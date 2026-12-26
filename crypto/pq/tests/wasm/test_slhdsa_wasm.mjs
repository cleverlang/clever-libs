#!/usr/bin/env node
// node --no-maglev tests/wasm/test_slhdsa_wasm.mjs <clever.wasm> [--quick] [--set sha2_128f]
import { readFileSync } from "node:fs";
import { parseArgs } from "node:util";
import { cleverExports, loadWasm, selectedSets } from "./slhdsa.mjs";

const { values, positionals } = parseArgs({ allowPositionals: true, options: {
  quick: { type: "boolean" }, set: { type: "string" },
} });
if (positionals.length > 1) throw new Error("Expected a single Clever Wasm module path");
const wasmPath = positionals[0] ?? "out/dist/clever_pq.wasm";
const sets = selectedSets(values.set);
const mem = await loadWasm(wasmPath);
const operations = ["keygen_internal", "sign_internal", "sign", "sign_hardened", "sign_prehash",
  "verify_internal", "verify", "verify_prehash"];
const phIds = ["none", "SHA2-256", "SHA2-512", "SHAKE-128", "SHAKE-256", "SHA2-224",
  "SHA2-384", "SHA2-512/224", "SHA2-512/256", "SHA3-224", "SHA3-256", "SHA3-384", "SHA3-512"];

function cases(set, operation) {
  const path = new URL(`../vectors/slhdsa/${set.tag}_${operation}.vec`, import.meta.url);
  const body = readFileSync(path, "utf8").replace(/^#.*$/gm, "").trim();
  if (!body) throw new Error(`Empty vector file ${path.pathname}`);
  const vectors = body.split(/\r?\n\s*\r?\n/).map(stanza => {
    const v = Object.create(null);
    for (const line of stanza.split(/\r?\n/)) {
      const eq = line.indexOf("=");
      if (eq <= 0) throw new Error(`Malformed vector field in ${path.pathname}`);
      v[line.slice(0, eq)] = line.slice(eq + 1);
    }
    if (!v.tgId || !v.tcId) throw new Error(`Missing vector ID in ${path.pathname}`);
    return v;
  });
  if (!values.quick) return vectors;
  // Prefer an ABI-callable verifier case when the first vector only exercises the host length gate.
  const groups = new Map();
  for (const v of vectors) {
    const first = groups.get(v.tgId);
    if (!first || (operation === "sigver" && first.signature.length !== 2 * set.sig &&
        v.signature.length === 2 * set.sig)) groups.set(v.tgId, v);
  }
  return groups.values();
}

function hex(v, field, len) {
  const str = v[field];
  if (typeof str !== "string" || str.length % 2 || /[^0-9a-f]/i.test(str) ||
      (len !== undefined && str.length !== 2 * len)) throw new Error(`Invalid ${field} bytes`);
  return Buffer.from(str, "hex");
}

function flag(v, field) {
  if (v[field] === "1") return true;
  if (v[field] === "0") return false;
  throw new Error(`Invalid ${field} flag`);
}

function expectBytes(ptr, expected, what) {
  const actual = mem.view(ptr, expected.length);
  if (!actual.equals(expected)) {
    const i = actual.findIndex((b, j) => b !== expected[j]);
    throw new Error(`${what} differs at byte ${i} (got ${actual[i]}, expected ${expected[i]})`);
  }
}

let lengthGated = 0;
function runCase(s, api, op, v) {
  mem.reset();
  const input = (field, size) => mem.put(hex(v, field, size));
  if (op === "keygen") {
    const pk = mem.alloc(s.pk), sk = mem.alloc(s.sk);
    mem.view(pk, s.pk).fill(0xa5);
    mem.view(sk, s.sk).fill(0xa5);
    api.keygen_internal(pk, sk, input("skSeed", s.n), input("skPrf", s.n), input("pkSeed", s.n));
    expectBytes(pk, hex(v, "pk", s.pk), "public key");
    expectBytes(sk, hex(v, "sk", s.sk), "secret key");
    return;
  }
  const internal = v.interface === "internal";
  const prehash = v.preHash === "preHash";
  if (internal ? v.preHash !== "none" : v.interface !== "external" || (!prehash && v.preHash !== "pure")) {
    throw new Error("Unknown signature interface");
  }
  const ph = phIds.indexOf(v.hashAlg);
  if (prehash ? ph <= 0 : ph !== 0) throw new Error(`Invalid hashAlg '${v.hashAlg}'`);
  const msg = hex(v, "message");
  const payload = [mem.put(msg), BigInt(msg.length)];
  if (!internal) {
    const ctx = hex(v, "context");
    payload.push(mem.put(ctx), BigInt(ctx.length));
  }
  if (prehash) payload.push(ph);
  const sig = hex(v, "signature", op === "siggen" ? s.sig : undefined);
  if (op === "sigver") {
    // Fixed-array exports have no signature length parameter. Reject malformed lengths at the boundary.
    const pk = input("pk", s.pk);
    let result = 0;
    if (sig.length === s.sig) {
      const verify = internal ? api.verify_internal : prehash ? api.verify_prehash : api.verify;
      result = verify(pk, ...payload, mem.put(sig));
    } else {
      lengthGated++;
    }
    if (result !== Number(flag(v, "testPassed"))) {
      throw new Error(`Unexpected verify result ${result} (${v.reason})`);
    }
    return;
  }
  const sk = input("sk", s.sk), rnd = input("addrnd", s.n), hedged = !flag(v, "deterministic");
  const out = mem.alloc(s.sig);
  const signs = internal ? ["sign_internal"] : prehash ? ["sign_prehash"] : ["sign", "sign_hardened"];
  for (const sign of signs) {
    mem.view(out, s.sig).fill(sign === "sign_hardened" ? 0x5a : 0xa5);
    const ok = api[sign](out, sk, ...payload, rnd, hedged);
    if (!internal && ok !== 1) throw new Error(`${sign} returned ${ok}`);
    expectBytes(out, sig, sign);
  }
}

let pass = 0, fail = 0;
for (const s of sets) {
  const api = cleverExports(mem.ex, s.tag, operations);
  const before = pass + fail;
  for (const op of ["keygen", "siggen", "sigver"]) {
    for (const v of cases(s, op)) {
      try {
        runCase(s, api, op, v);
        pass++;
      } catch (error) {
        fail++;
        console.error(`FAIL ${s.tag} ${op} tgId=${v.tgId} tcId=${v.tcId}: ${error.message}`);
        if (error instanceof WebAssembly.RuntimeError) throw error;
      }
    }
  }
  console.log(`${s.tag}: ${pass + fail - before} vectors`);
}
console.log(`${lengthGated} wrong-length signatures rejected by the binding`);
console.log(`WASM SLH-DSA ACVP (${wasmPath}): ${pass} passed, ${fail} failed`);
process.exitCode = fail ? 1 : 0;
