#!/usr/bin/env -S node --no-maglev
// node --no-maglev bench/wasm/bench_slhdsa_wasm.mjs <direct.wasm> <llvm.wasm> <fastslhdsa.wasm>
//     [--set sha2_128f] [--rounds 7] [--hardened]
// Direct and LLVM default to the dist artifacts. FASTSLHDSA_WASM can supply the third path.
import { spawnSync } from "node:child_process";
import { performance } from "node:perf_hooks";
import { parseArgs } from "node:util";
import { cleverExports, loadWasm, selectedSets } from "../../tests/wasm/slhdsa.mjs";

if (!process.execArgv.includes("--no-maglev")) {
  const run = spawnSync(process.execPath, [...process.execArgv, "--no-maglev", ...process.argv.slice(1)],
    { stdio: "inherit" });
  if (run.error) throw run.error;
  process.exit(run.status ?? 1);
}
const { values, positionals } = parseArgs({ allowPositionals: true, options: {
  set: { type: "string" }, rounds: { type: "string", default: "7" }, hardened: { type: "boolean" },
} });
if (positionals.length > 3) throw new Error("Expected direct.wasm llvm.wasm fastslhdsa.wasm");
const [directPath = "out/dist/clever_pq.wasm", llvmPath = "out/dist/clever_pq.llvm.wasm",
  fastPath = process.env.FASTSLHDSA_WASM ?? "fastslhdsa.wasm"] = positionals;
const rounds = Number(values.rounds);
if (!Number.isSafeInteger(rounds) || rounds < 1) throw new Error("--rounds requires a positive integer");
const sets = selectedSets(values.set);
const [direct, llvm, fast] = await Promise.all([
  loadWasm(directPath), loadWasm(llvmPath), loadWasm(fastPath, true),
]);
const f = fast.ex;
function status(label, got, expected) {
  if (got !== expected) throw new Error(`${label}: returned ${got}, expected ${expected}`);
}
status("fastslhdsa_check_abi(1)", f.fastslhdsa_check_abi(1), 0);

function buffers(m, s) {
  const seed = m.put(Buffer.from(Array.from({ length: 3 * s.n }, (_, i) => i * 9 + 2)));
  const msg = m.put(Buffer.from(Array.from({ length: 64 }, (_, i) => i * 13 + 7)));
  const pk = m.alloc(s.pk), sk = m.alloc(s.sk), sig = m.alloc(s.sig);
  return { seed, msg, pk, sk, sig, bytes: field => m.view({ pk, sk, sig }[field], s[field]) };
}

function cleverCase(m, s) {
  const a = buffers(m, s);
  const signOp = values.hardened ? "sign_hardened" : "sign";
  const api = cleverExports(m.ex, s.tag, ["keygen_internal", signOp, "verify"]);
  const rnd = m.put(Buffer.alloc(s.n));
  return {
    ...a,
    keygen: () => api.keygen_internal(a.pk, a.sk, a.seed, a.seed + s.n, a.seed + 2 * s.n),
    sign: () => status(signOp, api[signOp](a.sig, a.sk, a.msg, 64n, a.msg, 0n, rnd, 0), 1),
    verify: (valid = true) => status("Clever verify", api.verify(a.pk, a.msg, 64n, a.msg, 0n, a.sig), valid ? 1 : 0),
  };
}

function fastCase(s) {
  const a = buffers(fast, s), id = s.fastId;
  status("fast public key size", f.fastslhdsa_public_key_bytes(id), s.pk);
  status("fast secret key size", f.fastslhdsa_secret_key_bytes(id), s.sk);
  status("fast signature size", f.fastslhdsa_signature_bytes(id), s.sig);
  const size = f.fastslhdsa_signer_size(id, 0);
  if (size <= 0) throw new Error(`${s.tag}: no fast signer storage`);
  const signer = fast.alloc(size), outLen = fast.alloc(4);
  // wasm32 size_t lengths are i32. Clever's slice lengths are i64 on both backends.
  return {
    ...a,
    keygen: () => status("fast keygen", f.fastslhdsa_keygen_from_seed(id, a.seed, 3 * s.n,
      a.pk, s.pk, a.sk, s.sk), 0),
    init: () => status("fast signer init", f.fastslhdsa_signer_init(signer, size, id, a.sk, s.sk, 1, 0), 0),
    destroy: () => status("fast signer destroy", f.fastslhdsa_signer_destroy(signer), 0),
    sign: () => status("fast signer sign", f.fastslhdsa_signer_sign_deterministic(signer,
      a.msg, 64, 0, 0, a.sig, s.sig, outLen), 0),
    oneShot: () => status("fast one-shot sign", f.fastslhdsa_sign_deterministic(id, a.sk, s.sk,
      a.msg, 64, 0, 0, a.sig, s.sig, outLen), 0),
    resetLength: () => fast.view(outLen, 4).fill(0xff),
    checkLength: () => status("fast signature length", fast.view(outLen, 4).readUInt32LE(), s.sig),
    verify: (valid = true) => status("fast verify", f.fastslhdsa_verify(id, a.pk, s.pk, a.msg, 64,
      0, 0, a.sig, s.sig), valid ? 0 : -1),
  };
}

