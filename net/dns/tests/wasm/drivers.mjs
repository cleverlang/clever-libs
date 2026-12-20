// The Wasm side of tests/dnssec_test.py, tests/denial_test.py and tests/chain_test.py: the
// same stdin format and output lines as tests/c/{dnssec,denial,chain}_driver.c.
//   node --no-maglev tests/wasm/drivers.mjs dnssec|denial|chain MODULE.wasm < cases
import { readFileSync } from "node:fs";

const [mode, path] = process.argv.slice(2);
const mod = new WebAssembly.Module(readFileSync(path));
const imports = {};
for (const imp of WebAssembly.Module.imports(mod)) {
  imports[imp.module] ??= {};
  imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); };
}
const ex = new WebAssembly.Instance(mod, imports).exports;
let top = Math.ceil(Number(ex.__heap_base?.value ?? 65536) / 64) * 64;
const alloc = (n) => {
  const p = top;
  top = Math.ceil((top + n + 64) / 64) * 64;
  const need = Math.ceil(top / 65536) - ex.memory.buffer.byteLength / 65536;
  if (need > 0) ex.memory.grow(need);
  return p;
};
const IDX = 8224, WORK = 196608;
const bufs = { m: alloc(70000), k: alloc(70000), d: alloc(70000), ix: alloc(IDX), kx: alloc(IDX), dx: alloc(IDX), i0: alloc(IDX), i1: alloc(IDX), i2: alloc(IDX), w: alloc(WORK), c: alloc(1 << 20) };
const mem = () => new Uint8Array(ex.memory.buffer);
const B = BigInt;
const u64 = (x) => BigInt.asUintN(64, x);

const all = readFileSync(0);
let at = 0;
const next = () => {
  if (at + 4 > all.length) return null;
  const n = all.readUInt32LE(at); at += 4;
  const b = all.subarray(at, at + n); at += n;
  return b;
};
const put = (p, b) => { mem().set(b, p); return B(b.length); };
const le16 = (m, p) => m[p] | (m[p + 1] << 8);
const out = [];
for (;;) {
  const a = next();
  if (a === null) break;
  if (mode === "dnssec") {
    const k = next(), d = next(), t = next();
    const now = t.length === 4 ? B(t.readUInt32LE(0)) : 0n;
    const mn = put(bufs.m, a), kn = put(bufs.k, k), dn = put(bufs.d, d);
    const r1 = u64(ex.dns_parse(bufs.m, mn, bufs.ix, B(IDX)));
    const r2 = u64(ex.dns_parse(bufs.k, kn, bufs.kx, B(IDX)));
    const r3 = u64(ex.dns_parse(bufs.d, dn, bufs.dx, B(IDX)));
    if ((r1 | r2 | r3) >> 63n) { out.push(`P ${r1.toString(16)} ${r2.toString(16)} ${r3.toString(16)}`); continue; }
    const parts = ["V"];
    const typ = (ix, i) => le16(mem(), ix + 32 + 16 * i + 2);
    for (let s = 0; s < Number(r1); s++) {
      if (typ(bufs.ix, s) !== 46) continue;
      for (let j = 0; j < Number(r2); j++) {
        if (typ(bufs.kx, j) !== 48) continue;
        parts.push(`${s}:${j}=${u64(ex.dns_verify_rrsig(bufs.m, mn, bufs.ix, B(IDX), B(s), bufs.k, kn, bufs.kx, B(IDX), B(j), now, bufs.w, B(WORK)))}`);
      }
    }
    for (let s = 0; s < Number(r3); s++) {
      if (typ(bufs.dx, s) !== 43) continue;
      for (let j = 0; j < Number(r2); j++) {
        if (typ(bufs.kx, j) !== 48) continue;
        parts.push(`${s}~${j}=${u64(ex.dns_ds_match(bufs.d, dn, bufs.dx, B(IDX), B(s), bufs.k, kn, bufs.kx, B(IDX), B(j), bufs.w, B(WORK)))}`);
      }
    }
    for (let j = 0; j < Number(r2); j++) {
      if (typ(bufs.kx, j) !== 48) continue;
      const e = bufs.kx + 32 + 16 * j, m = mem();
      parts.push(`t${u64(ex.dns_key_tag(bufs.k + le16(m, e + 12), B(le16(m, e + 6))))}`);
    }
    out.push(parts.join(" "));
  } else if (mode === "denial") {
    const q = next(), t = next();
    const mn = put(bufs.m, a), qn = put(bufs.k, q);
    const r = u64(ex.dns_parse(bufs.m, mn, bufs.ix, B(IDX)));
    out.push(r >> 63n ? `P ${r.toString(16)}` : `${u64(ex.dns_denial(bufs.m, mn, bufs.ix, B(IDX), bufs.k, qn, t.readUInt32LE(0)))}`);
  } else if (mode === "chain") {
    const c = next(), t = next();
    const an = put(bufs.m, a), cn = put(bufs.c, c);
    out.push(`${u64(ex.dns_chain_verify(bufs.m, an, bufs.c, cn, B(t.readUInt32LE(0)), bufs.w, B(WORK), bufs.i0, B(IDX), bufs.i1, B(IDX), bufs.i2, B(IDX)))}`);
  }
}
process.stdout.write(out.join("\n") + "\n");
