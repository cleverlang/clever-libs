// `clever wasm --direct` (Clever's verified Wasm emitter) against `clever wasm` (the LLVM
// route), in one Node/V8 process: decompression of FRAME files and compression of RAW files
// (at LEVEL), through the workspace entries. The two modules alternate, the order reversed
// every other round; a round runs one module for about MS ms and its time is the mean per
// call; outputs are compared between the modules once per workload. Prints the median MB/s
// (of uncompressed bytes) of each and the median of the per-round ratios direct / LLVM time
// (below 1: direct faster).
//
//   node bench/wasm/bench.mjs DIRECT.wasm LLVM.wasm ROUNDS MS d:FRAME... c:LEVEL:RAW...
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [directPath, llvmPath, roundsArg, msArg, ...work] = process.argv.slice(2);
const ROUNDS = Number(roundsArg), MS = Number(msArg);

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  return new WebAssembly.Instance(mod, imports).exports;
}

// lays out (input, output, workspace) above the heap base and returns a call
function setup(ex, kind, input, level, outLen) {
  const mem = ex.memory;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const wsz = kind === "d" ? Number(ex.clever_zstd_dctx_size()) : Number(ex.clever_zstd_cctx_size(level, BigInt(input.length)));
  const inAt = base, outAt = Math.ceil((inAt + input.length) / 16) * 16, wsAt = Math.ceil((outAt + outLen) / 16) * 16;
  const need = Math.ceil((wsAt + wsz + 16) / 65536) - mem.buffer.byteLength / 65536;
  if (need > 0) mem.grow(need);
  new Uint8Array(mem.buffer, inAt, input.length).set(input);
  const call = kind === "d"
    ? () => ex.clever_zstd_decompress_ws(outAt, BigInt(outLen), inAt, BigInt(input.length), wsAt, BigInt(wsz))
    : () => ex.clever_zstd_compress_ws(outAt, BigInt(outLen), inAt, BigInt(input.length), level, 0, wsAt, BigInt(wsz));
  const out = (n) => Buffer.from(new Uint8Array(mem.buffer, outAt, n));
  return { call, out };
}

const median = (v) => { const s = [...v].sort((a, b) => a - b); const m = s.length >> 1; return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2; };
const direct = load(directPath), llvm = load(llvmPath);
for (const w of work) {
  const parts = w.split(":");
  const kind = parts[0];
  const level = kind === "c" ? Number(parts[1]) : 0;
  const path = parts[parts.length - 1];
  const input = readFileSync(path);
  let rawLen, outLen;
  if (kind === "d") {
    // the content size from the frame's header (every benchmark frame has one)
    const at = Math.ceil(Number(llvm.__heap_base.value) / 16) * 16;
    const need = Math.ceil((at + input.length) / 65536) - llvm.memory.buffer.byteLength / 65536;
    if (need > 0) llvm.memory.grow(need);
    new Uint8Array(llvm.memory.buffer, at, input.length).set(input);
    rawLen = outLen = Number(llvm.clever_zstd_get_frame_content_size(at, BigInt(input.length)));
  } else {
    rawLen = input.length; outLen = Number(llvm.clever_zstd_compress_bound(BigInt(input.length)));
  }
  const a = setup(direct, kind, input, level, outLen), b = setup(llvm, kind, input, level, outLen);
  const ra = a.call(), rb = b.call();
  if (ra !== rb || Buffer.compare(a.out(Number(ra)), b.out(Number(rb))) !== 0) { console.log(`${w}: the modules disagree`); process.exit(1); }
  const td = [], tl = [], ratio = [];
  for (let r = 0; r < ROUNDS; r++) {
    const per = {};
    for (const which of (r % 2 ? ["l", "d"] : ["d", "l"])) {
      const s = which === "d" ? a : b;
      let calls = 0;
      const t0 = performance.now();
      let t = t0;
      do { s.call(); calls++; t = performance.now(); } while (t - t0 < MS);
      per[which] = (t - t0) / calls;
    }
    td.push(rawLen / per.d / 1e3); tl.push(rawLen / per.l / 1e3); ratio.push(per.d / per.l);
  }
  const what = kind === "d" ? `decompress ${basename(path)}` : `compress L${level} ${basename(path)}`;
  console.log(`${what.padEnd(36)} direct ${median(td).toFixed(0).padStart(6)} MB/s  llvm ${median(tl).toFixed(0).padStart(6)} MB/s  direct/llvm time ${median(ratio).toFixed(3)}`);
}
