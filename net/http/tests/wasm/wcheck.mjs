// clever-http compiled to WebAssembly (the LLVM route and `clever wasm --direct`) against
// native Clever: every input of INPUTS.bin (tests/c/replay.c gen) gives, through each module,
// the result bytes native Clever gave (RESULTS.bin, tests/c/replay.c run): the same head
// verdicts, info words and field spans; the same chunked verdicts and bytes, in one call and
// split in two; the same HPACK fields and blocks.
//
//   node --no-maglev tests/wasm/wcheck.mjs MODULE.wasm[,MODULE2.wasm] INPUTS.bin RESULTS.bin
//
// ABI (clever wasm, both routes): a `&Bytes` or a slice is an (i32 pointer, i64 length) pair
// into the exported memory, above `__heap_base`; U64 is i64. Exit 1 on any difference.
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [mods, inPath, resPath] = process.argv.slice(2);
const inputs = [];
{
  const b = readFileSync(inPath);
  for (let p = 0; p + 12 <= b.length;) {
    const kind = b[p], aux = b.readUInt32LE(p + 4), len = b.readUInt32LE(p + 8);
    inputs.push({ kind, aux, bytes: b.subarray(p + 12, p + 12 + len) });
    p += 12 + len;
  }
}
const want = [];
{
  const b = readFileSync(resPath);
  for (let p = 0; p + 4 <= b.length;) { const l = b.readUInt32LE(p); want.push(b.subarray(p + 4, p + 4 + l)); p += 4 + l; }
}
if (want.length !== inputs.length) { console.log(`results ${want.length} for ${inputs.length} inputs`); process.exit(1); }

const FAIL = 0xFFFFFFFFFFFFFF01n;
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
  // fixed regions above the heap base: input, two outputs, info, spans, state, context
  const R = { inp: base, out: base + (1 << 16), out2: base + (2 << 16), info: base + (3 << 16), sp: base + (3 << 16) + 256,
              st: base + (3 << 16) + 2048, ctx: base + (4 << 16) };
  const ctxn = Number(ex.clever_hpack_ctx_size(4096n));
  const top = R.ctx + ctxn + 64;
  const need = Math.ceil(top / 65536) - mem.buffer.byteLength / 65536;
  if (need > 0) mem.grow(need);
  const u8 = () => new Uint8Array(mem.buffer);
  const dv = () => new DataView(mem.buffer);
  const u64 = (at) => dv().getBigUint64(at, true);
  const u32 = (at) => dv().getUint32(at, true);
  const fail = (r) => BigInt.asUintN(64, r) >= FAIL;
  const big = (r) => BigInt.asUintN(64, r);

  let ok = 0;
  for (let k = 0; k < inputs.length; k++) {
    const { kind, aux, bytes } = inputs[k];
    u8().set(bytes, R.inp);
    const n = BigInt(bytes.length);
    const out = [];
    const w8 = (x) => { const b = Buffer.alloc(8); b.writeBigUInt64LE(big(x)); out.push(b); };
    const w4 = (x) => { const b = Buffer.alloc(4); b.writeUInt32LE(x >>> 0); out.push(b); };
    const wb = (at, len) => out.push(Buffer.from(u8().subarray(at, at + len)));
    if (kind <= 2) {
      const f = kind === 0 ? ex.clever_http_parse_request : kind === 1 ? ex.clever_http_parse_response : ex.clever_http_parse_headers;
      const r = f(R.inp, n, R.info, 16n, R.sp, 256n);
      w8(r);
      if (!fail(r)) {
        for (let i = 0; i < 16; i++) w8(u64(R.info + 8 * i));
        const nh = Number(u64(R.info + 48));
        for (let i = 0; i < 4 * nh; i++) w4(u32(R.sp + 4 * i));
      }
    } else if (kind === 3) {
      ex.clever_http_chunked_init(R.st, 8n);
      const r = ex.clever_http_chunked_decode(R.st, 8n, R.inp, n, R.out, 65536n);
      w8(r); w8(u64(R.st + 16)); w8(u64(R.st + 24));
      const one = fail(r) ? 0 : Number(u64(R.st + 16));
      const cut = Math.min(aux, bytes.length);
      ex.clever_http_chunked_init(R.st, 8n);
      const r1 = ex.clever_http_chunked_decode(R.st, 8n, R.inp, BigInt(cut), R.out2, 65536n);
      w8(r1); w8(u64(R.st + 16)); w8(u64(R.st + 24));
      let got = fail(r1) ? 0 : Number(u64(R.st + 16));
      let r2 = 0n;
      if (!fail(r1) && u64(R.st + 24) === 0n) {
        r2 = ex.clever_http_chunked_decode(R.st, 8n, R.inp + cut, BigInt(bytes.length - cut), R.out2 + got, BigInt(65536 - got));
        if (!fail(r2)) got += Number(u64(R.st + 16));
      }
      w8(r2); w8(u64(R.st + 16)); w8(u64(R.st + 24));
      wb(R.out, one); wb(R.out2, got);
    } else if (kind === 4) {
      ex.clever_hpack_init(R.ctx, BigInt(ctxn), 4096n);
      const r = ex.clever_hpack_decode(R.ctx, BigInt(ctxn), R.inp, n, R.out, 65536n, R.sp, 256n, BigInt(aux));
      w8(r);
      if (!fail(r)) {
        let end = 0;
        for (let i = 0; i < Number(r); i++) {
          for (let j = 0; j < 4; j++) w4(u32(R.sp + 16 * i + 4 * j));
          end = Math.max(end, u32(R.sp + 16 * i + 8) + u32(R.sp + 16 * i + 12));
        }
        wb(R.out, end);
      }
    } else {
      // "name\0value\0" pairs to spans
      let c = 0;
      for (let i = 0; i < bytes.length && c < 64;) {
        const a = i; while (i < bytes.length && bytes[i]) i++;
        const na = i - a; i++;
        const v = i; while (i < bytes.length && bytes[i]) i++;
        const vl = i - v; i++;
        const d = dv();
        d.setUint32(R.sp + 16 * c, a, true); d.setUint32(R.sp + 16 * c + 4, na, true);
        d.setUint32(R.sp + 16 * c + 8, v, true); d.setUint32(R.sp + 16 * c + 12, vl, true);
        c++;
      }
      ex.clever_hpack_init(R.ctx, BigInt(ctxn), 4096n);
      const r = ex.clever_hpack_encode(R.ctx, BigInt(ctxn), R.inp, n, R.sp, BigInt(4 * c), BigInt(c), R.out, 65536n, BigInt(aux));
      w8(r);
      if (!fail(r)) wb(R.out, Number(r));
    }
    const got = Buffer.concat(out);
    if (Buffer.compare(got, want[k]) !== 0) {
      bad++;
      if (bad <= 10) console.log(`DIFF ${basename(path)} input ${k} (kind ${kind})`);
    } else ok++;
  }
  console.log(`${basename(path)}: ${ok}/${inputs.length} inputs give native Clever's results`);
}
process.exit(bad ? 1 : 0);
