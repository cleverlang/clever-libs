#!/usr/bin/env node
// bench_wasm.mjs — Paired Wasm benchmark: out/dist/clever_pq.wasm (verified direct emitter)
// vs out/dist/clever_pq.llvm.wasm (LLVM SIMD128) under `node --no-maglev`.
// Byte-exact outputs between both Wasm modules are verified BEFORE timing.
import fs from "node:fs";
import { performance } from "node:perf_hooks";

const directPath = process.argv[2] || "out/dist/clever_pq.wasm";
const llvmPath = process.argv[3] || "out/dist/clever_pq.llvm.wasm";
const rounds = Number(process.argv[4] || 7);

async function loadMod(path) {
  const { instance } = await WebAssembly.instantiate(fs.readFileSync(path), {});
  const ex = instance.exports;
  const mem = ex.memory;
  const base = ex.__heap_base ? Number(ex.__heap_base.value ?? ex.__heap_base) : 65536;
  if (mem.buffer.byteLength < base + 262144) mem.grow(8);
  let ptr = (base + 64) & ~15;
  const alloc = (n) => { const p = ptr; ptr = (ptr + n + 15) & ~15; return p; };
  const view = (p, n) => new Uint8Array(mem.buffer, p, n);
  return { ex, alloc, view };
}

