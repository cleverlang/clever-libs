// WebAssembly benchmarks: `clever wasm --direct` (Clever's verified emitter) against `clever
// wasm` (the LLVM route, SIMD128) in Node, on bench/corpus.py's inputs:
//   request and response heads (clever_http_parse_request / _response), chunked bodies
//   (clever_http_chunked_decode), the HPACK session (each list encoded, then each block
//   decoded, a fresh context per pass; the blocks are the module's own, the same bytes as
//   native Clever's).
// ROUNDS rounds; in each the two modules take turns (the order alternates), each running
// for about MS milliseconds; prints the median MB/s of each and the median ratio of
// direct / LLVM time (above 1: the direct emitter slower).
//
//   node --no-maglev bench/wasm/bench.mjs ROUNDS MS LLVM.wasm DIRECT.wasm CORPUSDIR
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";

const [rounds, ms, llvmPath, directPath, dir] = [Number(process.argv[2]), Number(process.argv[3]), ...process.argv.slice(4)];

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const R = { inp: base, out: base + (1 << 17), info: base + (2 << 17), sp: base + (2 << 17) + 256, st: base + (2 << 17) + 2048,
              ctx: base + (3 << 17), lists: base + (4 << 17) };
  const need = Math.ceil((R.lists + (1 << 20)) / 65536) - ex.memory.buffer.byteLength / 65536;
  if (need > 0) ex.memory.grow(need);
  return { ex, R, ctxn: BigInt(ex.clever_hpack_ctx_size(4096n)) };
}
const mods = [load(llvmPath), load(directPath)];
const names = ["llvm", "direct"];

const median = (v) => { const s = [...v].sort((a, b) => a - b); const n = s.length; return n % 2 ? s[n >> 1] : (s[n / 2 - 1] + s[n / 2]) / 2; };

// time job(m) for each module: returns MB/s medians and the ratio median
function bench(what, file, bytes, setup, job) {
  for (const m of mods) setup(m);
  for (const m of mods) if (!job(m)) { console.log(`${what} ${file}: FAILED (check)`); return; }
  const mb = [[], []], ratio = [];
  for (let r = 0; r < rounds; r++) {
    const per = [0, 0];
    for (let s = 0; s < 2; s++) {
      const i = (s + r) % 2, m = mods[i];
      let calls = 0;
      const t0 = performance.now();
      let t1;
      do { for (let k = 0; k < 64; k++) job(m); calls += 64; t1 = performance.now(); } while (t1 - t0 < ms);
      per[i] = (t1 - t0) / 1e3 / calls;
      mb[i].push(bytes / per[i] / 1e6);
    }
    ratio.push(per[1] / per[0]);
  }
  console.log(`${what.padEnd(16)} ${file.padEnd(24)} llvm ${median(mb[0]).toFixed(0).padStart(6)} direct ${median(mb[1]).toFixed(0).padStart(6)} MB/s | direct/llvm time ${median(ratio).toFixed(3)}`);
}

const files = readdirSync(dir).sort();
for (const f of files.filter((f) => f.endsWith(".http"))) {
  const b = readFileSync(join(dir, f));
  const resp = f.startsWith("resp-");
  bench(resp ? "response head" : "request head", f, b.length,
    (m) => new Uint8Array(m.ex.memory.buffer).set(b, m.R.inp),
    (m) => {
      const fn = resp ? m.ex.clever_http_parse_response : m.ex.clever_http_parse_request;
      return fn(m.R.inp, BigInt(b.length), m.R.info, 16n, m.R.sp, 256n) === BigInt(b.length);
    });
}
for (const f of files.filter((f) => f.startsWith("chunked-"))) {
  const b = readFileSync(join(dir, f));
  bench("chunked body", f, b.length,
    (m) => new Uint8Array(m.ex.memory.buffer).set(b, m.R.inp),
    (m) => {
      m.ex.clever_http_chunked_init(m.R.st, 8n);
      return m.ex.clever_http_chunked_decode(m.R.st, 8n, m.R.inp, BigInt(b.length), m.R.out, 1n << 17n) === BigInt(b.length);
    });
}
for (const f of files.filter((f) => f.startsWith("hpack-"))) {
  // the lists, laid out once: each list's bytes then its spans
  const lists = readFileSync(join(dir, f), "utf8").split("\n\n").filter((x) => x.trim()).map((l) => l.split("\n").filter(Boolean).map((x) => x.split("\t")));
  let total = 0;
  for (const l of lists) for (const [n, v] of l) total += Buffer.byteLength(n) + Buffer.byteLength(v);
  const layout = (m) => {
    const u8 = new Uint8Array(m.ex.memory.buffer), dv = new DataView(m.ex.memory.buffer);
    let p = m.R.lists;
    m.L = [];
    for (const l of lists) {
      const src = p, parts = [];
      for (const [n, v] of l) { const a = Buffer.from(n), b = Buffer.from(v); parts.push([p - src, a.length, p - src + a.length, b.length]); u8.set(a, p); u8.set(b, p + a.length); p += a.length + b.length; }
      const sp = Math.ceil(p / 8) * 8;
      parts.forEach((x, i) => x.forEach((y, j) => dv.setUint32(sp + 16 * i + 4 * j, y, true)));
      p = sp + 16 * parts.length;
      m.L.push({ src, srcn: sp - src, sp, count: parts.length });
    }
    // the blocks of this module's encoder, kept for the decode runs
    m.blocks = [];
    let bp = Math.ceil(p / 16) * 16;
    m.ex.clever_hpack_init(m.R.ctx, m.ctxn, 4096n);
    for (const l of m.L) {
      const r = Number(m.ex.clever_hpack_encode(m.R.ctx, m.ctxn, l.src, BigInt(l.srcn), l.sp, BigInt(4 * l.count), BigInt(l.count), bp, 1n << 14n, 0n));
      m.blocks.push({ at: bp, n: r, count: l.count });
      bp += Math.ceil(r / 16) * 16 + 16;
    }
  };
  bench("hpack encode", f, total, layout, (m) => {
    m.ex.clever_hpack_init(m.R.ctx, m.ctxn, 4096n);
    for (const l of m.L) if (m.ex.clever_hpack_encode(m.R.ctx, m.ctxn, l.src, BigInt(l.srcn), l.sp, BigInt(4 * l.count), BigInt(l.count), m.R.out, 1n << 16n, 0n) >= 0xFFFFFFFFFFFFFF01n) return false;
    return true;
  });
  bench("hpack decode", f, total, () => {}, (m) => {
    m.ex.clever_hpack_init(m.R.ctx, m.ctxn, 4096n);
    for (const b of m.blocks) if (m.ex.clever_hpack_decode(m.R.ctx, m.ctxn, b.at, BigInt(b.n), m.R.out, 1n << 16n, m.R.sp, 256n, 0n) !== BigInt(b.count)) return false;
    return true;
  });
}
