/* @ts-self-types="./index.d.ts" */
// clever-pq for JavaScript: SLH-DSA (FIPS 205, all 12 sets), ML-KEM (FIPS 203) and ML-DSA
// (FIPS 204) from the clever-pq WebAssembly build. Zero dependencies. Runs in Node.js, Deno,
// Bun and browsers.
//
//   import { load } from "clever-pq";
//   const pq = await load();
//   const slh = pq.slhDsa("SLH-DSA-SHA2-128f");
//   const { publicKey, secretKey } = slh.keygen();
//   const sig = slh.sign(secretKey, msg);            // hedged with crypto.getRandomValues
//   slh.verify(publicKey, msg, sig);                 // true

const SLH_SHAPES = [["128s", 16, 7856], ["128f", 16, 17088], ["192s", 24, 16224],
  ["192f", 24, 35664], ["256s", 32, 29792], ["256f", 32, 49856]];
const SLH_SETS = ["sha2", "shake"].flatMap(h => SLH_SHAPES.map(([s, n, sig]) => ({
  tag: `${h}_${s}`, name: `SLH-DSA-${h.toUpperCase()}-${s}`, n, sig,
})));
const SLH_OPS = ["keygen_internal", "sign_internal", "sign", "sign_hardened", "sign_prehash",
  "verify_internal", "verify", "verify_prehash"];
const MLKEM_SETS = [
  { tag: "768", name: "ML-KEM-768", ek: 1184, dk: 2400, ct: 1088 },
  { tag: "1024", name: "ML-KEM-1024", ek: 1568, dk: 3168, ct: 1568 },
];
const MLKEM_OPS = ["keygen_internal", "encaps_internal", "decaps", "check_ek", "check_dk"];
const MLDSA_SETS = [
  { tag: "44", name: "ML-DSA-44", pk: 1312, sk: 2560, sig: 2420 },
  { tag: "65", name: "ML-DSA-65", pk: 1952, sk: 4032, sig: 3309 },
  { tag: "87", name: "ML-DSA-87", pk: 2592, sk: 4896, sig: 4627 },
];
const MLDSA_OPS = ["keygen_internal", "sign_internal", "sign", "sign_mu", "verify_internal",
  "verify", "verify_mu"];

/** HashSLH-DSA pre-hash functions; values are the C ABI `ph_id`. */
export const PreHash = Object.freeze({
  SHA2_256: 1, SHA2_512: 2, SHAKE_128: 3, SHAKE_256: 4, SHA2_224: 5, SHA2_384: 6,
  SHA2_512_224: 7, SHA2_512_256: 8, SHA3_224: 9, SHA3_256: 10, SHA3_384: 11, SHA3_512: 12,
});
const PREHASH_ACVP = ["", "SHA2-256", "SHA2-512", "SHAKE-128", "SHAKE-256", "SHA2-224", "SHA2-384",
  "SHA2-512/224", "SHA2-512/256", "SHA3-224", "SHA3-256", "SHA3-384", "SHA3-512"];

/** Errors carry a machine-readable `code`. Verification never throws; it returns false. */
export class CleverPQError extends Error {
  constructor(code, message) {
    super(message);
    this.name = "CleverPQError";
    this.code = code;
  }
}

function parsePreHash(ph) {
  if (typeof ph === "number" && Number.isInteger(ph) && ph >= 1 && ph <= 12) return ph;
  if (typeof ph === "string") {
    const key = ph.trim().toUpperCase();
    const byAcvp = PREHASH_ACVP.indexOf(key);
    if (byAcvp > 0) return byAcvp;
    const byName = PreHash[key.replaceAll("/", "_").replaceAll("-", "_")];
    if (byName) return byName;
  }
  throw new CleverPQError("UNKNOWN_PREHASH", `unknown pre-hash ${String(ph)}`);
}

function bytes(value, what) {
  if (value instanceof Uint8Array) return value;
  if (value instanceof ArrayBuffer) return new Uint8Array(value);
  if (ArrayBuffer.isView(value)) return new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
  throw new TypeError(`${what} must be a Uint8Array, ArrayBuffer or ArrayBuffer view`);
}

