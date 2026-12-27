//! Idiomatic Zig binding for clever-pq:
//!   - FIPS 203 ML-KEM (768, 1024)
//!   - FIPS 204 ML-DSA (44, 65, 87)
//!   - FIPS 205 SLH-DSA (all 12 SHA2 and SHAKE parameter sets, fault-hardened by default)
//!   - Multi-threaded cached SLH-DSA Signer (on POSIX targets)
//!
//! Zero external dependencies: links the core that tools/ffi.sh compiles straight from LLVM IR.

const std = @import("std");
const build_options = @import("build_options");

pub const has_signer: bool = build_options.has_signer;

pub const Error = error{
    ContextTooLong,
    SigningFailed,
    FaultDetected,
    InvalidKey,
    InvalidLength,
    Busy,
    OutOfMemory,
    ThreadError,
    Unsupported,
};

// ============================ C ABI declarations ============================

const c = struct {
    // ML-KEM-768
    extern fn pq_mlkem768_keygen_internal(ek: [*]u8, dk: [*]u8, d: [*]const u8, z: [*]const u8) void;
    extern fn pq_mlkem768_encaps_internal(ct: [*]u8, ss: [*]u8, ek: [*]const u8, m: [*]const u8) void;
    extern fn pq_mlkem768_decaps(ss: [*]u8, dk: [*]const u8, ct: [*]const u8) void;
    extern fn pq_mlkem768_check_ek(ek: [*]const u8) bool;
    extern fn pq_mlkem768_check_dk(dk: [*]const u8) bool;

    // ML-KEM-1024
    extern fn pq_mlkem1024_keygen_internal(ek: [*]u8, dk: [*]u8, d: [*]const u8, z: [*]const u8) void;
    extern fn pq_mlkem1024_encaps_internal(ct: [*]u8, ss: [*]u8, ek: [*]const u8, m: [*]const u8) void;
    extern fn pq_mlkem1024_decaps(ss: [*]u8, dk: [*]const u8, ct: [*]const u8) void;
    extern fn pq_mlkem1024_check_ek(ek: [*]const u8) bool;
    extern fn pq_mlkem1024_check_dk(dk: [*]const u8) bool;

    // ML-DSA-44 / 65 / 87
    extern fn pq_mldsa44_keygen_internal(pk: [*]u8, sk: [*]u8, xi: [*]const u8) void;
    extern fn pq_mldsa44_sign(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, rnd: [*]const u8) bool;
    extern fn pq_mldsa44_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_mldsa65_keygen_internal(pk: [*]u8, sk: [*]u8, xi: [*]const u8) void;
    extern fn pq_mldsa65_sign(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, rnd: [*]const u8) bool;
    extern fn pq_mldsa65_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_mldsa87_keygen_internal(pk: [*]u8, sk: [*]u8, xi: [*]const u8) void;
    extern fn pq_mldsa87_sign(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, rnd: [*]const u8) bool;
    extern fn pq_mldsa87_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    // SLH-DSA (all 12 parameter sets)
    extern fn pq_slhdsa_sha2_128s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_128s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_128s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_sha2_128f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_128f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_128f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_sha2_192s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_192s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_192s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_sha2_192f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_192f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_192f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_sha2_256s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_256s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_256s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_sha2_256f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_sha2_256f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_sha2_256f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_128s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_128s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_128s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_128f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_128f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_128f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_192s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_192s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_192s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_192f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_192f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_192f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_256s_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_256s_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_256s_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    extern fn pq_slhdsa_shake_256f_keygen_internal(pk: [*]u8, sk: [*]u8, sk_seed: [*]const u8, sk_prf: [*]const u8, pk_seed: [*]const u8) void;
    extern fn pq_slhdsa_shake_256f_sign_hardened(sig: [*]u8, sk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, addrnd: [*]const u8, hedged: bool) bool;
    extern fn pq_slhdsa_shake_256f_verify(pk: [*]const u8, msg: [*]const u8, msg_len: u64, ctx: [*]const u8, ctx_len: u64, sig: [*]const u8) bool;

    // Multi-threaded cached SLH-DSA Signer (POSIX)
    const SignerHandle = opaque {};
    extern fn clever_slhdsa_signer_bytes(set: u8, cached_layers: u8) usize;
    extern fn clever_slhdsa_signer_new(
        out: *?*SignerHandle,
        set: u8,
        sk: [*]const u8,
        sk_len: usize,
        threads: c_uint,
        layers: c_uint,
    ) c_int;
    extern fn clever_slhdsa_signer_sign(
        s: *SignerHandle,
        msg: ?[*]const u8,
        msg_len: usize,
        ctx: ?[*]const u8,
        ctx_len: usize,
        addrnd: ?[*]const u8,
        addrnd_len: usize,
        sig: [*]u8,
        capacity: usize,
        written: *usize,
    ) c_int;
    extern fn clever_slhdsa_signer_free(s: ?*SignerHandle) void;
};

