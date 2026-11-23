// The count and is_match rows of bench/rows.tsv on WebAssembly builds in Node: each module
// given (`clever wasm --direct`, `clever wasm` through LLVM), with bench/c/bench.c's method
// and output format (engine = the module's file name).
//
//   node bench/wasm/bench.mjs [-u] ROWS CORPUSDIR MS MODULE.wasm[,MODULE2.wasm] [ROW-PREFIX]
// -u: patterns compiled with flags 96 (Unicode and UTF-8 mode).
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const argv = process.argv.slice(2);
const unicode = argv[0] === "-u";
if (unicode) argv.shift();
const [rowsPath, dir, msArg, mods, prefix = ""] = argv;
const ms = Number(msArg);
const rows = readFileSync(rowsPath, "utf8").split("\n").filter((l) => l && !l.startsWith("#")).map((l) => l.split("\t"))
  .filter((r) => r.length >= 4 && r[0].startsWith(prefix) && (r[1] === "count" || r[1] === "ismatch"));
const corpora = new Map();
const corpus = (name) => {
  if (!corpora.has(name)) {
    corpora.set(name, name.startsWith("a*") ? new Uint8Array(Number(name.slice(2))).fill(97) : new Uint8Array(readFileSync(`${dir}/${name}`)));
  }
  return corpora.get(name);
};
for (const path of mods.split(",")) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const mem = ex.memory;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const csize = Number(ex.clever_regex_compile_size());
  const ensure = (end) => {
    const need = Math.ceil(end / 65536) - mem.buffer.byteLength / 65536;
    if (need > 0) mem.grow(need);
  };
  for (const [name, kind, cname, pat] of rows) {
    const hay = corpus(cname);
    const patBytes = Buffer.from(pat, "utf8");
    ensure(base + csize + patBytes.length + 16);
    const patAt = base + csize;
    new Uint8Array(mem.buffer, patAt, patBytes.length).set(patBytes);
    const used = ex.clever_regex_compile(base, BigInt(csize), patAt, BigInt(patBytes.length), unicode ? 96 : 0);
    if (ex.clever_regex_is_error(used) !== 0) {
      console.log(`${name}\t${basename(path)}\t0\t0\t0\t0\t${hay.length}\terror`);
      continue;
    }
    const wsz = Number(ex.clever_regex_ws_size(base, used));
    const wsAt = patAt + 16 * Math.ceil((patBytes.length + 16) / 16);
    const hayAt = wsAt + wsz;
    ensure(hayAt + hay.length + 16);
    new Uint8Array(mem.buffer, wsAt, wsz).fill(0);
    new Uint8Array(mem.buffer, hayAt, hay.length).set(hay);
    const run = () => kind === "count"
      ? ex.clever_regex_count(base, used, hayAt, BigInt(hay.length), wsAt, BigInt(wsz))
      : ex.clever_regex_is_match(base, used, hayAt, BigInt(hay.length), wsAt, BigInt(wsz));
    const first = run();
    let batch = 1;
    for (;;) {
      const t = process.hrtime.bigint();
      for (let b = 0; b < batch; b++) run();
      if (Number(process.hrtime.bigint() - t) >= 20000 || batch >= 1 << 20) break;
      batch *= 2;
    }
    const times = [];
    const deadline = performance.now() + ms;
    while (times.length < 10000 && (times.length < 3 || performance.now() < deadline)) {
      const t = process.hrtime.bigint();
      let r = first;
      for (let b = 0; b < batch; b++) r = run();
      times.push(Number(process.hrtime.bigint() - t) / batch);
      if (r !== first) throw new Error(`${name}: unstable count`);
    }
    times.sort((a, b) => a - b);
    console.log(`${name}\t${basename(path)}\t${first}\t0\t${Math.round(times[0])}\t${Math.round(times[times.length >> 1])}\t${hay.length}\tok`);
  }
}
