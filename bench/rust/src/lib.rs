//! A C ABI over quiche's packet, frame, crypto, QPACK and recovery layers, for the interop tests
//! (tests/c/interop.c) and the benchmark (bench/c/bench.c). Every timed loop is in here, so a
//! row pays one foreign call per batch on either side.
#![allow(clippy::missing_safety_doc)]

use std::hint::black_box;
use std::slice;
use std::time::{Duration, Instant};

use octets::{Octets, OctetsMut};
use quiche::crypto::{self, Algorithm, Open, Seal};
use quiche::frame::Frame;
use quiche::h3::{self, NameValue};
use quiche::packet::{self, Epoch, Type};
use quiche::ranges::RangeSet;
use quiche::recovery::{HandshakeStatus, Recovery, RecoveryConfig, RecoveryOps, Sent};

unsafe fn sl<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if n == 0 { &[] } else { slice::from_raw_parts(p, n) }
}
unsafe fn slm<'a>(p: *mut u8, n: usize) -> &'a mut [u8] {
    if n == 0 { &mut [] } else { slice::from_raw_parts_mut(p, n) }
}
fn alg(a: u64) -> Algorithm {
    if a == 1 { Algorithm::AES128_GCM } else { Algorithm::ChaCha20_Poly1305 }
}
fn ptype(t: u64) -> Type {
    match t { 0 => Type::Initial, 1 => Type::ZeroRTT, 2 => Type::Handshake, _ => Type::Short }
}

// ---- varints ------------------------------------------------------------------------------

#[no_mangle]
pub unsafe extern "C" fn q_varints_decode(b: *const u8, n: usize, out: *mut u64, cap: usize) -> usize {
    let mut o = Octets::with_slice(sl(b, n));
    let mut k = 0;
    while o.cap() > 0 && k < cap {
        match o.get_varint() { Ok(v) => { *out.add(k) = v; k += 1; }, Err(_) => return usize::MAX }
    }
    k
}
#[no_mangle]
pub unsafe extern "C" fn q_varints_encode(out: *mut u8, cap: usize, v: *const u64, n: usize) -> usize {
    let mut o = OctetsMut::with_slice(slm(out, cap));
    for i in 0..n { if o.put_varint(*v.add(i)).is_err() { return usize::MAX; } }
    o.off()
}
#[no_mangle]
pub unsafe extern "C" fn qb_varints_decode(iters: u64, b: *const u8, n: usize, out: *mut u64, cap: usize) {
    for _ in 0..iters { black_box(q_varints_decode(black_box(b), n, out, cap)); }
}
#[no_mangle]
pub unsafe extern "C" fn qb_varints_encode(iters: u64, out: *mut u8, cap: usize, v: *const u64, n: usize) {
    for _ in 0..iters { black_box(q_varints_encode(out, cap, black_box(v), n)); }
}

// ---- keys and packets -----------------------------------------------------------------------

pub struct Keys { open: Open, seal: Seal }

/// Both directions of one traffic secret.
#[no_mangle]
pub unsafe extern "C" fn q_keys(a: u64, secret: *const u8) -> *mut Keys {
    let s = sl(secret, 32);
    Box::into_raw(Box::new(Keys { open: Open::from_secret(alg(a), s).unwrap(), seal: Seal::from_secret(alg(a), s).unwrap() }))
}
/// The Initial keys of a client's destination connection ID: the server's view.
#[no_mangle]
pub unsafe extern "C" fn q_initial_keys(dcid: *const u8, n: usize, server: u64) -> *mut Keys {
    let (open, seal) = crypto::derive_initial_key_material(sl(dcid, n), 1, server != 0, false).unwrap();
    Box::into_raw(Box::new(Keys { open, seal }))
}
#[no_mangle]
pub unsafe extern "C" fn q_keys_next(k: *mut Keys) -> *mut Keys {
    let k = &*k;
    Box::into_raw(Box::new(Keys { open: k.open.derive_next_packet_key().unwrap(), seal: k.seal.derive_next_packet_key().unwrap() }))
}
#[no_mangle]
pub unsafe extern "C" fn q_keys_free(k: *mut Keys) { drop(Box::from_raw(k)) }

