using System.Security.Cryptography;

namespace CleverPq;

public enum MlKemVariant { MlKem768 = 768, MlKem1024 = 1024 }
public enum MlDsaVariant { MlDsa44 = 44, MlDsa65 = 65, MlDsa87 = 87 }

public enum SlhDsaSet : byte
{
    Sha2_128s = 1, Sha2_128f = 2,
    Sha2_192s = 3, Sha2_192f = 4,
    Sha2_256s = 5, Sha2_256f = 6,
    Shake_128s = 7, Shake_128f = 8,
    Shake_192s = 9, Shake_192f = 10,
    Shake_256s = 11, Shake_256f = 12,
}

public static unsafe class MlKem
{
    public static (byte[] EncapsKey, byte[] DecapsKey) GenerateKeyPair(MlKemVariant variant)
    {
        Span<byte> d = stackalloc byte[32];
        Span<byte> z = stackalloc byte[32];
        RandomNumberGenerator.Fill(d);
        RandomNumberGenerator.Fill(z);
        byte[] ek = new byte[variant == MlKemVariant.MlKem768 ? 1184 : 1568];
        byte[] dk = new byte[variant == MlKemVariant.MlKem768 ? 2400 : 3168];
        fixed (byte* ekp = ek, dkp = dk, dp = d, zp = z)
        {
            if (variant == MlKemVariant.MlKem768) NativeMethods.pq_mlkem768_keygen_internal(ekp, dkp, dp, zp);
            else NativeMethods.pq_mlkem1024_keygen_internal(ekp, dkp, dp, zp);
        }
        return (ek, dk);
    }

    public static (byte[] Ciphertext, byte[] SharedSecret) Encapsulate(MlKemVariant variant, ReadOnlySpan<byte> ek)
    {
        int wantEk = variant == MlKemVariant.MlKem768 ? 1184 : 1568;
        if (ek.Length != wantEk) throw new ArgumentException($"ek must be {wantEk} bytes");
        Span<byte> m = stackalloc byte[32];
        RandomNumberGenerator.Fill(m);
        byte[] ct = new byte[variant == MlKemVariant.MlKem768 ? 1088 : 1568];
        byte[] ss = new byte[32];
        fixed (byte* ctp = ct, ssp = ss, ekp = ek, mp = m)
        {
            if (variant == MlKemVariant.MlKem768) NativeMethods.pq_mlkem768_encaps_internal(ctp, ssp, ekp, mp);
            else NativeMethods.pq_mlkem1024_encaps_internal(ctp, ssp, ekp, mp);
        }
        return (ct, ss);
    }

    public static byte[] Decapsulate(MlKemVariant variant, ReadOnlySpan<byte> dk, ReadOnlySpan<byte> ct)
    {
        int wantDk = variant == MlKemVariant.MlKem768 ? 2400 : 3168;
        int wantCt = variant == MlKemVariant.MlKem768 ? 1088 : 1568;
        if (dk.Length != wantDk || ct.Length != wantCt) throw new ArgumentException("invalid dk or ct length");
        byte[] ss = new byte[32];
        fixed (byte* ssp = ss, dkp = dk, ctp = ct)
        {
            if (variant == MlKemVariant.MlKem768) NativeMethods.pq_mlkem768_decaps(ssp, dkp, ctp);
            else NativeMethods.pq_mlkem1024_decaps(ssp, dkp, ctp);
        }
        return ss;
    }
}

public static unsafe class MlDsa
{
    public static (byte[] PublicKey, byte[] SecretKey) GenerateKeyPair(MlDsaVariant variant)
    {
        Span<byte> xi = stackalloc byte[32];
        RandomNumberGenerator.Fill(xi);
        byte[] pk = new byte[variant == MlDsaVariant.MlDsa44 ? 1312 : (variant == MlDsaVariant.MlDsa65 ? 1952 : 2592)];
        byte[] sk = new byte[variant == MlDsaVariant.MlDsa44 ? 2560 : (variant == MlDsaVariant.MlDsa65 ? 4032 : 4896)];
        fixed (byte* pkp = pk, skp = sk, xip = xi)
        {
            switch (variant)
            {
                case MlDsaVariant.MlDsa44: NativeMethods.pq_mldsa44_keygen_internal(pkp, skp, xip); break;
                case MlDsaVariant.MlDsa65: NativeMethods.pq_mldsa65_keygen_internal(pkp, skp, xip); break;
                case MlDsaVariant.MlDsa87: NativeMethods.pq_mldsa87_keygen_internal(pkp, skp, xip); break;
            }
        }
        return (pk, sk);
    }

