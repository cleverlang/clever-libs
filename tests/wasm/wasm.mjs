// The wasm module in Node: no imports, the published and OpenSSH vectors, a whole post-quantum
// session between two engines checked against Node's own crypto, and the packets dumped by
// tests/c/fuzz.c -d (same result, same payload, same state after as the native code).
//   node tests/wasm/wasm.mjs MODULE VECTORS.. [--cases FILE]
import fs from 'node:fs';
import crypto from 'node:crypto';
const args = process.argv.slice(2);
const ci = args.indexOf('--cases');
const cases = ci >= 0 ? args.splice(ci, 2)[1] : null;
const [modPath, ...vecPaths] = args;
const mod = new WebAssembly.Module(fs.readFileSync(modPath));
const imports = WebAssembly.Module.imports(mod);
if (imports.length) { console.error('imports:', imports); process.exit(1); }
const x = new WebAssembly.Instance(mod, {}).exports;
const base = (Number(x.__heap_base?.value ?? 65536) + 65535) & ~65535;
const need = base + (1 << 22);
if (x.memory.buffer.byteLength < need) x.memory.grow(Math.ceil((need - x.memory.buffer.byteLength) / 65536));
const M = new Uint8Array(x.memory.buffer);
let top = base;
const alloc = n => { const p = top; top += (n + 15) & ~15; if (top > M.length) throw new Error('memory'); M.fill(0, p, top); return p; };
const put = b => { const p = alloc(b.length || 1); M.set(b, p); return p; };
const get = (p, n) => Buffer.from(M.subarray(p, p + n));
const hex = h => (h === '-' ? Buffer.alloc(0) : Buffer.from(h, 'hex'));
const N = n => BigInt(n), u64 = v => BigInt.asUintN(64, v), ERR = 0xFFFFFFFFFFFFFF00n, isErr = v => u64(v) >= ERR;
let total = 0, fails = 0;
const check = (ok, what) => { total++; if (!ok) { fails++; if (fails < 20) console.log('FAIL', what); } };

let lines = 0;
for (const vp of vecPaths) for (const l of fs.readFileSync(vp, 'utf8').split('\n')) {
  const w = l.split(' '), t = w[0];
  if (!t || t === '#') continue;
  lines++; top = base;
  const b = w.map(hex), p = i => put(b[i]), n = i => N(b[i].length), o = alloc(70000), eq = (at, i, what) => check(get(at, b[i].length).equals(b[i]), `${t} ${what ?? ''} line ${lines}`);
  if (t === 'mpint') { check(u64(x.ssh_put_mpint(o, 70000n, p(1), n(1))) === n(2), t); eq(o, 2); }
  else if (t === 'mpint64') { check(u64(x.ssh_put_mpint_u64(o, 100n, BigInt(w[1]))) === n(2), t); eq(o, 2); }
  else if (t === 'mpcheck') check(isErr(x.ssh_check_mpint(p(1), n(1))) === (w[2] === '0'), t);
  else if (t === 'sha256') { x.ssh_sha256(o, p(1), n(1)); eq(o, 2); }
  else if (t === 'sha512') { x.ssh_sha512(o, p(1), n(1)); eq(o, 2); }
  else if (t === 'x25519') { x.ssh_x25519(o, p(1), p(2)); eq(o, 3); }
  else if (t === 'x25519base') { x.ssh_x25519_base(o, p(1)); eq(o, 2); }
  else if (t === 'ed25519') { x.ssh_ed25519_sign(o, p(1), p(2), p(3), n(3)); eq(o, 4); check(x.ssh_ed25519_verify(p(2), p(4), p(3), n(3)) === 1, t); }
  else if (t === 'mlkeygen') { const dk = alloc(2400); x.ssh_mlkem768_keygen(o, dk, p(1), p(2)); eq(o, 3); eq(dk, 4); }
  else if (t === 'mlenc') { const s = alloc(32); x.ssh_mlkem768_encaps(o, s, p(1), p(2)); eq(o, 3); eq(s, 4); }
  else if (t === 'mldec') { x.ssh_mlkem768_decaps(o, p(1), p(2)); eq(o, 3); }
  else if (t === 'chacha') {
    const key = p(1), seq = Number(w[2]) | 0, m = u64(x.ssh_cp_seal(o, 70000n, key, seq, p(3), n(3), p(4))), q = alloc(70000);
    check(m === n(5), t); eq(o, 5); check(u64(x.ssh_cp_length(key, seq, o)) === m - 20n, 'length');
    check(u64(x.ssh_cp_open(q, 70000n, key, seq, o, m)) === n(3), 'open'); eq(q, 3, 'open');
    M[o + Number(m) - 1 - (lines % Number(m))] ^= 1; check(isErr(x.ssh_cp_open(q, 70000n, key, seq, o, m)), 'tampered');
  } else if (t === 'gcm') {
    const ctx = alloc(1552), q = alloc(70000); x.ssh_gcm_init(ctx, p(1), p(2));
    const m = u64(x.ssh_gcm_seal(o, 70000n, ctx, BigInt(w[3]), p(4), n(4), p(5))); check(m === n(6), t); eq(o, 6);
    check(u64(x.ssh_gcm_open(q, 70000n, ctx, BigInt(w[3]), o, m)) === n(4), 'open'); eq(q, 4, 'open');
    M[o + (lines % Number(m))] ^= 1; check(isErr(x.ssh_gcm_open(q, 70000n, ctx, BigInt(w[3]), o, m)), 'tampered');
  } else if (t === 'kex') { check(u64(x.ssh_kex_client_finish(N(w[1]), o, p(2), b[3].length ? p(3) : alloc(2400), p(5), n(5))) === n(6), t); eq(o, 6); }
  else if (t === 'hash') { const a = []; for (let i = 1; i <= 7; i++) a.push(p(i), n(i)); x.ssh_exchange_hash(o, ...a, p(8), n(8)); eq(o, 9); }
  else if (t === 'kdf') { for (let i = 0; i < 6; i++) { x.ssh_kdf(o, p(1), n(1), p(2), 65 + i, p(3)); eq(o, 4 + i); } }
  else if (t === 'auth') { const pk = alloc(32), ev = alloc(64); check(u64(x.ssh_auth_sign(o, 2000n, p(1), p(2), p(3), n(3))) === n(4), t); eq(o, 4); check(x.ssh_auth_read(o, n(4), p(1), pk, ev) === 0n && M[ev] === 1, 'read'); }
  else if (t === 'keyfile') { const pk = alloc(32); check(x.ssh_keyfile_parse(o, pk, p(1), n(1)) === 0n, t); eq(o, 2); eq(pk, 3); }
  else if (t === 'lowpoint') check(isErr(x.ssh_kex_server(2n, o, alloc(40), p(1), 32n, put(crypto.randomBytes(96)))), t);
}
const vecs = total;

