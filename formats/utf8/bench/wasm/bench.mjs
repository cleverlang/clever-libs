// The WebAssembly benchmark (BENCHMARKS.md), under node --no-maglev: Clever's two Wasm
// builds (`clever wasm --direct`, out/dist/clever_utf8.wasm, and the LLVM route) against the
// Rust crates compiled to wasm32 with +simd128 (bench/wasm/rust: simdutf8, base64-simd,
// base64), with Node's built-ins (native C++, which in Node 24 is simdutf itself) as
// context rows only: they are not Wasm.
//
//   node --no-maglev bench/wasm/bench.mjs DIRECT.wasm LLVM.wasm RUST.wasm ROUNDS MS FILE...
//
// Paired rounds as in bench/c/bench.cpp; prints the same JSON shape (ns per call per round).
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [directPath, llvmPath, rustPath, roundsS, msS, ...files] = process.argv.slice(2);
const rounds = Number(roundsS), ms = Number(msS);

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  let top = ex.__heap_base ? Math.ceil(Number(ex.__heap_base.value) / 64) * 64 : 0;
  const alloc = ex.rs_alloc ? (n) => ex.rs_alloc(n + 64) : (n) => {
    const at = top;
    top = Math.ceil((top + n + 64) / 64) * 64;
    const need = Math.ceil(top / 65536) - ex.memory.buffer.byteLength / 65536;
    if (need > 0) ex.memory.grow(need);
    return at;
  };
  const put = (bytes) => { const at = alloc(bytes.length); new Uint8Array(ex.memory.buffer, at, bytes.length).set(bytes); return at; };
  return { ex, alloc, put };
}

const direct = load(directPath), llvm = load(llvmPath), rust = load(rustPath);
const works = [];
const same = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);
const must = (ok, what) => { if (!ok) { console.error(`bench: ${what}: outputs differ`); process.exit(1); } };

