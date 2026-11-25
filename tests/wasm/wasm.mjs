// The wasm module against native: no imports; RFC 9001 Appendix A byte for byte; the fuzzer's
// cases with the outcome hashes native gave.
//   node tests/wasm/wasm.mjs MODULE VECTORS CASES
import fs from 'node:fs';
const [, , mod, vecFile, caseFile] = process.argv;
const m = new WebAssembly.Module(fs.readFileSync(mod));
if (WebAssembly.Module.imports(m).length) throw new Error('imports');
const x = new WebAssembly.Instance(m, {}).exports;
const names = Object.keys(x).filter((n) => n.startsWith('quic_'));
const base = (Number(x.__heap_base.value ?? x.__heap_base) + 4095) & ~4095;
if (x.memory.buffer.byteLength < base + (1 << 21)) x.memory.grow(Math.ceil((base + (1 << 21) - x.memory.buffer.byteLength) / 65536));
const mem = () => new Uint8Array(x.memory.buffer);
let top = base;
const alloc = (n) => { const p = top; top = (top + n + 63) & ~63; return p; };
const put = (b) => { const p = alloc(b.length); mem().set(b, p); return p; };
const B = BigInt;
const u64 = (p, k = 0) => new DataView(x.memory.buffer).getBigUint64(p + 8 * k, true);
const U = (v) => BigInt.asUintN(64, v);
const isErr = (v) => U(v) >= 0xFFFFFFFFFFFFFF00n;
let checks = 0;
const check = (c, what) => { checks++; if (!c) throw new Error('FAIL ' + what); };

const hex = (s) => Uint8Array.from(s.match(/../g).map((h) => parseInt(h, 16)));
const vec = Object.fromEntries(fs.readFileSync(vecFile, 'utf8').trim().split('\n').map((l) => l.split(' ')).map(([n, v]) => [n, hex(v)]));
const eq = (p, v) => Buffer.compare(Buffer.from(mem().subarray(p, p + v.length)), Buffer.from(v)) === 0;
const NO_PN = 0xFFFFFFFFFFFFFFFFn;

// ---- Appendix A
{
  const cs = alloc(32), ss = alloc(32), ks = alloc(3328), out = alloc(4096), h = alloc(96), res = alloc(32);
  const dcid = put(vec.dcid);
  check(x.quic_initial_secrets(cs, ss, dcid, 8n) === 0n, 'secrets');
  check(eq(cs, vec.client_secret) && eq(ss, vec.server_secret), 'A.1');
  for (const w of ['client', 'server']) {
    check(x.quic_keys_install(ks, 1n, w === 'client' ? cs : ss) === 0n, 'install');
    check(eq(ks + 384 * 8, vec[w + '_iv']), 'iv');
    const pl = new Uint8Array(w === 'client' ? 1162 : vec.server_frames.length); pl.set(vec[w + '_frames']);
    const pn = w === 'client' ? 2n : 1n, hd = put(vec[w + '_header']), pp = put(pl);
    check(U(x.quic_protect(ks, 1n, out, 4096n, hd, B(vec[w + '_header'].length), pn, pp, B(pl.length))) === B(vec[w + '_packet'].length), 'len');
    check(eq(out, vec[w + '_packet']), 'A.2/3 ' + w);
    const pk = put(vec[w + '_packet']), n = B(vec[w + '_packet'].length);
    check(x.quic_header_parse(pk, n, 0n, h) === 0n, 'parse');
    check(U(x.quic_unprotect(ks, 1n, out, 4096n, pk, n, u64(h, 8), NO_PN, res)) === B(pl.length) && eq(out, pl) && u64(res) === pn, 'open');
  }
  const r = put(vec.retry_packet), tag = alloc(16);
  check(x.quic_retry_tag(tag, dcid, 8n, r, B(vec.retry_packet.length - 16)) === 0n && eq(tag, vec.retry_packet.subarray(-16)), 'A.4');
  check(x.quic_keys_install(ks, 2n, put(vec.chacha_secret)) === 0n, 'install');
  check(U(x.quic_protect(ks, 2n, out, 4096n, put(vec.chacha_header), 4n, 654360564n, put(Uint8Array.of(1)), 1n)) === 21n && eq(out, vec.chacha_packet), 'A.5');
}
const vectors = checks;

