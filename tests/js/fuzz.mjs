// Differential fuzzing against commonmark.js 0.31.2: random documents built from markdown
// fragments (block starts, inline delimiters, links, entities, HTML, unicode, tabs, CR/LF),
// plus every spec example spliced with others. The HTML must be equal byte for byte.
//   node tests/js/fuzz.mjs WASM [COUNT] [SEED]
import { readFileSync } from "node:fs";
import { loadMarkdown } from "../../js/clever-markdown.mjs";
const R = process.env.RIVALS || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const cm = await import(`${R}/commonmark/lib/index.js`);
const spec = (await import(`${R}/commonmark-spec/index.js`)).default;
const md = await loadMarkdown(readFileSync(process.argv[2]));
const count = +(process.argv[3] || 20000);
let seed = +(process.argv[4] || 12345);
const rnd = () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x80000000; };
const pick = (a) => a[Math.floor(rnd() * a.length)];
const frags = [
  "# ", "## ", "###### ", "####### ", "#", " ", "  ", "   ", "    ", "\t", "\n", "\n\n", "\r\n", "\r",
  "> ", ">", "- ", "* ", "+ ", "1. ", "2) ", "10. ", "-", "*", "_", "**", "__", "***", "~", "~~",
  "`", "``", "```", "~~~", "```js\n", "[", "]", "(", ")", "![", "](", "<", ">", "</", "/>", "<a href=\"x\">",
  "<div>", "</div>", "<!--", "-->", "<?", "?>", "<![CDATA[", "]]>", "<!DOC", "<pre>", "</pre>", "<script>",
  "&", "&amp;", "&copy;", "&#35;", "&#x22;", "&#0;", "&nbsp", "\\", "\\*", "\\[", "\\\n", "  \n",
  "foo", "bar", "a", "b", "baz qux", "http://x.y/z", "<http://a.b>", "<a@b.co>", "www.x.com", "a@b.co",
  "[foo]", "[foo]: /url", "[foo]: /url \"t\"", "[Foo]", "[foo][]", "[x][foo]", "\"title\"", "'t'", "(t)",
  "===", "---", "***", "___", "- - -", "|", "| a | b |", "|---|---|", ":-:", "é", "ä", "ß", "Σ", "😀", " ",
  " ", "!", ".", ",", ";", "'", "\"", "=", "+", "0", "9", "\u0000", "javascript:alert(1)", "[x](javascript:y)",
];
const p = new cm.Parser(), r = new cm.HtmlRenderer();
let bad = 0, gfmCompared = 0;
const specSrc = spec.tests.map((t) => t.markdown.replace(/→/g, "\t"));
for (let i = 0; i < count; i++) {
  let s = "";
  if (i % 4 === 0) { s = pick(specSrc) + pick(["", "\n", "\n\n"]) + pick(specSrc); }
  else { const n = 1 + Math.floor(rnd() * 40); for (let k = 0; k < n; k++) s += pick(frags); }
  const want = r.render(p.parse(s));
  const got = md.toHtml(s);
  if (got !== want) {
    if (bad < 8) console.log(`MISMATCH #${i}\n${JSON.stringify(s)}\nwant ${JSON.stringify(want)}\ngot  ${JSON.stringify(got)}`);
    bad++;
  }
  // GFM mode adds nothing where no extension can apply
  if (!/[|~@:]|www|\[[ xX]\]|<\/?(title|textarea|style|xmp|iframe|noembed|noframes|script|plaintext)/i.test(s)) {
    gfmCompared++;
    const g = md.toHtml(s, { gfm: true });
    if (g !== want) { if (bad < 8) console.log(`GFM MISMATCH #${i}\n${JSON.stringify(s)}\nwant ${JSON.stringify(want)}\ngot  ${JSON.stringify(g)}`); bad++; }
  }
}
console.log(`fuzz: ${bad} mismatches; ${count} documents equal to commonmark.js, ${gfmCompared} without GFM triggers also equal in GFM mode`);
process.exit(bad ? 1 : 0);
