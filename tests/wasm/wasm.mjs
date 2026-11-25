// The wasm module in Node: no imports, the published vectors, a handshake with traffic, and
// the fuzz cases dumped by tests/c/fuzz.c -d (same result, same state after, byte for byte).
//   node tests/wasm/wasm.mjs MODULE VECTORS [CASES]
import fs from 'node:fs';
import crypto from 'node:crypto';
const [, , modPath, vecPath, casePath] = process.argv;
const mod = new WebAssembly.Module(fs.readFileSync(modPath));
const imports = WebAssembly.Module.imports(mod);
if (imports.length) { console.error('imports:', imports); process.exit(1); }
const x = new WebAssembly.Instance(mod, {}).exports;
const base = (Number(x.__heap_base?.value ?? 65536) + 65535) & ~65535;
const need = base + (1 << 21);
if (x.memory.buffer.byteLength < need) x.memory.grow(Math.ceil((need - x.memory.buffer.byteLength) / 65536));
const M = new Uint8Array(x.memory.buffer), D = new DataView(x.memory.buffer);
let top = base;
const alloc = n => { const p = top; top += (n + 15) & ~15; if (top > M.length) throw new Error('memory'); return p; };
const put = b => { const p = alloc(b.length || 1); M.set(b, p); return p; };
const get = (p, n) => Buffer.from(M.subarray(p, p + n));
const hex = h => (h === '-' ? Buffer.alloc(0) : Buffer.from(h, 'hex'));
const N = n => BigInt(n);
const u64 = v => BigInt.asUintN(64, v);
let total = 0, fails = 0;
const check = (ok, what) => { total++; if (!ok) { fails++; if (fails < 20) console.log('FAIL', what); } };

// vectors
let line = 0;
for (const l of fs.readFileSync(vecPath, 'utf8').split('\n')) {
  line++;
  const w = l.split(' ');
  if (!w[0] || w[0] === '#') continue;
  top = base;
  const out = alloc(32), o2 = alloc(32), o3 = alloc(32);
  const b = w.slice(1).map(h => (/^[0-9a-f]*$|^-$/.test(h) && h.length % 2 === 0 || h === '-' ? hex(h) : Buffer.alloc(0)));
  if (w[0] === 'x25519') { x.wg_x25519(out, put(b[0]), put(b[1])); check(get(out, 32).equals(b[2]), 'x25519 ' + line); }
  else if (w[0] === 'x25519base') { x.wg_public_key(out, put(b[0])); check(get(out, 32).equals(b[1]), 'base ' + line); }
  else if (w[0] === 'blake2s') { const nn = parseInt(w[1], 16); x.wg_blake2s(out, N(nn), put(b[1]), N(b[1].length), put(b[2]), N(b[2].length)); check(get(out, nn).equals(b[3]), 'blake2s ' + line); }
  else if (w[0] === 'poly1305') { x.wg_poly1305(out, put(b[0]), put(b[1]), N(b[1].length)); check(get(out, 16).equals(b[2]), 'poly ' + line); }
  else if (w[0] === 'hchacha') { x.wg_hchacha20(out, put(b[0]), put(b[1])); check(get(out, 32).equals(b[2]), 'hchacha'); }
  else if (w[0] === 'kdf') { x.wg_kdf(out, o2, o3, 3n, put(Buffer.concat([b[0], Buffer.alloc(32)]).subarray(0, 32)), put(b[1]), N(b[1].length)); check(get(out, 32).equals(b[2]) && get(o2, 32).equals(b[3]) && get(o3, 32).equals(b[4]), 'kdf'); }
  else if (w[0] === 'aead' || w[0] === 'xaead') {
    const [key, nonce, aad, pt, ct] = b, p = put(pt), c = alloc(pt.length + 16), t = alloc(16);
    const k = put(key), n = put(nonce), a = put(aad);
    const seal = w[0] === 'aead' ? x.wg_aead_seal : x.wg_xaead_seal, open = w[0] === 'aead' ? x.wg_aead_open : x.wg_xaead_open;
    seal(c, N(pt.length), t, k, n, a, N(aad.length), p, N(pt.length));
    check(Buffer.concat([get(c, pt.length), get(t, 16)]).equals(ct), 'seal ' + line);
    const d = alloc(pt.length + 16);
    check(open(d, N(pt.length), t, k, n, a, N(aad.length), c, N(pt.length)) === 1 && get(d, pt.length).equals(pt), 'open ' + line);
    M[t] ^= 1;
    check(open(d, N(pt.length), t, k, n, a, N(aad.length), c, N(pt.length)) === 0 && get(d, pt.length).equals(Buffer.alloc(pt.length)), 'tamper ' + line);
  }
}
const vecs = total;

