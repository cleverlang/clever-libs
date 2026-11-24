// The decoder and encoder compiled to WebAssembly (both routes: `clever wasm` through LLVM
// and `clever wasm --direct`), on the corpus.
//
//   node tests/wasm/check.mjs EXPECTDIR MODULE.wasm[,MODULE2.wasm] FILE.jpg...
//
// Decoding: each JPEG must get the native C build's verdict (EXPECTDIR/NAME.verdict), and
// when that is "decodes", RGB pixels equal to libjpeg-turbo's (NAME.rgb, or NAME.nosmooth
// for a progressive file with uncoded coefficient bits), into a destination of exactly that
// size and a workspace of exactly clever_jpeg_decode_ws_size bytes; one byte less of the
// destination must fail.
// Encoding: those pixels at quality 85, 4:2:0 must give exactly the bytes libjpeg-turbo
// wrote (NAME.enc; tests/c/expect.c).
//
// ABI (both routes): a `&Bytes` is an (i32 pointer, i64 length) pair into the exported
// memory above __heap_base; U64 is i64, U32 is i32. Exit 1 on any mismatch.
import { existsSync, readFileSync } from "node:fs";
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
  const isErr = (r) => ex.clever_jpeg_is_error(r) !== 0;
  const code = (r) => Number(ex.clever_jpeg_error_code(r));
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
    const verdict = Number(readFileSync(`${edir}/${name}.verdict`, "utf8"));
    const srcAt = put(src), n = BigInt(src.length);
    const wsz = ex.clever_jpeg_decode_ws_size(srcAt, n);
    let got = wsz, dstAt = 0, want = null;
    if (!isErr(wsz)) {
      const infoAt = alloc(64);
      ex.clever_jpeg_info(srcAt, n, infoAt, 64n);
      const iv = new BigUint64Array(mem.buffer.slice(infoAt, infoAt + 64));
      const size = Number(iv[0]) * Number(iv[1]) * 3;
      const wsAt = alloc(Number(wsz));
      dstAt = alloc(size);
      got = ex.clever_jpeg_decode(dstAt, BigInt(size), srcAt, n, 0, wsAt, wsz);
      if (!isErr(got) && size > 0 && !isErr(ex.clever_jpeg_decode(alloc(size), BigInt(size - 1), srcAt, n, 0, wsAt, wsz))) {
        console.log(`DIFF ${path} ${name}: a destination one byte short was accepted`); bad++;
      }
    }
    const gotCode = isErr(got) ? code(got) : 0;
    if (gotCode !== verdict) { console.log(`DIFF ${path} ${name}: verdict ${gotCode}, native ${verdict}`); bad++; continue; }
    if (verdict !== 0) { rej++; continue; }
    const size = Number(got);
    const out = view(dstAt, size);
    if (existsSync(`${edir}/${name}.rgb`)) {
      want = readFileSync(`${edir}/${name}.rgb`);
      let ok = want.length === size && Buffer.compare(out, want) === 0;
      if (!ok && existsSync(`${edir}/${name}.nosmooth`)) ok = Buffer.compare(out, readFileSync(`${edir}/${name}.nosmooth`)) === 0;
      if (!ok) { console.log(`DIFF ${path} ${name}: pixels differ from libjpeg-turbo's`); bad++; continue; }
    } else { console.log(`DIFF ${path} ${name}: decodes, but libjpeg-turbo does not`); bad++; continue; }
    dec++;
    // the encoder: libjpeg-turbo's bytes
    const encPath = `${edir}/${name}.enc`;
    if (existsSync(encPath)) {
      const ref = readFileSync(encPath);
      const infoAt = alloc(64);
      ex.clever_jpeg_info(srcAt, n, infoAt, 64n);
      const iv = new BigUint64Array(mem.buffer.slice(infoAt, infoAt + 64));
      const [w, h] = [Number(iv[0]), Number(iv[1])];
      const pxAt = put(want);
      const ews = ex.clever_jpeg_encode_ws_size(w, h, 0, 2), bound = ex.clever_jpeg_encode_bound(w, h, 0, 2);
      const ewsAt = alloc(Number(ews)), oAt = alloc(Number(bound));
      const r = ex.clever_jpeg_encode(oAt, bound, pxAt, BigInt(want.length), w, h, 0, 85, 2, 0, ewsAt, ews);
      if (isErr(r) || Number(r) !== ref.length || Buffer.compare(view(oAt, ref.length), ref) !== 0) {
        console.log(`DIFF ${path} ${name}: encoding differs from libjpeg-turbo's`); bad++; continue;
      }
      enc++;
    }
  }
  console.log(`wasm ${basename(path)}: ${dec} decoded as libjpeg-turbo, ${rej} rejected as native, ${enc} encoded as libjpeg-turbo`);
}
if (bad) { console.log(`wasm: ${bad} MISMATCHES`); process.exit(1); }