    public static byte[] Sign(MlDsaVariant variant, ReadOnlySpan<byte> sk, ReadOnlySpan<byte> msg, ReadOnlySpan<byte> ctx = default, bool deterministic = false)
    {
        if (ctx.Length > 255) throw new ArgumentException("ctx must be <= 255 bytes");
        int wantSk = variant == MlDsaVariant.MlDsa44 ? 2560 : (variant == MlDsaVariant.MlDsa65 ? 4032 : 4896);
        int sigLen = variant == MlDsaVariant.MlDsa44 ? 2420 : (variant == MlDsaVariant.MlDsa65 ? 3309 : 4627);
        if (sk.Length != wantSk) throw new ArgumentException($"sk must be {wantSk} bytes");
        Span<byte> rnd = stackalloc byte[32];
        if (!deterministic) RandomNumberGenerator.Fill(rnd);
        byte[] sig = new byte[sigLen];
        byte dummy = 0;
        fixed (byte* sigp = sig, skp = sk, mp = msg, cp = ctx, rp = rnd)
        {
            byte* m = msg.IsEmpty ? &dummy : mp;
            byte* c = ctx.IsEmpty ? &dummy : cp;
            bool ok = variant switch
            {
                MlDsaVariant.MlDsa44 => NativeMethods.pq_mldsa44_sign(sigp, skp, m, (ulong)msg.Length, c, (ulong)ctx.Length, rp),
                MlDsaVariant.MlDsa65 => NativeMethods.pq_mldsa65_sign(sigp, skp, m, (ulong)msg.Length, c, (ulong)ctx.Length, rp),
                MlDsaVariant.MlDsa87 => NativeMethods.pq_mldsa87_sign(sigp, skp, m, (ulong)msg.Length, c, (ulong)ctx.Length, rp),
                _ => false,
            };
            if (!ok) throw new CryptographicException("ML-DSA signing failed");
        }
        return sig;
    }

    public static bool Verify(MlDsaVariant variant, ReadOnlySpan<byte> pk, ReadOnlySpan<byte> msg, ReadOnlySpan<byte> sig, ReadOnlySpan<byte> ctx = default)
    {
        int wantPk = variant == MlDsaVariant.MlDsa44 ? 1312 : (variant == MlDsaVariant.MlDsa65 ? 1952 : 2592);
        int wantSig = variant == MlDsaVariant.MlDsa44 ? 2420 : (variant == MlDsaVariant.MlDsa65 ? 3309 : 4627);
        if (pk.Length != wantPk || sig.Length != wantSig || ctx.Length > 255) return false;
        byte dummy = 0;
        fixed (byte* pkp = pk, mp = msg, cp = ctx, sigp = sig)
        {
            byte* m = msg.IsEmpty ? &dummy : mp;
            byte* c = ctx.IsEmpty ? &dummy : cp;
            return variant switch
            {
                MlDsaVariant.MlDsa44 => NativeMethods.pq_mldsa44_verify(pkp, m, (ulong)msg.Length, c, (ulong)ctx.Length, sigp),
                MlDsaVariant.MlDsa65 => NativeMethods.pq_mldsa65_verify(pkp, m, (ulong)msg.Length, c, (ulong)ctx.Length, sigp),
                MlDsaVariant.MlDsa87 => NativeMethods.pq_mldsa87_verify(pkp, m, (ulong)msg.Length, c, (ulong)ctx.Length, sigp),
                _ => false,
            };
        }
    }
}

public static unsafe class SlhDsa
{
    public static int N(SlhDsaSet set) => set switch
    {
        SlhDsaSet.Sha2_128s or SlhDsaSet.Sha2_128f or SlhDsaSet.Shake_128s or SlhDsaSet.Shake_128f => 16,
        SlhDsaSet.Sha2_192s or SlhDsaSet.Sha2_192f or SlhDsaSet.Shake_192s or SlhDsaSet.Shake_192f => 24,
        _ => 32,
    };

