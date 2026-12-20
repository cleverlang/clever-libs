// The differential checker of tests/c/check.c for WebAssembly builds: every case of the
// oracle files through each module (the LLVM route and `clever wasm --direct`), compared
// with Rust regex's verdicts: rejection, groups, is_match, count, and the captures of the
// first 64 matches (captures_iter replayed with clever_regex_captures_at).
//
//   node tests/wasm/check.mjs KNOWN[,PRIVATE] MODULE.wasm[,MODULE2.wasm] FILE...
//
// Verdicts and lists as tests/c/check.c: BIG and E_TOO_BIG are size-limit differences,
// UNSPEC cases are checked for compiling and their group count only, PRIVATE lists cases
// under responsible disclosure (kept outside the repository).
//
// ABI (clever wasm, both routes): a `&Bytes` is an (i32 pointer, i64 length) pair into the
// exported memory, above `__heap_base`; U64 is i64, U32 i32, Bool i32.
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [knownPaths, mods, ...files] = process.argv.slice(2);
const list = (p) => (p ? readFileSync(p, "utf8").split("\n").filter((l) => l && !l.startsWith("#")) : []);
const [knownPath, privPath] = knownPaths.split(",");
const known = new Set(list(knownPath));
const priv = new Set(list(privPath));
const unhex = (s) => (s === "-" ? new Uint8Array(0) : Uint8Array.from(s.match(/../g), (h) => parseInt(h, 16)));
const cases = [];
for (const f of files) {
  for (const line of readFileSync(f, "utf8").split("\n")) {
    if (!line) continue;
    cases.push(line.split("\t"));
  }
}
const NONE = 0xffffffffffffffffn;
let bad = 0;
for (const path of mods.split(",")) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const mem = ex.memory;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const csize = Number(ex.clever_regex_compile_size());
  // layout: compile buffer, workspace (grown as needed), then the per-case inputs
  let wsAt = base + csize, wsCap = 0;
  const ensure = (end) => {
    const need = Math.ceil(end / 65536) - mem.buffer.byteLength / 65536;
    if (need > 0) mem.grow(need);
  };
  ensure(wsAt);
  let n = 0, diffs = 0, rejected = 0, knownd = 0, sized = 0, unspec = 0, privd = 0;
  for (const c of cases) {
    const pat = unhex(c[0]), flags = Number(c[1]), hay = unhex(c[2]);
    const wantBig = c[3] === "BIG", wantErr = wantBig || c[3] === "ERR";
    ensure(base + csize);
    new Uint8Array(mem.buffer, base, 4096).fill(0xa5);
    const patAt = wsAt + wsCap;
    ensure(patAt + pat.length + 16);
    new Uint8Array(mem.buffer, patAt, pat.length).set(pat);
    const used = ex.clever_regex_compile(base, BigInt(csize), patAt, BigInt(pat.length), flags);
    const gotErr = ex.clever_regex_is_error(used) !== 0;
    const gotBig = gotErr && ex.clever_regex_error_code(used) === 19n;
    n++;
    if (wantBig && gotBig) { rejected++; continue; }
    if (gotErr !== wantErr || (wantErr && wantBig !== gotBig)) {
      if (known.has(c[0])) { knownd++; continue; }
      if (wantBig || gotBig) { sized++; continue; }
      if (gotErr === wantErr) { rejected++; continue; }
      diffs++;
      console.log(`DIFF ${basename(path)} compile: rust ${wantErr ? "rejects" : "accepts"} ${JSON.stringify(Buffer.from(pat).toString("latin1"))}`);
      continue;
    }
    if (gotErr) { rejected++; continue; }
    const wsz = Number(ex.clever_regex_ws_size(base, used));
    if (wsz > wsCap) { wsCap = wsz; ensure(wsAt + wsCap); }
    const hayAt = wsAt + wsCap, slotsAt = Math.ceil((hayAt + hay.length + 16) / 16) * 16, iterAt = slotsAt + 8 * 2 * 4096, spanAt = iterAt + 16;
    ensure(spanAt + 32);
    new Uint8Array(mem.buffer, hayAt, hay.length).set(hay);
    const P = [base, used], H = [hayAt, BigInt(hay.length)], W = [wsAt, BigInt(wsCap)];
    const ng = Number(ex.clever_regex_group_count(...P));
    if (c[3] === "UNSPEC") {
      if (ng !== Number(c[4])) { diffs++; console.log(`DIFF ${basename(path)} groups ${JSON.stringify(Buffer.from(pat).toString("latin1"))}`); }
      else unspec++;
      continue;
    }
    const isM = Number(ex.clever_regex_is_match(...P, ...H, ...W));
    const cnt = Number(ex.clever_regex_count(...P, ...H, ...W));
    const out = [];
    let at = 0n, last = NONE;
    while (out.length < 64) {
      let r = ex.clever_regex_captures_at(...P, ...H, at, slotsAt, BigInt(8 * 2 * 4096), ...W);
      if (r !== 1n) break;
      let s = new BigUint64Array(mem.buffer, slotsAt, 2 * ng);
      if (s[0] === s[1] && s[1] === last) {
        if (at >= BigInt(hay.length)) break;
        r = ex.clever_regex_captures_at(...P, ...H, at + 1n, slotsAt, BigInt(8 * 2 * 4096), ...W);
        if (r !== 1n) break;
        s = new BigUint64Array(mem.buffer, slotsAt, 2 * ng);
      }
      const g = [];
      for (let i = 0; i < ng; i++) g.push(s[2 * i] === NONE ? "-" : `${s[2 * i]},${s[2 * i + 1]}`);
      out.push(g.join("|"));
      at = s[1]; last = s[1];
    }
    const got = out.length ? out.join(";") : "-";
    // find_next: the spans of group 0, as many as count
    new Uint8Array(mem.buffer, iterAt, 16).fill(0);
    let fn = 0;
    while (ex.clever_regex_find_next(...P, ...H, iterAt, 16n, spanAt, 16n, ...W) === 1n && fn <= hay.length + 2) fn++;
    if (ng !== Number(c[4]) || isM !== Number(c[5]) || cnt !== Number(c[6]) || got !== c[7] || fn !== Number(c[6])) {
      if (priv.has(c[0])) { privd++; continue; }
      diffs++;
      console.log(`DIFF ${basename(path)} search ${JSON.stringify(Buffer.from(pat).toString("latin1"))} on ${JSON.stringify(Buffer.from(hay).toString("latin1"))}\n  rust:   ${c.slice(4).join(" ")}\n  clever: ${ng} ${isM} ${cnt} ${got} (find_next ${fn})`);
    }
  }
  console.log(`${basename(path)}: ${n} cases: ${diffs} differences, ${rejected} rejected by both, ${knownd} known differences, ${sized} size-limit differences` +
    (privd ? `, ${privd} under responsible disclosure` : "") + (unspec ? `, ${unspec} unspecified searches` : ""));
  bad += diffs;
}
process.exit(bad ? 1 : 0);