/// buf holds a header of h bytes ending in an n-byte packet number, then p bytes of payload.
#[no_mangle]
pub unsafe extern "C" fn q_protect(k: *mut Keys, buf: *mut u8, cap: usize, h: usize, pn: u64, n: usize, p: usize) -> usize {
    let mut b = OctetsMut::with_slice(slm(buf, cap));
    packet::encrypt_pkt(&mut b, pn, n, p, h, None, &mut (*k).seal).unwrap_or(usize::MAX)
}
/// A whole received packet: header parsed, unprotected, opened in place. res: packet number,
/// its length, payload offset, payload length, packet type.
#[no_mangle]
pub unsafe extern "C" fn q_unprotect(k: *mut Keys, buf: *mut u8, n: usize, dcid_len: usize, largest: u64, res: *mut u64) -> i32 {
    let mut b = OctetsMut::with_slice(slm(buf, n));
    let mut hdr = match packet::Header::from_bytes(&mut b, dcid_len) { Ok(h) => h, Err(_) => return -1 };
    let len = if hdr.ty == Type::Short { b.cap() } else {
        match b.get_varint() { Ok(v) => v as usize, Err(_) => return -2 }
    };
    if len > b.cap() { return -2 }
    if packet::decrypt_hdr(&mut b, &mut hdr, &(*k).open).is_err() { return -3 }
    let pn = packet::decode_pkt_num(largest, hdr.pkt_num, hdr.pkt_num_len);
    let off = b.off();
    match packet::decrypt_pkt(&mut b, pn, hdr.pkt_num_len, len, &(*k).open) {
        Ok(p) => {
            *res = pn;
            *res.add(1) = hdr.pkt_num_len as u64;
            *res.add(2) = off as u64;
            *res.add(3) = p.len() as u64;
            *res.add(4) = match hdr.ty { Type::Initial => 0, Type::ZeroRTT => 1, Type::Handshake => 2, _ => 5 };
            0
        },
        Err(_) => -4,
    }
}
#[no_mangle]
pub extern "C" fn q_pn_decode(largest: u64, t: u64, n: u64) -> u64 { packet::decode_pkt_num(largest, t, n as usize) }
#[no_mangle]
pub extern "C" fn q_pn_len(pn: u64, acked: u64) -> u64 { packet::pkt_num_len(pn, acked) as u64 }

