// Safe mode (flag 2) on random documents (tests/js/fuzz.mjs's fragments, heavy on HTML and
// URLs), GFM on and off:
//  - every tag in the output is one the renderer itself writes (raw HTML is escaped as text);
//  - no href/src uses javascript:, vbscript:, file: or data: (data:image/png|gif|jpeg|webp
//    images excepted), case-insensitively, also after entity/percent decoding by the browser;
//  - on inputs without '<' the output equals commonmark.js's with { safe: true }.
//   node tests/js/safe.mjs WASM [COUNT] [SEED]
import { readFileSync } from "node:fs";
import { loadMarkdown } from "../../js/clever-markdown.mjs";
const R = process.env.RIVALS || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const cm = await import(`${R}/commonmark/lib/index.js`);
const md = await loadMarkdown(readFileSync(process.argv[2]));
const count = +(process.argv[3] || 20000);
let seed = +(process.argv[4] || 777);
const rnd = () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x80000000; };
const pick = (a) => a[Math.floor(rnd() * a.length)];
const frags = ["<script>", "</script>", "<img src=x onerror=alert(1)>", "<a href=\"javascript:x\">", "<div>", "\n", "\n\n", " ", "x",
  "[a](", ")", "javascript:alert(1)", "JaVaScRiPt:", "vbscript:", "file:///", "data:text/html,", "data:image/png;base64,AA",
  "![i](", "<", ">", "&#x6a;", "&colon;", "%6a", "\\", "\"", "'", "[r]", "[r]: ", "<!-- c -->", "<?php ?>", "<![CDATA[x]]>",
  "<iframe>", "<style>", "| a | b |\n|---|---|\n", "- [ ] ", "www.x.com", "https://a.b/c", "<http://a>", "<javascript:x>",
  "`", "*", "_", "~~", "<textarea>", "<svg onload=x>", " title", "(", "]"];
const allowed = new Set(["p", "/p", "h1", "/h1", "h2", "/h2", "h3", "/h3", "h4", "/h4", "h5", "/h5", "h6", "/h6", "pre", "/pre", "code", "/code",
  "hr", "blockquote", "/blockquote", "ul", "/ul", "ol", "/ol", "li", "/li", "br", "a", "/a", "img", "em", "/em", "strong", "/strong",
  "del", "/del", "table", "/table", "thead", "/thead", "tbody", "/tbody", "tr", "/tr", "th", "/th", "td", "/td", "input"]);
const decode = (u) => { let s = u.replace(/&#x([0-9a-f]+);?/gi, (_, h) => String.fromCodePoint(parseInt(h, 16))).replace(/&#(\d+);?/g, (_, d) => String.fromCodePoint(+d)).replace(/&amp;/g, "&").replace(/&colon;/gi, ":"); try { s = decodeURIComponent(s); } catch {} return s.replace(/[\u0000- ]/g, ""); };
const unsafe = (u) => /^(javascript|vbscript|file):/i.test(decode(u)) || (/^data:/i.test(decode(u)) && !/^data:image\/(png|gif|jpeg|webp)/i.test(decode(u)));
const p = new cm.Parser(), r = new cm.HtmlRenderer({ safe: true });
let bad = 0, compared = 0;
for (let i = 0; i < count; i++) {
  let s = ""; const n = 1 + Math.floor(rnd() * 30); for (let k = 0; k < n; k++) s += pick(frags);
  for (const gfm of [false, true]) {
    const h = md.toHtml(s, { safe: true, gfm });
    for (const m of h.matchAll(/<(\/?[a-z0-9]+)/g)) if (!allowed.has(m[1])) { bad++; if (bad < 6) console.log(`tag <${m[1]}> in`, JSON.stringify(s), JSON.stringify(h)); }
    for (const m of h.matchAll(/ (href|src)="([^"]*)"/g)) if (unsafe(m[2])) { bad++; if (bad < 6) console.log(`unsafe ${m[1]} in`, JSON.stringify(s), JSON.stringify(h)); }
    if (!gfm && !s.includes("<")) { compared++; const want = r.render(p.parse(s)); if (want !== h) { bad++; if (bad < 6) console.log("differs from commonmark.js safe:", JSON.stringify(s), "\nwant", JSON.stringify(want), "\ngot ", JSON.stringify(h)); } }
  }
}
console.log(`safe: ${bad ? bad + " FAILURES" : "ok"} on ${count} documents x 2 modes (${compared} compared to commonmark.js safe)`);
process.exit(bad ? 1 : 0);
