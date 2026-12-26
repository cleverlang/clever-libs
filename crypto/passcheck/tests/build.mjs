// The dictionary built in the core from the lists' text (clever_passwd_dict_build) is byte for
// byte the trie of tools/gen.mjs; malformed texts are refused.
//   node tests/build.mjs WASM
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const mod = new WebAssembly.Module(readFileSync(process.argv[2]));
const ex = new WebAssembly.Instance(mod, {}).exports;
const text = readFileSync(join(root, "data/clever_passwd_lists.txt"));
const want = readFileSync(join(root, "data/clever_passwd_dict.bin"));
function build(t) {
  const n = BigInt(t.length), wsz = Number(ex.clever_passwd_dict_build_ws_size(n)), osz = Number(ex.clever_passwd_dict_build_bound(n));
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16, pT = base, pW = pT + Math.ceil(t.length / 16) * 16 + 16, pO = pW + wsz + 16;
  const need = Math.ceil((pO + osz + 16) / 65536) - ex.memory.buffer.byteLength / 65536;
  if (need > 0) ex.memory.grow(need);
  new Uint8Array(ex.memory.buffer, pT, t.length).set(t);
  const t0 = performance.now();
  const r = BigInt.asUintN(64, ex.clever_passwd_dict_build(pO, BigInt(osz), pT, n, pW, BigInt(wsz)));
  const ms = performance.now() - t0;
  return r >= 1n << 63n ? { err: Number(r & 0xffn) } : { bytes: new Uint8Array(ex.memory.buffer, pO, Number(r)).slice(), ms };
}
let bad = 0;
const r = build(text);
if (!r.bytes || Buffer.compare(Buffer.from(r.bytes), want) !== 0) { bad++; console.log("FAIL: the built trie differs from data/clever_passwd_dict.bin", r.err, r.bytes?.length, want.length); }
for (const [name, t] of [["a word twice", "abc\nabc\n"], ["a space", "ab c\n"], ["a 33-letter word", "a".repeat(33) + "\n"], ["seven lists", "a\n\nb\n\nc\n\nd\n\ne\n\nf\n\ng\n"], ["a byte over 0x7e", "abÿc\n"]]) {
  const x = build(Buffer.from(t, "latin1"));
  if (!x.err) { bad++; console.log(`FAIL: ${name} accepted`); }
}
console.log(`build: ${bad ? "FAILED" : "the trie from the text equals gen.mjs's"} (${r.bytes?.length} bytes in ${r.ms?.toFixed(1)} ms); 5 malformed texts refused`);
process.exit(bad ? 1 : 0);
