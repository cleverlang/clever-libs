# clever-pq (JavaScript / TypeScript)

**clever-pq** in WebAssembly: formally verified, constant-time FIPS 205 **SLH-DSA** (all 12
parameter sets), FIPS 203 **ML-KEM** (768/1024) and FIPS 204 **ML-DSA** (44/65/87).

It is one zero-dependency ES module (`index.mjs`) with full TypeScript types (`index.d.ts`).
It loads `clever_pq.llvm.wasm` directly with `WebAssembly.instantiate`. The module imports
nothing and needs no Emscripten glue or WASI, so it runs unchanged in **Node.js ≥ 18, Deno, Bun
and browsers**.

```js
import { load, PreHash } from "clever-pq";

const pq = await load();
const slh = pq.slhDsa("SLH-DSA-SHA2-128f");          // or "sha2_128f"; pq.slhDsaParams = all 12
const { publicKey, secretKey } = slh.keygen();       // crypto.getRandomValues
const sig = slh.sign(secretKey, msg, { context });   // hedged with crypto.getRandomValues
slh.verify(publicKey, msg, sig, { context });        // true

slh.sign(secretKey, msg, { deterministic: true });   // opt_rand = PK.seed
slh.sign(secretKey, msg, { addrnd });                // explicit n-byte opt_rand
slh.signHardened(secretKey, msg);                    // fault-checked; throws code FAULT_DETECTED
const ph = slh.signPrehash(secretKey, msg, PreHash.SHA2_256);   // or "SHA2-256", or 1
slh.verifyPrehash(publicKey, msg, ph, "SHA2-256");
slh.signInternal(secretKey, msg); slh.verifyInternal(publicKey, msg, sig);
slh.keygenInternal(skSeed, skPrf, pkSeed);

const kem = pq.mlKem(768);
const { encapsulationKey, decapsulationKey } = kem.keygen();
const { ciphertext, sharedSecret } = kem.encapsulate(encapsulationKey);
kem.decapsulate(decapsulationKey, ciphertext);       // == sharedSecret

const dsa = pq.mlDsa(65);
const kp = dsa.keygen();
dsa.verify(kp.publicKey, msg, dsa.sign(kp.secretKey, msg));
```

## Loading the module

`load(source?)` accepts a `WebAssembly.Module`, bytes, a `Response` (or a promise of one), a
`URL`, or a path. Without an argument it tries, in order:

1. `$CLEVER_PQ_WASM` (Node, Bun, and Deno with `--allow-env`)
2. `./clever_pq.llvm.wasm` next to `index.mjs` (copied in by `npm pack`)
3. `./dist/pq.wasm`, in packages `tools/ffi/ship.py` builds
4. in a repository checkout, `crypto/pq/out/dist/clever_pq.llvm.wasm` (`tools/dist.sh`), then
   `crypto/pq/out/ffi/pq/wasm/pq.wasm` (`tools/ffi.sh`)

Browsers fetch relative to `import.meta.url`, or you can pass `load(fetch("/clever_pq.llvm.wasm"))`.
The browser loading paths (`Response`, promise of `Response`, `WebAssembly.Module`, bytes) have been
tested under Node, Deno and Bun, but not yet in a real browser.

## Behaviour

- Inputs are `Uint8Array`, `ArrayBuffer` or any `ArrayBufferView` (including `Buffer`).
- Lengths, contexts and pre-hash ids are checked in JS before the Wasm call. Failures throw a
  `CleverPQError` with a `code`: `INVALID_LENGTH`, `CONTEXT_TOO_LONG`, `FAULT_DETECTED`, ...
- `verify*` never throws on malformed input; it returns `false`.
- Scratch memory is caller-owned linear memory above `__heap_base`. It is **zeroed after every
  call**, so secret keys and randomness don't linger in the Wasm heap.
- `pq.families` lists what the loaded Wasm build exports. Calling a missing family throws
  `UNAVAILABLE`.

## Testing

```sh
node --test  # SLH-DSA, ML-KEM and ML-DSA
```

`npm test` runs `node --test "test/*.test.mjs"`, and the test files run in parallel processes.

- All 12 SLH-DSA sets get round trip and tamper rejection (message, context, public key,
  signature bytes, lengths) plus input validation.
- The `f` sets also check deterministic, hedged and hardened signing (including the fault
  path), the internal interface, pre-hash, empty and 255-byte contexts, and a 1 MiB message that
  grows memory.
- ACVP: every keyGen and sigVer case for all 12 sets, plus sigGen (one per test group for the
  `f` sets, one deterministic case for the `s` sets, which take about 2 s per signature in Wasm).
- Vectors come from `<repo>/tests/vectors`; override with `CLEVER_PQ_VECTORS`.
