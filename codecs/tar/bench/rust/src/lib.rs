use std::io::Cursor;
use std::os::unix::ffi::OsStrExt;
use std::slice;
use tar::{Archive, Builder, EntryType, Header};

#[repr(C)]
pub struct RustTarStats {
    pub entries: u64,
    pub files: u64,
    pub dirs: u64,
    pub links: u64,
    pub data_bytes: u64,
    pub path_bytes: u64,
    pub digest: u64,
}

#[inline]
fn fnv_byte(h: u64, b: u8) -> u64 {
    (h ^ (b as u64)).wrapping_mul(1099511628211u64)
}

#[inline]
fn fnv_u64(h: u64, v: u64) -> u64 {
    (h ^ v).wrapping_mul(1099511628211u64)
}

#[inline]
fn fnv_slice(mut h: u64, s: &[u8]) -> u64 {
    for &b in s {
        h = fnv_byte(h, b);
    }
    h
}

#[inline]
fn norm_typeflag(et: EntryType) -> u64 {
    let b = et.as_byte();
    if b == 0 { 48u64 } else { b as u64 }
}

#[no_mangle]
pub unsafe extern "C" fn rust_tar_scan(
    buf: *const u8,
    len: usize,
    out: *mut RustTarStats,
) -> i32 {
    if buf.is_null() || out.is_null() {
        return -1;
    }
    let data = slice::from_raw_parts(buf, len);
    let mut ar = Archive::new(Cursor::new(data));
    let iter = match ar.entries() {
        Ok(it) => it,
        Err(_) => return -2,
    };

    let mut st = RustTarStats {
        entries: 0,
        files: 0,
        dirs: 0,
        links: 0,
        data_bytes: 0,
        path_bytes: 0,
        digest: 14695981039346656037u64,
    };

    for entry_res in iter {
        let entry = match entry_res {
            Ok(e) => e,
            Err(_) => return -3,
        };
        let path_cow = match entry.path_bytes() {
            p => p,
        };
        let path_bytes = path_cow.as_ref();
        let link_cow = match entry.link_name_bytes() {
            Some(l) => l,
            None => std::borrow::Cow::Borrowed(&[][..]),
        };
        let link_bytes = link_cow.as_ref();

        let hdr = entry.header();
        let tf = norm_typeflag(hdr.entry_type());
        let mode = match hdr.mode() {
            Ok(m) => (m as u64) & 0xFFFu64,
            Err(_) => return -4,
        };
        let sz = entry.size();

        st.entries += 1;
        if tf == 48 || tf == 55 {
            st.files += 1;
        } else if tf == 53 {
            st.dirs += 1;
        } else if tf == 49 || tf == 50 {
            st.links += 1;
        }
        st.data_bytes = st.data_bytes.wrapping_add(sz);
        st.path_bytes = st.path_bytes.wrapping_add(path_bytes.len() as u64);

        st.digest = fnv_u64(st.digest, tf);
        st.digest = fnv_u64(st.digest, mode);
        st.digest = fnv_u64(st.digest, sz);
        st.digest = fnv_u64(st.digest, path_bytes.len() as u64);
        st.digest = fnv_slice(st.digest, path_bytes);
        st.digest = fnv_u64(st.digest, link_bytes.len() as u64);
        if !link_bytes.is_empty() {
            st.digest = fnv_slice(st.digest, link_bytes);
        }
    }

    *out = st;
    0
}

#[no_mangle]
pub unsafe extern "C" fn rust_tar_write_batch(
    paths: *const *const u8,
    path_lens: *const usize,
    datas: *const *const u8,
    data_lens: *const usize,
    modes: *const u32,
    count: usize,
    out_buf: *mut u8,
    out_cap: usize,
) -> i64 {
    if out_buf.is_null() {
        return -1;
    }
    let out_slice = slice::from_raw_parts_mut(out_buf, out_cap);
    let mut cursor = Cursor::new(out_slice);
    {
        let mut builder = Builder::new(&mut cursor);
        for i in 0..count {
            let p_ptr = *paths.add(i);
            let p_len = *path_lens.add(i);
            let d_ptr = *datas.add(i);
            let d_len = *data_lens.add(i);
            let mode = *modes.add(i);

            let p_bytes = slice::from_raw_parts(p_ptr, p_len);
            let p_os = std::ffi::OsStr::from_bytes(p_bytes);
            let d_bytes = if d_len == 0 {
                &[][..]
            } else {
                slice::from_raw_parts(d_ptr, d_len)
            };

            let mut hdr = Header::new_ustar();
            hdr.set_entry_type(EntryType::Regular);
            hdr.set_mode(mode);
            hdr.set_uid(0);
            hdr.set_gid(0);
            hdr.set_mtime(1700000000);
            hdr.set_size(d_len as u64);
            if builder.append_data(&mut hdr, p_os, d_bytes).is_err() {
                return -2;
            }
        }
        if builder.finish().is_err() {
            return -3;
        }
    }
    cursor.position() as i64
}
