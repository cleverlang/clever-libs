// The Wasm side of tests/difftest.py: the same cases on stdin ([u32 length][bytes]...) and
// the same lines as tests/c/driver.c, from a clever_dns module. 64 canary bytes before and
// after the index and name buffers must survive every call (else the line is "X").
//   node --no-maglev tests/wasm/driver.mjs MODULE.wasm < cases
import { readFileSync } from "node:fs";

const mod = new WebAssembly.Module(readFileSync(process.argv[2]));
const imports = {};
for (const imp of WebAssembly.Module.imports(mod)) {
  imports[imp.module] ??= {};
  imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); };
}
const ex = new WebAssembly.Instance(mod, imports).exports;
const base = Math.ceil(Number(ex.__heap_base?.value ?? 65536) / 64) * 64;
const C = 64, IDX = 8224, NB = 256;
const msgAt = base + C, idxAt = msgAt + 65536 + 2 * C, nbAt = idxAt + IDX + 2 * C;
const need = Math.ceil((nbAt + NB + C) / 65536) - ex.memory.buffer.byteLength / 65536;
if (need > 0) ex.memory.grow(need);

const all = readFileSync(0);
const out = [];
let at = 0;
const canary = (m, p, n) => { m.fill(0xA5, p - C, p); m.fill(0x5A, p + n, p + n + C); };
const intact = (m, p, n) => { for (let i = 0; i < C; i++) if (m[p - C + i] !== 0xA5 || m[p + n + i] !== 0x5A) return false; return true; };
while (at + 4 <= all.length) {
  const n = all.readUInt32LE(at); at += 4;
  let m = new Uint8Array(ex.memory.buffer);
  m.set(all.subarray(at, at + n), msgAt); at += n;
  m.fill(0xAA, idxAt, idxAt + IDX);
  canary(m, idxAt, IDX); canary(m, nbAt, NB);
  const r = BigInt.asUintN(64, ex.dns_parse(msgAt, BigInt(n), idxAt, BigInt(IDX)));
  m = new Uint8Array(ex.memory.buffer);
  if (!intact(m, idxAt, IDX)) { out.push("X"); continue; }
  if (r >> 63n) { out.push(`E ${r & 0xFFn} ${(r >> 8n) & 0xFFFFFFn}`); continue; }
  const le16 = (p) => m[p] | (m[p + 1] << 8), le32 = (p) => (m[p] | (m[p + 1] << 8) | (m[p + 2] << 16) | (m[p + 3] << 24)) >>> 0;
  const parts = [`K ${r}`];
  const hf = [0, 2, 4, 6, 8, 10, 12, 14].map((o) => le16(idxAt + o));
  parts.push(hf.concat([m[idxAt + 16], m[idxAt + 17], m[idxAt + 18], le16(idxAt + 20), le16(idxAt + 22), le16(idxAt + 24), le16(idxAt + 26)]).join(" "));
  const cnt = Number(r);
  for (let i = 0; i < cnt; i++) {
    const e = idxAt + 32 + 16 * i;
    parts.push([le16(e), le16(e + 2), le16(e + 4), le16(e + 6), le32(e + 8), le16(e + 12), m[e + 14], m[e + 15] + 1].join(","));
  }
  if (cnt) {
    const names = [];
    for (let i = 0; i < cnt; i++) {
      const own = le16(idxAt + 32 + 16 * i);
      const w = BigInt.asUintN(64, ex.dns_name_read(msgAt, BigInt(n), BigInt(own), nbAt, BigInt(NB), 1));
      const mm = new Uint8Array(ex.memory.buffer);
      if (!intact(mm, nbAt, NB)) { names.push("X"); continue; }
      names.push(w >> 63n ? "ERR" : Buffer.from(mm.subarray(nbAt, nbAt + Number(w))).toString("hex"));
    }
    parts.push("N " + names.join(":"));
  }
  out.push(parts.join(" "));
}
process.stdout.write(out.join("\n") + "\n");
