// The clever-pdf exports from a Clever wasm build (either route), as JS functions over
// Uint8Array. ABI (wasmcore.js / SPEC-v3 §11.2): &Bytes is (ptr i32, len i64) of a
// clv_bytes_new buffer; a Bytes result is a handle (clv_bytes_data / len, clv_drop);
// U32 is i32, U64 is i64 (BigInt).
import { readFileSync } from "node:fs";

export function loadPdfWasm(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  let ex = new WebAssembly.Instance(mod, {}).exports;
  const te = new TextEncoder();
  const asBytes = (x) => typeof x === "string" ? te.encode(x) : (x ?? new Uint8Array(0));
  function call(name, args, tys, ret) {
    const handles = [], wargs = [];
    try {
      for (let i = 0; i < tys.length; i++) {
        if (tys[i] === "b") {
          const x = asBytes(args[i]);
          const h = ex.clv_bytes_new(BigInt(x.length));
          handles.push(h);
          const p = ex.clv_bytes_data(h);
          if (x.length) new Uint8Array(ex.memory.buffer, p, x.length).set(x);
          wargs.push(p, BigInt(x.length));
        } else wargs.push(args[i] >>> 0);
      }
      const r = ex[name](...wargs);
      if (ret === "b") {
        const n = Number(ex.clv_bytes_len(r));
        const out = n ? new Uint8Array(ex.memory.buffer, ex.clv_bytes_data(r), n).slice() : new Uint8Array(0);
        ex.clv_drop(r);
        return out;
      }
      return BigInt.asUintN(64, r);
    } catch (e) {
      if (e instanceof WebAssembly.RuntimeError) { ex = new WebAssembly.Instance(mod, {}).exports; handles.length = 0; }
      throw e;
    } finally { for (const h of handles) ex.clv_drop(h); }
  }
  const td = new TextDecoder();
  const isErr = (b) => b.length > 0 && b[0] === 33;
  const check = (b) => { if (isErr(b)) throw new Error("clever-pdf: " + td.decode(b)); return b; };
  const json = (b) => JSON.parse(td.decode(check(b)));
  const u32s = (a) => new Uint8Array(new Uint32Array(a).buffer);
  return {
    get exports() { return ex; },
    raw: call,
    isErr,
    pageCount: (src, pw = "") => { const r = call("pdf_page_count", [src, pw], "bb", "u64"); if (r > 0xFFFFFFFFFFFFFFC0n) throw new Error("clever-pdf error " + (2n ** 64n - r)); return Number(r); },
    info: (src, pw = "") => json(call("pdf_info", [src, pw], "bb", "b")),
    fonts: (src, pw = "") => json(call("pdf_fonts", [src, pw], "bb", "b")),
    attachments: (src, pw = "") => json(call("pdf_attachments", [src, pw], "bb", "b")),
    attachment: (src, i, pw = "") => check(call("pdf_attachment", [src, pw, i], "bbu", "b")),
    xmp: (src, pw = "") => check(call("pdf_xmp", [src, pw], "bb", "b")),
    rewrite: (src, flags = 1, pw = "") => check(call("pdf_rewrite", [src, pw, flags], "bbu", "b")),
    rewriteRaw: (src, flags = 1, pw = "") => call("pdf_rewrite", [src, pw, flags], "bbu", "b"),
    // docs: [Uint8Array], spec: [[doc (1-based), page (0-based), rotation], ...]
    assemble: (docs, spec, flags = 1, pw = "") => {
      const total = docs.reduce((n, d) => n + d.length, 0), all = new Uint8Array(total);
      let o = 0; for (const d of docs) { all.set(d, o); o += d.length; }
      return check(call("pdf_assemble", [all, u32s(docs.map((d) => d.length)), u32s(spec.flat()), pw, flags], "bbbbu", "b"));
    },
    encrypt: (src, user, owner, p = 0xFFFFFFFC, seed, flags = 0, pw = "") =>
      check(call("pdf_encrypt", [src, pw, user, owner, p, seed, flags], "bbbbubu", "b")),
  };
}
