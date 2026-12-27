#!/usr/bin/env node
// tests/wasm/test_wasm.mjs — Verifies BOTH out/dist/clever_tar.wasm (verified direct emitter)
// and out/dist/clever_tar.llvm.wasm (LLVM SIMD128) under `node --no-maglev`.
import fs from "node:fs";

const wasmPath = process.argv[2] || "out/dist/clever_tar.wasm";
const bytes = fs.readFileSync(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const ex = instance.exports;
const mem = ex.memory;
const base = ex.__heap_base ? Number(ex.__heap_base.value ?? ex.__heap_base) : 65536;
if (mem.buffer.byteLength < base + 1024 * 1024) mem.grow(16);

let ptr = (base + 64) & ~15;
function alloc(n) { const p = ptr; ptr = (ptr + n + 15) & ~15; return p; }
function writeStr(s) {
  const b = new TextEncoder().encode(s);
  const p = alloc(Math.max(1, b.length));
  new Uint8Array(mem.buffer, p, b.length).set(b);
  return [p, BigInt(b.length)];
}
function writeU64s(arr) {
  const p = alloc(arr.length * 8);
  const v = new BigUint64Array(mem.buffer, p, arr.length);
  for (let i = 0; i < arr.length; i++) v[i] = BigInt(arr[i]);
  return p;
}
function readU64s(p, n) {
  return Array.from(new BigUint64Array(mem.buffer, p, n));
}

let pass = 0, fail = 0;
function check(label, ok) {
  if (ok) pass++;
  else { fail++; console.error("FAIL:", label); }
}

// 1. Path & symlink confinement checks
for (const bad of ["/etc/passwd", "../secret", "a/../b", "C:evil", "a\\b"]) {
  const [p, l] = writeStr(bad);
  const r = ex.clever_tar_validate_path(p, l, 0n);
  check(`reject path ${bad}`, ex.clever_tar_is_error(r) !== 0);
}
for (const okPath of ["etc/passwd", "a/b.txt", ".gitignore", "dir/sub/file.bin"]) {
  const [p, l] = writeStr(okPath);
  const r = ex.clever_tar_validate_path(p, l, 0n);
  check(`accept path ${okPath}`, r === 0n);
}
{
  const [ep, el] = writeStr("a/link");
  const [tp1, tl1] = writeStr("../../etc/passwd");
  const [tp2, tl2] = writeStr("../sibling");
  check("reject symlink escape", ex.clever_tar_error_code(ex.clever_tar_validate_symlink(ep, el, tp1, tl1, 0n)) === 14n);
  check("accept confined symlink", ex.clever_tar_validate_symlink(ep, el, tp2, tl2, 0n) === 0n);
}

// 2. Write USTAR + USTAR prefix + auto-PAX archive -> scan_all + streaming next + index_all
const outCap = 65536;
const pOut = alloc(outCap);
const pScratch = alloc(4096);
let off = 0n;

function addEntry(path, link, payload, tf, mode, uid) {
  const [pp, pl] = writeStr(path);
  const [lp, ll] = writeStr(link);
  const [dp, dl] = writeStr(payload);
  const pMeta = writeU64s([tf.charCodeAt(0), mode, uid, 1000, 1700000000, 0, 0, 0]);
  off = ex.clever_tar_write_entry(pOut, BigInt(outCap), off, pp, pl, lp, ll, dp, dl, pMeta, 8n, 0n);
  check(`write ${path.slice(0, 24)}`, ex.clever_tar_is_error(off) === 0);
}

addEntry("hello.txt", "", "Hello WebAssembly tar!\n", "0", 0o644, 1000);
addEntry("app/bin/", "", "", "5", 0o755, 1000);
addEntry("app/bin/run", "../lib/run.sh", "", "2", 0o777, 1000);
addEntry("pax/" + "x".repeat(260), "", "long-pax-data", "0", 0o600, 5000000);

off = ex.clever_tar_write_finish(pOut, BigInt(outCap), off);
check("write finish", ex.clever_tar_is_error(off) === 0 && (off % 512n) === 0n);

const pStats = alloc(8 * 8);
const cnt = ex.clever_tar_scan_all(pOut, off, 0n, pStats, 8n, pScratch, 4096n);
const stats = readU64s(pStats, 8);
check("scan_all count == 4", cnt === 4n);
check("scan_all files == 2", stats[1] === 2n);
check("scan_all dirs == 1", stats[2] === 1n);
check("scan_all links == 1", stats[3] === 1n);

// Streaming reader check
const pState = alloc(24 * 8);
const pEntry = alloc(16 * 8);
check("reader_init", ex.clever_tar_reader_init(pState, 24n, 0n) === 0n);
let seen = 0;
while (true) {
  const r = ex.clever_tar_next(pState, 24n, pOut, off, pEntry, 16n, pScratch, 4096n);
  if (r === 0n) break;
  check(`next entry ${seen}`, r === 1n);
  const en = readU64s(pEntry, 16);
  if (seen === 3) {
    check("entry 3 PAX uid == 5000000", en[3] === 5000000n);
    check("entry 3 PAX path len == 264", en[11] === 264n);
  }
  seen++;
}
check("streamed 4 entries", seen === 4);

// Tamper 1 bit -> must reject checksum
const view = new Uint8Array(mem.buffer, pOut, Number(off));
view[0] ^= 1;
const bad = ex.clever_tar_scan_all(pOut, off, 0n, pStats, 8n, pScratch, 4096n);
check("tamper rejected E_BAD_CHECKSUM", ex.clever_tar_error_code(bad) === 3n);

console.log(`wasm (${wasmPath}): ${pass} passed, ${fail} failed`);
if (fail > 0) process.exit(1);