function exact(value, len, what) {
  const b = bytes(value, what);
  if (b.length !== len) {
    throw new CleverPQError("INVALID_LENGTH", `${what} must be ${len} bytes, got ${b.length}`);
  }
  return b;
}

function context(opts) {
  const ctx = bytes(opts?.context ?? new Uint8Array(0), "context");
  if (ctx.length > 255) {
    throw new CleverPQError("CONTEXT_TOO_LONG", `context must be at most 255 bytes, got ${ctx.length}`);
  }
  return ctx;
}

// ------------------------------------------------------------------ loading

const isNodeLike = typeof globalThis.process?.versions?.node === "string" ||
  typeof globalThis.Deno !== "undefined" || typeof globalThis.Bun !== "undefined";

function envWasmPath() {
  try {
    if (globalThis.process?.env?.CLEVER_PQ_WASM) return globalThis.process.env.CLEVER_PQ_WASM;
  } catch { /* no process.env */ }
  try {
    return globalThis.Deno?.env?.get("CLEVER_PQ_WASM") || undefined;
  } catch { /* Deno without --allow-env */ }
  return undefined;
}

async function readLocal(urlOrPath) {
  const fsName = "node:fs/promises"; // hidden from bundlers; only reached in Node/Deno/Bun
  const { readFile } = await import(fsName);
  return readFile(urlOrPath);
}

async function fetchBytes(url) {
  const res = await fetch(url);
  if (!res.ok) throw new Error(`fetching ${url}: HTTP ${res.status}`);
  return new Uint8Array(await res.arrayBuffer());
}

async function resolveSource(source) {
  if (source instanceof WebAssembly.Module) return source;
  if (source && typeof source.then === "function") source = await source;
  if (typeof Response !== "undefined" && source instanceof Response) {
    return new Uint8Array(await source.arrayBuffer());
  }
  if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) return bytes(source, "wasm");
  if (source instanceof URL) {
    return source.protocol === "file:" && isNodeLike ? readLocal(source) : fetchBytes(source);
  }
  if (typeof source === "string") {
    if (/^(https?|data|blob):/i.test(source) || !isNodeLike) return fetchBytes(source);
    return readLocal(source.startsWith("file:") ? new URL(source) : source);
  }
  throw new TypeError("wasm source must be a URL, path, bytes, Response or WebAssembly.Module");
}

const DEFAULT_LOCATIONS = [
  "./clever_pq.llvm.wasm", // vendored into the published package (npm prepack)
  "./dist/pq.wasm", // package built by tools/ffi/ship.py
  "../../out/dist/clever_pq.llvm.wasm", // repository checkout, after tools/dist.sh
  "../../out/ffi/pq/wasm/pq.wasm", // repository checkout, after tools/ffi.sh
];

/**
 * Instantiates clever-pq. `source` may be a WebAssembly.Module, bytes, a Response, a URL or a
 * path. By default it uses `$CLEVER_PQ_WASM` if set (Node/Deno/Bun), then the packaged
 * `clever_pq.llvm.wasm` or `dist/pq.wasm`, then a repository checkout's `out/dist/` (tools/dist.sh)
 * and `out/ffi/` (tools/ffi.sh).
 */
export async function load(source) {
  let module;
  if (source !== undefined) {
    module = await resolveSource(source);
  } else {
    const env = envWasmPath();
    const candidates = env ? [env] : DEFAULT_LOCATIONS.map(p => new URL(p, import.meta.url));
    const errors = [];
    for (const c of candidates) {
      try {
        module = await resolveSource(c);
        break;
      } catch (e) {
        errors.push(`${c}: ${e.message}`);
      }
    }
    if (!module) throw new Error(`clever-pq: could not load the Wasm module:\n  ${errors.join("\n  ")}`);
  }
  const instance = module instanceof WebAssembly.Module
    ? await WebAssembly.instantiate(module, {})
    : (await WebAssembly.instantiate(module, {})).instance;
  let random = globalThis.crypto?.getRandomValues?.bind(globalThis.crypto);
  if (!random && isNodeLike) {
    const cryptoName = "node:crypto";
    const { webcrypto } = await import(cryptoName);
    random = webcrypto.getRandomValues.bind(webcrypto);
  }
  return new CleverPQ(instance.exports, random);
}

