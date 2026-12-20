// The passphrase generator against an independent JavaScript reading of the same rule (16-bit
// little-endian draws, accepted below 8 * 7776 or 50 * 1296, word = draw % size; a digit is a
// byte below 250, mod 10), on random and boundary bytes, with every option; the word lists are
// read from data/ (the EFF files), not from the generated tables. Also: every word is hit
// about equally often (chi-square), and running out of random bytes is reported, not guessed.
//   node tests/passphrase.mjs WASM [N]
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { randomBytes } from "node:crypto";
import { createPasswd } from "../js/clever_passwd.mjs";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const [wasmPath, nArg] = process.argv.slice(2);
const N = Number(nArg || 20000);
const zx = await createPasswd({ wasm: readFileSync(wasmPath), dict: readFileSync(join(root, "dist/clever_passwd_dict.bin")) });
const lists = {
  large: readFileSync(join(root, "data/eff_large_wordlist.txt"), "latin1").trim().split("\n").map((l) => l.split("\t")[1]),
  short: readFileSync(join(root, "data/eff_short_wordlist_1.txt"), "latin1").trim().split("\n").map((l) => l.split("\t")[1]),
};
const LIMIT = { large: 62208, short: 64800 };

function reference(rnd, words, list, sep, caps, digit) {
  const L = lists[list]; let p = 0; const out = [];
  for (let w = 0; w < words; w++) {
    let idx = -1;
    while (p + 2 <= rnd.length) { const r = rnd[p] | (rnd[p + 1] << 8); p += 2; if (r < LIMIT[list]) { idx = r % L.length; break; } }
    if (idx < 0) return null;
    out.push(caps ? L[idx][0].toUpperCase() + L[idx].slice(1) : L[idx]);
  }
  let s = out.join(sep);
  if (digit) {
    let d = -1;
    while (p < rnd.length) { const r = rnd[p++]; if (r < 250) { d = r % 10; break; } }
    if (d < 0) return null;
    s += sep + d;
  }
  return s;
}

let bad = 0, outOfRandom = 0;
const counts = { large: new Uint32Array(7776), short: new Uint32Array(1296) };
for (let t = 0; t < N; t++) {
  const list = t % 3 === 0 ? "short" : "large";
  const words = 1 + (t % 12), sep = ["-", " ", ".", "", "_"][t % 5], caps = t % 7 === 0, digit = t % 4 === 0;
  // short buffers sometimes, and draws near the limits
  let rnd = randomBytes(t % 50 === 0 ? words * 2 : words * 4 + 8);
  if (t % 10 === 1) { const r = LIMIT[list] - 1 + (t % 3); rnd[0] = r & 255; rnd[1] = r >> 8; }
  const want = reference(rnd, words, list, sep, caps, digit);
  let got;
  try { got = zx.passphrase({ words, list, sep, caps, digit }, ((once) => (n) => { if (once) throw new Error("again"); once = true; return rnd; })(false)); }
  catch (e) { got = null; if (e.message !== "again") throw e; }
  if (got === null) outOfRandom++;
  if (got !== want) { if (bad++ < 10) console.log(`DIFF ${list} ${words} ${JSON.stringify(sep)} caps=${caps} digit=${digit}: ${JSON.stringify(got)} vs ${JSON.stringify(want)}`); }
  else if (got && !caps && sep === "-" && !digit) for (const w of got.split("-")) counts[list][lists[list].indexOf(w)]++;
}
// uniformity of single-word draws (chi-square, 1,296 bins, 1,296,000 draws)
const bins = new Uint32Array(1296);
for (let t = 0; t < 1296000 / 64; t++) {
  const s = zx.passphrase({ words: 64, list: "short", sep: " " });
  for (const w of s.split(" ")) bins[lists.short.indexOf(w)]++;
}
const e = 1296000 / 1296;
const chi = bins.reduce((c, o) => c + (o - e) ** 2 / e, 0);
// df = 1295: mean 1295, sd ~ 50.9; fail beyond 6 sd
const chiOk = Math.abs(chi - 1295) < 6 * Math.sqrt(2 * 1295);
console.log(`passphrase: ${N} cases (${outOfRandom} out of random bytes, reported), ${bad} differing from the reference; chi-square ${chi.toFixed(1)} over 1295 df ${chiOk ? "(uniform)" : "(NOT uniform)"}`);
process.exit(bad || !chiOk ? 1 : 0);
