// NIST ACVP spot checks for all 12 SLH-DSA parameter sets: every keyGen and sigVer case
// (including the wrong-length signatures), plus one sigGen case per test group ("f" sets) or
// one deterministic pure sigGen case ("s" sets, ~2 s per signature in Wasm).
import { describe, it } from "node:test";
import assert from "node:assert/strict";
import { pq, vectors, hex } from "../support/testkit.mjs";

const have = pq.families.has("slh_dsa");
const skip = (!have && "SLH-DSA not exported by this Wasm build") ||
  (!vectors("slhdsa/sha2_128s_keygen.vec") && "tests/vectors/slhdsa not found (set CLEVER_PQ_VECTORS)");

describe("SLH-DSA ACVP", { skip }, () => {
  for (const p of skip ? [] : pq.slhDsaParams) {
    it(p.name, () => {
      for (const v of vectors(`slhdsa/${p.tag}_keygen.vec`)) {
        const { publicKey, secretKey } = p.keygenInternal(hex(v.skSeed), hex(v.skPrf), hex(v.pkSeed));
        assert.equal(Buffer.from(publicKey).toString("hex"), v.pk, `keyGen tcId=${v.tcId}`);
        assert.equal(Buffer.from(secretKey).toString("hex"), v.sk, `keyGen tcId=${v.tcId}`);
      }

      const fast = p.tag.endsWith("f"), seen = new Set();
      for (const v of vectors(`slhdsa/${p.tag}_siggen.vec`)) {
        const wanted = fast ? !seen.has(v.tgId)
          : seen.size === 0 && v.preHash === "pure" && v.deterministic === "1";
        if (!wanted) continue;
        seen.add(v.tgId);
        const opts = v.deterministic === "1" ? { deterministic: true } : { addrnd: hex(v.addrnd) };
        const sk = hex(v.sk), msg = hex(v.message);
        const sig = v.interface === "internal" ? p.signInternal(sk, msg, opts)
          : v.preHash === "pure" ? p.sign(sk, msg, { ...opts, context: hex(v.context) })
            : p.signPrehash(sk, msg, v.hashAlg, { ...opts, context: hex(v.context) });
        assert.equal(Buffer.from(sig).toString("hex"), v.signature, `sigGen tcId=${v.tcId}`);
      }
      assert.ok(seen.size > 0);

      let gated = 0;
      for (const v of vectors(`slhdsa/${p.tag}_sigver.vec`)) {
        const pk = hex(v.pk), msg = hex(v.message), sig = hex(v.signature);
        if (sig.length !== p.signatureSize) gated++;
        const got = v.interface === "internal" ? p.verifyInternal(pk, msg, sig)
          : v.preHash === "pure" ? p.verify(pk, msg, sig, { context: hex(v.context) })
            : p.verifyPrehash(pk, msg, sig, v.hashAlg, { context: hex(v.context) });
        assert.equal(got, v.testPassed === "1", `sigVer tcId=${v.tcId} (${v.reason})`);
      }
      assert.ok(gated > 0, "expected wrong-length sigVer cases");
    });
  }
});
