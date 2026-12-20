package dev.cleverlang.pq;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public final class CleverPqTest {
    private static void check(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    public static void main(String[] args) {
        for (CleverPq.MlKemSet set : CleverPq.MlKemSet.values()) {
            var kp = set.generateKeyPair();
            var enc = set.encapsulate(kp.publicKey());
            byte[] ss = set.decapsulate(kp.secretKey(), enc.ciphertext());
            check(Arrays.equals(enc.sharedSecret(), ss), "ML-KEM mismatch: " + set);
        }

        byte[] msg = "clever-pq java test".getBytes(StandardCharsets.UTF_8);
        byte[] ctx = "jni-ctx".getBytes(StandardCharsets.UTF_8);

        for (CleverPq.MlDsaSet set : CleverPq.MlDsaSet.values()) {
            var kp = set.generateKeyPair();
            byte[] sig = set.sign(kp.secretKey(), msg, ctx, false);
            check(set.verify(kp.publicKey(), msg, ctx, sig), "ML-DSA verify failed: " + set);
            sig[0] ^= 1;
            check(!set.verify(kp.publicKey(), msg, ctx, sig), "ML-DSA tamper accepted: " + set);
        }

        for (CleverPq.SlhDsaSet set : new CleverPq.SlhDsaSet[]{
                CleverPq.SlhDsaSet.SHA2_128F, CleverPq.SlhDsaSet.SHAKE_128F, CleverPq.SlhDsaSet.SHA2_128S}) {
            var kp = set.generateKeyPair();
            byte[] sig = set.sign(kp.secretKey(), msg, ctx, false);
            check(set.verify(kp.publicKey(), msg, ctx, sig), "SLH-DSA verify failed: " + set);
            sig[0] ^= (byte) 0x80;
            check(!set.verify(kp.publicKey(), msg, ctx, sig), "SLH-DSA tamper accepted: " + set);
        }

        if (!System.getProperty("os.name").toLowerCase().contains("win")) {
            var kp = CleverPq.SlhDsaSet.SHA2_128F.generateKeyPair();
            try (var signer = CleverPq.SlhDsaSet.SHA2_128F.newSigner(kp.secretKey(), 4, 1)) {
                byte[] sig = signer.sign(msg, ctx, false);
                check(CleverPq.SlhDsaSet.SHA2_128F.verify(kp.publicKey(), msg, ctx, sig), "Signer verify failed");
            }
        }
        System.out.println("Java/JNI bindings: PASS (ML-KEM, ML-DSA, SLH-DSA + 4T cached Signer)");
    }
}