function bytesEq(a, b) {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

function median(arr) {
  const s = [...arr].sort((a, b) => a - b);
  return (s.length & 1) ? s[s.length >> 1] : 0.5 * (s[(s.length >> 1) - 1] + s[s.length >> 1]);
}

const direct = await loadMod(directPath);
const llvm = await loadMod(llvmPath);

function benchPair(label, fnDirect, fnLlvm, iters) {
  // Warmup
  fnDirect(Math.max(1, iters >> 3));
  fnLlvm(Math.max(1, iters >> 3));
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
  console.log(`${label.padEnd(22)} | ${md.toFixed(1).padStart(9)} us | ${ml.toFixed(1).padStart(9)} us | ${(md / ml).toFixed(2)}x`);
}

console.log(`Wasm Benchmark (--no-maglev, ${rounds} rounds; direct/llvm ratio):`);
console.log(`${"Operation".padEnd(22)} | ${"Wasm direct".padStart(12)} | ${"Wasm LLVM".padStart(12)} | direct/LLVM`);
console.log("-----------------------+--------------+--------------+------------");

for (const [tag, ekLen, dkLen, ctLen, iters] of [["768", 1184, 2400, 1088, 120], ["1024", 1568, 3168, 1568, 80]]) {
  const setup = (m) => {
    const pEk = m.alloc(ekLen), pDk = m.alloc(dkLen), pCt = m.alloc(ctLen);
    const pD = m.alloc(32), pZ = m.alloc(32), pM = m.alloc(32), pSs = m.alloc(32);
    for (let i = 0; i < 32; i++) { m.view(pD, 32)[i] = i * 7 + 1; m.view(pZ, 32)[i] = i * 11 + 3; m.view(pM, 32)[i] = i * 13 + 5; }
    m.ex[`pq_mlkem${tag}_keygen_internal`](pEk, pDk, pD, pZ);
    m.ex[`pq_mlkem${tag}_encaps_internal`](pCt, pSs, pEk, pM);
    return { pEk, pDk, pCt, pD, pZ, pM, pSs };
  };
  const d = setup(direct), l = setup(llvm);
  if (!bytesEq(direct.view(d.pEk, ekLen), llvm.view(l.pEk, ekLen)) ||
      !bytesEq(direct.view(d.pCt, ctLen), llvm.view(l.pCt, ctLen)) ||
      !bytesEq(direct.view(d.pSs, 32), llvm.view(l.pSs, 32))) throw new Error(`mlkem${tag} wasm mismatch`);

  benchPair(`ML-KEM-${tag} KeyGen`,
    (n) => { for (let i = 0; i < n; i++) direct.ex[`pq_mlkem${tag}_keygen_internal`](d.pEk, d.pDk, d.pD, d.pZ); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex[`pq_mlkem${tag}_keygen_internal`](l.pEk, l.pDk, l.pD, l.pZ); }, iters);
  benchPair(`ML-KEM-${tag} Encaps`,
    (n) => { for (let i = 0; i < n; i++) direct.ex[`pq_mlkem${tag}_encaps_internal`](d.pCt, d.pSs, d.pEk, d.pM); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex[`pq_mlkem${tag}_encaps_internal`](l.pCt, l.pSs, l.pEk, l.pM); }, iters);
  benchPair(`ML-KEM-${tag} Decaps`,
    (n) => { for (let i = 0; i < n; i++) direct.ex[`pq_mlkem${tag}_decaps`](d.pSs, d.pDk, d.pCt); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex[`pq_mlkem${tag}_decaps`](l.pSs, l.pDk, l.pCt); }, iters);
}

for (const [tag, pkLen, skLen, sigLen, iters] of [["44", 1312, 2560, 2420, 32], ["65", 1952, 4032, 3309, 20], ["87", 2592, 4896, 4627, 16]]) {
  const setup = (m) => {
    const pPk = m.alloc(pkLen), pSk = m.alloc(skLen), pSig = m.alloc(sigLen);
    const pSeed = m.alloc(32), pRnd = m.alloc(32), pMsg = m.alloc(64);
    for (let i = 0; i < 32; i++) m.view(pSeed, 32)[i] = i * 9 + 2;
    for (let i = 0; i < 64; i++) m.view(pMsg, 64)[i] = i * 13 + 7;
    m.ex[`pq_mldsa${tag}_keygen_internal`](pPk, pSk, pSeed);
    m.ex[`pq_mldsa${tag}_sign`](pSig, pSk, pMsg, 64n, pMsg, 0n, pRnd);
    return { pPk, pSk, pSig, pSeed, pRnd, pMsg };
  };
  const d = setup(direct), l = setup(llvm);
  if (!bytesEq(direct.view(d.pPk, pkLen), llvm.view(l.pPk, pkLen)) ||
      !bytesEq(direct.view(d.pSig, sigLen), llvm.view(l.pSig, sigLen))) throw new Error(`mldsa${tag} wasm mismatch`);
  if (!direct.ex[`pq_mldsa${tag}_verify`](d.pPk, d.pMsg, 64n, d.pMsg, 0n, d.pSig) ||
      !llvm.ex[`pq_mldsa${tag}_verify`](l.pPk, l.pMsg, 64n, l.pMsg, 0n, l.pSig)) throw new Error(`mldsa${tag} wasm verify fail`);

  benchPair(`ML-DSA-${tag} KeyGen`,
    (n) => { for (let i = 0; i < n; i++) direct.ex[`pq_mldsa${tag}_keygen_internal`](d.pPk, d.pSk, d.pSeed); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex[`pq_mldsa${tag}_keygen_internal`](l.pPk, l.pSk, l.pSeed); }, iters);
  benchPair(`ML-DSA-${tag} Sign`,
    (n) => { for (let i = 0; i < n; i++) direct.ex[`pq_mldsa${tag}_sign`](d.pSig, d.pSk, d.pMsg, 64n, d.pMsg, 0n, d.pRnd); },
    (n) => { for (let i = 0; i < n; i++) llvm.ex[`pq_mldsa${tag}_sign`](l.pSig, l.pSk, l.pMsg, 64n, l.pMsg, 0n, l.pRnd); }, Math.max(8, iters >> 1));
  benchPair(`ML-DSA-${tag} Verify`,
    (n) => { for (let i = 0; i < n; i++) { if (!direct.ex[`pq_mldsa${tag}_verify`](d.pPk, d.pMsg, 64n, d.pMsg, 0n, d.pSig)) throw new Error("v"); } },
    (n) => { for (let i = 0; i < n; i++) { if (!llvm.ex[`pq_mldsa${tag}_verify`](l.pPk, l.pMsg, 64n, l.pMsg, 0n, l.pSig)) throw new Error("v"); } }, iters);
}
