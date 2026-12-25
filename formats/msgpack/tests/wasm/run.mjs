// The wasm side of tests/wasm.py: runs each call of the case file in the module and prints the
// result and every buffer afterwards. 64 guard bytes on both sides of each buffer must be
// unchanged.
//   node run.mjs MODULE.wasm CASES.jsonl
import { readFileSync } from "node:fs";

const [path, cases] = process.argv.slice(2);
const mod = new WebAssembly.Module(readFileSync(path));
if (WebAssembly.Module.imports(mod).length) throw new Error("the module has imports");
const ex = new WebAssembly.Instance(mod, {}).exports;
const base = Math.ceil(Number(ex.__heap_base.value) / 64) * 64;
const G = 64;
const up = (x) => Math.ceil(x / 64) * 64;
const out = [];

for (const line of readFileSync(cases, "utf8").split("\n")) {
  if (!line) continue;
  const { f, a } = JSON.parse(line);
  const args = [], bufs = [];
  let at = base + G;
  for (const [kind, v] of a) {
    if (kind === "n") args.push(v);
    else if (kind === "q") args.push(BigInt(v));
    else {
      const bytes = kind === "b" ? Buffer.from(v, "hex") : Buffer.alloc(8 * v, Buffer.from([7, 0, 0, 0, 0, 0, 0, 0]));
      const need = at + bytes.length + 2 * G;
      if (need > ex.memory.buffer.byteLength) ex.memory.grow(Math.ceil((need - ex.memory.buffer.byteLength) / 65536));
      const mem = new Uint8Array(ex.memory.buffer);
      mem.fill(0x5a, at - G, at + bytes.length + G);
      mem.set(bytes, at);
      bufs.push([at, bytes.length]);
      args.push(at, BigInt(kind === "b" ? bytes.length : v));
      at = up(at + bytes.length + G) + G;
    }
  }
  const r = ex["clever_msgpack_" + f](...args);
  const mem = new Uint8Array(ex.memory.buffer);
  for (const [p, n] of bufs) {
    for (let i = 1; i <= G; i++) if (mem[p - i] !== 0x5a) throw new Error(`${f}: wrote before a buffer`);
    for (let i = 0; i < G; i++) if (mem[p + n + i] !== 0x5a) throw new Error(`${f}: wrote after a buffer`);
  }
  const res = typeof r === "bigint" ? BigInt.asUintN(64, r).toString() : String(r);
  out.push(JSON.stringify([res, bufs.map(([p, n]) => Buffer.from(mem.subarray(p, p + n)).toString("hex"))]));
}
process.stdout.write(out.join("\n") + "\n");
