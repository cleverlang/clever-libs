// The decoder compiled to WebAssembly, on the corpus: every FILE.zst must decode to
// EXPECT/FILE.zst.out (tests/corpus.py writes it from the input) through
// clever_zstd_decompress_ws, with a destination of exactly that size; and one byte short
// must fail. Run for each module given (the LLVM route and `clever wasm --direct`).
//
//   node tests/wasm/dcheck.mjs EXPECTDIR MODULE.wasm[,MODULE2.wasm] FILE.zst...
//
// ABI (clever wasm, both routes): a `&Bytes` is an (i32 pointer, i64 length) pair into the
// exported memory, above `__heap_base`; U64 is i64. Prints a summary per module, exit 1 on
// any mismatch.
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [edir, mods, ...files] = process.argv.slice(2);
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
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const wsz = Number(ex.clever_zstd_dctx_size());
  const isErr = (r) => ex.clever_zstd_is_error(r) !== 0;
  let ok = 0;
  for (const f of files) {
    const src = readFileSync(f);
    const want = readFileSync(`${edir}/${basename(f)}.out`);
    for (const room of [want.length, want.length - 1]) {
      if (room < 0) continue;
      // layout above the heap base: workspace, source, destination
      const wsAt = base, srcAt = wsAt + wsz, dstAt = Math.ceil((srcAt + src.length) / 16) * 16;
      const need = Math.ceil((dstAt + room + 16) / 65536) - mem.buffer.byteLength / 65536;
      if (need > 0) mem.grow(need);
      new Uint8Array(mem.buffer, srcAt, src.length).set(src);
      const r = ex.clever_zstd_decompress_ws(dstAt, BigInt(room), srcAt, BigInt(src.length), wsAt, BigInt(wsz));
      if (room === want.length) {
        const out = new Uint8Array(mem.buffer, dstAt, room);
        if (isErr(r) || Number(r) !== want.length || Buffer.compare(Buffer.from(out), want) !== 0) {
          console.log(`DIFF ${path} ${f}: ${isErr(r) ? "error " + ex.clever_zstd_error_code(r) : "wrong output"}`);
          bad++;
        } else ok++;
      } else if (!isErr(r)) {
        console.log(`DIFF ${path} ${f}: one byte short decoded`);
        bad++;
      }
    }
  }
  console.log(`${basename(path)}: ${ok}/${files.length} frames decoded exactly`);
}
process.exit(bad ? 1 : 0);
