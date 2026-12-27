// The cost of calling the wasm module from JavaScript (i64 arguments are BigInts): ns per call.
import { readFileSync } from "node:fs";

const ex = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(new URL("../out/dist/clever_msgpack.wasm", import.meta.url))), {}).exports;
const base = Math.ceil(Number(ex.__heap_base.value) / 64) * 64;
if (ex.memory.buffer.byteLength < base + 256) ex.memory.grow(1);
const buf = base, tok = base + 64;
const n = ex.clever_msgpack_put_uint(buf, 16n, 0n, 1n << 40n);
let sink = 0n;
function cell(f) {
  const v = Array.from({ length: 7 }, () => {
    const t = process.hrtime.bigint();
    for (let i = 0; i < 1e6; i++) sink += f();
    return Number(process.hrtime.bigint() - t) / 1e6;
  }).sort((a, b) => a - b);
  return `${v[3].toFixed(0)} (${v[0].toFixed(0)}-${v[6].toFixed(0)})`;
}
const put = cell(() => ex.clever_msgpack_put_uint(buf, 16n, 0n, 1n << 40n));
const next = cell(() => ex.clever_msgpack_next(buf, n, 0n, tok, 4n));
console.log(`| wasm from Node | ${put} | ${next} |`);
if (sink === 0n) throw new Error("nothing ran");