#[no_mangle]
pub unsafe extern "C" fn qb_protect(iters: u64, k: *mut Keys, buf: *mut u8, cap: usize, hdr: *const u8, h: usize, n: usize, p: usize, pn: u64) {
    for i in 0..iters {
        std::ptr::copy_nonoverlapping(hdr, buf, h);
        *buf.add(h - 2) = ((pn + i) >> 8) as u8;
        *buf.add(h - 1) = (pn + i) as u8;
        black_box(q_protect(k, black_box(buf), cap, h, pn + i, n, p));
    }
}
/// Protect then unprotect a packet, in place; a new packet number (2 bytes) each time.
#[no_mangle]
pub unsafe extern "C" fn qb_roundtrip(iters: u64, k: *mut Keys, buf: *mut u8, cap: usize, hdr: *const u8, h: usize, n: usize, p: usize, dcid_len: usize, pn: u64) -> u64 {
    let mut bad = 0;
    let mut res = [0u64; 5];
    for i in 0..iters {
        std::ptr::copy_nonoverlapping(hdr, buf, h);
        *buf.add(h - 2) = ((pn + i) >> 8) as u8;
        *buf.add(h - 1) = (pn + i) as u8;
        let t = q_protect(k, black_box(buf), cap, h, pn + i, n, p);
        bad += (q_unprotect(k, buf, t, dcid_len, pn + i - 1, res.as_mut_ptr()) != 0) as u64;
    }
    bad
}
/// A received Initial: the datagram copied in (as recv does), header parsed, unprotected, opened,
/// every frame parsed. derive: the Initial keys are derived first, as for a client's first packet.
#[no_mangle]
pub unsafe extern "C" fn qb_initial(iters: u64, pkt: *const u8, n: usize, buf: *mut u8, derive: u64) -> u64 {
    let mut frames = 0;
    let mut res = [0u64; 5];
    let mut keys = None;
    for _ in 0..iters {
        std::ptr::copy_nonoverlapping(black_box(pkt), buf, n);
        if derive != 0 || keys.is_none() {
            let mut b = OctetsMut::with_slice(slm(buf, n));
            let hdr = packet::Header::from_bytes(&mut b, 0).unwrap();
            let (open, seal) = crypto::derive_initial_key_material(&hdr.dcid, 1, true, false).unwrap();
            keys = Some(Keys { open, seal });
        }
        let k = keys.as_mut().unwrap();
        if q_unprotect(k, buf, n, 0, 0, res.as_mut_ptr()) != 0 { return u64::MAX; }
        frames += q_frames_parse(buf.add(res[2] as usize), res[3] as usize, 0);
    }
    frames
}
#[no_mangle]
pub unsafe extern "C" fn qb_initial_keys(iters: u64, dcid: *const u8, n: usize) {
    for _ in 0..iters { black_box(crypto::derive_initial_key_material(black_box(sl(dcid, n)), 1, true, false).unwrap()); }
}

// ---- frames ---------------------------------------------------------------------------------

#[no_mangle]
pub unsafe extern "C" fn q_frames_parse(b: *const u8, n: usize, t: u64) -> u64 {
    let mut o = Octets::with_slice(sl(b, n));
    let mut k = 0;
    while o.cap() > 0 {
        match Frame::from_bytes(&mut o, ptype(t)) { Ok(f) => { black_box(&f); k += 1; }, Err(_) => return u64::MAX }
    }
    k
}
/// Parses and writes back: the length, or usize::MAX.
#[no_mangle]
pub unsafe extern "C" fn q_frames_echo(b: *const u8, n: usize, t: u64, out: *mut u8, cap: usize) -> usize {
    let mut o = Octets::with_slice(sl(b, n));
    let mut w = OctetsMut::with_slice(slm(out, cap));
    while o.cap() > 0 {
        match Frame::from_bytes(&mut o, ptype(t)) {
            Ok(f) => if f.to_bytes(&mut w).is_err() { return usize::MAX },
            Err(_) => return usize::MAX,
        }
    }
    w.off()
}
#[no_mangle]
pub unsafe extern "C" fn qb_frames_parse(iters: u64, b: *const u8, n: usize, t: u64) -> u64 {
    let mut k = 0;
    for _ in 0..iters { k += q_frames_parse(black_box(b), n, t); }
    k
}
pub struct Frames(Vec<Frame>);
#[no_mangle]
pub unsafe extern "C" fn q_frames(b: *const u8, n: usize, t: u64) -> *mut Frames {
    let mut o = Octets::with_slice(sl(b, n));
    let mut v = Vec::new();
    while o.cap() > 0 { v.push(Frame::from_bytes(&mut o, ptype(t)).unwrap()); }
    Box::into_raw(Box::new(Frames(v)))
}
#[no_mangle]
pub unsafe extern "C" fn q_frames_write(f: *const Frames, out: *mut u8, cap: usize) -> usize {
    let mut w = OctetsMut::with_slice(slm(out, cap));
    for x in &(*f).0 { if x.to_bytes(&mut w).is_err() { return usize::MAX } }
    w.off()
}
#[no_mangle]
pub unsafe extern "C" fn qb_frames_write(iters: u64, f: *const Frames, out: *mut u8, cap: usize) {
    for _ in 0..iters { black_box(q_frames_write(black_box(f), out, cap)); }
}