// ------------------------------------------------------------------ Wasm memory

/** Caller-owned scratch above `__heap_base`; wiped and reset after every call. */
class Arena {
  constructor(ex) {
    if (!(ex.memory instanceof WebAssembly.Memory) || !Number.isInteger(ex.__heap_base?.value)) {
      throw new Error("clever-pq: Wasm module must export `memory` and `__heap_base`");
    }
    this.memory = ex.memory;
    this.base = Math.ceil(ex.__heap_base.value / 16) * 16;
    this.top = this.base;
  }
  alloc(len) {
    const ptr = Math.ceil(this.top / 16) * 16;
    this.top = ptr + Math.max(1, len);
    const need = this.top - this.memory.buffer.byteLength;
    if (need > 0) this.memory.grow(Math.ceil(need / 65536));
    return ptr;
  }
  put(b) {
    const ptr = this.alloc(b.length);
    this.view(ptr, b.length).set(b);
    return ptr;
  }
  // memory.grow detaches old views: always take a fresh one at the point of use.
  view(ptr, len) {
    return new Uint8Array(this.memory.buffer, ptr, len);
  }
  take(ptr, len) {
    return this.view(ptr, len).slice();
  }
  run(fn) {
    try {
      return fn(this);
    } finally {
      this.view(this.base, this.top - this.base).fill(0);
      this.top = this.base;
    }
  }
}

function exportsFor(ex, prefix, sets, ops) {
  const out = sets.map(s => Object.fromEntries(ops.map(op => [op, ex[`${prefix}${s.tag}_${op}`]])));
  const present = out.every(f => ops.every(op => typeof f[op] === "function"));
  return present ? out : null;
}

const SIGN_INTERNAL = 0, SIGN_PURE = 1, SIGN_HARDENED = 2, SIGN_PREHASH = 3;

/** A loaded clever-pq instance. */
export class CleverPQ {
  constructor(ex, random) {
    this._arena = new Arena(ex);
    this._random = random;
    const slh = exportsFor(ex, "pq_slhdsa_", SLH_SETS, SLH_OPS);
    const kem = exportsFor(ex, "pq_mlkem", MLKEM_SETS, MLKEM_OPS);
    const dsa = exportsFor(ex, "pq_mldsa", MLDSA_SETS, MLDSA_OPS);
    /** Families exported by this Wasm build: subset of "slh_dsa", "ml_kem", "ml_dsa". */
    this.families = new Set([slh && "slh_dsa", kem && "ml_kem", dsa && "ml_dsa"].filter(Boolean));
    this._slh = slh ? SLH_SETS.map((s, i) => new SlhDsa(this, s, slh[i])) : [];
    this._kem = kem ? MLKEM_SETS.map((s, i) => new MlKem(this, s, kem[i])) : [];
    this._dsa = dsa ? MLDSA_SETS.map((s, i) => new MlDsa(this, s, dsa[i])) : [];
  }

  _randomBytes(n) {
    if (!this._random) throw new CleverPQError("NO_RNG", "no crypto.getRandomValues available");
    return this._random(new Uint8Array(n));
  }

  _require(family, what) {
    if (!this.families.has(family)) {
      throw new CleverPQError("UNAVAILABLE", `${what} is not exported by this Wasm build ` +
        `(it has: ${[...this.families].join(", ") || "nothing"})`);
    }
  }

  /** All 12 SLH-DSA parameter sets. */
  get slhDsaParams() { return [...this._slh]; }