// a handshake and traffic, keys cross-checked with Node's own X25519
top = base;
const key = () => { const { privateKey, publicKey } = crypto.generateKeyPairSync('x25519'); return [privateKey.export({ format: 'der', type: 'pkcs8' }).subarray(-32), publicKey.export({ format: 'der', type: 'spki' }).subarray(-32)]; };
const [ska, pka] = key(), [skb, pkb] = key(), psk = crypto.randomBytes(32);
const tun = (sk, peer) => { const st = alloc(2048), ks = alloc(704); check(u64(x.wg_init(st, ks, put(sk), put(peer), put(psk))) === 0n, 'init'); check(get(st + 72, 32).length === 32, 'st'); return { st, ks }; };
const a = tun(ska, pkb), b = tun(skb, pka);
check(get(a.st + 72, 32).equals(pka) && get(b.st + 72, 32).equals(pkb), 'public keys agree with Node');
const m = alloc(148), r = alloc(92), pkt = alloc(20000), out = alloc(20000), tai = put(Buffer.from('400000000000000100000001', 'hex'));
check(x.wg_initiate(a.st, a.ks, m, 148n, put(crypto.randomBytes(32)), 7n, tai, 1000n) === 148n, 'initiate');
check(x.wg_consume_initiation(b.st, b.ks, m, 148n, 1000n) === 0n, 'consume initiation');
check(x.wg_respond(b.st, b.ks, r, 92n, put(crypto.randomBytes(32)), 9n, 1000n) === 92n, 'respond');
check(x.wg_consume_response(a.st, a.ks, r, 92n, 1000n) === 0n, 'consume response');
for (let n = 20; n < 9000; n += 1 + (n >> 4)) for (const [s, d] of [[a, b], [b, a]]) {
  const p = crypto.randomBytes(n); p[0] = 0x45; p[2] = n >> 8; p[3] = n;
  const keep = top;
  const k = x.wg_encap(s.st, s.ks, pkt, 20000n, put(p), N(n), 1420n, 1000n);
  check(x.wg_decap(d.st, d.ks, out, 20000n, pkt, k, 1000n) === N(n) && get(out, n).equals(p), 'traffic ' + n);
  check(u64(x.wg_decap(d.st, d.ks, out, 20000n, pkt, k, 1000n)) === 0xFFFFFFFFFFFFFF07n, 'replay');
  M[pkt + 8] ^= 0x40; check(u64(x.wg_decap(d.st, d.ks, out, 20000n, pkt, k, 1000n)) >= 0xFFFFFFFFFFFFFF00n, 'tampered');
  top = keep;
}
const live = total - vecs;

// fuzz cases
let cases = 0;
if (casePath) {
  const f = fs.readFileSync(casePath);
  let p = 0;
  while (p < f.length) {
    const kind = f.readUInt32LE(p), k = f.readUInt32LE(p + 4), lo = f.readUInt32LE(p + 8), now = f.readBigUInt64LE(p + 12), want = f.readBigUInt64LE(p + 20);
    p += 28;
    top = base;
    const st = put(f.subarray(p, p + 2048)); p += 2048;
    const ks = put(f.subarray(p, p + 704)); p += 704;
    const inp = put(f.subarray(p, p + k)); p += k;
    const o = alloc(lo || 1), src = put(Buffer.from([1, 2, 3, 4, 5, 6]));
    let got;
    if (kind === 0) got = x.wg_consume_initiation(st, ks, inp, N(k), now);
    else if (kind === 1) got = x.wg_consume_response(st, ks, inp, N(k), now);
    else if (kind === 2) got = x.wg_consume_cookie(st, ks, inp, N(k), now);
    else if (kind === 5) got = x.wg_check_macs(st, ks, inp, N(k), src, 6n, 1n, now);
    else got = x.wg_decap(st, ks, o, N(lo), inp, N(k), now);
    check(u64(got) === want && get(st, 2048).equals(f.subarray(p, p + 2048)) && get(ks, 704).equals(f.subarray(p + 2048, p + 2752)), `fuzz case ${cases} kind ${kind}`);
    p += 2752;
    cases++;
  }
}
console.log(`wasm ${modPath.split('/').pop()}: 0 imports, ${Object.keys(x).filter(k => k.startsWith('wg_')).length} exports, ${vecs} vector checks, ${live} live checks, ${cases} fuzz cases replayed, ${fails} failed`);
process.exit(fails ? 1 : 0);
