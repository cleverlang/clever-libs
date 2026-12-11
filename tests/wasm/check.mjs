// The wasm builds against node's zlib (Google's brotli, native): every corpus file
// compressed by zlib at qualities 0, 1, 5, 9, 11 (windows 16 and 22) decodes exactly in
// each module, one byte less of destination fails; the encoder's streams at qualities
// 0..4 decode through zlib to the input and are byte for byte the same in every module.
//   node tests/wasm/check.mjs A.wasm,B.wasm FILE...
import { readFileSync } from "node:fs";
import zlib from "node:zlib";

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) { imports[imp.module] ??= {}; imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); }; }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  let top = base;
  const alloc = (n) => {
    n = Number(n); const p = top; top = Math.ceil((top + n + 1) / 16) * 16;
    const need = top - ex.memory.buffer.byteLength;
    if (need > 0) ex.memory.grow(Math.ceil(need / 65536));
    return p;
  };
  const put = (b) => { const p = alloc(b.length); new Uint8Array(ex.memory.buffer, p, b.length).set(b); return p; };
  const get = (p, n) => new Uint8Array(ex.memory.buffer, p, Number(n)).slice();
  return { path, ex, alloc, put, get, reset: () => { top = base; } };
}
const same = (a, b) => a.length === b.length && Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;
const [mods, ...files] = process.argv.slice(2);
const M = mods.split(",").map(load);
let dec = 0, enc = 0, bad = 0;
const fail = (s) => { console.log("FAIL " + s); bad++; };
for (const f of files) {
  const src = new Uint8Array(readFileSync(f));
  for (const q of [0, 1, 5, 9, 11]) for (const lg of [16, 22]) {
    const comp = new Uint8Array(zlib.brotliCompressSync(src, { params: { [zlib.constants.BROTLI_PARAM_QUALITY]: q, [zlib.constants.BROTLI_PARAM_LGWIN]: lg } }));
    for (const m of M) {
      const { ex } = m; m.reset();
      const s = m.put(comp), wsz = ex.clever_brotli_decode_ws_size(), ws = m.alloc(wsz), d = m.alloc(src.length + 1);
      const r = ex.clever_brotli_decode(d, BigInt(src.length), s, BigInt(comp.length), ws, wsz);
      if (ex.clever_brotli_is_error(r) || Number(r) !== src.length || !same(m.get(d, src.length), src)) fail(`${m.path} ${f} q${q} w${lg}: decode`);
      if (src.length > 0) {
        const r2 = ex.clever_brotli_decode(d, BigInt(src.length - 1), s, BigInt(comp.length), ws, wsz);
        if (!ex.clever_brotli_is_error(r2) || ex.clever_brotli_error_code(r2) !== 1n) fail(`${m.path} ${f} q${q} w${lg}: one byte short`);
      }
      dec++;
    }
  }
  for (const q of [0, 1, 2, 3, 4]) {
    let first = null;
    for (const m of M) {
      const { ex } = m; m.reset();
      const s = m.put(src), cap = ex.clever_brotli_encode_bound(BigInt(src.length)), d = m.alloc(cap);
      const wsz = ex.clever_brotli_encode_ws_size(q), ws = m.alloc(wsz);
      const r = ex.clever_brotli_encode(d, cap, s, BigInt(src.length), q, 22, ws, wsz);
      if (ex.clever_brotli_is_error(r)) { fail(`${m.path} ${f} q${q}: encode error ${ex.clever_brotli_error_code(r)}`); continue; }
      const out = m.get(d, r);
      if (!same(new Uint8Array(zlib.brotliDecompressSync(out)), src)) fail(`${m.path} ${f} q${q}: zlib decodes the stream to something else`);
      if (first && !same(first, out)) fail(`${m.path} ${f} q${q}: stream differs between modules`);
      first ??= out; enc++;
    }
  }
}
console.log(`wasm: ${dec} decodes and ${enc} encodes in ${M.length} modules checked, ${bad} failures`);
process.exit(bad ? 1 : 0);
