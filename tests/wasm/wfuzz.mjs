// Differential fuzzing of the WebAssembly builds (the LLVM route and `clever wasm --direct`):
// mutants of block and frame seeds (bit flips, overwrites, inserts, deletes, truncation,
// offsets set to 0 or 0xFFFF) are decoded by each module, then by native Clever and
// liblz4 through tests/c/replay.c, in batches. Each module's verdict, size and output
// hash must be native Clever's (which replay checks against liblz4).
//
//   node tests/wasm/wfuzz.mjs SEED ITERS REPLAY MODULE.wasm[,MODULE2.wasm] TMPDIR RAW... -- FRAME.lz4...
//
// Block seeds are the modules' own fast and HC blocks of each RAW input (liblz4's bytes:
// tests/c/bcheck.c). Exit 1 on any difference.
import { readFileSync, writeFileSync } from "node:fs";
import { execFileSync } from "node:child_process";
import { basename } from "node:path";

const [seedArg, itersArg, replay, mods, tmp, ...rest] = process.argv.slice(2);
const sep = rest.indexOf("--");
const raws = rest.slice(0, sep), frameFiles = rest.slice(sep + 1);
let rs = BigInt(seedArg) * 0x9E3779B97F4A7C15n + 1n;
const M64 = (1n << 64n) - 1n;
const rnd = () => { rs ^= (rs << 13n) & M64; rs ^= rs >> 7n; rs ^= (rs << 17n) & M64; return Number(rs & 0xFFFFFFFFn); };

function instance(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  return new WebAssembly.Instance(mod, imports).exports;
}
const fnv = (b) => { let h = 2166136261; for (let i = 0; i < b.length; i++) { h ^= b[i]; h = Math.imul(h, 16777619) >>> 0; } return h; };

const exs = mods.split(",").map((p) => ({ path: p, ex: instance(p) }));
function call(ex, f) {
  const mem = ex.memory, base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  return { mem, base, ensure(end) { const need = Math.ceil(end / 65536) - mem.buffer.byteLength / 65536; if (need > 0) mem.grow(need); } };
}
// block seeds from the first module's encoders
const seeds = [];
{
  const ex = exs[0].ex, c = call(ex);
  for (const f of raws) {
    const src = readFileSync(f);
    const bound = Number(ex.clever_lz4_compress_bound(BigInt(src.length)));
    for (const lvl of [0, 9]) {
      const wsz = Number(lvl ? ex.clever_lz4_ws_size_hc() : ex.clever_lz4_ws_size_fast());
      const s = c.base, d = s + src.length + 64, w = d + bound + 64;
      c.ensure(w + wsz + 64);
      new Uint8Array(c.mem.buffer, s, src.length).set(src);
      const r = lvl ? ex.clever_lz4_compress_hc_ws(s, BigInt(src.length), d, BigInt(bound), lvl, w, BigInt(wsz))
                    : ex.clever_lz4_compress_fast_ws(s, BigInt(src.length), d, BigInt(bound), 1n, w, BigInt(wsz));
      seeds.push({ kind: 0, b: Buffer.from(new Uint8Array(c.mem.buffer, d, Number(r))), content: src.length });
    }
  }
  for (const f of frameFiles) {
    const z = readFileSync(f);
    const s = c.base, d = s + z.length + 64;
    c.ensure(d + (16 << 20));
    new Uint8Array(c.mem.buffer, s, z.length).set(z);
    const r = ex.clever_lz4f_decompress(d, BigInt(16 << 20), s, BigInt(z.length));
    seeds.push({ kind: 1, b: z, content: ex.clever_lz4_is_error(r) ? 65536 : Number(r) });
  }
}

function mutate(seed) {
  let m = Buffer.from(seed.b);
  const kinds = 1 + (rnd() % 3);
  for (let k = 0; k < kinds; k++) {
    const op = rnd() % 8, at = m.length ? rnd() % m.length : 0;
    if (op <= 2 && m.length) m[at] ^= 1 << (rnd() % 8);
    else if (op === 3 && m.length) m[at] = rnd() & 255;
    else if (op === 4 && m.length > 1) m = m.subarray(0, 1 + (rnd() % (m.length - 1)));
    else if (op === 5) { const ins = Buffer.alloc(1 + (rnd() % 8)); for (let i = 0; i < ins.length; i++) ins[i] = rnd() & 255; m = Buffer.concat([m.subarray(0, at), ins, m.subarray(at)]); }
    else if (op === 6 && m.length > 2) m = Buffer.concat([m.subarray(0, at), m.subarray(Math.min(m.length, at + 1 + (rnd() % 8)))]);
    else if (op === 7 && m.length > 2) { const o = rnd() % 3 === 0 ? 0 : 0xFFFF; m[at] = o & 255; if (at + 1 < m.length) m[at + 1] = o >> 8; }
  }
  return m;
}

const iters = Number(itersArg), batch = 20000;
let done = 0, diffs = 0;
while (done < iters) {
  const n = Math.min(batch, iters - done), cases = [];
  for (let i = 0; i < n; i++) {
    const s = seeds[rnd() % seeds.length];
    const cap = (rnd() % 2) ? s.content : s.content * 4 + 1024;
    cases.push({ kind: s.kind, cap, z: mutate(s) });
  }
  // the modules' verdicts
  const lines = exs.map(() => []);
  exs.forEach(({ ex }, mi) => {
    const c = call(ex);
    for (const t of cases) {
      const s = c.base, d = Math.ceil((s + t.z.length + 64) / 16) * 16;
      c.ensure(d + t.cap + 64);
      new Uint8Array(c.mem.buffer, s, t.z.length).set(t.z);
      const r = t.kind ? ex.clever_lz4f_decompress(d, BigInt(t.cap), s, BigInt(t.z.length))
                       : ex.clever_lz4_decompress_safe(s, BigInt(t.z.length), d, BigInt(t.cap));
      const err = ex.clever_lz4_is_error(r) !== 0;
      lines[mi].push(err ? "1 0 00000000" : `0 ${r} ${fnv(new Uint8Array(c.mem.buffer, d, Number(r))).toString(16).padStart(8, "0")}`);
    }
  });
  // native Clever (and liblz4) on the same inputs
  const parts = [];
  for (const t of cases) {
    const h = Buffer.alloc(16);
    h.writeUInt32LE(t.kind, 0); h.writeBigUInt64LE(BigInt(t.cap), 4); h.writeUInt32LE(t.z.length, 12);
    parts.push(h, t.z);
  }
  writeFileSync(`${tmp}/batch.bin`, Buffer.concat(parts));
  const native = execFileSync(replay, [`${tmp}/batch.bin`], { maxBuffer: 1 << 28 }).toString().trim().split("\n");
  exs.forEach(({ path }, mi) => {
    for (let i = 0; i < n; i++) if (lines[mi][i] !== native[i]) {
      diffs++;
      if (diffs < 20) { writeFileSync(`${tmp}/wasm-diff-${diffs}.bin`, cases[i].z); console.log(`DIFF ${basename(path)} case ${done + i}: wasm "${lines[mi][i]}" native "${native[i]}"`); }
    }
  });
  done += n;
}
console.log(`wasm fuzz: ${done} inputs through ${exs.map((e) => basename(e.path)).join(" and ")}, ${diffs} differences from native Clever`);
process.exit(diffs ? 1 : 0);