  /** Looks up an SLH-DSA set: "SLH-DSA-SHA2-128s", "sha2_128s", "SHAKE-256F", ... */
  slhDsa(name) {
    this._require("slh_dsa", "SLH-DSA");
    const key = String(name).trim().toLowerCase().replaceAll("-", "_").replace(/^slh_dsa_/, "");
    const p = this._slh.find(s => s.tag === key);
    if (!p) throw new CleverPQError("UNKNOWN_PARAM", `unknown SLH-DSA parameter set ${name}`);
    return p;
  }

  /** "ML-KEM-768" / 768 or "ML-KEM-1024" / 1024. */
  mlKem(name) {
    this._require("ml_kem", "ML-KEM");
    const p = this._kem.find(s => s.name === String(name).toUpperCase() || s.tag === String(name));
    if (!p) throw new CleverPQError("UNKNOWN_PARAM", `unknown ML-KEM parameter set ${name}`);
    return p;
  }

  /** "ML-DSA-44" / 44, "ML-DSA-65" / 65 or "ML-DSA-87" / 87. */
  mlDsa(name) {
    this._require("ml_dsa", "ML-DSA");
    const p = this._dsa.find(s => s.name === String(name).toUpperCase() || s.tag === String(name));
    if (!p) throw new CleverPQError("UNKNOWN_PARAM", `unknown ML-DSA parameter set ${name}`);
    return p;
  }
}

// ------------------------------------------------------------------ SLH-DSA

/** One SLH-DSA parameter set. */
export class SlhDsa {
  constructor(pq, set, fns) {
    this._pq = pq;
    this._f = fns;
    this.name = set.name;
    this.tag = set.tag;
    this.n = set.n;
    this.publicKeySize = 2 * set.n;
    this.secretKeySize = 4 * set.n;
    this.signatureSize = set.sig;
    Object.freeze(this);
  }

  /** FIPS 205 Algorithm 18. */
  keygenInternal(skSeed, skPrf, pkSeed) {
    const n = this.n;
    const a = exact(skSeed, n, "SK.seed"), b = exact(skPrf, n, "SK.prf"), c = exact(pkSeed, n, "PK.seed");
    return this._pq._arena.run(m => {
      const pk = m.alloc(2 * n), sk = m.alloc(4 * n);
      this._f.keygen_internal(pk, sk, m.put(a), m.put(b), m.put(c));
      return { publicKey: m.take(pk, 2 * n), secretKey: m.take(sk, 4 * n) };
    });
  }

  /** FIPS 205 Algorithm 21 with crypto.getRandomValues. */
  keygen() {
    const n = this.n, seed = this._pq._randomBytes(3 * n);
    try {
      return this.keygenInternal(seed.subarray(0, n), seed.subarray(n, 2 * n), seed.subarray(2 * n));
    } finally {
      seed.fill(0);
    }
  }

  _sign(mode, secretKey, message, opts, ph = 0) {
    const sk = exact(secretKey, this.secretKeySize, "secret key");
    const msg = bytes(message, "message");
    const ctx = mode === SIGN_INTERNAL ? new Uint8Array(0) : context(opts);
    let rnd, hedged = true, generated = false;
    if (opts?.deterministic) {
      if (opts.addrnd) throw new TypeError("pass either deterministic or addrnd, not both");
      rnd = new Uint8Array(this.n);
      hedged = false;
    } else if (opts?.addrnd) {
      rnd = exact(opts.addrnd, this.n, "addrnd");
    } else {
      rnd = this._pq._randomBytes(this.n);
      generated = true;
    }
    try {
      return this._signWith(mode, sk, msg, ctx, rnd, hedged, ph);
    } finally {
      if (generated) rnd.fill(0);
    }
  }

