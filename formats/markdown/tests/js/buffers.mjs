// The buffer contract, on spec examples and larger documents, through the raw exports:
//  - out exactly the HTML's length works; one byte less gives ERR_OUT with clever_md_needed
//    equal to the length (and writes nothing past out);
//  - any workspace / arena size gives either the exact HTML or ERR_WS / ERR_ARENA (never a
//    wrong result), and the guards around every buffer stay untouched;
//  - clever_md_ws_size / clever_md_arena_size are always enough.
//   node tests/js/buffers.mjs WASM
import { readFileSync } from "node:fs";
const R = process.env.RIVALS || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const cm = await import(`${R}/commonmark/lib/index.js`);
const spec = (await import(`${R}/commonmark-spec/index.js`)).default;
const mod = new WebAssembly.Module(readFileSync(process.argv[2]));
const ex = new WebAssembly.Instance(mod, {}).exports;
const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
const enc = new TextEncoder(), dec = new TextDecoder();
const GUARD = 64;
function call(src, outN, arenaN, wsN, flags = 0) {
  const s = base + GUARD, o = s + src.length + 2 * GUARD, a = o + outN + 2 * GUARD, w = Math.ceil((a + arenaN + 2 * GUARD) / 4) * 4, end = w + wsN * 4 + GUARD;
  const need = Math.ceil(end / 65536) - ex.memory.buffer.byteLength / 65536; if (need > 0) ex.memory.grow(need);
  const m = new Uint8Array(ex.memory.buffer);
  m.fill(0xA5, base, end);
  m.set(src, s);
  const r = ex.clever_md_to_html(s, BigInt(src.length), o, BigInt(outN), a, BigInt(arenaN), w, BigInt(wsN), flags);
  const g = (p, n) => m.subarray(p, p + n).every((x) => x === 0xA5);
  if (!g(s - GUARD, GUARD) || !g(s + src.length, GUARD) || !g(o - GUARD, GUARD) || !g(o + outN, GUARD) || !g(a - GUARD, GUARD) || !g(a + arenaN, GUARD) || !g(w + wsN * 4, GUARD)) throw new Error("a guard was overwritten");
  if (ex.clever_md_is_error(r)) return { err: Number(ex.clever_md_error_code(r)), needed: Number(ex.clever_md_needed(w, BigInt(wsN))) };
  return { html: dec.decode(m.subarray(o, o + Number(r))) };
}
const p = new cm.Parser(), rr = new cm.HtmlRenderer();
const docs = spec.tests.map((t) => t.markdown.replace(/→/g, "\t"));
docs.push(readFileSync(`${R}/commonmark-spec/spec.txt`, "utf8"), readFileSync(`${R}/commonmark/README.md`, "utf8"));
let n = 0;
for (const [i, d] of docs.entries()) {
  const src = enc.encode(d), want = rr.render(p.parse(d)), wl = enc.encode(want).length;
  const wsN = Number(ex.clever_md_ws_size(BigInt(src.length))), aN = Number(ex.clever_md_arena_size(BigInt(src.length)));
  let r = call(src, wl, aN, wsN);
  if (r.html !== want) throw new Error(`doc ${i}: exact out size: ${JSON.stringify(r)}`);
  if (wl > 0) { r = call(src, wl - 1, aN, wsN); if (r.err !== 1 || r.needed !== wl) throw new Error(`doc ${i}: out - 1: ${JSON.stringify(r)}`); }
  // shrinking workspace and arena
  const steps = i < docs.length - 2 ? [512, 600, 800, 1200, 2000, 4000] : [512, 4096, 32768, 100000, 300000];
  for (const ws of steps) for (const ar of [64, 100, 300, 1000, 5000, 100000]) {
    r = call(src, wl + 16, ar, ws);
    if (r.html !== undefined ? r.html !== want : !(r.err === 2 || r.err === 3)) throw new Error(`doc ${i} ws ${ws} arena ${ar}: ${JSON.stringify(r).slice(0, 300)}`);
    n++;
  }
}
console.log(`buffers: ok (${docs.length} documents, ${n} small-buffer runs)`);