// ---- HTTP/3 and QPACK ---------------------------------------------------------------------------

pub struct Headers(Vec<h3::Header>);
/// fields: 4 words each (name offset, name length, value offset, value length) into src.
#[no_mangle]
pub unsafe extern "C" fn q_headers(src: *const u8, fields: *const u32, n: usize) -> *mut Headers {
    let f = slice::from_raw_parts(fields, 4 * n);
    let v = (0..n).map(|i| {
        let w = &f[4 * i..4 * i + 4];
        h3::Header::new(sl(src.add(w[0] as usize), (w[1] & 0x7fff_ffff) as usize), sl(src.add(w[2] as usize), w[3] as usize))
    }).collect();
    Box::into_raw(Box::new(Headers(v)))
}
#[no_mangle]
pub unsafe extern "C" fn q_qpack_encode(h: *const Headers, out: *mut u8, cap: usize) -> usize {
    h3::qpack::Encoder::new().encode(&(*h).0, slm(out, cap)).unwrap_or(usize::MAX)
}
/// A HEADERS frame: the section encoded, then the frame written around it.
#[no_mangle]
pub unsafe extern "C" fn q_headers_frame(h: *const Headers, tmp: *mut u8, tcap: usize, out: *mut u8, cap: usize) -> usize {
    let n = match h3::qpack::Encoder::new().encode(&(*h).0, slm(tmp, tcap)) { Ok(n) => n, Err(_) => return usize::MAX };
    let mut b = OctetsMut::with_slice(slm(out, cap));
    b.put_varint(h3::frame::HEADERS_FRAME_TYPE_ID).unwrap();
    b.put_varint(n as u64).unwrap();
    b.put_bytes(sl(tmp, n)).unwrap();
    b.off()
}
/// Decodes a section; out gets `name \0 value \n` lines. The number of fields, or usize::MAX.
#[no_mangle]
pub unsafe extern "C" fn q_qpack_decode(b: *const u8, n: usize, out: *mut u8, cap: usize, used: *mut usize) -> usize {
    match h3::qpack::Decoder::new().decode(sl(b, n), u64::MAX >> 8) {
        Ok(v) => {
            let o = slm(out, cap);
            let mut p = 0;
            for h in &v {
                for part in [h.name(), h.value()] {
                    if p + part.len() + 1 > cap { return usize::MAX; }
                    o[p..p + part.len()].copy_from_slice(part);
                    p += part.len();
                    o[p] = b'\n';
                    p += 1;
                }
            }
            *used = p;
            v.len()
        },
        Err(_) => usize::MAX,
    }
}
#[no_mangle]
pub unsafe extern "C" fn qb_headers_frame(iters: u64, h: *const Headers, tmp: *mut u8, tcap: usize, out: *mut u8, cap: usize) {
    for _ in 0..iters { black_box(q_headers_frame(black_box(h), tmp, tcap, out, cap)); }
}
/// frame: a HEADERS frame. Its header is parsed, then the section.
#[no_mangle]
pub unsafe extern "C" fn qb_headers_decode(iters: u64, frame: *const u8, n: usize) -> u64 {
    let mut k = 0;
    for _ in 0..iters {
        let mut b = Octets::with_slice(black_box(sl(frame, n)));
        let ty = b.get_varint().unwrap();
        let len = b.get_varint().unwrap();
        black_box(ty);
        let sec = b.get_bytes(len as usize).unwrap();
        let v = h3::qpack::Decoder::new().decode(sec.buf(), u64::MAX >> 8).unwrap();
        k += black_box(&v).len() as u64;
    }
    k
}
/// SETTINGS, GOAWAY and MAX_PUSH_ID as quiche writes them
#[no_mangle]
pub unsafe extern "C" fn q_h3_goaway(id: u64, out: *mut u8, cap: usize) -> usize {
    let mut b = OctetsMut::with_slice(slm(out, cap));
    h3::frame::Frame::GoAway { id }.to_bytes(&mut b).unwrap();
    b.off()
}
#[no_mangle]
pub unsafe extern "C" fn q_h3_max_push(id: u64, out: *mut u8, cap: usize) -> usize {
    let mut b = OctetsMut::with_slice(slm(out, cap));
    h3::frame::Frame::MaxPushId { push_id: id }.to_bytes(&mut b).unwrap();
    b.off()
}
/// res: max_field_section_size, qpack_max_table_capacity, qpack_blocked_streams; 0 ok
#[no_mangle]
pub unsafe extern "C" fn q_h3_settings_parse(b: *const u8, n: usize, res: *mut u64) -> i32 {
    match h3::frame::Frame::from_bytes(4, n as u64, sl(b, n)) {
        Ok(h3::frame::Frame::Settings { max_field_section_size, qpack_max_table_capacity, qpack_blocked_streams, .. }) => {
            *res = max_field_section_size.unwrap_or(u64::MAX);
            *res.add(1) = qpack_max_table_capacity.unwrap_or(u64::MAX);
            *res.add(2) = qpack_blocked_streams.unwrap_or(u64::MAX);
            0
        },
        _ => -1,
    }
}