  _signWith(mode, sk, msg, ctx, rnd, hedged, ph) {
    return this._pq._arena.run(m => {
      const sig = m.alloc(this.signatureSize);
      const skp = m.put(sk), mp = m.put(msg), cp = m.put(ctx), rp = m.put(rnd);
      const ml = BigInt(msg.length), cl = BigInt(ctx.length), h = hedged ? 1 : 0;
      let ok = 1;
      switch (mode) {
        case SIGN_INTERNAL: this._f.sign_internal(sig, skp, mp, ml, rp, h); break;
        case SIGN_PURE: ok = this._f.sign(sig, skp, mp, ml, cp, cl, rp, h); break;
        case SIGN_HARDENED: ok = this._f.sign_hardened(sig, skp, mp, ml, cp, cl, rp, h); break;
        default: ok = this._f.sign_prehash(sig, skp, mp, ml, cp, cl, ph, rp, h);
      }
      if (!ok) {
        throw mode === SIGN_HARDENED
          ? new CleverPQError("FAULT_DETECTED", `${this.name}: fault detected while signing`)
          : new CleverPQError("SIGNING_FAILED", `${this.name}: signing failed`);
      }
      return m.take(sig, this.signatureSize);
    });
  }

  /** FIPS 205 Algorithm 22 (pure). opts: { context, deterministic, addrnd }. Hedged by default. */
  sign(secretKey, message, opts) { return this._sign(SIGN_PURE, secretKey, message, opts); }

  /** Like sign(), but recomputes and verifies before releasing; throws FAULT_DETECTED otherwise. */
  signHardened(secretKey, message, opts) { return this._sign(SIGN_HARDENED, secretKey, message, opts); }

  /** FIPS 205 Algorithm 19 over the raw message. opts: { deterministic, addrnd }. */
  signInternal(secretKey, message, opts) { return this._sign(SIGN_INTERNAL, secretKey, message, opts); }

  /** FIPS 205 Algorithm 23 (HashSLH-DSA); `message` is the raw message. */
  signPrehash(secretKey, message, preHash, opts) {
    return this._sign(SIGN_PREHASH, secretKey, message, opts, parsePreHash(preHash));
  }

  _verify(mode, publicKey, message, signature, opts, ph = 0) {
    const pk = bytes(publicKey, "public key"), sig = bytes(signature, "signature");
    const msg = bytes(message, "message");
    const ctx = bytes(opts?.context ?? new Uint8Array(0), "context");
    if (pk.length !== this.publicKeySize || sig.length !== this.signatureSize || ctx.length > 255) {
      return false;
    }
    return this._pq._arena.run(m => {
      const pkp = m.put(pk), mp = m.put(msg), cp = m.put(ctx), sp = m.put(sig);
      const ml = BigInt(msg.length), cl = BigInt(ctx.length);
      switch (mode) {
        case SIGN_INTERNAL: return this._f.verify_internal(pkp, mp, ml, sp) === 1;
        case SIGN_PURE: return this._f.verify(pkp, mp, ml, cp, cl, sp) === 1;
        default: return this._f.verify_prehash(pkp, mp, ml, cp, cl, ph, sp) === 1;
      }
    });
  }

  /** FIPS 205 Algorithm 24. opts: { context }. False for any invalid or malformed input. */
  verify(publicKey, message, signature, opts) {
    return this._verify(SIGN_PURE, publicKey, message, signature, opts);
  }

  /** FIPS 205 Algorithm 20 over the raw message. */
  verifyInternal(publicKey, message, signature) {
    return this._verify(SIGN_INTERNAL, publicKey, message, signature);
  }

  /** FIPS 205 Algorithm 25 (HashSLH-DSA). */
  verifyPrehash(publicKey, message, signature, preHash, opts) {
    let ph;
    try { ph = parsePreHash(preHash); } catch { return false; }
    return this._verify(SIGN_PREHASH, publicKey, message, signature, opts, ph);
  }
}

// ------------------------------------------------------------------ ML-KEM

/** An ML-KEM parameter set. */
export class MlKem {
  constructor(pq, set, fns) {
    this._pq = pq;
    this._f = fns;
    this.name = set.name;
    this.tag = set.tag;
    this.encapsulationKeySize = set.ek;
    this.decapsulationKeySize = set.dk;
    this.ciphertextSize = set.ct;
    this.sharedSecretSize = 32;
    Object.freeze(this);
  }