function preflight(s, d, l, z, initialized) {
  const impls = [d, l, z];
  for (const [i, impl] of impls.entries()) {
    for (const field of ["pk", "sk", "sig"]) impl.bytes(field).fill(0xa0 + i);
    impl.keygen();
  }
  function equal(field) {
    if (!impls.every(imp => imp.bytes(field).equals(z.bytes(field)))) {
      throw new Error(`${s.tag}: direct/LLVM/fast ${field} mismatch`);
    }
  }
  equal("pk");
  equal("sk");
  z.init();
  initialized.push(z);
  z.resetLength();
  for (const impl of impls) impl.sign();
  z.checkLength();
  equal("sig");
  z.bytes("sig").fill(0x5a);
  z.resetLength();
  z.oneShot();
  z.checkLength();
  equal("sig");
  // All three produced the same bytes. Exercise acceptance and a fixed-length rejection on each.
  for (const impl of impls) {
    impl.verify();
    impl.bytes("sig")[s.n] ^= 1;
    impl.verify(false);
    impl.bytes("sig")[s.n] ^= 1;
  }
}

function median(samples) {
  const sorted = [...samples].sort((a, b) => a - b);
  const mid = Math.floor(sorted.length / 2);
  return sorted.length % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
}
function elapsed(fn, count) {
  const start = performance.now();
  for (let i = 0; i < count; i++) fn();
  return performance.now() - start;
}

function timeRow(label, fns) {
  // Identical work per lane. Calibrate on the slowest warm-up, outside the recorded rounds.
  const slowest = Math.max(...fns.map(fn => elapsed(fn, 1)));
  const count = Math.min(256, Math.max(1, Math.ceil(25 / slowest)));
  const samples = fns.map(() => []);
  for (let round = 0; round < rounds; round++) {
    // Each pair of rounds runs in opposite order. Rotate the first lane at the next pair.
    const offset = Math.floor(round / 2) % fns.length;
    for (let step = 0; step < fns.length; step++) {
      const i = (offset + (round % 2 ? fns.length - 1 - step : step)) % fns.length;
      samples[i].push(elapsed(fns[i], count) * 1000 / count);
    }
  }
  const times = samples.map(a => median(a).toFixed(1).padStart(12));
  if (times.length === 3) times.push("—".padStart(12));
  const paired = samples.slice(0, 2).map(a => median(a.map((time, r) => samples[2][r] / time)));
  console.log(`${label.padEnd(21)} ${String(count).padStart(4)} ${times.join(" ")} ${paired.map(x => x.toFixed(2).padStart(8) + "x").join(" ")}`);
}

console.log(`SLH-DSA Wasm | Node ${process.version} --no-maglev | ${rounds} paired rounds`);
console.log(`direct=${directPath}\nllvm=${llvmPath}\nfast=${fastPath}`);
console.log(`Clever Sign=${values.hardened ? "hardened" : "unchecked"}; fastslhdsa Sign=always hardened. 64-byte message, empty context, deterministic.`);
console.log("fast Sign uses a prevalidated 1-thread, 0-cache-layer signer. One-shot includes key validation.");
const fixtures = [];
const initialized = [];
try {
  for (const set of sets) {
    const d = cleverCase(direct, set), l = cleverCase(llvm, set), z = fastCase(set);
    preflight(set, d, l, z, initialized);
    fixtures.push({ set, d, l, z });
  }
  console.log(`Preflight passed for ${fixtures.length} set(s): pk, sk, deterministic signature, valid and tampered Verify.`);
  console.log("Median us/op. Ratios are median paired fast/direct and fast/LLVM (above 1 = Clever faster).");
  console.log("Operation             iters       direct         LLVM         fast     one-shot       F/D       F/L");
  for (const { set, d, l, z } of fixtures) {
    timeRow(set.tag + " KeyGen", [d.keygen, l.keygen, z.keygen]);
    timeRow(set.tag + " Sign", [d.sign, l.sign, z.sign, z.oneShot]);
    timeRow(set.tag + " Verify", [d.verify, l.verify, z.verify]);
  }
} finally {
  for (const z of initialized) z.destroy();
}