for (const path of files) {
  const file = basename(path);
  const tag = file.slice(0, file.indexOf("."));
  const data = new Uint8Array(readFileSync(path));
  if (file.endsWith(".b64raw")) {
    const n = data.length;
    const text = new Uint8Array(Buffer.from(Buffer.from(data).toString("base64"), "latin1"));
    const tl = text.length;
    const jobs = { encode: {}, decode: {} };
    for (const [name, m] of [["clever-direct", direct], ["clever-llvm", llvm]]) {
      const src = m.put(data), txt = m.put(text), o1 = m.alloc(tl + 64), o2 = m.alloc(n + 64);
      must(Number(m.ex.clever_base64_encode(o1, BigInt(tl + 64), src, BigInt(n), 0)) === tl, `${name} enc`);
      must(same(new Uint8Array(m.ex.memory.buffer, o1, tl), text), `${name} enc bytes`);
      must(Number(m.ex.clever_base64_decode(o2, BigInt(n + 64), txt, BigInt(tl), 0)) === n, `${name} dec`);
      jobs.encode[name] = () => m.ex.clever_base64_encode(o1, BigInt(tl + 64), src, BigInt(n), 0);
      jobs.decode[name] = () => m.ex.clever_base64_decode(o2, BigInt(n + 64), txt, BigInt(tl), 0);
    }
    {
      const m = rust, src = m.put(data), txt = m.put(text), o1 = m.alloc(tl + 64), o2 = m.alloc(n + 64);
      must(m.ex.rs_base64simd_encode(src, n, o1, tl + 64) === tl, "b64simd enc");
      must(m.ex.rs_base64simd_decode(txt, tl, o2, n + 64) === n, "b64simd dec");
      must(m.ex.rs_base64_decode(txt, tl, o2, n + 64) === n, "base64 dec");
      jobs.encode["base64-simd (wasm)"] = () => m.ex.rs_base64simd_encode(src, n, o1, tl + 64);
      jobs.decode["base64-simd (wasm)"] = () => m.ex.rs_base64simd_decode(txt, tl, o2, n + 64);
      jobs.encode["base64 (wasm)"] = () => m.ex.rs_base64_encode(src, n, o1, tl + 64);
      jobs.decode["base64 (wasm)"] = () => m.ex.rs_base64_decode(txt, tl, o2, n + 64);
    }
    const buf = Buffer.from(data), str = buf.toString("base64");
    jobs.encode["node Buffer (native)"] = () => buf.toString("base64").length;
    jobs.decode["node Buffer (native)"] = () => Buffer.from(str, "base64").length;
    works.push({ op: "base64-encode", file: tag, bytes: tl, jobs: jobs.encode });
    works.push({ op: "base64-decode", file: tag, bytes: tl, jobs: jobs.decode });
    continue;
  }
  const n = data.length;
  const v = {}, t16 = {}, f16 = {};
  const ub = Buffer.from(new TextDecoder().decode(data), "utf16le");
  const units = new Uint16Array(ub.buffer, ub.byteOffset, ub.length / 2).slice();
  for (const [name, m] of [["clever-direct", direct], ["clever-llvm", llvm]]) {
    const src = m.put(data);
    const o16 = m.alloc(2 * n + 64);
    const s16 = m.put(new Uint8Array(units.buffer));
    const o8 = m.alloc(3 * units.length + 128);
    must(Number(m.ex.clever_utf8_validate(src, BigInt(n))) === n, `${name} validate`);
    must(Number(m.ex.clever_utf8_to_utf16le(o16, BigInt(n + 16), src, BigInt(n))) === units.length, `${name} u8->16`);
    must(same(new Uint16Array(m.ex.memory.buffer.slice(o16, o16 + 2 * units.length)), units), `${name} u8->16 units`);
    must(Number(m.ex.clever_utf16le_to_utf8(o8, BigInt(3 * units.length + 128), s16, BigInt(units.length))) === n, `${name} u16->8`);
    must(same(new Uint8Array(m.ex.memory.buffer, o8, n), data), `${name} u16->8 bytes`);
    v[name] = () => m.ex.clever_utf8_validate(src, BigInt(n));
    t16[name] = () => m.ex.clever_utf8_to_utf16le(o16, BigInt(n + 16), src, BigInt(n));
    f16[name] = () => m.ex.clever_utf16le_to_utf8(o8, BigInt(3 * units.length + 128), s16, BigInt(units.length));
  }
  {
    const src = rust.put(data);
    must(rust.ex.rs_simdutf8_basic(src, n) === 1, "simdutf8");
    v["simdutf8 (wasm)"] = () => rust.ex.rs_simdutf8_basic(src, n);
    v["std::str::from_utf8 (wasm)"] = () => rust.ex.rs_std_utf8(src, n);
  }
  const dec = new TextDecoder("utf-8", { fatal: true }), enc = new TextEncoder();
  const js = dec.decode(data), out = new Uint8Array(3 * js.length + 16);
  t16["node TextDecoder (native)"] = () => dec.decode(data).length;
  f16["node TextEncoder.encodeInto (native)"] = () => enc.encodeInto(js, out).written;
  works.push({ op: "utf8-validate", file: tag, bytes: n, jobs: v });
  works.push({ op: "utf8-to-utf16le", file: tag, bytes: n, jobs: t16 });
  works.push({ op: "utf16le-to-utf8", file: tag, bytes: n, jobs: f16 });
}

let sink = 0;
const time = (f, iters) => {
  const t0 = process.hrtime.bigint();
  for (let i = 0; i < iters; i++) sink += Number(f()) & 1;
  return Number(process.hrtime.bigint() - t0) / iters;
};
let seed = 1;
const rand = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
const res = [];
for (const w of works) {
  const names = Object.keys(w.jobs);
  const iters = {};
  for (const k of names) {
    time(w.jobs[k], 3);
    let t = time(w.jobs[k], 20);
    t = time(w.jobs[k], Math.max(1, Math.round(ms * 1e6 / Math.max(t, 1) / 4)));
    iters[k] = Math.max(1, Math.round(ms * 1e6 / Math.max(t, 1)));
  }
  const ns = Object.fromEntries(names.map((k) => [k, []]));
  for (let r = 0; r < rounds; r++) {
    const order = [...names].sort(() => rand() - 0.5);
    for (const k of order) ns[k].push(Number(time(w.jobs[k], iters[k]).toFixed(2)));
  }
  // the Clever direct build is the reference column (key "clever")
  const out = { clever: ns["clever-direct"] };
  for (const k of names) if (k !== "clever-direct") out[k] = ns[k];
  res.push({ op: w.op, file: w.file, bytes: w.bytes, ns: out });
}
process.stdout.write(JSON.stringify({ rounds, ms, node: process.version, works: res, sink }, null, 0)
  .replace(/\{"op"/g, "\n  {\"op\"") + "\n");
