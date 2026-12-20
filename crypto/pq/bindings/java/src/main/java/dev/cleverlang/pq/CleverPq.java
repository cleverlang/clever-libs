package dev.cleverlang.pq;

import java.security.SecureRandom;

/**
 * JNI wrapper for clever-pq: FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA (all 12 sets),
 * and the multi-threaded cached SLH-DSA Signer.
 */
public final class CleverPq {
    private static final SecureRandom RNG = new SecureRandom();

    static {
        System.loadLibrary("clever_pq_jni");
    }

    private CleverPq() {}

    private static byte[] randomBytes(int len) {
        byte[] out = new byte[len];
        RNG.nextBytes(out);
        return out;
    }

    public record KeyPair(byte[] publicKey, byte[] secretKey) {}
    public record EncapsResult(byte[] ciphertext, byte[] sharedSecret) {}

    public enum MlKemSet {
        ML_KEM_768(768),
        ML_KEM_1024(1024);

        final int code;
        MlKemSet(int code) { this.code = code; }

        public KeyPair generateKeyPair() {
            byte[][] pair = nativeMlkemKeygen(code, randomBytes(32), randomBytes(32));
            return new KeyPair(pair[0], pair[1]);
        }

        public EncapsResult encapsulate(byte[] ek) {
            byte[][] res = nativeMlkemEncaps(code, ek, randomBytes(32));
            return new EncapsResult(res[0], res[1]);
        }

        public byte[] decapsulate(byte[] dk, byte[] ct) {
            return nativeMlkemDecaps(code, dk, ct);
        }
    }

    public enum MlDsaSet {
        ML_DSA_44(44),
        ML_DSA_65(65),
        ML_DSA_87(87);

        final int code;
        MlDsaSet(int code) { this.code = code; }

        public KeyPair generateKeyPair() {
            byte[][] pair = nativeMldsaKeygen(code, randomBytes(32));
            return new KeyPair(pair[0], pair[1]);
        }

        public byte[] sign(byte[] sk, byte[] msg, byte[] ctx, boolean deterministic) {
            byte[] rnd = deterministic ? new byte[32] : randomBytes(32);
            return nativeMldsaSign(code, sk, msg, ctx == null ? new byte[0] : ctx, rnd);
        }

        public boolean verify(byte[] pk, byte[] msg, byte[] ctx, byte[] sig) {
            return nativeMldsaVerify(code, pk, msg, ctx == null ? new byte[0] : ctx, sig);
        }
    }

    public enum SlhDsaSet {
        SHA2_128S(1, 16),  SHA2_128F(2, 16),
        SHA2_192S(3, 24),  SHA2_192F(4, 24),
        SHA2_256S(5, 32),  SHA2_256F(6, 32),
        SHAKE_128S(7, 16), SHAKE_128F(8, 16),
        SHAKE_192S(9, 24), SHAKE_192F(10, 24),
        SHAKE_256S(11, 32), SHAKE_256F(12, 32);

        final int id;
        final int n;
        SlhDsaSet(int id, int n) { this.id = id; this.n = n; }

        public KeyPair generateKeyPair() {
            byte[][] pair = nativeSlhKeygen(id, randomBytes(n), randomBytes(n), randomBytes(n));
            return new KeyPair(pair[0], pair[1]);
        }

        public byte[] sign(byte[] sk, byte[] msg, byte[] ctx, boolean deterministic) {
            byte[] rnd = deterministic ? null : randomBytes(n);
            return nativeSlhSign(id, sk, msg, ctx == null ? new byte[0] : ctx, rnd);
        }

        public boolean verify(byte[] pk, byte[] msg, byte[] ctx, byte[] sig) {
            return nativeSlhVerify(id, pk, msg, ctx == null ? new byte[0] : ctx, sig);
        }

        public SlhDsaSigner newSigner(byte[] sk, int threads, int cachedLayers) {
            return new SlhDsaSigner(this, sk, threads, cachedLayers);
        }
    }

    public static final class SlhDsaSigner implements AutoCloseable {
        private final SlhDsaSet set;
        private long handle;

        public SlhDsaSigner(SlhDsaSet set, byte[] sk, int threads, int cachedLayers) {
            this.set = set;
            this.handle = nativeSignerNew(set.id, sk, threads, cachedLayers);
        }

        public byte[] sign(byte[] msg, byte[] ctx, boolean deterministic) {
            if (handle == 0) throw new IllegalStateException("Signer already closed");
            byte[] rnd = deterministic ? null : randomBytes(set.n);
            return nativeSignerSign(handle, set.id, msg, ctx == null ? new byte[0] : ctx, rnd);
        }

        @Override
        public void close() {
            if (handle != 0) {
                nativeSignerFree(handle);
                handle = 0;
            }
        }
    }

    private static native byte[][] nativeMlkemKeygen(int variant, byte[] d, byte[] z);
    private static native byte[][] nativeMlkemEncaps(int variant, byte[] ek, byte[] m);
    private static native byte[] nativeMlkemDecaps(int variant, byte[] dk, byte[] ct);

    private static native byte[][] nativeMldsaKeygen(int variant, byte[] xi);
    private static native byte[] nativeMldsaSign(int variant, byte[] sk, byte[] msg, byte[] ctx, byte[] rnd);
    private static native boolean nativeMldsaVerify(int variant, byte[] pk, byte[] msg, byte[] ctx, byte[] sig);

    private static native byte[][] nativeSlhKeygen(int setId, byte[] skSeed, byte[] skPrf, byte[] pkSeed);
    private static native byte[] nativeSlhSign(int setId, byte[] sk, byte[] msg, byte[] ctx, byte[] rnd);
    private static native boolean nativeSlhVerify(int setId, byte[] pk, byte[] msg, byte[] ctx, byte[] sig);

    private static native long nativeSignerNew(int setId, byte[] sk, int threads, int layers);
    private static native byte[] nativeSignerSign(long handle, int setId, byte[] msg, byte[] ctx, byte[] rnd);
    private static native void nativeSignerFree(long handle);
}