var dummy_byte: [1]u8 = .{0};
fn slicePtr(s: []const u8) [*]const u8 {
    return if (s.len == 0) &dummy_byte else s.ptr;
}

// ============================ FIPS 203: ML-KEM ============================

fn MlKemScheme(comptime ek_bytes: usize, comptime dk_bytes: usize, comptime ct_bytes: usize, comptime fns: anytype) type {
    return struct {
        pub const ek_len = ek_bytes;
        pub const dk_len = dk_bytes;
        pub const ct_len = ct_bytes;
        pub const ss_len = 32;

        pub const KeyPair = struct {
            ek: [ek_len]u8,
            dk: [dk_len]u8,
        };

        pub const EncapsResult = struct {
            ct: [ct_len]u8,
            ss: [ss_len]u8,
        };

        pub fn keygenInternal(d: *const [32]u8, z: *const [32]u8) KeyPair {
            var kp: KeyPair = undefined;
            fns.keygen(&kp.ek, &kp.dk, d, z);
            return kp;
        }

        pub fn encapsInternal(ek: *const [ek_len]u8, m: *const [32]u8) EncapsResult {
            var out: EncapsResult = undefined;
            fns.encaps(&out.ct, &out.ss, ek, m);
            return out;
        }

        pub fn decaps(dk: *const [dk_len]u8, ct: *const [ct_len]u8) [ss_len]u8 {
            var ss: [ss_len]u8 = undefined;
            fns.decaps(&ss, dk, ct);
            return ss;
        }

        pub fn checkEk(ek: *const [ek_len]u8) bool {
            return fns.check_ek(ek);
        }

        pub fn checkDk(dk: *const [dk_len]u8) bool {
            return fns.check_dk(dk);
        }
    };
}

pub const MlKem768 = MlKemScheme(1184, 2400, 1088, .{
    .keygen = c.pq_mlkem768_keygen_internal,
    .encaps = c.pq_mlkem768_encaps_internal,
    .decaps = c.pq_mlkem768_decaps,
    .check_ek = c.pq_mlkem768_check_ek,
    .check_dk = c.pq_mlkem768_check_dk,
});

pub const MlKem1024 = MlKemScheme(1568, 3168, 1568, .{
    .keygen = c.pq_mlkem1024_keygen_internal,
    .encaps = c.pq_mlkem1024_encaps_internal,
    .decaps = c.pq_mlkem1024_decaps,
    .check_ek = c.pq_mlkem1024_check_ek,
    .check_dk = c.pq_mlkem1024_check_dk,
});

// ============================ FIPS 204: ML-DSA ============================

fn MlDsaScheme(comptime pk_bytes: usize, comptime sk_bytes: usize, comptime sig_bytes: usize, comptime fns: anytype) type {
    return struct {
        pub const pk_len = pk_bytes;
        pub const sk_len = sk_bytes;
        pub const sig_len = sig_bytes;

        pub const KeyPair = struct {
            pk: [pk_len]u8,
            sk: [sk_len]u8,
        };

        pub fn keygenInternal(xi: *const [32]u8) KeyPair {
            var kp: KeyPair = undefined;
            fns.keygen(&kp.pk, &kp.sk, xi);
            return kp;
        }

        pub fn sign(sk: *const [sk_len]u8, msg: []const u8, ctx: []const u8, rnd: ?*const [32]u8) Error![sig_len]u8 {
            if (ctx.len > 255) return Error.ContextTooLong;
            const zeros: [32]u8 = @splat(0);
            const rnd_ptr: [*]const u8 = if (rnd) |r| r else &zeros;
            var sig: [sig_len]u8 = undefined;
            if (!fns.sign(&sig, sk, slicePtr(msg), msg.len, slicePtr(ctx), ctx.len, rnd_ptr)) {
                return Error.SigningFailed;
            }
            return sig;
        }

        pub fn verify(pk: *const [pk_len]u8, msg: []const u8, ctx: []const u8, sig: *const [sig_len]u8) bool {
            if (ctx.len > 255) return false;
            return fns.verify(pk, slicePtr(msg), msg.len, slicePtr(ctx), ctx.len, sig);
        }
    };
}

