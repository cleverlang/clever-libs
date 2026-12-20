// SLH-DSA round trip + tamper rejection for all 12 parameter sets.
// The "f" sets (fast signing) additionally run the extended checks; in Wasm an "s"-set
// signature takes ~2 s, so those sets run the core suite only (ACVP covers them byte-exactly).
import { describe, it } from "node:test";
import assert from "node:assert/strict";
import { CleverPQError, PreHash } from "../index.mjs";
import { pq, flip, utf8 } from "../support/testkit.mjs";

const skip = !pq.families.has("slh_dsa") && "SLH-DSA not exported by this Wasm build";
const msg = utf8("clever-pq wasm binding"), ctx = utf8("ctx");
const code = c => e => e instanceof CleverPQError && e.code === c;

describe("SLH-DSA", { skip }, () => {
  it("exposes all 12 parameter sets", () => {
    assert.equal(pq.slhDsaParams.length, 12);
    assert.equal(pq.slhDsa("SLH-DSA-SHAKE-256f").tag, "shake_256f");
    assert.equal(pq.slhDsa("sha2_128s").name, "SLH-DSA-SHA2-128s");
    assert.throws(() => pq.slhDsa("sha2_512s"), code("UNKNOWN_PARAM"));
  });

  for (const [i, p] of (skip ? [] : pq.slhDsaParams).entries()) {
    it(`${p.name}: round trip + tamper rejection`, () => {
      const { publicKey: pk, secretKey: sk } = p.keygen();
      assert.equal(pk.length, p.publicKeySize);
      assert.deepEqual(sk.subarray(2 * p.n), pk);

      const sig = p.sign(sk, msg, { context: ctx }); // hedged, crypto.getRandomValues
      assert.equal(sig.length, p.signatureSize);
      assert.ok(p.verify(pk, msg, sig, { context: ctx }));

      assert.ok(!p.verify(pk, utf8("clever-pq wasm bindinG"), sig, { context: ctx }), "message");
      assert.ok(!p.verify(pk, msg, sig, { context: utf8("ctX") }), "context");
      assert.ok(!p.verify(pk, msg, sig), "missing context");
      assert.ok(!p.verify(flip(pk, 0), msg, sig, { context: ctx }), "PK.seed");
      assert.ok(!p.verify(flip(pk, pk.length - 1), msg, sig, { context: ctx }), "PK.root");
      for (const j of [0, p.n, sig.length >> 1, sig.length - 1]) {
        assert.ok(!p.verify(pk, msg, flip(sig, j), { context: ctx }), `signature byte ${j}`);
      }
      assert.ok(!p.verify(pk, msg, sig.subarray(1), { context: ctx }), "short signature");
      assert.ok(!p.verify(pk, msg, new Uint8Array([...sig, 0]), { context: ctx }), "long signature");
      assert.ok(!p.verify(pk.subarray(1), msg, sig, { context: ctx }), "short public key");
      assert.ok(!p.verify(pk, msg, sig, { context: new Uint8Array(256) }), "256-byte context");
      assert.ok(!p.verifyInternal(pk, msg, sig), "pure signature as internal");
      assert.ok(!p.verifyPrehash(pk, msg, sig, PreHash.SHA2_256, { context: ctx }), "pure as prehash");

      // Input validation never reaches the Wasm module.
      assert.throws(() => p.sign(sk, msg, { context: new Uint8Array(256) }), code("CONTEXT_TOO_LONG"));
      assert.throws(() => p.sign(sk.subarray(1), msg), code("INVALID_LENGTH"));
      assert.throws(() => p.sign(sk, msg, { addrnd: new Uint8Array(p.n - 1) }), code("INVALID_LENGTH"));
      assert.throws(() => p.signPrehash(sk, msg, 13), code("UNKNOWN_PREHASH"));
      assert.throws(() => p.sign(sk, "not bytes"), TypeError);
    });

    if (!p.tag.endsWith("f")) continue;

    it(`${p.name}: deterministic, hardened, internal, pre-hash, edge cases`, () => {
      const { publicKey: pk, secretKey: sk } = p.keygen();
      const d = p.sign(sk, msg, { context: ctx, deterministic: true });
      assert.deepEqual(p.sign(sk, msg, { context: ctx, deterministic: true }), d);
      assert.ok(p.verify(pk, msg, d, { context: ctx }));

      const addrnd = new Uint8Array(p.n).fill(0xa5);
      const h = p.sign(sk, msg, { context: ctx, addrnd });
      assert.notDeepEqual(h, d);
      assert.deepEqual(p.signHardened(sk, msg, { context: ctx, addrnd }), h);
      assert.throws(() => p.signHardened(flip(sk, sk.length - 1), msg, { deterministic: true }),
        code("FAULT_DETECTED"));

      const s = p.signInternal(sk, msg);
      assert.ok(p.verifyInternal(pk, msg, s));
      assert.ok(!p.verify(pk, msg, s));

      const ph = (i % 12) + 1, other = (ph % 12) + 1;
      const ps = p.signPrehash(sk, msg, ph, { context: ctx });
      assert.ok(p.verifyPrehash(pk, msg, ps, ph, { context: ctx }));
      assert.ok(!p.verifyPrehash(pk, msg, ps, other, { context: ctx }));
      assert.ok(!p.verify(pk, msg, ps, { context: ctx }));

      const e = p.sign(sk, new Uint8Array(0), { deterministic: true });
      assert.ok(p.verify(pk, new ArrayBuffer(0), e));
      const big = new Uint8Array(255).fill(0x5a);
      assert.ok(p.verify(pk, msg, p.sign(sk, msg, { context: big }), { context: big }));
      const large = new Uint8Array(1 << 20).fill(7); // forces memory.grow
      assert.ok(p.verify(Buffer.from(pk), large, p.sign(sk, large)));
    });
  }

  it("signs with every pre-hash function", { skip }, () => {
    const p = pq.slhDsa("sha2_128f");
    const { publicKey, secretKey } = p.keygen();
    for (const name of Object.keys(PreHash)) {
      const sig = p.signPrehash(secretKey, msg, name);
      assert.ok(p.verifyPrehash(publicKey, msg, sig, PreHash[name]), name);
    }
  });
});
