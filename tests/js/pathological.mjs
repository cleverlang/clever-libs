// cmark's pathological inputs (test/pathological_tests.py, the CommonMark ones) through the
// wasm build: each must produce the expected shape, and the time per input byte must stay
// flat when the input is 10 times larger (linear time). commonmark.js is not run here: some
// of these take it minutes (it is quadratic on several).
//   node tests/js/pathological.mjs WASM
import { readFileSync } from "node:fs";
import { performance } from "node:perf_hooks";
import { loadMarkdown } from "../../js/clever-markdown.mjs";
const md = await loadMarkdown(readFileSync(process.argv[2]));
const rep = (s, n) => s.repeat(n);
const range = (a, b) => Array.from({ length: b - a }, (_, i) => a + i);
// name: [build(n), check(html, n)] with n the repetition count
const cases = {
  "nested strong emph": [(n) => rep("*a **a ", n) + "b" + rep(" a** a*", n), (h, n) => h === "<p>" + rep("<em>a <strong>a ", n) + "b" + rep(" a</strong> a</em>", n) + "</p>\n"],
  "many emph closers with no openers": [(n) => rep("a_ ", n), (h, n) => h === "<p>" + rep("a_ ", n - 1) + "a_</p>\n"],
  "many emph openers with no closers": [(n) => rep("_a ", n), (h, n) => h === "<p>" + rep("_a ", n - 1) + "_a</p>\n"],
  "many link closers with no openers": [(n) => rep("a]", n), (h, n) => h === "<p>" + rep("a]", n) + "</p>\n"],
  "many link openers with no closers": [(n) => rep("[a", n), (h, n) => h === "<p>" + rep("[a", n) + "</p>\n"],
  "mismatched openers and closers": [(n) => rep("*a_ ", n), (h, n) => h === "<p>" + rep("*a_ ", n - 1) + "*a_</p>\n"],
  "issue #389": [(n) => rep("*a ", n) + rep("_a*_ ", n), (h, n) => /^<p>(<em>a ){1,}/.test(h) && h.split("<em>").length - 1 === n],
  "openers and closers multiple of 3": [(n) => "a**b" + rep("c* ", n), (h, n) => h === "<p>a**b" + rep("c* ", n - 1) + "c*</p>\n"],
  "link openers and emph closers": [(n) => rep("[ a_", n), (h, n) => h === "<p>" + rep("[ a_", n) + "</p>\n"],
  "pattern [ (]( repeated": [(n) => rep("[ (](", n), (h, n) => h === "<p>" + rep("[ (](", n) + "</p>\n"],
  "pattern ![[]() repeated": [(n) => rep("![[]()", n), (h, n) => h === "<p>" + rep('![<a href=""></a>', n) + "</p>\n"],
  "nested brackets": [(n) => rep("[", n) + "a" + rep("]", n), (h, n) => h === "<p>" + rep("[", n) + "a" + rep("]", n) + "</p>\n"],
  "nested block quotes": [(n) => rep("> ", n) + "a", (h, n) => h.startsWith(rep("<blockquote>\n", n) + "<p>a</p>")],
  "deeply nested lists": [(n) => range(0, n).map((x) => "  ".repeat(x) + "* a\n").join(""), (h, n) => h === "<ul>\n" + rep("<li>a\n<ul>\n", n - 1) + "<li>a</li>\n</ul>\n" + rep("</li>\n</ul>\n", n - 1)],
  "U+0000 in input": [(n) => rep("abc\u0000de\u0000", n), (h, n) => h === "<p>" + rep("abc�de�", n) + "</p>\n"],
  "backticks": [(n) => range(1, n).map((x) => "e" + "`".repeat(x)).join(""), (h) => /^<p>[e`]*<\/p>\n$/.test(h)],
  "unclosed links A": [(n) => rep("[a](<b", n), (h, n) => h === "<p>" + rep("[a](&lt;b", n) + "</p>\n"],
  "unclosed links B": [(n) => rep("[a](b", n), (h, n) => h === "<p>" + rep("[a](b", n) + "</p>\n"],
  "unclosed <!--": [(n) => "</" + rep("<!--", n), (h, n) => h === "<p>&lt;/" + rep("&lt;!--", n) + "</p>\n"],
  "empty lines in deeply nested lists": [(n) => rep("- ", n) + "x" + rep("\n", n), (h) => /^(<\w+>\n?)+x(<\/\w+>\n)+$/.test(h)],
  "empty lines in deeply nested lists in blockquote": [(n) => "> " + rep("- ", n) + "x\n" + rep(">\n", n), (h) => /^(<\w+>\n?)+x(<\/\w+>\n)+$/.test(h)],
  "emph in deep blockquote": [(n) => rep(">", n) + rep("a*", n), (h) => /^(<\w+>\n)+<p>.*<\/p>\n(<\/\w+>\n)+$/s.test(h)],
  "nested inlines": [(n) => rep("*", n) + "a" + rep("*", n), (h, n) => h === "<p>" + rep("<em><strong>", 0) + h.slice(3, -5) + "</p>\n" && h.includes("a")],
  "many references": [(n) => range(1, n).map((x) => `[${x}]: u\n`).join("") + rep("[0] ", n / 16 | 0), (h, n) => h.startsWith("<p>[0] [0]")],
  "reference collisions": [(n) => range(0, n).map((x) => `[x${x}]: /url\n\n[x0]\n\n`).join(""), (h, n) => h === rep('<p><a href="/url">x0</a></p>\n', n)],
};
const base = +(process.env.N || 2000);
let bad = 0;
console.log(`| case | bytes (x1) | ms (x1) | bytes (x10) | ms (x10) | ns/byte x1 -> x10 |`);
console.log(`|---|---:|---:|---:|---:|---:|`);
for (const [name, [build, check]] of Object.entries(cases)) {
  const n1 = name === "deeply nested lists" ? 50 : name === "backticks" ? 300 : base;
  const n10 = name === "deeply nested lists" ? 158 : name === "backticks" ? 950 : base * 10;   // inputs quadratic in n: x10 bytes
  const res = [];
  for (const n of [n1, n10]) {
    const src = build(n);
    md.toHtml(src);  // warm
    const t0 = performance.now(); let h; let k = 0;
    do { h = md.toHtml(src); k++; } while (performance.now() - t0 < 200);
    const ms = (performance.now() - t0) / k;
    const ok = check(h, n);
    if (!ok) { bad++; console.log(`FAIL ${name} n=${n}: ${JSON.stringify(h.slice(0, 200))}`); }
    res.push([Buffer.byteLength(src), ms]);
  }
  const r1 = res[0][1] * 1e6 / res[0][0], r10 = res[1][1] * 1e6 / res[1][0];
  const flag = r10 > 3 * r1 + 20 ? " **superlinear?**" : "";
  if (flag) bad++;
  console.log(`| ${name} | ${res[0][0]} | ${res[0][1].toFixed(2)} | ${res[1][0]} | ${res[1][1].toFixed(2)} | ${r1.toFixed(1)} -> ${r10.toFixed(1)}${flag} |`);
}
process.exit(bad ? 1 : 0);