// ---- recovery --------------------------------------------------------------------------------------

pub struct Rec { r: Recovery, base: Instant, hs: HandshakeStatus }

fn rec_config(cc: u64, mds: usize, max_ack_delay: u64) -> RecoveryConfig {
    let mut cfg = quiche::Config::new(quiche::PROTOCOL_VERSION).unwrap();
    cfg.set_cc_algorithm(if cc == 0 { quiche::CongestionControlAlgorithm::Reno } else { quiche::CongestionControlAlgorithm::CUBIC });
    cfg.enable_hystart(false);
    cfg.enable_pacing(false);
    cfg.set_max_send_udp_payload_size(mds);
    let mut c = RecoveryConfig::from_config(&cfg);
    c.max_ack_delay = Duration::from_nanos(max_ack_delay);
    c
}
fn sent(pn: u64, size: usize, now: Instant) -> Sent {
    Sent {
        pkt_num: pn, frames: Default::default(), time_sent: now, time_acked: None, time_lost: None, size,
        ack_eliciting: true, in_flight: true, delivered: 0, delivered_time: now, first_sent_time: now,
        is_app_limited: false, tx_in_flight: 0, lost: 0, has_data: true, is_pmtud_probe: false,
    }
}
fn hs() -> HandshakeStatus { HandshakeStatus { has_handshake_keys: true, peer_verified_address: true, completed: true } }

