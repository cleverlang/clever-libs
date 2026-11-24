// Decoding and encoding in WebAssembly: `clever wasm` (LLVM, SIMD128) and
// `clever wasm --direct` (Clever's own emitter; vectors as scalars).
//
//   node bench/wasm/bench.mjs LLVM.wasm DIRECT.wasm ROUNDS MS FILE.jpg...
//
// Before timing, each module's results are checked: no call may return an error
// (clever_jpeg_is_error, with the code printed), and the two modules must give the same
// decoded pixels and the same encoded bytes (tests/wasm/check.mjs compares them with
// libjpeg-turbo's on the corpus). Then ROUNDS rounds: in a round each module runs each
// operation repeatedly for MS milliseconds, and which module goes first alternates from
// round to round. Reported: the MEDIAN over the rounds, in megapixels a second.
import { readFileSync } from "node:fs";
import { basename } from "node:path";
import { performance } from "node:perf_hooks";

const [llvm, direct, rounds, ms, ...files] = process.argv.slice(2);
const median = (v) => { const s = [...v].sort((a, b) => a - b); const n = s.length; return n & 1 ? s[(n - 1) / 2] : 0.5 * (s[n / 2 - 1] + s[n / 2]); };
let failed = false;

function load(path, src) {
  const ex = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(path)), {}).exports;
  const mem = ex.memory;
  let top = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const alloc = (n) => {
    const at = top;
    top = Math.ceil((top + n + 16) / 16) * 16;
    const need = Math.ceil(top / 65536) - mem.buffer.byteLength / 65536;
    if (need > 0) mem.grow(need);
    return at;
  };
  const check = (what, r) => { if (ex.clever_jpeg_is_error(r) !== 0) throw new Error(`${basename(path)}: ${what}: error ${ex.clever_jpeg_error_code(r)}`); return r; };
  const srcAt = alloc(src.length);
  new Uint8Array(mem.buffer, srcAt, src.length).set(src);
  const n = BigInt(src.length);
  const infoAt = alloc(64);
  check("info", ex.clever_jpeg_info(srcAt, n, infoAt, 64n));
  const iv = new BigUint64Array(mem.buffer.slice(infoAt, infoAt + 64));
  const [w, h] = [Number(iv[0]), Number(iv[1])];
  const size = w * h * 3, wsz = check("decode_ws_size", ex.clever_jpeg_decode_ws_size(srcAt, n));
  const wsAt = alloc(Number(wsz)), dstAt = alloc(size);
  const sub = Number(iv[4]) === 1 ? 0 : Number(iv[5]) === 1 ? 1 : 2;
  const ews = check("encode_ws_size", ex.clever_jpeg_encode_ws_size(w, h, 0, sub)), bound = check("encode_bound", ex.clever_jpeg_encode_bound(w, h, 0, sub));
  const ewsAt = alloc(Number(ews)), encAt = alloc(Number(bound));
  const dec = () => ex.clever_jpeg_decode(dstAt, BigInt(size), srcAt, n, 0, wsAt, wsz);
  const enc = () => ex.clever_jpeg_encode(encAt, bound, dstAt, BigInt(size), w, h, 0, 85, sub, 0, ewsAt, ews);
  // the checked results
  const dn = Number(check("decode", dec()));
  if (dn !== size) throw new Error(`${basename(path)}: decode returned ${dn}, expected ${size}`);
  const pixels = Buffer.from(new Uint8Array(mem.buffer, dstAt, size));
  const en = Number(check("encode", enc()));
  const file = Buffer.from(new Uint8Array(mem.buffer, encAt, en));
  return { w, h, dec, enc, pixels, file };
}

for (const f of files) {
  const src = readFileSync(f);
  let m;
  try { m = [load(llvm, src), load(direct, src)]; } catch (e) { console.log(`FAIL ${basename(f)}: ${e.message}`); failed = true; continue; }
  if (Buffer.compare(m[0].pixels, m[1].pixels) !== 0) { console.log(`FAIL ${basename(f)}: the two modules decode to different pixels`); failed = true; continue; }
  if (Buffer.compare(m[0].file, m[1].file) !== 0) { console.log(`FAIL ${basename(f)}: the two modules encode to different bytes`); failed = true; continue; }
  const t = [{ dec: [], enc: [] }, { dec: [], enc: [] }];
  for (let r = 0; r < Number(rounds); r++) {
    for (let k = 0; k < 2; k++) {
      const i = (k + r) & 1;   // llvm first in even rounds, direct first in odd ones
      for (const op of ["dec", "enc"]) {
        let it = 0; const t0 = performance.now(); let t1;
        do { m[i][op](); it++; t1 = performance.now(); } while (t1 - t0 < Number(ms));
        t[i][op].push((t1 - t0) / it);
      }
    }
  }
  const mp = m[0].w * m[0].h / 1e6;
  const rate = (v) => (mp / (median(v) / 1e3)).toFixed(1).padStart(6);
  console.log(`${basename(f).padEnd(30)}  llvm: decode ${rate(t[0].dec)} MP/s, encode ${rate(t[0].enc)} MP/s  direct: decode ${rate(t[1].dec)} MP/s, encode ${rate(t[1].enc)} MP/s  (median of ${rounds})`);
}
if (failed) process.exit(1);