// ---- the fuzzer's cases
const ksA = alloc(3328), ksC = alloc(3328);
{
  const s = put(Uint8Array.from({ length: 32 }, (_, i) => (i * 7 + 1) & 255));
  x.quic_keys_install(ksA, 1n, s); x.quic_keys_install(ksC, 2n, s);
}
const mark = top;
let hs;
const mix = (p, n) => { const b = mem().subarray(p, p + n); for (let i = 0; i < n; i++) hs = U((hs ^ B(b[i])) * 0x100000001B3n); };
const scratch = alloc(8);
const mix64 = (v) => { new DataView(x.memory.buffer).setBigUint64(scratch, U(v), true); mix(scratch, 8); };
const mark2 = top;
const f = fs.readFileSync(caseFile);
let at = 0, cases = 0;
while (at < f.length) {
  const kind = f[at], p1 = f.readBigUInt64LE(at + 1), n = f.readUInt32LE(at + 9), inp = f.subarray(at + 13, at + 13 + n), want = f.readBigUInt64LE(at + 13 + n);
  at += 21 + n; cases++;
  top = mark2;
  hs = 14695981039346656037n;
  const p = put(inp), N = B(n);
  if (kind === 1) {
    const recs = alloc(64 * n + 64), rg = alloc(16 * n + 128), stop = alloc(32);
    mem().fill(0, stop, stop + 32);
    const c = U(x.quic_frames_decode(p, N, p1, recs, 8n * N + 8n, rg, 2n * N + 16n, stop));
    mix64(c); mix(stop, 24);
    if (!isErr(c)) {
      for (let i = 0; i < Number(c); i++) {
        const r = recs + 64 * i, ty = u64(r);
        if (ty === 2n || ty === 3n) for (let j = 0; j < Number(u64(r, 3)); j++) mix(rg + 16 * (Number(u64(r, 4)) + j), 16);
        mix64(ty);
      }
      const o = alloc(2 * n + 64), w = U(x.quic_frames_encode(o, 2n * N + 64n, recs, 8n * c, c, p, N, rg, 2n * N + 16n));
      mix(o, Number(w));
    }
  } else if (kind === 2) {
    const v = alloc(8 * n + 8), c = U(x.quic_varints_decode(p, N, v, N));
    mix64(c); if (!isErr(c)) mix(v, 8 * Number(c));
  } else if (kind === 3) {
    const h = alloc(96), res = alloc(32), o = alloc(n + 1), cl = p1 & 31n, alg = (p1 >> 5n) & 3n, ks = alg === 1n ? ksA : ksC;
    const e = U(x.quic_header_parse(p, N, cl, h));
    mix64(e); mix(h, 96);
    if (e === 0n && (u64(h) <= 2n || u64(h) === 5n)) mix64(x.quic_unprotect(ks, alg, o, N, p, u64(h, 10), u64(h, 8), p1 >> 8n, res));
  } else if (kind === 4) {
    const o = alloc(8192), fl = alloc(16 * n + 16), used = alloc(16);
    const c = U(x.quic_qpack_decode(p, N, o, 8192n, fl, 4n * (N + 1n), p1, used));
    mix64(c);
    if (!isErr(c)) {
      const un = u64(used), wc = 4n * un + 16n * c + 16n, w = alloc(Number(wc));
      mix(o, Number(un)); mix(fl, 16 * Number(c));
      mix(w, Number(U(x.quic_qpack_encode(w, wc, o, un, fl, 4n * c, c))));
    }
  } else if (kind === 5) {
    const rec = alloc(64), ss = alloc(512);
    mix64(x.quic_h3_decode(p, N, 0n, p1, rec, ss, 64n)); mix(rec, 64);
  }
  check(hs === want, `case ${cases} kind ${kind}`);
}

// ---- recovery: a short trace
{
  top = mark2;
  const cap = 64n, nw = Number(x.quic_rec_size(cap)), st = alloc(8 * nw), a = alloc(512), l = alloc(512), res = alloc(32);
  check(x.quic_rec_init(st, B(nw), cap, 1200n, 0n, 25000000n, 1n) === 0n, 'rec init');
  for (let i = 0n; i < 10n; i++) check(x.quic_rec_sent(st, B(nw), 2n, i, 1200n, 3n, 1000000n + i) === 0n, 'sent');
  const rg = put(new Uint8Array(new BigUint64Array([9n, 9n, 4n, 6n]).buffer));
  check(x.quic_rec_ack(st, B(nw), 2n, rg, 4n, 0n, 2n, 0n, 0n, 31000000n, a, 64n, l, 64n, res) === 0n, 'ack');
  check(u64(res) === 4n && u64(res, 1) === 4n && u64(l) === 0n && u64(l, 3) === 3n && u64(st, 11) === 2400n, 'acked 4, lost 0..3 by threshold, 7 and 8 in flight');
}
console.log(`   ${mod}: ${names.length} exports, 0 imports; ${vectors} vector checks; ${cases} fuzz cases with native's outcome`);
