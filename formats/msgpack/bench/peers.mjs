// @msgpack/msgpack on the messages of `msgpack-bench --dump DIR`. Objects in and out: not
// comparable with a caller-buffer codec. NODE_PATH-free: run from tests/js (see run.sh).
import { readdirSync, readFileSync } from "node:fs";
import { decodeMulti, encode } from "../tests/js/node_modules/@msgpack/msgpack/dist.esm/index.mjs";

const dir = process.argv[2];
let sink = 0;
function time(f) {
  for (let n = 1; ; n *= 2) {
    const t = process.hrtime.bigint();
    for (let i = 0; i < n; i++) sink += f().length;
    const ns = Number(process.hrtime.bigint() - t);
    if (ns >= 1e8) return ns / n / 1e3;
  }
}
const show = (f) => {
  const v = Array.from({ length: 7 }, () => time(f)).sort((a, b) => a - b);
  return `${v[3].toFixed(1)} (${v[0].toFixed(1)}-${v[6].toFixed(1)})`;
};
console.log("| workload | decode us (range) | encode us (range) |\n|---|---|---|");
for (const name of readdirSync(dir).sort()) {
  const data = readFileSync(`${dir}/${name}`);
  const unpack = () => [...decodeMulti(data, { useBigInt64: true })];
  const objs = unpack();
  console.log(`| ${name.slice(0, -8).replaceAll("_", " ")} | ${show(unpack)} | ${show(() => objs.map((o) => encode(o, { useBigInt64: true })))} |`);
}
if (sink === 0) throw new Error("nothing ran");