// a session between two engines in this module; Node checks the host key and the exchange's signature
top = base;
const mk = server => { const st = alloc(2048), pb = alloc(12288), ks = alloc(5728); x.ssh_session_init(st, pb, ks, server ? 1 : 0); return { st, pb, ks }; };
const c = mk(false), s = mk(true), io = alloc(300000), pay = alloc(300000), h4 = alloc(4);
const raw = (k, t) => (t === 'priv' ? k.export({ format: 'der', type: 'pkcs8' }) : k.export({ format: 'der', type: 'spki' })).subarray(-32);
const host = crypto.generateKeyPairSync('ed25519'), user = crypto.generateKeyPairSync('ed25519');
check(x.ssh_set_host_key(s.st, s.pb, s.ks, put(raw(host.privateKey, 'priv'))) === 0n, 'host key');
check(x.ssh_pin_host_key(c.st, c.pb, put(raw(host.publicKey, 'pub'))) === 0n, 'the host key is the one Node derives');
for (const [a, b] of [[c, s], [s, c]]) { const n = x.ssh_version_write(a.st, io, 300n); check(x.ssh_version_read(b.st, b.pb, b.ks, io, n) === n, 'version'); }
const deliver = (b, n, m) => { check(u64(x.ssh_packet_length(b.st, b.ks, io)) === n, 'length'); return u64(x.ssh_recv(b.st, b.pb, b.ks, pay, 300000n, io, n)); };
const kex = () => { for (;;) { let any = false; for (const [a, b] of [[c, s], [s, c]]) { const keep = top; const n = u64(x.ssh_next(a.st, a.pb, a.ks, io, 4096n, put(crypto.randomBytes(96)), put(crypto.randomBytes(32)))); top = keep; check(!isErr(n), 'next'); if (n) { any = true; check(!isErr(deliver(b, n)), 'deliver'); } } if (!any) break; } check(x.ssh_open(c.st) === 1 && x.ssh_open(s.st) === 1, 'open'); };
kex();
const sid = alloc(32), sid2 = alloc(32); x.ssh_session_id(c.st, c.pb, sid); x.ssh_session_id(s.st, s.pb, sid2); check(get(sid, 32).equals(get(sid2, 32)), 'session id');
const send = (a, b, m) => { const keep = top; const n = u64(x.ssh_seal(a.st, a.ks, io, 300000n, put(m), N(m.length), put(crypto.randomBytes(32)))); top = keep; check(!isErr(n), 'seal'); const r = deliver(b, n); check(r === N(m.length) && get(pay, m.length).equals(m), 'payload ' + m.length); };
const msg = alloc(4096), name = put(Buffer.from('node')), pk = alloc(32), ev = alloc(64);
let n = u64(x.ssh_auth_request(c.st, c.pb, msg, 4096n, put(raw(user.privateKey, 'priv')), name, 4n));
const req = get(msg, Number(n)), l32 = b => { const o = Buffer.alloc(4); o.writeUInt32BE(b.length); return Buffer.concat([o, b]); };
check(crypto.verify(null, Buffer.concat([l32(get(sid, 32)), req.subarray(0, req.length - 87)]), user.publicKey, req.subarray(-64)), "Node verifies the request's signature");
send(c, s, req);
check(x.ssh_auth_check(s.st, s.pb, pay, n, pk, ev) === 0n && M[ev] === 1 && get(pk, 32).equals(raw(user.publicKey, 'pub')), 'auth');
n = x.ssh_auth_accept(s.st, msg, 100n); send(s, c, Buffer.from([52])); check(x.ssh_authenticated(c.st) === 1, 'authenticated');
for (let round = 0; round < 3; round++) { for (let k = 1; k < 40000; k += 1 + (k >> 2)) { const m = crypto.randomBytes(k); m[0] = 80; send(c, s, m); send(s, c, m); } x.ssh_rekey(round & 1 ? s.st : c.st); kex(); }
// Node opens what the module seals under a known key (chacha20-poly1305@openssh.com by hand)
for (let i = 0; i < 200; i++) {
  const keep = top, key = crypto.randomBytes(64), seq = crypto.randomInt(2 ** 31), m = crypto.randomBytes(1 + crypto.randomInt(3000));
  const k = Number(u64(x.ssh_cp_seal(io, 300000n, put(key), seq, put(m), N(m.length), put(Buffer.alloc(32)))));
  const pkt = get(io, k), iv = ctr => { const v = Buffer.alloc(16); v.writeUInt32LE(ctr, 0); v.writeUInt32BE(seq, 12); return v; };
  const dec = (kk, ctr, d) => crypto.createDecipheriv('chacha20', kk, iv(ctr)).update(d);
  const len = dec(key.subarray(32), 0, pkt.subarray(0, 4)).readUInt32BE(0), bodyb = dec(key.subarray(0, 32), 1, pkt.subarray(4, k - 16));
  check(len === k - 20 && bodyb.subarray(1, 1 + m.length).equals(m) && bodyb[0] === len - 1 - m.length, 'Node opens the packet'); top = keep;
}
const sess = total - vecs;

