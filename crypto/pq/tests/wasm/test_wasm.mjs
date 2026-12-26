#!/usr/bin/env node
// test_wasm.mjs — Verifies BOTH out/dist/clever_pq.wasm (verified direct emitter)
// and out/dist/clever_pq.llvm.wasm (LLVM SIMD128) byte-for-byte against official NIST ACVP vectors.
// Run with: node --no-maglev tests/wasm/test_wasm.mjs <wasm_path>
import fs from "node:fs";

const wasmPath = process.argv[2] || "out/dist/clever_pq.wasm";
const bytes = fs.readFileSync(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const ex = instance.exports;
const mem = ex.memory;
const base = ex.__heap_base ? Number(ex.__heap_base.value ?? ex.__heap_base) : 65536;
if (mem.buffer.byteLength < base + 262144) mem.grow(8);

function hexToBytes(h) {
  if (!h) return new Uint8Array(0);
  const out = new Uint8Array(h.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(h.slice(2 * i, 2 * i + 2), 16);
  return out;
}
function bytesEq(a, b) {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}
function parseVecs(path) {
  const txt = fs.readFileSync(path, "utf8");
  const out = [];
  let cur = {};
  for (const raw of txt.split("\n")) {
    const line = raw.trim();
    if (!line) {
      if (Object.keys(cur).length) {
        out.push(cur);
        cur = {};
      }
      continue;
    }
    if (line.startsWith("#")) continue;
    const eq = line.indexOf("=");
    if (eq >= 0) cur[line.slice(0, eq)] = line.slice(eq + 1);
  }
  if (Object.keys(cur).length) out.push(cur);
  return out;
}

let ptr = (base + 64) & ~15;
function resetBump() { ptr = (base + 64) & ~15; }
function alloc(n) { const p = ptr; ptr = (ptr + n + 15) & ~15; return p; }
function writeBuf(arr) {
  const p = alloc(arr.length || 1);
  new Uint8Array(mem.buffer, p, arr.length).set(arr);
  return p;
}
function readBuf(p, n) { return new Uint8Array(mem.buffer.slice(p, p + n)); }

let pass = 0, fail = 0;
function check(label, ok) {
  if (ok) pass++;
  else { fail++; console.error("FAIL:", label); }
}
// The prepared-key API is checked on the same vectors, counted separately.
let ppass = 0, pfail = 0;
function pcheck(label, ok) {
  if (ok) ppass++;
  else { pfail++; console.error("FAIL (prepared):", label); }
}

// ML-KEM-768 & 1024
for (const [tag, ekLen, dkLen, ctLen, pekLen, pdkLen] of [["768", 1184, 2400, 1088, 3088, 784], ["1024", 1568, 3168, 1568, 5136, 1040]]) {
  for (const v of parseVecs(`tests/vectors/mlkem${tag}_keygen.vec`)) {
    resetBump();
    const pEk = alloc(ekLen), pDk = alloc(dkLen);
    const pD = writeBuf(hexToBytes(v.d)), pZ = writeBuf(hexToBytes(v.z));
    ex[`pq_mlkem${tag}_keygen_internal`](pEk, pDk, pD, pZ);
    check(`mlkem${tag} keygen ek tc=${v.tcId}`, bytesEq(readBuf(pEk, ekLen), hexToBytes(v.ek)));
    check(`mlkem${tag} keygen dk tc=${v.tcId}`, bytesEq(readBuf(pDk, dkLen), hexToBytes(v.dk)));
  }
  for (const v of parseVecs(`tests/vectors/mlkem${tag}_encapdecap.vec`)) {
    resetBump();
    if (v.function === "encapsulation") {
      const pCt = alloc(ctLen), pSs = alloc(32);
      const pEk = writeBuf(hexToBytes(v.ek)), pM = writeBuf(hexToBytes(v.m));
      ex[`pq_mlkem${tag}_encaps_internal`](pCt, pSs, pEk, pM);
      check(`mlkem${tag} encaps ct tc=${v.tcId}`, bytesEq(readBuf(pCt, ctLen), hexToBytes(v.c)));
      check(`mlkem${tag} encaps ss tc=${v.tcId}`, bytesEq(readBuf(pSs, 32), hexToBytes(v.k)));
      const pPek = alloc(2 * pekLen);
      pcheck(`mlkem${tag} prepare_ek tc=${v.tcId}`, ex[`pq_mlkem${tag}_prepare_ek`](pPek, pEk) !== 0);
      ex[`pq_mlkem${tag}_encaps_prepared_internal`](pCt, pSs, pPek, pM);
      pcheck(`mlkem${tag} encaps_prepared ct tc=${v.tcId}`, bytesEq(readBuf(pCt, ctLen), hexToBytes(v.c)));
      pcheck(`mlkem${tag} encaps_prepared ss tc=${v.tcId}`, bytesEq(readBuf(pSs, 32), hexToBytes(v.k)));
    } else if (v.function === "decapsulation") {
      const pSs = alloc(32);
      const pDk = writeBuf(hexToBytes(v.dk)), pCt = writeBuf(hexToBytes(v.c));
      ex[`pq_mlkem${tag}_decaps`](pSs, pDk, pCt);
      check(`mlkem${tag} decaps ss tc=${v.tcId}`, bytesEq(readBuf(pSs, 32), hexToBytes(v.k)));
      const pPek = alloc(2 * pekLen), pPdk = alloc(2 * pdkLen);
      pcheck(`mlkem${tag} prepare_dk tc=${v.tcId}`, ex[`pq_mlkem${tag}_prepare_dk`](pPek, pPdk, pDk) !== 0);
      ex[`pq_mlkem${tag}_decaps_prepared`](pSs, pPek, pPdk, pCt);
      pcheck(`mlkem${tag} decaps_prepared ss tc=${v.tcId}`, bytesEq(readBuf(pSs, 32), hexToBytes(v.k)));
    } else if (v.function === "encapsulationKeyCheck") {
      const pEk = writeBuf(hexToBytes(v.ek));
      const got = ex[`pq_mlkem${tag}_check_ek`](pEk) !== 0;
      check(`mlkem${tag} check_ek tc=${v.tcId}`, got === (v.testPassed === "1"));
      const pPek = alloc(2 * pekLen);
      pcheck(`mlkem${tag} prepare_ek check tc=${v.tcId}`, (ex[`pq_mlkem${tag}_prepare_ek`](pPek, pEk) !== 0) === got);
    } else if (v.function === "decapsulationKeyCheck") {
      const pDk = writeBuf(hexToBytes(v.dk));
      const got = ex[`pq_mlkem${tag}_check_dk`](pDk) !== 0;
      check(`mlkem${tag} check_dk tc=${v.tcId}`, got === (v.testPassed === "1"));
      const pPek = alloc(2 * pekLen), pPdk = alloc(2 * pdkLen);
      const pgot = ex[`pq_mlkem${tag}_prepare_dk`](pPek, pPdk, pDk) !== 0;
      pcheck(`mlkem${tag} prepare_dk check tc=${v.tcId}`, !got ? !pgot : true);
    }
  }
}

// ML-DSA-44, 65, 87
for (const [tag, pkLen, skLen, sigLen, ppkLen, pskLen] of [["44", 1312, 2560, 2420, 5136, 3080], ["65", 1952, 4032, 3309, 9232, 4360], ["87", 2592, 4896, 4627, 16400, 5896]]) {
  for (const v of parseVecs(`tests/vectors/mldsa${tag}_keygen.vec`)) {
    resetBump();
    const pPk = alloc(pkLen), pSk = alloc(skLen);
    const pSeed = writeBuf(hexToBytes(v.seed));
    ex[`pq_mldsa${tag}_keygen_internal`](pPk, pSk, pSeed);
    check(`mldsa${tag} keygen pk tc=${v.tcId}`, bytesEq(readBuf(pPk, pkLen), hexToBytes(v.pk)));
    check(`mldsa${tag} keygen sk tc=${v.tcId}`, bytesEq(readBuf(pSk, skLen), hexToBytes(v.sk)));
  }
  for (const v of parseVecs(`tests/vectors/mldsa${tag}_siggen.vec`)) {
    resetBump();
    const pSig = alloc(sigLen);
    const pSk = writeBuf(hexToBytes(v.sk));
    const pRnd = writeBuf(hexToBytes(v.rnd));
    let ok = 0;
    if (v.externalMu === "1") {
      const pMu = writeBuf(hexToBytes(v.mu));
      ok = ex[`pq_mldsa${tag}_sign_mu`](pSig, pSk, pMu, pRnd);
    } else if (v.interface === "external") {
      const msg = hexToBytes(v.message), ctx = hexToBytes(v.context);
      const pMsg = writeBuf(msg), pCtx = writeBuf(ctx);
      ok = ex[`pq_mldsa${tag}_sign`](pSig, pSk, pMsg, BigInt(msg.length), pCtx, BigInt(ctx.length), pRnd);
      const pPpk = alloc(4 * ppkLen), pPsk = alloc(4 * pskLen), pSig2 = alloc(sigLen);
      pcheck(`mldsa${tag} prepare_sk tc=${v.tcId}`, ex[`pq_mldsa${tag}_prepare_sk`](pPpk, pPsk, pSk) !== 0);
      const ok2 = ex[`pq_mldsa${tag}_sign_prepared`](pSig2, pPpk, pPsk, pMsg, BigInt(msg.length), pCtx, BigInt(ctx.length), pRnd);
      pcheck(`mldsa${tag} sign_prepared tc=${v.tcId}`, ok2 !== 0 && bytesEq(readBuf(pSig2, sigLen), hexToBytes(v.signature)));
    } else {
      const msg = hexToBytes(v.message);
      const pMsg = writeBuf(msg);
      ok = ex[`pq_mldsa${tag}_sign_internal`](pSig, pSk, pMsg, BigInt(msg.length), pRnd);
    }
    check(`mldsa${tag} siggen ok tc=${v.tcId}`, ok !== 0);
    check(`mldsa${tag} siggen sig tc=${v.tcId}`, bytesEq(readBuf(pSig, sigLen), hexToBytes(v.signature)));
  }
  for (const v of parseVecs(`tests/vectors/mldsa${tag}_sigver.vec`)) {
    resetBump();
    const pPk = writeBuf(hexToBytes(v.pk));
    const pSig = writeBuf(hexToBytes(v.signature));
    let got = 0;
    if (v.externalMu === "1") {
      const pMu = writeBuf(hexToBytes(v.mu));
      got = ex[`pq_mldsa${tag}_verify_mu`](pPk, pMu, pSig);
    } else if (v.interface === "external") {
      const msg = hexToBytes(v.message), ctx = hexToBytes(v.context);
      const pMsg = writeBuf(msg), pCtx = writeBuf(ctx);
      got = ex[`pq_mldsa${tag}_verify`](pPk, pMsg, BigInt(msg.length), pCtx, BigInt(ctx.length), pSig);
      const pPpk = alloc(4 * ppkLen);
      ex[`pq_mldsa${tag}_prepare_pk`](pPpk, pPk);
      const got2 = ex[`pq_mldsa${tag}_verify_prepared`](pPpk, pMsg, BigInt(msg.length), pCtx, BigInt(ctx.length), pSig);
      pcheck(`mldsa${tag} verify_prepared tc=${v.tcId}`, (got2 !== 0) === (v.testPassed === "1"));
    } else {
      const msg = hexToBytes(v.message);
      const pMsg = writeBuf(msg);
      got = ex[`pq_mldsa${tag}_verify_internal`](pPk, pMsg, BigInt(msg.length), pSig);
    }
    check(`mldsa${tag} sigver tc=${v.tcId}`, (got !== 0) === (v.testPassed === "1"));
  }
}

console.log(`WASM ACVP (${wasmPath}): ${pass} passed, ${fail} failed`);
console.log(`WASM PREPARED ACVP (${wasmPath}): ${ppass} passed, ${pfail} failed`);
process.exit(fail === 0 && pfail === 0 ? 0 : 1);
