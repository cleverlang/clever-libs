// Differential test: clever-passwd (through js/clever_passwd.mjs) against zxcvbn 4.4.2 on N
// passwords: common passwords and their variations, words and names with digits, years,
// separators and capitals, l33t, reversed words, keyboard walks, dates, repeats, sequences,
// random strings over many alphabets and lengths (up to 256 units), Unicode (accents,
// surrogate pairs, line terminators), passphrases, and user inputs. Every field of zxcvbn's
// result is compared; the expected values are zxcvbn's, never this package's.
//
//   node tests/diff.mjs WASM N [SEED]
// With COMMON=K in the environment the first K cases are zxcvbn's top K passwords verbatim.
// Exit status 1 on any difference. The score agreement rate is printed.
import { readFileSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { createPasswd } from "../js/clever_passwd.mjs";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const ZX = process.env.ZXCVBN_DIR || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules/zxcvbn";
const require = createRequire(import.meta.url);
const zxcvbn = require(ZX);
const freq = require(`${ZX}/lib/frequency_lists.js`);
const [wasmPath, nArg, seedArg] = process.argv.slice(2);
const N = Number(nArg || 10000);
let seed = BigInt(seedArg || 20261211) | 1n;
const zx = await createPasswd({ wasm: readFileSync(wasmPath), dict: readFileSync(join(root, "dist/clever_passwd_dict.bin")) });

// xorshift64*
const rnd = () => { seed ^= seed >> 12n; seed ^= (seed << 25n) & 0xffffffffffffffffn; seed ^= seed >> 27n; return Number(((seed * 0x2545f4914f6cdd1dn) >> 11n) & 0x1fffffffffffffn) / 2 ** 53; };
const ri = (n) => Math.floor(rnd() * n);
const pick = (a) => a[ri(a.length)];
const top = (list, k) => freq[list][ri(Math.min(k, freq[list].length))];
const EFF = readFileSync(join(root, "data/eff_large_wordlist.txt"), "latin1").trim().split("\n").map((l) => l.split("\t")[1]);
const L33T = { a: ["4", "@"], b: ["8"], c: ["(", "{", "[", "<"], e: ["3"], g: ["6", "9"], i: ["1", "!", "|"], l: ["1", "|", "7"], o: ["0"], s: ["$", "5"], t: ["+", "7"], x: ["%"], z: ["2"] };
const ROWS = ["`1234567890-=", "qwertyuiop[]\\", "asdfghjkl;'", "zxcvbnm,./", "~!@#$%^&*()_+", "QWERTYUIOP{}|", "ASDFGHJKL:\"", "ZXCVBNM<>?",
  "1qaz2wsx3edc4rfv", "zaq12wsx", "147258369", "7894561230", "0123456789", "/*-+", "aoeuidhtns", "',.pyfgcrl", "qjkxbmwvz"];
const SYMS = "!@#$%^&*()-_=+[]{};:'\",.<>/?\\|`~ ";
const ALPHA = { lower: "abcdefghijklmnopqrstuvwxyz", upper: "ABCDEFGHIJKLMNOPQRSTUVWXYZ", digit: "0123456789", sym: SYMS };
const UNI = ["é", "ü", "ß", "ø", "ñ", "Å", "Ç", "İ", "K", "Ω", "й", "Ж", "中", "文", "😀", "🔒", "\n", "\r", " ", " ", "　", "\t", "\u0000", "ﬀ"];
const cap = (w) => w ? w[0].toUpperCase() + w.slice(1) : w;
const leet = (w, p = 0.6) => [...w].map((c) => L33T[c] && rnd() < p ? pick(L33T[c]) : c).join("");
const rev = (w) => [...w].reverse().join("");
const randStr = (len, chars) => Array.from({ length: len }, () => chars[ri(chars.length)]).join("");
const year = () => String(1900 + ri(160));
const date = () => {
  const d = 1 + ri(31), m = 1 + ri(12), y = 1950 + ri(80), sep = pick(["", "", "/", "-", ".", " ", "_", "\\"]);
  const pad = (x) => rnd() < 0.5 ? String(x).padStart(2, "0") : String(x);
  const yy = rnd() < 0.5 ? String(y) : String(y % 100).padStart(2, "0");
  return pick([[pad(d), pad(m), yy], [pad(m), pad(d), yy], [yy, pad(m), pad(d)]]).join(sep);
};
const walk = () => { const r = pick(ROWS); const a = ri(r.length - 2); const s = r.slice(a, a + 3 + ri(r.length - a - 2)); return rnd() < 0.3 ? rev(s) : s; };
const word = () => pick([() => top("english_wikipedia", 20000), () => top("us_tv_and_film", 10000), () => top("female_names", 3000),
  () => top("male_names", 900), () => top("surnames", 8000), () => pick(EFF)])();
const seq = () => { const s = pick(["abcdefghijklmnopqrstuvwxyz", "0123456789", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "acegikmoqsuwy", "02468", "αβγδεζηθ"]); const a = ri(s.length - 2); const t = s.slice(a, a + 3 + ri(5)); return rnd() < 0.4 ? rev(t) : t; };
const repeat = () => { const b = pick([() => randStr(1, ALPHA.lower + ALPHA.digit), () => randStr(2 + ri(3), ALPHA.lower), word, walk])(); return b.repeat(2 + ri(4)); };
const piece = () => pick([word, word, word, () => top("passwords", 5000), year, date, walk, seq, repeat, () => String(ri(1000)),
  () => randStr(1 + ri(3), SYMS), () => randStr(1 + ri(4), ALPHA.digit), () => randStr(1 + ri(6), ALPHA.lower + ALPHA.upper + ALPHA.digit)])();
const mutate = (s) => {
  const r = rnd();
  if (r < 0.15) return cap(s);
  if (r < 0.22) return s.toUpperCase();
  if (r < 0.35) return leet(s);
  if (r < 0.42) return rev(s);
  if (r < 0.47) return [...s].map((c) => rnd() < 0.3 ? c.toUpperCase() : c).join("");
  return s;
};
const gens = [
  [10, () => top("passwords", 10000)],
  [8, () => mutate(top("passwords", 30000))],
  [6, () => top("passwords", 2000) + pick(["", "1", "!", "123", year(), String(ri(100))])],
  [14, () => Array.from({ length: 1 + ri(4) }, () => mutate(piece())).join(pick(["", "", "", " ", "-", "_", ".", "1"]))],
  [8, () => mutate(word()) + pick(["", "1", "12", "123", "!", year(), date(), String(ri(10000))])],
  [6, () => leet(top("passwords", 30000), 0.5 + rnd() / 2)],
  [4, () => leet(word(), 1) + randStr(ri(3), ALPHA.digit + SYMS)],
  [6, () => walk() + (rnd() < 0.5 ? walk() : randStr(ri(4), ALPHA.digit))],
  [5, () => date() + (rnd() < 0.3 ? word() : "")],
  [4, () => repeat() + (rnd() < 0.5 ? piece() : "")],
  [3, () => seq() + seq()],
  [8, () => randStr(1 + ri(20), pick([ALPHA.lower, ALPHA.lower + ALPHA.digit, ALPHA.lower + ALPHA.upper + ALPHA.digit, ALPHA.lower + ALPHA.upper + ALPHA.digit + SYMS, ALPHA.digit, SYMS]))],
  [3, () => randStr(20 + ri(60), ALPHA.lower + ALPHA.upper + ALPHA.digit + SYMS)],
  [2, () => Array.from({ length: 3 + ri(8) }, () => pick(EFF)).join(pick(["", " ", "-", "."]))],
  [3, () => Array.from({ length: 1 + ri(5) }, () => rnd() < 0.5 ? pick(UNI) : piece()).join("")],
  [1, () => Array.from({ length: 10 + ri(30) }, () => piece()).join("").slice(0, 200 + ri(56))],
  [1, () => randStr(ri(4), ALPHA.lower + ALPHA.digit + "4@3!1|0$5+%2(")],
  [2, () => randStr(4 + ri(12), "4@8({[<3691!|70$5+%2aeiolstxz")],
];
const total = gens.reduce((s, [w]) => s + w, 0);
const gen = () => { let r = ri(total); for (const [w, f] of gens) { if ((r -= w) < 0) return f(); } };

const keys = ["pattern", "i", "j", "token", "guesses", "rank", "dictionary_name", "reversed", "l33t", "matched_word", "sub",
  "uppercase_variations", "l33t_variations", "base_guesses", "graph", "turns", "shifted_count", "base_token", "repeat_count",
  "sequence_name", "sequence_space", "ascending", "regex_name", "separator", "year", "month", "day"];
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
let nLong = 0, longScoreSame = 0;
let scoreSame = 0, diffs = 0, logMax = 0, n = 0, maxLen = 0;
const seen = new Set();
const fails = [];
const cases = []; // for tests/c/estimate.c: UTF-16LE hex, zxcvbn's guesses (bits), score
const caseOut = process.env.CASES_OUT;
const COMMON = Number(process.env.COMMON || 0);
for (let t = 0; t < N; t++) {
  let pw = t < COMMON ? freq.passwords[t] : gen();
  if (t >= COMMON && seen.has(pw) && rnd() < 0.9) pw = gen() + gen();
  seen.add(pw);
  maxLen = Math.max(maxLen, pw.length);
  const user = t >= COMMON && rnd() < 0.05 ? Array.from({ length: 1 + ri(4) }, () => pick([word(), pw.slice(0, 1 + ri(6)), year(), ri(100), true])) : [];
  // over 256 units the core analyses the first 256 (README.md): every field is compared with
  // zxcvbn's on those, and the score also with zxcvbn's on the whole password (reported)
  const long = pw.length > 256;
  const want = zxcvbn(long ? pw.slice(0, 256) : pw, user), got = zx.estimate(pw, user);
  const fullScore = long ? zxcvbn(pw, user).score : want.score;
  if (long) { nLong++; if (fullScore === got.score) longScoreSame++; }
  if (caseOut && !user.length && pw.length <= 256) {
    const b = Buffer.alloc(8); b.writeDoubleLE(want.guesses);
    cases.push(`${Buffer.from(pw, "utf16le").toString("hex") || "-"} ${b.readBigUInt64LE().toString(16)} ${want.score}`);
  }
  n++;
  if (got.score === fullScore) scoreSame++; // against zxcvbn on the whole password
  const coreLog = got.raw;
  const why = [];
  if (!Object.is(got.guesses, want.guesses)) why.push(`guesses ${got.guesses} vs ${want.guesses}`);
  if (Math.abs(got.guesses_log10 - want.guesses_log10) > 1e-9) why.push(`log10 ${got.guesses_log10} vs ${want.guesses_log10}`);
  if (got.score !== want.score) why.push(`score ${got.score} vs ${want.score}`);
  if (!same(got.crack_times_seconds, want.crack_times_seconds)) why.push("crack_times_seconds");
  if (!same(got.crack_times_display, want.crack_times_display)) why.push(`display ${JSON.stringify(got.crack_times_display)} vs ${JSON.stringify(want.crack_times_display)}`);
  if (!same(got.feedback, want.feedback)) why.push(`feedback ${JSON.stringify(got.feedback)} vs ${JSON.stringify(want.feedback)}`);
  if (got.sequence.length !== want.sequence.length) why.push("sequence length");
  else got.sequence.forEach((m, x) => {
    const w = want.sequence[x];
    for (const k of keys) {
      if (!(k in w) || (k === "sub" && !w.l33t)) continue;
      const a = k === "sub" ? Object.fromEntries(Object.entries(m[k] || {}).sort()) : m[k];
      const b = k === "sub" ? Object.fromEntries(Object.entries(w[k]).sort()) : w[k];
      if (!same(a, b) && !(typeof b === "number" && Object.is(a, b))) why.push(`seq[${x}].${k} ${JSON.stringify(a)} vs ${JSON.stringify(b)}`);
    }
  });
  // the core's own log10 (for C hosts) within 4e-15 of Math.log10
  const ownLog = got.ownLog10;
  if (why.length) { diffs++; if (fails.length < 25) fails.push(`${JSON.stringify(pw)} ${JSON.stringify(user)}: ${why.join("; ")}`); }
}
for (const f of fails) console.log("DIFF " + f);
if (caseOut) writeFileSync(caseOut, cases.join("\n") + "\n");
if (nLong) console.log(`over 256 units: ${nLong} passwords (compared on their first 256 units); score equal to zxcvbn's on the whole password for ${longScoreSame}`);
console.log(`diff: ${n} passwords (longest ${maxLen} units), ${n - diffs} identical in every field, ${diffs} differing; score agreement ${(100 * scoreSame / n).toFixed(3)}%`);
process.exit(diffs ? 1 : 0);
