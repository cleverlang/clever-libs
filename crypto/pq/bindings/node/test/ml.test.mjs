// ML-KEM / ML-DSA round trip, tamper rejection and ACVP keyGen / encapsulation checks.
import { describe, it } from "node:test";
import assert from "node:assert/strict";
import { CleverPQError } from "../index.mjs";
import { pq, vectors, hex, flip, utf8 } from "../support/testkit.mjs";

const code = c => e => e instanceof CleverPQError && e.code === c;
const toHex = b => Buffer.from(b).toString("hex");

describe("ML-KEM", { skip: !pq.families.has("ml_kem") && "ML-KEM not exported by this Wasm build" }, () => {
  for (const tag of [768, 1024]) {
    it(`ML-KEM-${tag}`, () => {
      const p = pq.mlKem(tag);
      const { encapsulationKey: ek, decapsulationKey: dk } = p.keygen();
      const { ciphertext: ct, sharedSecret: ss } = p.encapsulate(ek);
      assert.deepEqual(p.decapsulate(dk, ct), ss);
      assert.notDeepEqual(p.decapsulate(dk, flip(ct, 0)), ss);
      assert.throws(() => p.encapsulate(new Uint8Array(ek.length).fill(0xff)), code("INVALID_KEY"));
      assert.throws(() => p.decapsulate(dk, ct.subarray(1)), code("INVALID_LENGTH"));
      for (const v of vectors(`mlkem${tag}_keygen.vec`) ?? []) {
        const k = p.keygenInternal(hex(v.d), hex(v.z));
        assert.equal(toHex(k.encapsulationKey), v.ek);
        assert.equal(toHex(k.decapsulationKey), v.dk);
      }
      for (const v of (vectors(`mlkem${tag}_encapdecap.vec`) ?? []).filter(v => v.function === "encapsulation")) {
        const r = p.encapsulateInternal(hex(v.ek), hex(v.m));
        assert.equal(toHex(r.ciphertext), v.c);
        assert.equal(toHex(r.sharedSecret), v.k);
      }
    });
  }
});

describe("ML-DSA", { skip: !pq.families.has("ml_dsa") && "ML-DSA not exported by this Wasm build" }, () => {
  for (const tag of [44, 65, 87]) {
    it(`ML-DSA-${tag}`, () => {
      const p = pq.mlDsa(tag), msg = utf8("msg"), ctx = utf8("ctx");
      const { publicKey: pk, secretKey: sk } = p.keygen();
      const sig = p.sign(sk, msg, { context: ctx });
      assert.ok(p.verify(pk, msg, sig, { context: ctx }));
      assert.ok(!p.verify(pk, utf8("msG"), sig, { context: ctx }));
      assert.ok(!p.verify(pk, msg, sig));
      assert.ok(!p.verify(pk, msg, flip(sig, 5), { context: ctx }));
      assert.ok(!p.verify(pk, msg, sig.subarray(1), { context: ctx }));
      const d = p.sign(sk, new Uint8Array(0), { deterministic: true });
      assert.deepEqual(p.sign(sk, new Uint8Array(0), { deterministic: true }), d);
      assert.ok(p.verifyInternal(pk, msg, p.signInternal(sk, msg)));
      const mu = new Uint8Array(64).fill(7);
      assert.ok(p.verifyMu(pk, mu, p.signMu(sk, mu)));
      assert.throws(() => p.sign(sk, msg, { context: new Uint8Array(256) }), code("CONTEXT_TOO_LONG"));
      for (const v of vectors(`mldsa${tag}_keygen.vec`) ?? []) {
        const k = p.keygenInternal(hex(v.seed));
        assert.equal(toHex(k.publicKey), v.pk);
        assert.equal(toHex(k.secretKey), v.sk);
      }
    });
  }
});

describe("availability", () => {
  it("reports missing families clearly", () => {
    assert.ok(pq.families.size > 0);
    if (!pq.families.has("ml_kem")) assert.throws(() => pq.mlKem(768), code("UNAVAILABLE"));
    if (!pq.families.has("slh_dsa")) assert.throws(() => pq.slhDsa("sha2_128s"), code("UNAVAILABLE"));
  });
});
