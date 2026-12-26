// Type definitions for clever-pq (WebAssembly build).

export type Bytes = Uint8Array | ArrayBuffer | ArrayBufferView;
export type Family = "slh_dsa" | "ml_kem" | "ml_dsa";

/** HashSLH-DSA pre-hash functions; values are the C ABI `ph_id`. */
export declare const PreHash: Readonly<{
  SHA2_256: 1; SHA2_512: 2; SHAKE_128: 3; SHAKE_256: 4; SHA2_224: 5; SHA2_384: 6;
  SHA2_512_224: 7; SHA2_512_256: 8; SHA3_224: 9; SHA3_256: 10; SHA3_384: 11; SHA3_512: 12;
}>;
/** A `PreHash` value (1..12), a `PreHash` key ("SHA2_512_256") or an ACVP name ("SHA2-512/256"). */
export type PreHashLike = (typeof PreHash)[keyof typeof PreHash] | keyof typeof PreHash | string;

export type CleverPQErrorCode =
  | "INVALID_LENGTH" | "CONTEXT_TOO_LONG" | "FAULT_DETECTED" | "SIGNING_FAILED" | "INVALID_KEY"
  | "UNKNOWN_PARAM" | "UNKNOWN_PREHASH" | "UNAVAILABLE" | "NO_RNG";

export declare class CleverPQError extends Error {
  readonly code: CleverPQErrorCode;
}

/**
 * Instantiates clever-pq. Without `source`: `$CLEVER_PQ_WASM` (Node/Deno/Bun), then the packaged
 * `clever_pq.llvm.wasm` or `dist/pq.wasm`, then a repository checkout's `out/dist/` and `out/ffi/`.
 */
export declare function load(
  source?: WebAssembly.Module | Bytes | Response | PromiseLike<Response> | URL | string,
): Promise<CleverPQ>;

export interface KeyPair {
  publicKey: Uint8Array;
  secretKey: Uint8Array;
}

export interface SlhDsaSignOptions {
  /** Context string, at most 255 bytes (not used by `signInternal`). */
  context?: Bytes;
  /** FIPS 205 deterministic variant (`opt_rand = PK.seed`). */
  deterministic?: boolean;
  /** Explicit `n`-byte `opt_rand`. Default: fresh `crypto.getRandomValues` bytes. */
  addrnd?: Bytes;
}

export interface ContextOptions {
  context?: Bytes;
}

export declare class CleverPQ {
  /** Algorithm families exported by the loaded Wasm build. */
  readonly families: ReadonlySet<Family>;
  /** All 12 SLH-DSA parameter sets. */
  readonly slhDsaParams: SlhDsa[];
  /** "SLH-DSA-SHA2-128s", "sha2_128s", "SHAKE-256F", ... */
  slhDsa(name: string): SlhDsa;
  mlKem(name: "ML-KEM-768" | "ML-KEM-1024" | 768 | 1024 | string): MlKem;
  mlDsa(name: "ML-DSA-44" | "ML-DSA-65" | "ML-DSA-87" | 44 | 65 | 87 | string): MlDsa;
}

export declare class SlhDsa {
  readonly name: string;
  readonly tag: string;
  readonly n: 16 | 24 | 32;
  readonly publicKeySize: number;
  readonly secretKeySize: number;
  readonly signatureSize: number;
  /** FIPS 205 Algorithm 18. */
  keygenInternal(skSeed: Bytes, skPrf: Bytes, pkSeed: Bytes): KeyPair;
  /** FIPS 205 Algorithm 21 with crypto.getRandomValues. */
  keygen(): KeyPair;
  /** FIPS 205 Algorithm 22 (pure SLH-DSA). Hedged by default. */
  sign(secretKey: Bytes, message: Bytes, opts?: SlhDsaSignOptions): Uint8Array;
  /** `sign` with fault detection; throws `FAULT_DETECTED` instead of releasing a bad signature. */
  signHardened(secretKey: Bytes, message: Bytes, opts?: SlhDsaSignOptions): Uint8Array;
  /** FIPS 205 Algorithm 19 over the raw message. */
  signInternal(secretKey: Bytes, message: Bytes, opts?: Omit<SlhDsaSignOptions, "context">): Uint8Array;
  /** FIPS 205 Algorithm 23 (HashSLH-DSA); `message` is the raw message. */
  signPrehash(secretKey: Bytes, message: Bytes, preHash: PreHashLike, opts?: SlhDsaSignOptions): Uint8Array;
  /** FIPS 205 Algorithm 24. `false` for any invalid or malformed input. */
  verify(publicKey: Bytes, message: Bytes, signature: Bytes, opts?: ContextOptions): boolean;
  /** FIPS 205 Algorithm 20. */
  verifyInternal(publicKey: Bytes, message: Bytes, signature: Bytes): boolean;
  /** FIPS 205 Algorithm 25. */
  verifyPrehash(publicKey: Bytes, message: Bytes, signature: Bytes, preHash: PreHashLike, opts?: ContextOptions): boolean;
}

export interface MlKemKeyPair {
  encapsulationKey: Uint8Array;
  decapsulationKey: Uint8Array;
}

export interface Encapsulation {
  ciphertext: Uint8Array;
  sharedSecret: Uint8Array;
}

export declare class MlKem {
  readonly name: string;
  readonly tag: "768" | "1024";
  readonly encapsulationKeySize: number;
  readonly decapsulationKeySize: number;
  readonly ciphertextSize: number;
  readonly sharedSecretSize: 32;
  keygenInternal(d: Bytes, z: Bytes): MlKemKeyPair;
  keygen(): MlKemKeyPair;
  checkEncapsulationKey(ek: Bytes): boolean;
  checkDecapsulationKey(dk: Bytes): boolean;
  encapsulateInternal(ek: Bytes, m: Bytes): Encapsulation;
  encapsulate(ek: Bytes): Encapsulation;
  decapsulate(dk: Bytes, ciphertext: Bytes): Uint8Array;
}

export interface MlDsaSignOptions {
  context?: Bytes;
  /** FIPS 204 deterministic variant (`rnd = 0^32`). */
  deterministic?: boolean;
  /** Explicit 32-byte `rnd`. Default: fresh `crypto.getRandomValues` bytes. */
  rnd?: Bytes;
}

export declare class MlDsa {
  readonly name: string;
  readonly tag: "44" | "65" | "87";
  readonly publicKeySize: number;
  readonly secretKeySize: number;
  readonly signatureSize: number;
  keygenInternal(xi: Bytes): KeyPair;
  keygen(): KeyPair;
  sign(secretKey: Bytes, message: Bytes, opts?: MlDsaSignOptions): Uint8Array;
  signInternal(secretKey: Bytes, message: Bytes, opts?: Omit<MlDsaSignOptions, "context">): Uint8Array;
  signMu(secretKey: Bytes, mu: Bytes, opts?: Omit<MlDsaSignOptions, "context">): Uint8Array;
  verify(publicKey: Bytes, message: Bytes, signature: Bytes, opts?: ContextOptions): boolean;
  verifyInternal(publicKey: Bytes, message: Bytes, signature: Bytes): boolean;
  verifyMu(publicKey: Bytes, mu: Bytes, signature: Bytes): boolean;
}