#[no_mangle]
pub extern "C" fn q_rec_new(cc: u64, mds: usize, max_ack_delay: u64) -> *mut Rec {
    let base = Instant::now();
    Box::into_raw(Box::new(Rec { r: Recovery::new_with_config(&rec_config(cc, mds, max_ack_delay)), base, hs: hs() }))
}
#[no_mangle]
pub unsafe extern "C" fn q_rec_free(r: *mut Rec) { drop(Box::from_raw(r)) }
#[no_mangle]
pub unsafe extern "C" fn q_rec_sent(r: *mut Rec, pn: u64, size: usize, now: u64) {
    let r = &mut *r;
    let t = r.base + Duration::from_nanos(now);
    r.r.on_packet_sent(sent(pn, size, t), Epoch::Application, r.hs, t, "");
}
/// ranges: pairs (smallest, largest). res: lost packets, acked bytes. delay in microseconds.
#[no_mangle]
pub unsafe extern "C" fn q_rec_ack(r: *mut Rec, ranges: *const u64, n: usize, delay_us: u64, now: u64, res: *mut u64) -> i32 {
    let r = &mut *r;
    let t = r.base + Duration::from_nanos(now);
    let mut s = RangeSet::default();
    for i in 0..n { s.insert(*ranges.add(2 * i)..*ranges.add(2 * i + 1) + 1); }
    match r.r.on_ack_received(&s, delay_us, Epoch::Application, r.hs, t, None, "") {
        Ok(o) => { *res = o.lost_packets as u64; *res.add(1) = o.acked_bytes as u64; 0 },
        Err(_) => -1,
    }
}
/// out: smoothed rtt, rttvar, min rtt (ns), cwnd, bytes in flight, the timer (ns, 0 none)
#[no_mangle]
pub unsafe extern "C" fn q_rec_get(r: *const Rec, out: *mut u64) {
    let r = &*r;
    *out = r.r.rtt().as_nanos() as u64;
    *out.add(1) = r.r.rttvar().as_nanos() as u64;
    *out.add(2) = r.r.min_rtt().map_or(0, |d| d.as_nanos() as u64);
    *out.add(3) = r.r.cwnd() as u64;
    *out.add(4) = r.r.bytes_in_flight() as u64;
    *out.add(5) = r.r.loss_detection_timer().map_or(0, |t| t.duration_since(r.base).as_nanos() as u64);
}
/// The recovery row: `rounds` steps of one connection; each sends `per` packets and processes an
/// ACK whose ranges (pairs, relative to the step's first packet number, largest first) are given;
/// the ACK's ranges are already decoded, as frames are in the other rows.
#[no_mangle]
pub unsafe extern "C" fn qb_rec(iters: u64, rounds: u64, per: u64, mds: usize, rel: *const u64, n: usize, cc: u64) -> u64 {
    // made once per process: quiche::Config holds a TLS context, which is no part of this row
    static CFG: std::sync::OnceLock<[RecoveryConfig; 2]> = std::sync::OnceLock::new();
    let cfg = CFG.get_or_init(|| [rec_config(0, mds, 25_000_000), rec_config(1, mds, 25_000_000)])[cc as usize];
    let mut acc = 0;
    for _ in 0..iters {
        let base = Instant::now();
        let mut r = Recovery::new_with_config(black_box(&cfg));
        r.update_app_limited(false);
        let h = hs();
        let mut now = base;
        let mut pn = 0u64;
        for _ in 0..rounds {
            for k in 0..per {
                now += Duration::from_micros(10);
                r.on_packet_sent(sent(pn + k, mds, now), Epoch::Application, h, now, "");
            }
            now += Duration::from_millis(20);
            let mut s = RangeSet::default();
            for i in 0..n { s.insert(pn + *rel.add(2 * i)..pn + *rel.add(2 * i + 1) + 1); }
            let o = r.on_ack_received(&s, 1000, Epoch::Application, h, now, None, "").unwrap();
            while r.next_acked_frame(Epoch::Application).is_some() {}
            while r.next_lost_frame(Epoch::Application).is_some() {}
            acc += o.lost_packets as u64;
            pn += per;
        }
        acc += r.cwnd() as u64;
    }
    acc
}

// ---- a live client and server ---------------------------------------------------------------------------

use std::sync::{Arc, Mutex};

#[derive(Clone)]
struct Log(Arc<Mutex<Vec<u8>>>);
impl std::io::Write for Log {
    fn write(&mut self, b: &[u8]) -> std::io::Result<usize> { self.0.lock().unwrap().extend_from_slice(b); Ok(b.len()) }
    fn flush(&mut self) -> std::io::Result<()> { Ok(()) }
}

pub struct Pair {
    client: quiche::Connection,
    server: quiche::Connection,
    h3c: Option<h3::Connection>,
    h3s: Option<h3::Connection>,
    log: Log,
    /// datagrams seen: (from the server?, bytes)
    seen: Vec<(bool, Vec<u8>)>,
    ca: std::net::SocketAddr,
    sa: std::net::SocketAddr,
}

