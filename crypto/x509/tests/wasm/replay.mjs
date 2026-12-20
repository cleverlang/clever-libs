// A case file (tests/limbo/convert.py's format, or the fuzzers') replayed in WebAssembly:
// every case's x509_verify result must be native's (the 4th column of tests/c/limbo.c's
// output), in every module given (`clever wasm --direct` and the LLVM route). A trap
// would throw: it counts as a difference.
//
//   node tests/wasm/replay.mjs CASES.bin NATIVE.txt MODULE.wasm...
//
// ABI: a `&Bytes` is an (i32 pointer, i64 length) pair into the exported memory above
// __heap_base; U64 is i64.
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [casesPath, nativePath, ...mods] = process.argv.slice(2);
const raw = readFileSync(casesPath);
const native = readFileSync(nativePath, "utf8").trim().split("\n").map((l) => BigInt(l.split(" ")[3]));
const cases = [];
for (let o = 0; o < raw.length;) {
  const blob = () => { const n = raw.readUInt32LE(o); const b = raw.subarray(o + 4, o + 4 + n); o += 4 + n; return b; };
  const id = blob().toString(), chain = blob(), anchors = blob(), host = blob();
  let time = raw.readBigUInt64LE(o); const purpose = raw[o + 8]; o += 11;
  if (time === 0n) time = BigInt(Math.floor(Date.now() / 1000));
  cases.push({ id, chain, anchors, host, time, purpose });
}
if (cases.length !== native.length) throw new Error(`${cases.length} cases, ${native.length} native results`);

let bad = 0;
for (const path of mods) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const mem = ex.memory;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const CAP = 1 << 20;
  const at = { chain: base, anchors: base + CAP, host: base + 2 * CAP, pend: base + 2 * CAP + 4096, work: base + 2 * CAP + 8192 };
  const need = Math.ceil((at.work + 65536) / 65536) - mem.buffer.byteLength / 65536;
  if (need > 0) mem.grow(need);
  let diff = 0, t0 = performance.now();
  cases.forEach((c, i) => {
    const u8 = new Uint8Array(mem.buffer);
    u8.set(c.chain, at.chain); u8.set(c.anchors, at.anchors); u8.set(c.host, at.host);
    let r;
    try {
      r = BigInt.asUintN(64, ex.x509_verify(at.chain, BigInt(c.chain.length), at.anchors, BigInt(c.anchors.length),
        at.host, BigInt(c.host.length), c.time, BigInt(c.purpose), at.pend, 512n, at.work));
    } catch (e) {
      r = `trap: ${e.message}`;
    }
    if (r !== native[i]) { diff++; if (diff <= 10) console.log(`DIFF ${basename(path)} ${c.id}: wasm ${r}, native ${native[i]}`); }
  });
  console.log(`${basename(path)}: ${cases.length - diff} of ${cases.length} cases as native, ${diff} differ (${((performance.now() - t0) / 1000).toFixed(1)} s)`);
  bad += diff;
}
process.exit(bad ? 1 : 0);
