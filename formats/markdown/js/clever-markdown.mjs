// clever-markdown in JavaScript: a thin wrapper over out/dist/clever_markdown.wasm (either build).
// Strings in, strings out; the module's memory holds the input, output, arena and workspace,
// grown on demand (ERR_OUT / ERR_WS / ERR_ARENA ask for more and nothing is corrupted).
//
//   import { loadMarkdown } from "./clever-markdown.mjs";
//   const md = await loadMarkdown(wasmBytesOrModule);
//   md.toHtml("# hi", { gfm: true, safe: false, breaks: false })   -> "<h1>hi</h1>\n"
//   md.outline("# hi\n## there")                                    -> [{ level: 1, text: "hi" }, ...]
export const GFM = 1, SAFE = 2, HARDBREAKS = 4;

export async function loadMarkdown(wasm) {
  const mod = wasm instanceof WebAssembly.Module ? wasm : await WebAssembly.compile(wasm);
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) { imports[imp.module] ??= {}; imports[imp.module][imp.name] = () => { throw new Error(`clever-markdown: unexpected import ${imp.name}`); }; }
  const ex = (await WebAssembly.instantiate(mod, imports)).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const enc = new TextEncoder(), dec = new TextDecoder();
  let wsWords = 0, arenaBytes = 0, outBytes = 0, srcBytes = 0;
  // layout: [src][out][arena][ws], each 16-byte aligned, regrown as a whole when needed
  const layout = () => {
    const src = base, out = src + al(srcBytes), arena = out + al(outBytes), ws = arena + al(arenaBytes), end = ws + wsWords * 4;
    const need = Math.ceil(end / 65536) - ex.memory.buffer.byteLength / 65536;
    if (need > 0) ex.memory.grow(need);
    return { src, out, arena, ws };
  };
  const al = (n) => Math.ceil((n + 16) / 16) * 16;
  const flagsOf = (o = {}) => (o.gfm ? GFM : 0) | (o.safe ? SAFE : 0) | (o.breaks ? HARDBREAKS : 0);
  function run(fn, text, flags) {
    // UTF-8 is at most 3 bytes per UTF-16 unit
    const maxSrc = text.length * 3;
    if (maxSrc > srcBytes) srcBytes = maxSrc;
    let n0 = Math.max(maxSrc, 64);
    if (wsWords < Number(ex.clever_md_ws_size(BigInt(n0)))) wsWords = Number(ex.clever_md_ws_size(BigInt(n0)));
    if (arenaBytes < Number(ex.clever_md_arena_size(BigInt(n0)))) arenaBytes = Number(ex.clever_md_arena_size(BigInt(n0)));
    if (outBytes < n0 + 4096) outBytes = n0 * 2 + 4096;
    let L = layout();
    const { written: n } = enc.encodeInto(text, new Uint8Array(ex.memory.buffer, L.src, srcBytes));
    for (let tries = 0; tries < 40; tries++) {
      const r = fn(L.src, BigInt(n), L.out, BigInt(outBytes), L.arena, BigInt(arenaBytes), L.ws, BigInt(wsWords), flags);
      if (!ex.clever_md_is_error(r)) return dec.decode(new Uint8Array(ex.memory.buffer, L.out, Number(r)));
      const e = Number(ex.clever_md_error_code(r));
      if (e === 1) outBytes = Number(ex.clever_md_needed(L.ws, BigInt(wsWords))) + 64;
      else if (e === 2) wsWords *= 2;
      else if (e === 3) arenaBytes *= 2;
      else throw new Error(`clever-markdown: error ${e}`);
      // the input stays at L.src (base): only the later regions move
      L = layout();
    }
    throw new Error("clever-markdown: buffers did not converge");
  }
  return {
    exports: ex,
    toHtml: (text, opts) => run(ex.clever_md_to_html, text, flagsOf(opts)),
    outline: (text, opts) => run(ex.clever_md_outline, text, flagsOf(opts)).split("\n").filter(Boolean)
      .map((l) => ({ level: +l[0], text: l.slice(2) })),
  };
}