pub const MlDsa44 = MlDsaScheme(1312, 2560, 2420, .{
    .keygen = c.pq_mldsa44_keygen_internal,
    .sign = c.pq_mldsa44_sign,
    .verify = c.pq_mldsa44_verify,
});

pub const MlDsa65 = MlDsaScheme(1952, 4032, 3309, .{
    .keygen = c.pq_mldsa65_keygen_internal,
    .sign = c.pq_mldsa65_sign,
    .verify = c.pq_mldsa65_verify,
});

pub const MlDsa87 = MlDsaScheme(2592, 4896, 4627, .{
    .keygen = c.pq_mldsa87_keygen_internal,
    .sign = c.pq_mldsa87_sign,
    .verify = c.pq_mldsa87_verify,
});

// ============================ FIPS 205: SLH-DSA ============================

pub const SlhDsaSet = enum(u8) {
    sha2_128s = 1,
    sha2_128f = 2,
    sha2_192s = 3,
    sha2_192f = 4,
    sha2_256s = 5,
    sha2_256f = 6,
    shake_128s = 7,
    shake_128f = 8,
    shake_192s = 9,
    shake_192f = 10,
    shake_256s = 11,
    shake_256f = 12,
};

fn SlhDsaScheme(
    comptime set_tag: SlhDsaSet,
    comptime n_bytes: usize,
    comptime sig_bytes: usize,
    comptime fns: anytype,
) type {
    return struct {
        pub const set = set_tag;
        pub const n = n_bytes;
        pub const pk_len = 2 * n_bytes;
        pub const sk_len = 4 * n_bytes;
        pub const sig_len = sig_bytes;

        pub const KeyPair = struct {
            pk: [pk_len]u8,
            sk: [sk_len]u8,
        };

        pub fn keygenInternal(sk_seed: *const [n]u8, sk_prf: *const [n]u8, pk_seed: *const [n]u8) KeyPair {
            var kp: KeyPair = undefined;
            fns.keygen(&kp.pk, &kp.sk, sk_seed, sk_prf, pk_seed);
            return kp;
        }

        /// Fault-hardened signing (FIPS 205 Algorithm 22 + self-verification).
        /// Pass `addrnd = null` for deterministic signing, or `&opt_rand` for hedged signing.
        pub fn sign(sk: *const [sk_len]u8, msg: []const u8, ctx: []const u8, addrnd: ?*const [n]u8) Error![sig_len]u8 {
            if (ctx.len > 255) return Error.ContextTooLong;
            const zeros: [n]u8 = @splat(0);
            const rnd_ptr: [*]const u8 = if (addrnd) |r| r else &zeros;
            var sig: [sig_len]u8 = undefined;
            if (!fns.sign_hardened(&sig, sk, slicePtr(msg), msg.len, slicePtr(ctx), ctx.len, rnd_ptr, addrnd != null)) {
                return Error.FaultDetected;
            }
            return sig;
        }

        pub fn verify(pk: *const [pk_len]u8, msg: []const u8, ctx: []const u8, sig: *const [sig_len]u8) bool {
            if (ctx.len > 255) return false;
            return fns.verify(pk, slicePtr(msg), msg.len, slicePtr(ctx), ctx.len, sig);
        }
    };
}

