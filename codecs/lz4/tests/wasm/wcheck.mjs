// The codec compiled to WebAssembly (the LLVM route and `clever wasm --direct`):
//   - every FILE.lz4 decodes through clever_lz4f_decompress into a destination of exactly
//     its content's size (EXPECT/FILE.lz4.out), and one byte short fails;
//   - every RAW input's blocks from clever_lz4_compress_fast_ws (acceleration 1) and
//     clever_lz4_compress_hc_ws (levels 3, 9, 12) are REFS/NAME.fast, .hc3, .hc9, .hc12
//     (liblz4's bytes, written by tests/c/natenc.c), and its frames from
//     clever_lz4f_compress_ws (levels 1 and 9, every option) are native Clever's
//     (REFS/NAME.f1, .f9); each block decodes back through clever_lz4_decompress_safe.
//
//   node tests/wasm/wcheck.mjs MODULE.wasm[,MODULE2.wasm] EXPECTDIR REFSDIR FILE.lz4... -- RAW...
//
// ABI (clever wasm, both routes): a `&Bytes` is an (i32 pointer, i64 length) pair into the
// exported memory, above `__heap_base`; U64 is i64. Exit 1 on any mismatch.
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [mods, edir, rdir, ...rest] = process.argv.slice(2);
const sep = rest.indexOf("--");
const frames = rest.slice(0, sep), raws = rest.slice(sep + 1);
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
  const isErr = (r) => ex.clever_lz4_is_error(r) !== 0;
  const align = (x) => Math.ceil(x / 16) * 16;
  // lays the buffers out above the heap base (growing memory), copies `fill` in
  const layout = (sizes, fill) => {
    const at = [];
    let p = base;
    for (const s of sizes) { at.push(p); p = align(p + s + 16); }
    const need = Math.ceil(p / 65536) - mem.buffer.byteLength / 65536;
    if (need > 0) mem.grow(need);
    fill.forEach((b, i) => { if (b) new Uint8Array(mem.buffer, at[i], b.length).set(b); });
    return at;
  };
  const bytes = (at, n) => Buffer.from(new Uint8Array(mem.buffer, at, n));
  let okF = 0, okE = 0;
  for (const f of frames) {
    const src = readFileSync(f), want = readFileSync(`${edir}/${basename(f)}.out`);
    for (const room of [want.length, want.length - 1]) {
      if (room < 0) continue;
      const [s, d] = layout([src.length, room], [src, null]);
      const r = ex.clever_lz4f_decompress(d, BigInt(room), s, BigInt(src.length));
      if (room === want.length) {
        if (isErr(r) || Number(r) !== want.length || Buffer.compare(bytes(d, room), want) !== 0) { console.log(`DIFF ${path} ${f}`); bad++; } else okF++;
      } else if (!isErr(r)) { console.log(`DIFF ${path} ${f}: one byte short decoded`); bad++; }
    }
  }
  const wsFast = Number(ex.clever_lz4_ws_size_fast()), wsHc = Number(ex.clever_lz4_ws_size_hc());
  for (const f of raws) {
    const src = readFileSync(f), name = basename(f);
    const bound = Number(ex.clever_lz4_compress_bound(BigInt(src.length)));
    const jobs = [["fast", 0], ["hc3", 3], ["hc9", 9], ["hc12", 12]];
    for (const [ext, lvl] of jobs) {
      const want = readFileSync(`${rdir}/${name}.${ext}`);
      const [s, d, w, back] = layout([src.length, bound, lvl ? wsHc : wsFast, src.length], [src, null, null, null]);
      const r = lvl ? ex.clever_lz4_compress_hc_ws(s, BigInt(src.length), d, BigInt(bound), lvl, w, BigInt(wsHc))
                    : ex.clever_lz4_compress_fast_ws(s, BigInt(src.length), d, BigInt(bound), 1n, w, BigInt(wsFast));
      if (isErr(r) || Buffer.compare(bytes(d, Number(r)), want) !== 0) { console.log(`DIFF ${path} ${name}.${ext}`); bad++; continue; }
      const dr = ex.clever_lz4_decompress_safe(d, r, back, BigInt(src.length));
      if (isErr(dr) || Buffer.compare(bytes(back, src.length), src) !== 0) { console.log(`DIFF ${path} ${name}.${ext}: decode`); bad++; continue; }
      okE++;
    }
    for (const [ext, lvl] of [["f1", 1], ["f9", 9]]) {
      const want = readFileSync(`${rdir}/${name}.${ext}`);
      const fb = Number(ex.clever_lz4f_compress_bound(BigInt(src.length), 0n, 15n)), wsz = Number(ex.clever_lz4f_ws_size(lvl));
      const [s, d, w] = layout([src.length, fb, wsz], [src, null, null]);
      const r = ex.clever_lz4f_compress_ws(d, BigInt(fb), s, BigInt(src.length), lvl, 0n, 15n, w, BigInt(wsz));
      if (isErr(r) || Buffer.compare(bytes(d, Number(r)), want) !== 0) { console.log(`DIFF ${path} ${name}.${ext}`); bad++; } else okE++;
    }
  }
  console.log(`${basename(path)}: ${okF}/${frames.length} frames decoded exactly, ${okE}/${raws.length * 6} encodings byte-identical`);
}
process.exit(bad ? 1 : 0);
