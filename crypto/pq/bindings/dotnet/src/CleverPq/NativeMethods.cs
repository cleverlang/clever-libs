using System.Runtime.InteropServices;

namespace CleverPq;

internal static unsafe class NativeMethods
{
    private const string Lib = "clever_pq";

    // ML-KEM-768 / 1024
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem768_keygen_internal(byte* ek, byte* dk, byte* d, byte* z);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem768_encaps_internal(byte* ct, byte* ss, byte* ek, byte* m);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem768_decaps(byte* ss, byte* dk, byte* ct);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem1024_keygen_internal(byte* ek, byte* dk, byte* d, byte* z);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem1024_encaps_internal(byte* ct, byte* ss, byte* ek, byte* m);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mlkem1024_decaps(byte* ss, byte* dk, byte* ct);

    // ML-DSA-44 / 65 / 87
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mldsa44_keygen_internal(byte* pk, byte* sk, byte* xi);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa44_sign(byte* sig, byte* sk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* rnd);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa44_verify(byte* pk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mldsa65_keygen_internal(byte* pk, byte* sk, byte* xi);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa65_sign(byte* sig, byte* sk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* rnd);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa65_verify(byte* pk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void pq_mldsa87_keygen_internal(byte* pk, byte* sk, byte* xi);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa87_sign(byte* sig, byte* sk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* rnd);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    internal static extern bool pq_mldsa87_verify(byte* pk, byte* msg, ulong msgLen, byte* ctx, ulong ctxLen, byte* sig);

    // SLH-DSA (all 12 sets: keygen_internal, sign_hardened, verify)
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_128s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_128s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_128s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_128f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_128f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_128f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_192s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_192s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_192s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_192f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_192f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_192f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_256s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_256s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_256s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_sha2_256f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_256f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_sha2_256f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_128s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_128s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_128s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_128f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_128f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_128f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_192s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_192s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_192s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_192f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_192f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_192f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_256s_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_256s_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_256s_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] internal static extern void pq_slhdsa_shake_256f_keygen_internal(byte* pk, byte* sk, byte* s1, byte* s2, byte* s3);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_256f_sign_hardened(byte* sig, byte* sk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* rnd, [MarshalAs(UnmanagedType.I1)] bool hedged);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] internal static extern bool pq_slhdsa_shake_256f_verify(byte* pk, byte* msg, ulong ml, byte* ctx, ulong cl, byte* sig);

    // Multi-threaded cached SLH-DSA Signer (POSIX builds)
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int clever_slhdsa_signer_new(out nint handle, byte set, byte* sk, nuint skLen, uint threads, uint layers);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int clever_slhdsa_signer_sign(nint handle, byte* msg, nuint msgLen, byte* ctx, nuint ctxLen, byte* rnd, nuint rndLen, byte* sig, nuint cap, out nuint written);
    [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void clever_slhdsa_signer_free(nint handle);
}