    public static int SignatureBytes(SlhDsaSet set) => set switch
    {
        SlhDsaSet.Sha2_128s or SlhDsaSet.Shake_128s => 7856,
        SlhDsaSet.Sha2_128f or SlhDsaSet.Shake_128f => 17088,
        SlhDsaSet.Sha2_192s or SlhDsaSet.Shake_192s => 16224,
        SlhDsaSet.Sha2_192f or SlhDsaSet.Shake_192f => 35664,
        SlhDsaSet.Sha2_256s or SlhDsaSet.Shake_256s => 29792,
        _ => 49856,
    };

    public static (byte[] PublicKey, byte[] SecretKey) GenerateKeyPair(SlhDsaSet set)
    {
        int n = N(set);
        Span<byte> s1 = stackalloc byte[n];
        Span<byte> s2 = stackalloc byte[n];
        Span<byte> s3 = stackalloc byte[n];
        RandomNumberGenerator.Fill(s1);
        RandomNumberGenerator.Fill(s2);
        RandomNumberGenerator.Fill(s3);
        byte[] pk = new byte[2 * n];
        byte[] sk = new byte[4 * n];
        fixed (byte* pkp = pk, skp = sk, p1 = s1, p2 = s2, p3 = s3)
        {
            switch (set)
            {
                case SlhDsaSet.Sha2_128s: NativeMethods.pq_slhdsa_sha2_128s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Sha2_128f: NativeMethods.pq_slhdsa_sha2_128f_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Sha2_192s: NativeMethods.pq_slhdsa_sha2_192s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Sha2_192f: NativeMethods.pq_slhdsa_sha2_192f_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Sha2_256s: NativeMethods.pq_slhdsa_sha2_256s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Sha2_256f: NativeMethods.pq_slhdsa_sha2_256f_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_128s: NativeMethods.pq_slhdsa_shake_128s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_128f: NativeMethods.pq_slhdsa_shake_128f_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_192s: NativeMethods.pq_slhdsa_shake_192s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_192f: NativeMethods.pq_slhdsa_shake_192f_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_256s: NativeMethods.pq_slhdsa_shake_256s_keygen_internal(pkp, skp, p1, p2, p3); break;
                case SlhDsaSet.Shake_256f: NativeMethods.pq_slhdsa_shake_256f_keygen_internal(pkp, skp, p1, p2, p3); break;
            }
        }
        return (pk, sk);
    }

    public static byte[] Sign(SlhDsaSet set, ReadOnlySpan<byte> sk, ReadOnlySpan<byte> msg, ReadOnlySpan<byte> ctx = default, bool deterministic = false)
    {
        int n = N(set);
        if (sk.Length != 4 * n) throw new ArgumentException($"sk must be {4 * n} bytes");
        if (ctx.Length > 255) throw new ArgumentException("ctx must be <= 255 bytes");
        Span<byte> rnd = stackalloc byte[n];
        if (!deterministic) RandomNumberGenerator.Fill(rnd);
        bool hedged = !deterministic;
        byte[] sig = new byte[SignatureBytes(set)];
        byte dummy = 0;
        fixed (byte* sigp = sig, skp = sk, mp = msg, cp = ctx, rp = rnd)
        {
            byte* m = msg.IsEmpty ? &dummy : mp;
            byte* c = ctx.IsEmpty ? &dummy : cp;
            ulong ml = (ulong)msg.Length, cl = (ulong)ctx.Length;
            bool ok = set switch
            {
                SlhDsaSet.Sha2_128s => NativeMethods.pq_slhdsa_sha2_128s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Sha2_128f => NativeMethods.pq_slhdsa_sha2_128f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Sha2_192s => NativeMethods.pq_slhdsa_sha2_192s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Sha2_192f => NativeMethods.pq_slhdsa_sha2_192f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Sha2_256s => NativeMethods.pq_slhdsa_sha2_256s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Sha2_256f => NativeMethods.pq_slhdsa_sha2_256f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_128s => NativeMethods.pq_slhdsa_shake_128s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_128f => NativeMethods.pq_slhdsa_shake_128f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_192s => NativeMethods.pq_slhdsa_shake_192s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_192f => NativeMethods.pq_slhdsa_shake_192f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_256s => NativeMethods.pq_slhdsa_shake_256s_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                SlhDsaSet.Shake_256f => NativeMethods.pq_slhdsa_shake_256f_sign_hardened(sigp, skp, m, ml, c, cl, rp, hedged),
                _ => false,
            };
            if (!ok) throw new CryptographicException("SLH-DSA fault check failed");
        }
        return sig;
    }