fn config(cert: Option<(&str, &str)>) -> quiche::Config {
    let mut c = quiche::Config::new(quiche::PROTOCOL_VERSION).unwrap();
    if let Some((crt, key)) = cert {
        c.load_cert_chain_from_pem_file(crt).unwrap();
        c.load_priv_key_from_pem_file(key).unwrap();
    }
    c.set_application_protos(h3::APPLICATION_PROTOCOL).unwrap();
    c.set_initial_max_data(10_000_000);
    c.set_initial_max_stream_data_bidi_local(1_000_000);
    c.set_initial_max_stream_data_bidi_remote(1_000_000);
    c.set_initial_max_stream_data_uni(1_000_000);
    c.set_initial_max_streams_bidi(100);
    c.set_initial_max_streams_uni(10);
    c.verify_peer(false);
    c.log_keys();
    c
}

/// A client and a server of quiche in one process, handshake not started. cert, key: PEM files.
#[no_mangle]
pub unsafe extern "C" fn q_pair(cert: *const std::ffi::c_char, key: *const std::ffi::c_char, seed: u64) -> *mut Pair {
    let cert = std::ffi::CStr::from_ptr(cert).to_str().unwrap();
    let key = std::ffi::CStr::from_ptr(key).to_str().unwrap();
    let ca = "127.0.0.1:1234".parse().unwrap();
    let sa = "127.0.0.1:4321".parse().unwrap();
    let mut scid = [0u8; 16];
    scid[..8].copy_from_slice(&seed.to_le_bytes());
    let mut ssid = [0xA5u8; 16];
    ssid[..8].copy_from_slice(&(seed ^ 0x1234_5678).to_le_bytes());
    let log = Log(Arc::new(Mutex::new(Vec::new())));
    let mut client = quiche::connect(Some("quic.tech"), &quiche::ConnectionId::from_ref(&scid), ca, sa, &mut config(None)).unwrap();
    client.set_keylog(Box::new(log.clone()));
    let server = quiche::accept(&quiche::ConnectionId::from_ref(&ssid), None, sa, ca, &mut config(Some((cert, key)))).unwrap();
    Box::into_raw(Box::new(Pair { client, server, h3c: None, h3s: None, log, seen: Vec::new(), ca, sa }))
}

fn flush(from: &mut quiche::Connection, server: bool, seen: &mut Vec<(bool, Vec<u8>)>) -> Vec<Vec<u8>> {
    let mut v = Vec::new();
    let mut buf = [0u8; 1500];
    while let Ok((n, _)) = from.send(&mut buf) {
        seen.push((server, buf[..n].to_vec()));
        v.push(buf[..n].to_vec());
    }
    v
}

impl Pair {
    fn pump(&mut self) {
        loop {
            let a = flush(&mut self.client, false, &mut self.seen);
            let b = flush(&mut self.server, true, &mut self.seen);
            if a.is_empty() && b.is_empty() { break; }
            for mut d in a { let _ = self.server.recv(&mut d, quiche::RecvInfo { from: self.ca, to: self.sa }); }
            for mut d in b { let _ = self.client.recv(&mut d, quiche::RecvInfo { from: self.sa, to: self.ca }); }
        }
    }
}

