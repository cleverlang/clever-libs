// Generates the package's data from its sources (run from the repository root):
//
//   dist/clever_passwd_dict.bin   the six zxcvbn frequency lists as one trie (the format is in
//                                 src/dict.clvr, which reads it)
//   dist/clever_passwd_lists.txt  the same lists as text, from which src/build.clvr builds it
//   src/tables.clvr               the keyboard adjacency graphs, the IEEE double tables
//                                 (Math.pow and the factorials as V8 computes them, so every
//                                 guess estimate is bit for bit zxcvbn's) and the two EFF word
//                                 lists for the passphrase generator
//
// Sources: zxcvbn 4.4.2 (MIT, Dropbox; its lib/ in the benchmark harness's rivals) and the EFF
// dice word lists in data/ (CC BY 3.0 US, Electronic Frontier Foundation). Deterministic: the
// gate regenerates both and compares them byte for byte.
//   node tools/gen.mjs [OUTDIR]       (OUTDIR defaults to the repository: dist/ and src/)
import { readFileSync, writeFileSync, mkdirSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const ZX = process.env.ZXCVBN_DIR || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules/zxcvbn";
const require = createRequire(import.meta.url);
const freq = require(`${ZX}/lib/frequency_lists.js`);
const graphs = require(`${ZX}/lib/adjacency_graphs.js`);
const scoring = require(`${ZX}/lib/scoring.js`);
const outDir = process.argv[2];
const distDir = outDir ? join(outDir, "dist") : join(root, "dist");
const srcDir = outDir ? join(outDir, "src") : join(root, "src");
mkdirSync(distDir, { recursive: true });
mkdirSync(srcDir, { recursive: true });

// ------------------------------------------------------------------ the dictionary trie
const DICTS = ["passwords", "english_wikipedia", "female_names", "surnames", "us_tv_and_film", "male_names"];
if (JSON.stringify(Object.keys(freq)) !== JSON.stringify(DICTS)) throw new Error("zxcvbn's list order changed");
const words = new Map(); // word -> [dict 1..6, rank]
for (let d = 0; d < DICTS.length; d++) {
  freq[DICTS[d]].forEach((w, i) => {
    if (words.has(w)) throw new Error(`word in two lists: ${w}`); // zxcvbn's build dedups them
    if (i + 1 > 32767) throw new Error("rank over 15 bits");
    words.set(w, [d + 1, i + 1]);
  });
}
const alphabet = [...new Set([...words.keys()].join(""))].sort();
for (const c of alphabet) if (c.charCodeAt(0) > 127) throw new Error("non-ASCII letter");
// labels: a..z are 1..26, the others follow in byte order
const others = alphabet.filter((c) => c < "a" || c > "z");
const label = new Map(alphabet.map((c) => [c, c >= "a" && c <= "z" ? c.charCodeAt(0) - 96 : 27 + others.indexOf(c)]));
// trie: node = { kids: Map(label -> node), dict, rank }
const mk = () => ({ kids: new Map(), dict: 0, rank: 0 });
const trieRoot = mk();
let maxLen = 0;
for (const [w, [d, r]] of words) {
  let v = trieRoot;
  for (const c of w) { const l = label.get(c); if (!v.kids.has(l)) v.kids.set(l, mk()); v = v.kids.get(l); }
  v.dict = d; v.rank = r; maxLen = Math.max(maxLen, w.length);
}
// BFS numbering, children sorted by label: the children of node v are first[v] .. first[v+1]-1
const order = [trieRoot]; const lab = [0];
for (let q = 0; q < order.length; q++) {
  const v = order[q]; v.first = order.length;
  for (const l of [...v.kids.keys()].sort((a, b) => a - b)) { order.push(v.kids.get(l)); lab.push(l); }
}
const N = order.length;
if (N >= 1 << 18) throw new Error("over 2^18 nodes");
const HDR = 640, wOff = HDR, lOff = wOff + 8 * (N + 1), total = (lOff + N + 3) & ~3;
const blob = Buffer.alloc(total);
blob.write("ZXCV", 0, "latin1");
blob.writeUInt32LE(2, 4); blob.writeUInt32LE(N, 8); blob.writeUInt32LE(wOff, 12); blob.writeUInt32LE(lOff, 16);
blob.writeUInt32LE(total, 20); blob.writeUInt32LE(maxLen, 24); blob.writeUInt32LE(words.size, 28);
for (const [c, l] of label) blob[128 + c.charCodeAt(0)] = l;
for (const [l, kid] of trieRoot.kids) blob.writeUInt32LE(order.indexOf(kid), 256 + 4 * l);
for (let v = 0; v < N; v++) {
  const n = order[v];
  let mask = 0n; // the letters with a child, and bit 26: another label with one
  for (const l of n.kids.keys()) mask |= 1n << BigInt(Math.min(l, 27) - 1);
  blob.writeBigUInt64LE(BigInt(n.first) | (BigInt(n.dict) << 18n) | (BigInt(n.rank) << 21n) | (mask << 36n), wOff + 8 * v);
  blob[lOff + v] = lab[v];
}
blob.writeBigUInt64LE(BigInt(N), wOff + 8 * N); // sentinel: the end of the last node's children
writeFileSync(join(distDir, "clever_passwd_dict.bin"), blob);
// the same lists as text (one word a line in rank order, a blank line between lists): what a
// page downloads; clever_passwd_dict_build turns it into the trie above, byte for byte
writeFileSync(join(distDir, "clever_passwd_lists.txt"), DICTS.map((d) => freq[d].join("\n")).join("\n\n") + "\n");

// ------------------------------------------------------------------ src/tables.clvr
const bits = (x) => { const b = Buffer.alloc(8); b.writeDoubleLE(x); return "0x" + b.readBigUInt64LE().toString(16).padStart(16, "0"); };
const arr = (name, ty, xs, per = 8) => {
  const rows = [];
  for (let i = 0; i < xs.length; i += per) rows.push("  " + xs.slice(i, i + per).join(", "));
  return `const ${name}: Array<${ty}, ${xs.length}> = [\n${rows.join(",\n")}\n]\n`;
};
const P = 257; // exponents 0..256: tokens and sequences are at most 256 UTF-16 units
const pw = (b) => Array.from({ length: P }, (_, k) => bits(Math.pow(b, k)));
const fact = []; { let f = 1; for (let n = 0; n <= 257; n++) { if (n >= 2) f *= n; fact.push(bits(n < 2 ? 1 : f)); } }
let out = `package passwd

// GENERATED by tools/gen.mjs from zxcvbn 4.4.2 (MIT, Copyright (c) 2012-2016 Dan Wheeler and
// Dropbox, Inc.) and the EFF dice word lists (CC BY 3.0 US, Electronic Frontier Foundation).
// Do not edit: the gate regenerates this file and compares it byte for byte.

// IEEE doubles (as bits) exactly as V8 computes them, so the estimates are zxcvbn's to the bit:
// POW10[k] = Math.pow(10, k), POW1E4[k] = Math.pow(10000, k) (the D^(l-1) term of the search),
// POWKB[k] = Math.pow(KEYBOARD_AVERAGE_DEGREE, k), POWKP[k] = Math.pow(KEYPAD_AVERAGE_DEGREE, k),
// FACT[n] = n! by zxcvbn's loop (f *= i for i in 2..n; Infinity from 171).
const KB_AVG_DEGREE: U64 = ${bits(scoring.KEYBOARD_AVERAGE_DEGREE)}u64   // ${scoring.KEYBOARD_AVERAGE_DEGREE}
const KP_AVG_DEGREE: U64 = ${bits(scoring.KEYPAD_AVERAGE_DEGREE)}u64   // ${scoring.KEYPAD_AVERAGE_DEGREE}
const KB_STARTS: U64 = ${scoring.KEYBOARD_STARTING_POSITIONS}u64
const KP_STARTS: U64 = ${scoring.KEYPAD_STARTING_POSITIONS}u64
`;
out += arr("POW10", "U64", pw(10), 4);
out += arr("POW1E4", "U64", pw(10000), 4);
out += arr("POWKB", "U64", pw(scoring.KEYBOARD_AVERAGE_DEGREE), 4);
out += arr("POWKP", "U64", pw(scoring.KEYPAD_AVERAGE_DEGREE), 4);
out += arr("FACT", "U64", fact, 4);

// adjacency: ADJ[(g * 94 + (c - 33)) * 8 + d] for graph g (0 qwerty, 1 dvorak, 2 keypad,
// 3 mac_keypad), key c (33..126), direction d: 0 for no key, else the unshifted char in bits
// 0..7 and the shifted one in bits 8..15 (0 on the keypads). ADJN[g * 94 + c - 33]: how many
// directions the key has (0: not on this graph).
const GN = ["qwerty", "dvorak", "keypad", "mac_keypad"];
if (JSON.stringify(Object.keys(graphs)) !== JSON.stringify(GN)) throw new Error("graph order changed");
const adj = [], adjn = [];
for (const g of GN) for (let c = 33; c <= 126; c++) {
  const a = graphs[g][String.fromCharCode(c)];
  adjn.push(a ? a.length : 0);
  for (let d = 0; d < 8; d++) {
    const s = a && a[d];
    if (!s) { adj.push(0); continue; }
    if (s.length > 2) throw new Error("adjacency entry over 2 chars");
    adj.push(s.charCodeAt(0) | (s.length > 1 ? s.charCodeAt(1) << 8 : 0));
  }
}
out += `\n// keyboard adjacency graphs (zxcvbn's adjacency_graphs)\n`;
out += arr("ADJ", "U16", adj, 16);
out += arr("ADJN", "U8", adjn, 32);
// for keys a, b (33..126): the graphs (bit g) whose adjacency list of a holds b, shifted or not:
// whether adjacent() finds a direction, as one load for all four graphs
const adjg = [];
for (let a = 0; a < 94; a++) for (let b = 33; b <= 126; b++) {
  let m = 0;
  for (let g = 0; g < 4; g++) for (let d = 0; d < 8; d++) {
    const e = adj[(g * 94 + a) * 8 + d];
    if (e && ((e & 255) === b || (g < 2 && e >> 8 === b))) m |= 1 << g;
  }
  adjg.push(m);
}
out += `\n// ADJG[(a - 33) * 94 + b - 33]: bit g set when key b is a neighbour of key a on graph g\n`;
out += arr("ADJG", "U8", adjg, 47);

// EFF lists: the words' letters concatenated, and offsets (n + 1 of them)
const eff = (file) => readFileSync(join(root, "data", file), "latin1").trim().split("\n").map((l) => l.split("\t")[1].trim());
for (const [name, file, n] of [["EFFL", "eff_large_wordlist.txt", 7776], ["EFFS", "eff_short_wordlist_1.txt", 1296]]) {
  const ws = eff(file);
  if (ws.length !== n) throw new Error(`${file}: ${ws.length} words`);
  const chars = [], offs = [0];
  for (const w of ws) { for (const c of w) chars.push(c.charCodeAt(0)); offs.push(chars.length); }
  if (chars.length > 65535) throw new Error("EFF list over 64K letters");
  out += `\n// ${file}: ${n} words\n`;
  out += `const ${name}_CHN: U64 = ${chars.length}u64\n`;
  out += arr(`${name}_CH`, "U8", chars, 32);
  out += arr(`${name}_OFF`, "U16", offs, 16);
}
writeFileSync(join(srcDir, "tables.clvr"), out);
console.log(`dict: ${N} nodes, ${words.size} words, ${blob.length} bytes; alphabet ${alphabet.length}; longest word ${maxLen}`);