pub const SlhDsaSha2_128s = SlhDsaScheme(.sha2_128s, 16, 7856, .{
    .keygen = c.pq_slhdsa_sha2_128s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_128s_sign_hardened,
    .verify = c.pq_slhdsa_sha2_128s_verify,
});
pub const SlhDsaSha2_128f = SlhDsaScheme(.sha2_128f, 16, 17088, .{
    .keygen = c.pq_slhdsa_sha2_128f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_128f_sign_hardened,
    .verify = c.pq_slhdsa_sha2_128f_verify,
});
pub const SlhDsaSha2_192s = SlhDsaScheme(.sha2_192s, 24, 16224, .{
    .keygen = c.pq_slhdsa_sha2_192s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_192s_sign_hardened,
    .verify = c.pq_slhdsa_sha2_192s_verify,
});
pub const SlhDsaSha2_192f = SlhDsaScheme(.sha2_192f, 24, 35664, .{
    .keygen = c.pq_slhdsa_sha2_192f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_192f_sign_hardened,
    .verify = c.pq_slhdsa_sha2_192f_verify,
});
pub const SlhDsaSha2_256s = SlhDsaScheme(.sha2_256s, 32, 29792, .{
    .keygen = c.pq_slhdsa_sha2_256s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_256s_sign_hardened,
    .verify = c.pq_slhdsa_sha2_256s_verify,
});
pub const SlhDsaSha2_256f = SlhDsaScheme(.sha2_256f, 32, 49856, .{
    .keygen = c.pq_slhdsa_sha2_256f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_sha2_256f_sign_hardened,
    .verify = c.pq_slhdsa_sha2_256f_verify,
});
pub const SlhDsaShake_128s = SlhDsaScheme(.shake_128s, 16, 7856, .{
    .keygen = c.pq_slhdsa_shake_128s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_128s_sign_hardened,
    .verify = c.pq_slhdsa_shake_128s_verify,
});
pub const SlhDsaShake_128f = SlhDsaScheme(.shake_128f, 16, 17088, .{
    .keygen = c.pq_slhdsa_shake_128f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_128f_sign_hardened,
    .verify = c.pq_slhdsa_shake_128f_verify,
});
pub const SlhDsaShake_192s = SlhDsaScheme(.shake_192s, 24, 16224, .{
    .keygen = c.pq_slhdsa_shake_192s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_192s_sign_hardened,
    .verify = c.pq_slhdsa_shake_192s_verify,
});
pub const SlhDsaShake_192f = SlhDsaScheme(.shake_192f, 24, 35664, .{
    .keygen = c.pq_slhdsa_shake_192f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_192f_sign_hardened,
    .verify = c.pq_slhdsa_shake_192f_verify,
});
pub const SlhDsaShake_256s = SlhDsaScheme(.shake_256s, 32, 29792, .{
    .keygen = c.pq_slhdsa_shake_256s_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_256s_sign_hardened,
    .verify = c.pq_slhdsa_shake_256s_verify,
});
pub const SlhDsaShake_256f = SlhDsaScheme(.shake_256f, 32, 49856, .{
    .keygen = c.pq_slhdsa_shake_256f_keygen_internal,
    .sign_hardened = c.pq_slhdsa_shake_256f_sign_hardened,
    .verify = c.pq_slhdsa_shake_256f_verify,
});

/// Multi-threaded, top-layer-cached SLH-DSA Signer (available on POSIX targets).
pub const SlhDsaSigner = struct {
    handle: *c.SignerHandle,

    pub fn heapBytes(set: SlhDsaSet, cached_layers: u8) usize {
        if (!has_signer) return 0;
        return c.clever_slhdsa_signer_bytes(@intFromEnum(set), cached_layers);
    }

    pub fn init(set: SlhDsaSet, sk: []const u8, threads: u32, cached_layers: u32) Error!SlhDsaSigner {
        if (!has_signer) return Error.Unsupported;
        var raw: ?*c.SignerHandle = null;
        const rc = c.clever_slhdsa_signer_new(&raw, @intFromEnum(set), slicePtr(sk), sk.len, threads, cached_layers);
        try mapSignerRc(rc);
        return .{ .handle = raw.? };
    }

    pub fn deinit(self: *SlhDsaSigner) void {
        if (!has_signer) return;
        c.clever_slhdsa_signer_free(self.handle);
    }

    pub fn signInto(
        self: *SlhDsaSigner,
        msg: []const u8,
        ctx: []const u8,
        addrnd: ?[]const u8,
        out_sig: []u8,
    ) Error!usize {
        if (!has_signer) return Error.Unsupported;
        var written: usize = 0;
        const rnd_ptr: ?[*]const u8 = if (addrnd) |r| (if (r.len == 0) null else r.ptr) else null;
        const rnd_len: usize = if (addrnd) |r| r.len else 0;
        const rc = c.clever_slhdsa_signer_sign(
            self.handle,
            if (msg.len == 0) null else msg.ptr,
            msg.len,
            if (ctx.len == 0) null else ctx.ptr,
            ctx.len,
            rnd_ptr,
            rnd_len,
            out_sig.ptr,
            out_sig.len,
            &written,
        );
        try mapSignerRc(rc);
        return written;
    }

    fn mapSignerRc(rc: c_int) Error!void {
        return switch (rc) {
            0 => {},
            -1 => Error.InvalidLength,
            -2 => Error.Busy,
            -3 => Error.OutOfMemory,
            -4 => Error.ThreadError,
            -5 => Error.FaultDetected,
            else => Error.SigningFailed,
        };
    }
};

