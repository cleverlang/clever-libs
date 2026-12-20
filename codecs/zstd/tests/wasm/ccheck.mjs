// The encoder compiled to WebAssembly: every RAWDIR/NAME compressed at each level by
// clever_zstd_compress_ws (and by the allocating clever_zstd_compress) must give exactly
// the bytes native C gave (FRAMEDIR/NAME.LEVEL.zst, written by tests/c/ccheck.c -o), and
// decode back through clever_zstd_decompress_ws and the allocating clever_zstd_decompress.
//
//   node tests/wasm/ccheck.mjs RAWDIR FRAMEDIR LEVELS MODULE.wasm[,MODULE2.wasm]
import { readFileSync, readdirSync, existsSync } from "node:fs";

const [rawDir, frameDir, levelsArg, mods] = process.argv.slice(2);
const levels = levelsArg.split(",").map(Number);
let bad = 0;
for (const path of mods.split(",")) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const mem = ex.memory;
  const isErr = (r) => ex.clever_zstd_is_error(r) !== 0;
  let n = 0;
  for (const name of readdirSync(rawDir).sort()) {
    const src = readFileSync(`${rawDir}/${name}`);
    for (const lv of levels) {
      const want = `${frameDir}/${name}.${lv}.zst`;
      if (!existsSync(want)) continue;
      const ref = readFileSync(want);
      const bound = Number(ex.clever_zstd_compress_bound(BigInt(src.length)));
      const wsz = Math.max(Number(ex.clever_zstd_cctx_size(lv, BigInt(src.length))), Number(ex.clever_zstd_dctx_size()));
      // layout above the heap base: source, destination, workspace, then room for the
      // allocating calls' heap (it grows from the top of what is used here)
      const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
      const srcAt = base, dstAt = Math.ceil((srcAt + src.length) / 16) * 16;
      const wsAt = Math.ceil((dstAt + bound + 16) / 16) * 16, outAt = Math.ceil((wsAt + wsz) / 16) * 16;
      const need = Math.ceil((outAt + src.length + 16) / 65536) - mem.buffer.byteLength / 65536;
      if (need > 0) mem.grow(need);
      new Uint8Array(mem.buffer, srcAt, src.length).set(src);
      const c = ex.clever_zstd_compress_ws(dstAt, BigInt(bound), srcAt, BigInt(src.length), lv, 0, wsAt, BigInt(wsz));
      const got = isErr(c) ? null : Buffer.from(new Uint8Array(mem.buffer, dstAt, Number(c)));
      if (!got || Buffer.compare(got, ref) !== 0) {
        console.log(`DIFF ${path} ${name} level ${lv}: ${got ? "bytes differ from native C" : "error " + ex.clever_zstd_error_code(c)}`);
        bad++;
        continue;
      }
      const d = ex.clever_zstd_decompress_ws(outAt, BigInt(src.length), dstAt, c, wsAt, BigInt(wsz));
      const back = isErr(d) ? null : Buffer.from(new Uint8Array(mem.buffer, outAt, src.length));
      if (!back || Number(d) !== src.length || Buffer.compare(back, src) !== 0) {
        console.log(`DIFF ${path} ${name} level ${lv}: does not decode back`);
        bad++;
      }
      n++;
    }
  }
  // the allocating entries, once each on a mid-size input
  const name = readdirSync(rawDir).sort().find((f) => f.startsWith("json65536")) ?? readdirSync(rawDir)[0];
  const src = readFileSync(`${rawDir}/${name}`);
  const bound = Number(ex.clever_zstd_compress_bound(BigInt(src.length)));
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  // put the buffers high up, above where the heap allocations land
  const hi = Math.ceil(mem.buffer.byteLength / 16) * 16 + (64 << 20);
  const need = Math.ceil((hi + bound + src.length + 64) / 65536) - mem.buffer.byteLength / 65536;
  if (need > 0) mem.grow(need);
  const srcAt = hi, dstAt = srcAt + Math.ceil(src.length / 16) * 16, outAt = dstAt + Math.ceil(bound / 16) * 16;
  new Uint8Array(mem.buffer, srcAt, src.length).set(src);
  const c = ex.clever_zstd_compress(dstAt, BigInt(bound), srcAt, BigInt(src.length), 3);
  const d = isErr(c) ? c : ex.clever_zstd_decompress(outAt, BigInt(src.length), dstAt, c);
  const back = isErr(d) ? null : Buffer.from(new Uint8Array(mem.buffer, outAt, src.length));
  if (!back || Buffer.compare(back, src) !== 0) { console.log(`DIFF ${path}: the allocating entries`); bad++; }
  void base;
  console.log(`${path.split("/").pop()}: ${n} frames identical to native C and decoded back; allocating entries ok`);
}
process.exit(bad ? 1 : 0);