    public static bool Verify(SlhDsaSet set, ReadOnlySpan<byte> pk, ReadOnlySpan<byte> msg, ReadOnlySpan<byte> sig, ReadOnlySpan<byte> ctx = default)
    {
        if (pk.Length != 2 * N(set) || sig.Length != SignatureBytes(set) || ctx.Length > 255) return false;
        byte dummy = 0;
        fixed (byte* pkp = pk, mp = msg, cp = ctx, sigp = sig)
        {
            byte* m = msg.IsEmpty ? &dummy : mp;
            byte* c = ctx.IsEmpty ? &dummy : cp;
            ulong ml = (ulong)msg.Length, cl = (ulong)ctx.Length;
            return set switch
            {
                SlhDsaSet.Sha2_128s => NativeMethods.pq_slhdsa_sha2_128s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Sha2_128f => NativeMethods.pq_slhdsa_sha2_128f_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Sha2_192s => NativeMethods.pq_slhdsa_sha2_192s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Sha2_192f => NativeMethods.pq_slhdsa_sha2_192f_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Sha2_256s => NativeMethods.pq_slhdsa_sha2_256s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Sha2_256f => NativeMethods.pq_slhdsa_sha2_256f_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_128s => NativeMethods.pq_slhdsa_shake_128s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_128f => NativeMethods.pq_slhdsa_shake_128f_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_192s => NativeMethods.pq_slhdsa_shake_192s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_192f => NativeMethods.pq_slhdsa_shake_192f_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_256s => NativeMethods.pq_slhdsa_shake_256s_verify(pkp, m, ml, c, cl, sigp),
                SlhDsaSet.Shake_256f => NativeMethods.pq_slhdsa_shake_256f_verify(pkp, m, ml, c, cl, sigp),
                _ => false,
            };
        }
    }
}

/// <summary>Multi-threaded, top-layer-cached SLH-DSA Signer (POSIX shared library).</summary>
public sealed unsafe class SlhDsaSigner : IDisposable
{
    private readonly SlhDsaSet _set;
    private nint _handle;

    public SlhDsaSigner(SlhDsaSet set, ReadOnlySpan<byte> sk, uint threads = 4, uint cachedLayers = 1)
    {
        _set = set;
        fixed (byte* skp = sk)
        {
            int rc = NativeMethods.clever_slhdsa_signer_new(out _handle, (byte)set, skp, (nuint)sk.Length, threads, cachedLayers);
            if (rc != 0) throw new CryptographicException($"clever_slhdsa_signer_new failed (rc={rc})");
        }
    }

    public byte[] Sign(ReadOnlySpan<byte> msg, ReadOnlySpan<byte> ctx = default, bool deterministic = false)
    {
        ObjectDisposedException.ThrowIf(_handle == 0, this);
        Span<byte> rnd = stackalloc byte[deterministic ? 0 : SlhDsa.N(_set)];
        if (!deterministic) RandomNumberGenerator.Fill(rnd);
        byte[] sig = new byte[SlhDsa.SignatureBytes(_set)];
        fixed (byte* mp = msg, cp = ctx, rp = rnd, sigp = sig)
        {
            int rc = NativeMethods.clever_slhdsa_signer_sign(
                _handle,
                msg.IsEmpty ? null : mp, (nuint)msg.Length,
                ctx.IsEmpty ? null : cp, (nuint)ctx.Length,
                rnd.IsEmpty ? null : rp, (nuint)rnd.Length,
                sigp, (nuint)sig.Length, out _);
            if (rc != 0) throw new CryptographicException($"clever_slhdsa_signer_sign failed (rc={rc})");
        }
        return sig;
    }

    public void Dispose()
    {
        if (_handle != 0)
        {
            NativeMethods.clever_slhdsa_signer_free(_handle);
            _handle = 0;
        }
        GC.SuppressFinalize(this);
    }

    ~SlhDsaSigner() => Dispose();
}
