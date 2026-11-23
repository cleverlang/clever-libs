// The codec compiled to WebAssembly in Node: `clever wasm --direct` against the LLVM route
// (`clever wasm`), the same exports on the same inputs.
//
//   node bench/wasm/bench.mjs ROUNDS MS LLVM.wasm DIRECT.wasm FILE...
//
// Workloads per FILE: block decompression (of the module's own acceleration-1 block, the
// liblz4 bytes), block compression at acceleration 1 and at HC level 9, and frame
// decompression and compression (64 KiB linked blocks with the content checksum, level 1).
// Each output is checked first (decoded bytes against the input, compressed bytes equal
// between the two modules). Then ROUNDS rounds; in each the two modules take turns (the
// order alternates), each running back to back for about MS milliseconds of wall time.
// Prints per workload the median MB/s of each (uncompressed bytes per second) and the
// median of the per-round ratios LLVM time / direct time (above 1: direct faster).
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [roundsS, msS, llvmPath, directPath, ...files] = process.argv.slice(2);
const rounds = Number(roundsS), ms = Number(msS);
if (!rounds || !ms || !directPath || files.length === 0) {
  console.error("usage: node bench/wasm/bench.mjs ROUNDS MS LLVM.wasm DIRECT.wasm FILE...");
  process.exit(2);
}

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  // buffers above the heap base, 16-byte aligned, memory grown to fit; `fill` copied in
  const layout = (sizes, fill) => {
    const at = [];
    let p = base;
    for (const s of sizes) { at.push(p); p = Math.ceil((p + s + 16) / 16) * 16; }
    const need = Math.ceil(p / 65536) - ex.memory.buffer.byteLength / 65536;
    if (need > 0) ex.memory.grow(need);
    fill.forEach((b, i) => { if (b) new Uint8Array(ex.memory.buffer, at[i], b.length).set(b); });
    return at;
  };
  const bytes = (at, n) => Buffer.from(new Uint8Array(ex.memory.buffer, at, n));
  return { ex, layout, bytes, isErr: (r) => ex.clever_lz4_is_error(r) !== 0 };
}

// one workload's runner per module: () => runs it once; check() => the output or throws
function workloads(m, src) {
  const { ex, layout, bytes, isErr } = m;
  const n = BigInt(src.length);
  const bound = Number(ex.clever_lz4_compress_bound(n));
  const wsFast = Number(ex.clever_lz4_ws_size_fast()), wsHc = Number(ex.clever_lz4_ws_size_hc());
  const fbound = Number(ex.clever_lz4f_compress_bound(n, 4n, 4n)), wsF = Number(ex.clever_lz4f_ws_size(1));
  // every buffer laid out once (the runs reuse them): the decoders read z and fz, the
  // encoders write into cz and cfz
  const [s, z, d, w, wh, fz, fw, cz, cfz] = layout([src.length, bound, src.length, wsFast, wsHc, fbound, wsF, bound, fbound], [src]);
  const zn = ex.clever_lz4_compress_fast_ws(s, n, z, BigInt(bound), 1n, w, BigInt(wsFast));
  const fzn = ex.clever_lz4f_compress_ws(fz, BigInt(fbound), s, n, 1, 4n, 4n, fw, BigInt(wsF));
  if (isErr(zn) || isErr(fzn)) throw new Error("compression failed");
  const block = bytes(z, Number(zn)), frame = bytes(fz, Number(fzn));
  const decoded = (r) => { if (isErr(r) || r !== n || Buffer.compare(bytes(d, src.length), src) !== 0) throw new Error("decode differs"); };
  return [
    ["decompress block (accel 1)", () => ex.clever_lz4_decompress_safe(z, zn, d, n),
      (r) => { decoded(r); return block; }],
    ["compress block (accel 1)", () => ex.clever_lz4_compress_fast_ws(s, n, cz, BigInt(bound), 1n, w, BigInt(wsFast)),
      (r) => bytes(cz, Number(r))],
    ["compress block (HC 9)", () => ex.clever_lz4_compress_hc_ws(s, n, cz, BigInt(bound), 9, wh, BigInt(wsHc)),
      (r) => bytes(cz, Number(r))],
    ["decompress frame (64K linked)", () => ex.clever_lz4f_decompress(d, n, fz, fzn),
      (r) => { decoded(r); return frame; }],
    ["compress frame (64K linked, 1)", () => ex.clever_lz4f_compress_ws(cfz, BigInt(fbound), s, n, 1, 4n, 4n, fw, BigInt(wsF)),
      (r) => bytes(cfz, Number(r))],
  ];
}

const median = (v) => { const a = [...v].sort((x, y) => x - y); const k = a.length >> 1; return a.length % 2 ? a[k] : (a[k - 1] + a[k]) / 2; };
// seconds per call: back to back for about ms milliseconds
function time(run) {
  let calls = 0;
  const t0 = performance.now();
  let t = t0;
  do { run(); calls++; t = performance.now(); } while (t - t0 < ms);
  return (t - t0) / 1000 / calls;
}

const mods = [load(llvmPath), load(directPath)];
let bad = 0;
for (const f of files) {
  const src = readFileSync(f);
  const ws = mods.map((m) => workloads(m, src));
  for (let k = 0; k < ws[0].length; k++) {
    const [what] = ws[0][k];
    const runs = ws.map((w) => w[k][1]);
    const outs = ws.map((w) => w[k][2](w[k][1]()));
    if (Buffer.compare(outs[0], outs[1]) !== 0) { console.log(`${what} ${basename(f)}: the modules' bytes differ`); bad++; continue; }
    const t = [[], []], ratio = [];
    for (let r = 0; r < rounds; r++) {
      const order = r % 2 ? [1, 0] : [0, 1];
      const s = [];
      for (const i of order) s[i] = time(runs[i]);
      t[0].push(src.length / s[0] / 1e6);
      t[1].push(src.length / s[1] / 1e6);
      ratio.push(s[0] / s[1]);
    }
    console.log(`${what.padEnd(32)} ${basename(f).padEnd(10)} llvm ${median(t[0]).toFixed(0).padStart(6)}  direct ${median(t[1]).toFixed(0).padStart(6)}  MB/s | llvm/direct ${median(ratio).toFixed(3)}`);
  }
}
process.exit(bad ? 1 : 0);