  /** FIPS 203 Algorithm 16 from 32-byte seeds d and z. */
  keygenInternal(d, z) {
    const db = exact(d, 32, "d"), zb = exact(z, 32, "z");
    return this._pq._arena.run(m => {
      const ek = m.alloc(this.encapsulationKeySize), dk = m.alloc(this.decapsulationKeySize);
      this._f.keygen_internal(ek, dk, m.put(db), m.put(zb));
      return {
        encapsulationKey: m.take(ek, this.encapsulationKeySize),
        decapsulationKey: m.take(dk, this.decapsulationKeySize),
      };
    });
  }

  /** FIPS 203 Algorithm 19. */
  keygen() {
    const seed = this._pq._randomBytes(64);
    try { return this.keygenInternal(seed.subarray(0, 32), seed.subarray(32)); } finally { seed.fill(0); }
  }

  /** FIPS 203 section 7.2 input check. */
  checkEncapsulationKey(ek) {
    const b = bytes(ek, "encapsulation key");
    return b.length === this.encapsulationKeySize && this._pq._arena.run(m => this._f.check_ek(m.put(b)) === 1);
  }

  /** FIPS 203 section 7.3 input check. */
  checkDecapsulationKey(dk) {
    const b = bytes(dk, "decapsulation key");
    return b.length === this.decapsulationKeySize && this._pq._arena.run(m => this._f.check_dk(m.put(b)) === 1);
  }

  /** FIPS 203 Algorithm 17 with explicit 32-byte m (after the 7.2 check). */
  encapsulateInternal(ek, m32) {
    const ekb = exact(ek, this.encapsulationKeySize, "encapsulation key"), mb = exact(m32, 32, "m");
    if (!this.checkEncapsulationKey(ekb)) throw new CleverPQError("INVALID_KEY", `${this.name}: invalid encapsulation key`);
    return this._pq._arena.run(m => {
      const ct = m.alloc(this.ciphertextSize), ss = m.alloc(32);
      this._f.encaps_internal(ct, ss, m.put(ekb), m.put(mb));
      return { ciphertext: m.take(ct, this.ciphertextSize), sharedSecret: m.take(ss, 32) };
    });
  }

  /** FIPS 203 Algorithm 20. */
  encapsulate(ek) {
    const r = this._pq._randomBytes(32);
    try { return this.encapsulateInternal(ek, r); } finally { r.fill(0); }
  }

  /** FIPS 203 Algorithm 21 (after the 7.3 check). Tampered ciphertexts yield the implicit-rejection secret. */
  decapsulate(dk, ct) {
    const dkb = exact(dk, this.decapsulationKeySize, "decapsulation key");
    const ctb = exact(ct, this.ciphertextSize, "ciphertext");
    if (!this.checkDecapsulationKey(dkb)) throw new CleverPQError("INVALID_KEY", `${this.name}: invalid decapsulation key`);
    return this._pq._arena.run(m => {
      const ss = m.alloc(32);
      this._f.decaps(ss, m.put(dkb), m.put(ctb));
      return m.take(ss, 32);
    });
  }
}

// ------------------------------------------------------------------ ML-DSA

const DSA_INTERNAL = 0, DSA_PURE = 1, DSA_MU = 2;

/** An ML-DSA parameter set. */
export class MlDsa {
  constructor(pq, set, fns) {
    this._pq = pq;
    this._f = fns;
    this.name = set.name;
    this.tag = set.tag;
    this.publicKeySize = set.pk;
    this.secretKeySize = set.sk;
    this.signatureSize = set.sig;
    Object.freeze(this);
  }

  /** FIPS 204 Algorithm 6 from the 32-byte seed xi. */
  keygenInternal(xi) {
    const x = exact(xi, 32, "xi");
    return this._pq._arena.run(m => {
      const pk = m.alloc(this.publicKeySize), sk = m.alloc(this.secretKeySize);
      this._f.keygen_internal(pk, sk, m.put(x));
      return { publicKey: m.take(pk, this.publicKeySize), secretKey: m.take(sk, this.secretKeySize) };
    });
  }

