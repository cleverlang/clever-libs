#!/usr/bin/env node
// bench/wasm/bench_wasm.mjs — Paired Wasm benchmark: out/dist/clever_tar.wasm (verified direct emitter)
// vs out/dist/clever_tar.llvm.wasm (LLVM SIMD128) under `node --no-maglev`.
// Byte-exact digests between both Wasm modules are verified BEFORE timing.
import fs from "node:fs";
import { performance } from "node:perf_hooks";

const directPath = process.argv[2] || "out/dist/clever_tar.wasm";
const llvmPath = process.argv[3] || "out/dist/clever_tar.llvm.wasm";
const rounds = Number(process.argv[4] || 11);

async function loadMod(path) {
  const { instance } = await WebAssembly.instantiate(fs.readFileSync(path), {});
  const ex = instance.exports;
  const mem = ex.memory;
  const base = ex.__heap_base ? Number(ex.__heap_base.value ?? ex.__heap_base) : 65536;
  const needBytes = base + 40 * 1024 * 1024;
  if (mem.buffer.byteLength < needBytes) {
    mem.grow(Math.ceil((needBytes - mem.buffer.byteLength) / 65536));
  }
  let ptr = (base + 64) & ~15;
  const reset = () => { ptr = (base + 64) & ~15; };
  const alloc = (n) => { const p = ptr; ptr = (ptr + n + 15) & ~15; return p; };
  const u8 = (p, n) => new Uint8Array(mem.buffer, p, n);
  const u64 = (p, n) => new BigUint64Array(mem.buffer, p, n);
  return { ex, reset, alloc, u8, u64 };
}

function median(arr) {
  const s = [...arr].sort((a, b) => a - b);
  return (s.length & 1) ? s[s.length >> 1] : 0.5 * (s[(s.length >> 1) - 1] + s[s.length >> 1]);
}

const direct = await loadMod(directPath);
const llvm = await loadMod(llvmPath);
const enc = new TextEncoder();

function buildInMod(m, count, mode) {
  m.reset();
  const cap = 16 * 1024 * 1024;
  const pBuf = m.alloc(cap);
  const pScratch = m.alloc(4096);
  const pStats = m.alloc(64);
  const pPath = m.alloc(512);
  const pLink = m.alloc(256);
  const pData = m.alloc(4096);
  const pMeta = m.alloc(64);
  const dv = m.u8(pData, 4096);
  for (let i = 0; i < 4096; i++) dv[i] = (i * 13 + 7) & 255;

  let off = 0n;
  const mv = m.u64(pMeta, 8);
  mv[2] = 1000n; mv[3] = 1000n; mv[4] = 1700000000n; mv[5] = 0n; mv[6] = 0n; mv[7] = 0n;

  for (let i = 0; i < count; i++) {
    let path, link = "", tf = 48n, perm = 0o644n, sz = 0n;
    if (mode === "small") {
      path = `usr/lib/node_modules/pkg-${String(i % 40).padStart(2, "0")}/file_${String(i).padStart(5, "0")}.js`;
      sz = BigInt(64 + ((i * 37) % 448));
    } else {
      const k = i % 5;
      if (k === 0) { path = `srv/app/mod_${i % 30}/dir_${i}/`; tf = 53n; perm = 0o755n; }
      else if (k === 1) { path = `srv/app/mod_${i % 30}/bin/l_${i}`; link = `../lib/t_${i}.so`; tf = 50n; perm = 0o777n; }
      else if (k === 2) { path = `opt/oci/layers/pax_deep_0123456789abcdef/segment_0123456789abcdef/sub_0123456789abcdef/long_pax_${i}.json`; sz = BigInt(128 + (i % 512)); }
      else { path = `srv/app/mod_${i % 30}/src_${i}.c`; sz = BigInt(256 + ((i * 73) % 2048)); }
    }
    const pb = enc.encode(path);
    const lb = enc.encode(link);
    m.u8(pPath, pb.length).set(pb);
    if (lb.length) m.u8(pLink, lb.length).set(lb);
    mv[0] = tf; mv[1] = perm;
    off = m.ex.clever_tar_write_entry(pBuf, BigInt(cap), off, pPath, BigInt(pb.length),
      pLink, BigInt(lb.length), pData, sz, pMeta, 8n, 0n);
  }
  off = m.ex.clever_tar_write_finish(pBuf, BigInt(cap), off);
  return { pBuf, len: off, pScratch, pStats };
}

function benchPair(label, sizeBytes, fnDirect, fnLlvm, iters) {
  fnDirect(2); fnLlvm(2);
  const td = [], tl = [];
  for (let r = 0; r < rounds; r++) {
    if ((r & 1) === 0) {
      let t0 = performance.now(); fnDirect(iters); td.push((performance.now() - t0) * 1000 / iters);
      t0 = performance.now(); fnLlvm(iters); tl.push((performance.now() - t0) * 1000 / iters);
    } else {
      let t0 = performance.now(); fnLlvm(iters); tl.push((performance.now() - t0) * 1000 / iters);
      t0 = performance.now(); fnDirect(iters); td.push((performance.now() - t0) * 1000 / iters);
    }
  }
  const md = median(td), ml = median(tl);
  const mb = sizeBytes / (1024 * 1024);
  const gbsL = (sizeBytes / (ml * 1e3)); // GB/s = B / ns
  console.log(`${label.padEnd(20)} | ${mb.toFixed(1).padStart(6)} MB | ${md.toFixed(1).padStart(9)} us | ${ml.toFixed(1).padStart(9)} us | ${(md / ml).toFixed(2).padStart(5)}x | ${gbsL.toFixed(2).padStart(5)} GB/s (LLVM)`);
}

console.log(`Wasm Benchmark (--no-maglev, ${rounds} rounds; direct vs LLVM SIMD128):`);
console.log(`${"Workload".padEnd(20)} | ${"Size".padStart(9)} | ${"Wasm direct".padStart(12)} | ${"Wasm LLVM".padStart(12)} | d/LLVM | Throughput`);
console.log("---------------------+-----------+--------------+--------------+--------+-----------------");

for (const [label, count, mode, iters] of [
  ["scan-10k-small", 10000, "small", 8],
  ["scan-2k-mixed-pax", 2000, "mixed", 16],
]) {
  const d = buildInMod(direct, count, mode);
  const l = buildInMod(llvm, count, mode);
  const cd = direct.ex.clever_tar_scan_all(d.pBuf, d.len, 0n, d.pStats, 8n, d.pScratch, 4096n);
  const cl = llvm.ex.clever_tar_scan_all(l.pBuf, l.len, 0n, l.pStats, 8n, l.pScratch, 4096n);
  const dd = direct.u64(d.pStats, 8)[6];
  const dl = llvm.u64(l.pStats, 8)[6];
  if (cd !== cl || dd !== dl || d.len !== l.len) {
    throw new Error(`Wasm mismatch on ${label}: ${cd}/${cl} dig ${dd}/${dl}`);
  }
  benchPair(label, Number(d.len),
    (n) => { for (let i = 0; i < n; i++) direct.ex.clever_tar_scan_all(d.pBuf, d.len, 0n, d.pStats, 8n, d.pScratch, 4096n); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex.clever_tar_scan_all(l.pBuf, l.len, 0n, l.pStats, 8n, l.pScratch, 4096n); },
    iters);
}