/// Runs the handshake, then one HTTP/3 request and response. 0 when both sides finished.
#[no_mangle]
pub unsafe extern "C" fn q_pair_run(p: *mut Pair) -> i32 {
    let p = &mut *p;
    p.pump();
    if !p.client.is_established() || !p.server.is_established() { return -1; }
    let cfg = h3::Config::new().unwrap();
    p.h3c = Some(h3::Connection::with_transport(&mut p.client, &cfg).unwrap());
    p.h3s = Some(h3::Connection::with_transport(&mut p.server, &cfg).unwrap());
    p.pump();
    let req = [
        h3::Header::new(b":method", b"GET"), h3::Header::new(b":scheme", b"https"), h3::Header::new(b":authority", b"quic.tech"),
        h3::Header::new(b":path", b"/index.html?q=clever"), h3::Header::new(b"user-agent", b"quiche"),
        h3::Header::new(b"accept", b"*/*"), h3::Header::new(b"x-clever", b"interop"),
    ];
    p.h3c.as_mut().unwrap().send_request(&mut p.client, &req, true).unwrap();
    p.pump();
    let mut got = false;
    while let Ok((id, ev)) = p.h3s.as_mut().unwrap().poll(&mut p.server) {
        if let h3::Event::Headers { .. } = ev {
            got = true;
            let rsp = [h3::Header::new(b":status", b"200"), h3::Header::new(b"content-type", b"text/html; charset=utf-8"), h3::Header::new(b"server", b"quiche")];
            p.h3s.as_mut().unwrap().send_response(&mut p.server, id, &rsp, false).unwrap();
            p.h3s.as_mut().unwrap().send_body(&mut p.server, id, b"hello from quiche", true).unwrap();
        }
    }
    p.pump();
    while p.h3c.as_mut().unwrap().poll(&mut p.client).is_ok() {}
    p.pump();
    if got { 0 } else { -2 }
}
/// The client's key log (NSS format): its length.
#[no_mangle]
pub unsafe extern "C" fn q_pair_keylog(p: *const Pair, out: *mut u8, cap: usize) -> usize {
    let l = (*p).log.0.lock().unwrap();
    let n = l.len().min(cap);
    slm(out, n).copy_from_slice(&l[..n]);
    n
}
#[no_mangle]
pub unsafe extern "C" fn q_pair_datagrams(p: *const Pair) -> usize { (&(*p).seen).len() }
#[no_mangle]
pub unsafe extern "C" fn q_pair_datagram(p: *const Pair, i: usize, server: *mut u64, out: *mut u8) -> usize {
    let (s, d) = &(&(*p).seen)[i];
    *server = *s as u64;
    slm(out, d.len()).copy_from_slice(d);
    d.len()
}
/// Delivers a datagram to the server (or the client): 0 when quiche took it.
#[no_mangle]
pub unsafe extern "C" fn q_pair_deliver(p: *mut Pair, to_server: u64, d: *mut u8, n: usize) -> i32 {
    let p = &mut *p;
    let r = if to_server != 0 { p.server.recv(slm(d, n), quiche::RecvInfo { from: p.ca, to: p.sa }) }
        else { p.client.recv(slm(d, n), quiche::RecvInfo { from: p.sa, to: p.ca }) };
    match r { Ok(_) => 0, Err(_) => -1 }
}
/// Everything the server has received on the next stream with data, as `stream id` and bytes; the
/// HTTP/3 layer is not involved.
#[no_mangle]
pub unsafe extern "C" fn q_pair_stream(p: *mut Pair, id: u64, out: *mut u8, cap: usize, fin: *mut u64) -> usize {
    match (*p).server.stream_recv(id, slm(out, cap)) {
        Ok((n, f)) => { *fin = f as u64; n },
        Err(_) => usize::MAX,
    }
}
/// The server's HTTP/3 layer polls: header fields (name \n value \n ..) of the next request.
#[no_mangle]
pub unsafe extern "C" fn q_pair_request(p: *mut Pair, out: *mut u8, cap: usize) -> usize {
    let p = &mut *p;
    let o = slm(out, cap);
    while let Ok((_, ev)) = p.h3s.as_mut().unwrap().poll(&mut p.server) {
        if let h3::Event::Headers { list, .. } = ev {
            let mut k = 0;
            for h in &list {
                for part in [h.name(), h.value()] {
                    o[k..k + part.len()].copy_from_slice(part);
                    k += part.len();
                    o[k] = b'\n';
                    k += 1;
                }
            }
            return k;
        }
    }
    usize::MAX
}