// the packets of the native fuzz run
let ncases = 0;
if (cases) {
  const f = fs.readFileSync(cases); let at = 0; top = base;
  const st = alloc(2048), pb = alloc(12288), ks = alloc(5728), pk2 = alloc(8192), out = alloc(262200);
  while (at < f.length) {
    M.set(f.subarray(at, at + 2048), st); M.set(f.subarray(at + 2048, at + 14336), pb); M.set(f.subarray(at + 14336, at + 20064), ks); at += 20064;
    const k = f.readUInt32LE(at); at += 4; M.set(f.subarray(at, at + k), pk2); at += k;
    const want = f.readBigUInt64LE(at), hash = f.readBigUInt64LE(at + 8); at += 16;
    const r = u64(x.ssh_recv(st, pb, ks, out, 262164n, pk2, N(k)));
    check(r === want, `case ${ncases}: ${r} ${want}`);
    let h = 1469598103934665603n;
    if (ncases % 20 === 0) { for (const [p, len] of [[st, 2048], [pb, 12288], [ks, 5728]]) for (let i = 0; i < len; i++) h = BigInt.asUintN(64, (h ^ BigInt(M[p + i])) * 1099511628211n); check(h === hash, `case ${ncases}: state`); }
    if (want < ERR) { const m = Number(want); check(get(out, m).equals(f.subarray(at, at + m)), `case ${ncases}: payload`); at += m; }
    ncases++;
  }
}
console.log(`   wasm: 0 imports; ${lines} vector lines (${vecs} checks), a session (${sess} checks), ${ncases} replayed packets; ${total} checks, ${fails} failures`);
process.exit(fails ? 1 : 0);
