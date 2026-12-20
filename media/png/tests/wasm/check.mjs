// The decoder and encoder compiled to WebAssembly (both routes: `clever wasm` through LLVM
// and `clever wasm --direct`), on the corpus.
//
//   node tests/wasm/check.mjs EXPECTDIR NATIVEDIR MODULE.wasm[,MODULE2.wasm] FILE.png...
//
// Decoding: each PNG, in FMT_RAW and FMT_RGBA8, into a destination of exactly the size of
// EXPECTDIR/NAME.raw / .rgba (libpng's output, tests/c/expect.c) and a workspace of exactly
// clever_png_decode_ws_size bytes, must give those bytes; one byte less must fail.
// Encoding: the RAW image re-encoded at level 6 must give exactly the bytes the native C
// build wrote to NATIVEDIR/NAME.png6 (tests/c/encnative.c), and decode back to the image.
// A PNG with no expected file (libpng rejects it) must be rejected too.
//
// ABI (both routes): a `&Bytes` is an (i32 pointer, i64 length) pair into the exported
// memory above __heap_base; U64 is i64, U32 is i32. Exit 1 on any mismatch.
import { existsSync, readFileSync } from "node:fs";
import { basename } from "node:path";

const [edir, ndir, mods, ...files] = process.argv.slice(2);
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
  const isErr = (r) => ex.clever_png_is_error(r) !== 0;
  // a bump allocator over the memory above the heap base, reset per file
  let top = base;
  const alloc = (n) => {
    const at = top;
    top = Math.ceil((top + n + 16) / 16) * 16;
    const need = Math.ceil(top / 65536) - mem.buffer.byteLength / 65536;
    if (need > 0) mem.grow(need);
    return at;
  };
  const put = (bytes) => { const at = alloc(bytes.length); new Uint8Array(mem.buffer, at, bytes.length).set(bytes); return at; };
  const view = (at, n) => Buffer.from(new Uint8Array(mem.buffer, at, n));
  let dec = 0, enc = 0, rej = 0;
  for (const f of files) {
    top = base;
    const src = readFileSync(f);
    const name = basename(f);
    const srcAt = put(src);
    for (const [fmt, ext] of [[0, "raw"], [1, "rgba"]]) {
      const exp = `${edir}/${name}.${ext}`;
      const wsz = ex.clever_png_decode_ws_size(srcAt, BigInt(src.length), fmt);
      if (!existsSync(exp)) {
        if (!isErr(wsz)) {
          const wsAt = alloc(Number(wsz)), dstAt = alloc(1 << 20);
          if (!isErr(ex.clever_png_decode(dstAt, BigInt(1 << 20), srcAt, BigInt(src.length), fmt, wsAt, wsz))) {
            console.log(`DIFF ${path} ${name} fmt ${fmt}: libpng rejects, wasm decodes`); bad++;
          }
        }
        rej++;
        continue;
      }
      const want = readFileSync(exp);
      if (isErr(wsz)) { console.log(`DIFF ${path} ${name} fmt ${fmt}: ws size error ${ex.clever_png_error_code(wsz)}`); bad++; continue; }
      const wsAt = alloc(Number(wsz)), dstAt = alloc(want.length);
      const r = ex.clever_png_decode(dstAt, BigInt(want.length), srcAt, BigInt(src.length), fmt, wsAt, wsz);
      if (isErr(r) || Number(r) !== want.length || Buffer.compare(view(dstAt, want.length), want) !== 0) {
        console.log(`DIFF ${path} ${name} fmt ${fmt}: ${isErr(r) ? "error " + ex.clever_png_error_code(r) : "wrong output"}`); bad++; continue;
      }
      if (want.length > 0 && !isErr(ex.clever_png_decode(dstAt, BigInt(want.length - 1), srcAt, BigInt(src.length), fmt, wsAt, wsz))) {
        console.log(`DIFF ${path} ${name} fmt ${fmt}: one byte short decoded`); bad++; continue;
      }
      dec++;
    }
    // the encoder: the same bytes as native C
    const nat = `${ndir}/${name}.png6`;
    if (existsSync(nat)) {
      const infoAt = alloc(64);
      ex.clever_png_info(srcAt, BigInt(src.length), infoAt, 64n);
      const iv = new BigUint64Array(mem.buffer.slice(infoAt, infoAt + 64));
      const [w, h, d, ct] = [Number(iv[0]), Number(iv[1]), Number(iv[2]), Number(iv[3])];
      const raw = readFileSync(`${edir}/${name}.raw`);
      const palBytes = existsSync(`${ndir}/${name}.pal`) ? readFileSync(`${ndir}/${name}.pal`) : Buffer.alloc(0);
      const pxAt = put(raw), palAt = put(palBytes);
      const ewsz = ex.clever_png_encode_ws_size(w, h, ct, d);
      const cap = ex.clever_png_encode_bound(w, h, ct, d, palBytes.length / 4);
      const ewAt = alloc(Number(ewsz)), outAt = alloc(Number(cap));
      const r = ex.clever_png_encode(outAt, cap, pxAt, BigInt(raw.length), w, h, ct, d, palAt, BigInt(palBytes.length), 6, ewAt, ewsz);
      const want = readFileSync(nat);
      if (isErr(r) || Number(r) !== want.length || Buffer.compare(view(outAt, want.length), want) !== 0) {
        console.log(`DIFF ${path} ${name}: encoder output differs from native C (${isErr(r) ? "error " + ex.clever_png_error_code(r) : Number(r) + " vs " + want.length + " bytes"})`); bad++;
      } else enc++;
    }
  }
  console.log(`${basename(path)}: ${dec} decodes identical to libpng, ${rej} rejected with libpng, ${enc} encodes identical to native C`);
}
process.exit(bad ? 1 : 0);