// ============================ Unit tests ============================

test "ML-KEM-768 and ML-KEM-1024 roundtrip" {
    const d: [32]u8 = @splat(0x11);
    const z: [32]u8 = @splat(0x22);
    const m: [32]u8 = @splat(0x33);

    const kp768 = MlKem768.keygenInternal(&d, &z);
    try std.testing.expect(MlKem768.checkEk(&kp768.ek));
    try std.testing.expect(MlKem768.checkDk(&kp768.dk));
    const enc768 = MlKem768.encapsInternal(&kp768.ek, &m);
    const ss768 = MlKem768.decaps(&kp768.dk, &enc768.ct);
    try std.testing.expectEqualSlices(u8, &enc768.ss, &ss768);

    const kp1024 = MlKem1024.keygenInternal(&d, &z);
    try std.testing.expect(MlKem1024.checkEk(&kp1024.ek));
    try std.testing.expect(MlKem1024.checkDk(&kp1024.dk));
    const enc1024 = MlKem1024.encapsInternal(&kp1024.ek, &m);
    const ss1024 = MlKem1024.decaps(&kp1024.dk, &enc1024.ct);
    try std.testing.expectEqualSlices(u8, &enc1024.ss, &ss1024);
}

test "ML-DSA-44, 65, 87 roundtrip and tamper rejection" {
    const xi: [32]u8 = @splat(0x44);
    const msg = "clever-pq zig ml-dsa test";
    const ctx = "zig-ctx";

    inline for (.{ MlDsa44, MlDsa65, MlDsa87 }) |Scheme| {
        const kp = Scheme.keygenInternal(&xi);
        var sig = try Scheme.sign(&kp.sk, msg, ctx, null);
        try std.testing.expect(Scheme.verify(&kp.pk, msg, ctx, &sig));
        sig[0] ^= 1;
        try std.testing.expect(!Scheme.verify(&kp.pk, msg, ctx, &sig));
    }
}

test "SLH-DSA hardened sign/verify and multi-threaded cached Signer" {
    const sk_seed: [16]u8 = @splat(0x55);
    const sk_prf: [16]u8 = @splat(0x66);
    const pk_seed: [16]u8 = @splat(0x77);
    const rnd: [16]u8 = @splat(0x88);
    const msg = "clever-pq zig slh-dsa test";
    const ctx = "zig-slh";

    inline for (.{ SlhDsaSha2_128f, SlhDsaShake_128f, SlhDsaSha2_128s }) |Scheme| {
        const kp = Scheme.keygenInternal(&sk_seed, &sk_prf, &pk_seed);
        var sig = try Scheme.sign(&kp.sk, msg, ctx, &rnd);
        try std.testing.expect(Scheme.verify(&kp.pk, msg, ctx, &sig));
        sig[0] ^= 0x80;
        try std.testing.expect(!Scheme.verify(&kp.pk, msg, ctx, &sig));
    }

    if (has_signer) {
        const kp = SlhDsaSha2_128f.keygenInternal(&sk_seed, &sk_prf, &pk_seed);
        try std.testing.expect(SlhDsaSigner.heapBytes(.sha2_128f, 1) > 0);
        var signer = try SlhDsaSigner.init(.sha2_128f, &kp.sk, 4, 1);
        defer signer.deinit();

        var sig: [SlhDsaSha2_128f.sig_len]u8 = undefined;
        const written = try signer.signInto(msg, ctx, &rnd, &sig);
        try std.testing.expectEqual(@as(usize, SlhDsaSha2_128f.sig_len), written);
        try std.testing.expect(SlhDsaSha2_128f.verify(&kp.pk, msg, ctx, &sig));
    }
}
