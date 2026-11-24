// WebAssembly benchmark: `clever wasm --direct` against `clever wasm` (LLVM), in Node/V8,
// alternating rounds; PNG decoding (FMT_RAW) and encoding (level 6).
//
//   node bench/wasm/bench.mjs DIRECT.wasm LLVM.wasm ROUNDS MS FILE.png...
//
// Prints per file and workload the median MB/s of decoded image bytes for each module and
// the median of the per-round time ratios direct / LLVM (below 1: direct faster).
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [directPath, llvmPath, roundsS, msS, ...files] = process.argv.slice(2);
const rounds = Number(roundsS), ms = Number(msS);
function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  let top = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const alloc = (n) => {
    const at = top;
    top = Math.ceil((top + n + 16) / 16) * 16;
    const need = Math.ceil(top / 65536) - ex.memory.buffer.byteLength / 65536;
    if (need > 0) ex.memory.grow(need);
    return at;
  };
  return { ex, alloc };
}
const median = (v) => { const s = [...v].sort((a, b) => a - b); return s.length % 2 ? s[(s.length - 1) / 2] : (s[s.length / 2 - 1] + s[s.length / 2]) / 2; };
const mods = [load(directPath), load(llvmPath)];
for (const f of files) {
  const src = readFileSync(f);
  const jobs = mods.map(({ ex, alloc }) => {
    const srcAt = alloc(src.length);
    new Uint8Array(ex.memory.buffer, srcAt, src.length).set(src);
    const infoAt = alloc(64);
    ex.clever_png_info(srcAt, BigInt(src.length), infoAt, 64n);
    const iv = new BigUint64Array(ex.memory.buffer.slice(infoAt, infoAt + 64));
    const [w, h, d, ct, raw] = [Number(iv[0]), Number(iv[1]), Number(iv[2]), Number(iv[3]), Number(iv[5])];
    const wsz = ex.clever_png_decode_ws_size(srcAt, BigInt(src.length), 0);
    const wsAt = alloc(Number(wsz)), dstAt = alloc(raw);
    const ewsz = ex.clever_png_encode_ws_size(w, h, ct, d), cap = ex.clever_png_encode_bound(w, h, ct, d, 256);
    const ewAt = alloc(Number(ewsz)), outAt = alloc(Number(cap));
    const dec = () => ex.clever_png_decode(dstAt, BigInt(raw), srcAt, BigInt(src.length), 0, wsAt, wsz);
    const enc = () => ex.clever_png_encode(outAt, cap, dstAt, BigInt(raw), w, h, ct, d, dstAt, 0n, 6, ewAt, ewsz);
    if (Number(dec()) !== raw) throw new Error(`${f}: decode failed`);
    return { dec, enc, raw, ct, dstAt, ex };
  });
  const d0 = new Uint8Array(jobs[0].ex.memory.buffer, jobs[0].dstAt, jobs[0].raw);
  const d1 = new Uint8Array(jobs[1].ex.memory.buffer, jobs[1].dstAt, jobs[1].raw);
  if (Buffer.compare(d0, d1) !== 0) throw new Error(`${f}: direct and llvm wasm decoded pixels differ`);
  for (const work of ["decode", "encode L6"]) {
    if (work === "encode L6" && jobs[0].ct === 3) continue;
    const t = [[], []], q = [];
    for (let r = 0; r < rounds; r++) {
      const per = [0, 0];
      for (let k = 0; k < 2; k++) {
        const i = r % 2 ? 1 - k : k;
        const fn = work === "decode" ? jobs[i].dec : jobs[i].enc;
        let calls = 0;
        const t0 = performance.now();
        let t1;
        do { fn(); calls++; t1 = performance.now(); } while (t1 - t0 < ms);
        per[i] = (t1 - t0) / calls;
        t[i].push(jobs[i].raw / per[i] / 1e3);
      }
      q.push(per[0] / per[1]);
    }
    console.log(`${work} ${basename(f)}  direct ${median(t[0]).toFixed(0)} MB/s  llvm ${median(t[1]).toFixed(0)} MB/s  direct/llvm time ${median(q).toFixed(3)}`);
  }
}
