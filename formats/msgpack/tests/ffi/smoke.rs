//! A Rust host of the C library: the declarations are `clever rust`'s (ffi.rs beside this file at build
//! time), the code is out/dist/clever_msgpack.c.
#[path = "ffi.rs"]
mod ffi;
use ffi::*;

fn main() {
    let mut buf = [0u8; 32];
    let mut out = [0u64; 4];
    unsafe {
        let n = clever_msgpack_put_int(buf.as_mut_ptr(), 32, 0, -129);
        assert_eq!((n, &buf[..3]), (3, &[0xd1, 0xff, 0x7f][..]));
        let m = n + clever_msgpack_put_ext(buf.as_mut_ptr(), 32, n, -2, b"z".as_ptr(), 1);
        assert_eq!(&buf[3..m as usize], &[0xd4, 0xfe, b'z']);
        assert_eq!(clever_msgpack_get_int(buf.as_ptr(), m, 0, out.as_mut_ptr(), 4), 3);
        assert_eq!(out[0] as i64, -129);
        assert_eq!(clever_msgpack_get_ext(buf.as_ptr(), m, n, out.as_mut_ptr(), 4), m);
        assert_eq!(out[0] as i64, -2);
        assert!(clever_msgpack_is_error(clever_msgpack_skip(buf.as_ptr(), 2, 0, 8)));
    }
    println!("Rust smoke: ok");
}