  /** FIPS 204 Algorithm 1. */
  keygen() {
    const xi = this._pq._randomBytes(32);
    try { return this.keygenInternal(xi); } finally { xi.fill(0); }
  }

  _sign(mode, secretKey, message, opts) {
    const sk = exact(secretKey, this.secretKeySize, "secret key");
    const msg = mode === DSA_MU ? exact(message, 64, "mu") : bytes(message, "message");
    const ctx = mode === DSA_PURE ? context(opts) : new Uint8Array(0);
    let rnd;
    if (opts?.deterministic) {
      if (opts.rnd) throw new TypeError("pass either deterministic or rnd, not both");
      rnd = new Uint8Array(32);
    } else {
      rnd = opts?.rnd ? exact(opts.rnd, 32, "rnd") : this._pq._randomBytes(32);
    }
    try {
      return this._signWith(mode, sk, msg, ctx, rnd);
    } finally {
      if (!opts?.rnd) rnd.fill(0);
    }
  }

  _signWith(mode, sk, msg, ctx, rnd) {
    return this._pq._arena.run(m => {
      const sig = m.alloc(this.signatureSize);
      const skp = m.put(sk), mp = m.put(msg), cp = m.put(ctx), rp = m.put(rnd);
      const ok = mode === DSA_INTERNAL ? this._f.sign_internal(sig, skp, mp, BigInt(msg.length), rp)
        : mode === DSA_PURE ? this._f.sign(sig, skp, mp, BigInt(msg.length), cp, BigInt(ctx.length), rp)
          : this._f.sign_mu(sig, skp, mp, rp);
      if (!ok) throw new CleverPQError("SIGNING_FAILED", `${this.name}: signing failed`);
      return m.take(sig, this.signatureSize);
    });
  }

  /** FIPS 204 Algorithm 2. opts: { context, deterministic, rnd }. Hedged by default. */
  sign(secretKey, message, opts) { return this._sign(DSA_PURE, secretKey, message, opts); }

  /** FIPS 204 Algorithm 7 over the raw message. */
  signInternal(secretKey, message, opts) { return this._sign(DSA_INTERNAL, secretKey, message, opts); }

  /** Signs an externally computed 64-byte mu. */
  signMu(secretKey, mu, opts) { return this._sign(DSA_MU, secretKey, mu, opts); }

  _verify(mode, publicKey, message, signature, opts) {
    const pk = bytes(publicKey, "public key"), sig = bytes(signature, "signature");
    const msg = bytes(message, "message");
    const ctx = bytes(opts?.context ?? new Uint8Array(0), "context");
    if (pk.length !== this.publicKeySize || sig.length !== this.signatureSize || ctx.length > 255 ||
        (mode === DSA_MU && msg.length !== 64)) return false;
    return this._pq._arena.run(m => {
      const pkp = m.put(pk), mp = m.put(msg), cp = m.put(ctx), sp = m.put(sig);
      const r = mode === DSA_INTERNAL ? this._f.verify_internal(pkp, mp, BigInt(msg.length), sp)
        : mode === DSA_PURE ? this._f.verify(pkp, mp, BigInt(msg.length), cp, BigInt(ctx.length), sp)
          : this._f.verify_mu(pkp, mp, sp);
      return r === 1;
    });
  }

  /** FIPS 204 Algorithm 3. opts: { context }. */
  verify(publicKey, message, signature, opts) { return this._verify(DSA_PURE, publicKey, message, signature, opts); }

  /** FIPS 204 Algorithm 8 over the raw message. */
  verifyInternal(publicKey, message, signature) { return this._verify(DSA_INTERNAL, publicKey, message, signature); }

  /** Verifies a signature over an external 64-byte mu. */
  verifyMu(publicKey, mu, signature) { return this._verify(DSA_MU, publicKey, mu, signature); }
}
