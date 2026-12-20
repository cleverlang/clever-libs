import CCleverPQ
import Foundation

#if canImport(Security)
import Security
#endif

public enum CleverPQError: Error, Equatable, Sendable {
    case invalidLength(expected: Int, actual: Int)
    case contextTooLong(Int)
    case signingFailed
    case faultDetected
    case randomFailure
    case signerError(Int32)
}

private func randomBytes(_ count: Int) throws -> [UInt8] {
    var out = [UInt8](repeating: 0, count: count)
    #if canImport(Security)
    let status = SecRandomCopyBytes(kSecRandomDefault, count, &out)
    guard status == errSecSuccess else { throw CleverPQError.randomFailure }
    #else
    var rng = SystemRandomNumberGenerator()
    for i in 0..<count {
        out[i] = UInt8.random(in: 0...255, using: &rng)
    }
    #endif
    return out
}

@inline(__always)
private func withNonNullPointer<R>(_ data: [UInt8], _ body: (UnsafePointer<UInt8>) -> R) -> R {
    if data.isEmpty {
        var dummy: UInt8 = 0
        return withUnsafePointer(to: &dummy, body)
    }
    return data.withUnsafeBufferPointer { body($0.baseAddress!) }
}

// MARK: - FIPS 203: ML-KEM

public enum MLKEMParameterSet: Sendable {
    case mlkem768
    case mlkem1024

    public var ekBytes: Int { self == .mlkem768 ? 1184 : 1568 }
    public var dkBytes: Int { self == .mlkem768 ? 2400 : 3168 }
    public var ctBytes: Int { self == .mlkem768 ? 1088 : 1568 }
    public var ssBytes: Int { 32 }

    public struct KeyPair: Sendable {
        public let ek: [UInt8]
        public let dk: [UInt8]
    }

    public struct EncapsResult: Sendable {
        public let ciphertext: [UInt8]
        public let sharedSecret: [UInt8]
    }

    public func generateKeyPair() throws -> KeyPair {
        try keygenInternal(d: randomBytes(32), z: randomBytes(32))
    }

    public func keygenInternal(d: [UInt8], z: [UInt8]) throws -> KeyPair {
        guard d.count == 32 else { throw CleverPQError.invalidLength(expected: 32, actual: d.count) }
        guard z.count == 32 else { throw CleverPQError.invalidLength(expected: 32, actual: z.count) }
        var ek = [UInt8](repeating: 0, count: ekBytes)
        var dk = [UInt8](repeating: 0, count: dkBytes)
        switch self {
        case .mlkem768:
            pq_mlkem768_keygen_internal(&ek, &dk, d, z)
        case .mlkem1024:
            pq_mlkem1024_keygen_internal(&ek, &dk, d, z)
        }
        return KeyPair(ek: ek, dk: dk)
    }

    public func encapsulate(ek: [UInt8]) throws -> EncapsResult {
        try encapsInternal(ek: ek, m: randomBytes(32))
    }

    public func encapsInternal(ek: [UInt8], m: [UInt8]) throws -> EncapsResult {
        guard ek.count == ekBytes else { throw CleverPQError.invalidLength(expected: ekBytes, actual: ek.count) }
        guard m.count == 32 else { throw CleverPQError.invalidLength(expected: 32, actual: m.count) }
        var ct = [UInt8](repeating: 0, count: ctBytes)
        var ss = [UInt8](repeating: 0, count: ssBytes)
        switch self {
        case .mlkem768:
            pq_mlkem768_encaps_internal(&ct, &ss, ek, m)
        case .mlkem1024:
            pq_mlkem1024_encaps_internal(&ct, &ss, ek, m)
        }
        return EncapsResult(ciphertext: ct, sharedSecret: ss)
    }

    public func decapsulate(dk: [UInt8], ciphertext: [UInt8]) throws -> [UInt8] {
        guard dk.count == dkBytes else { throw CleverPQError.invalidLength(expected: dkBytes, actual: dk.count) }
        guard ciphertext.count == ctBytes else { throw CleverPQError.invalidLength(expected: ctBytes, actual: ciphertext.count) }
        var ss = [UInt8](repeating: 0, count: ssBytes)
        switch self {
        case .mlkem768:
            pq_mlkem768_decaps(&ss, dk, ciphertext)
        case .mlkem1024:
            pq_mlkem1024_decaps(&ss, dk, ciphertext)
        }
        return ss
    }

    public func checkEK(_ ek: [UInt8]) -> Bool {
        guard ek.count == ekBytes else { return false }
        return self == .mlkem768 ? pq_mlkem768_check_ek(ek) : pq_mlkem1024_check_ek(ek)
    }

    public func checkDK(_ dk: [UInt8]) -> Bool {
        guard dk.count == dkBytes else { return false }
        return self == .mlkem768 ? pq_mlkem768_check_dk(dk) : pq_mlkem1024_check_dk(dk)
    }
}

// MARK: - FIPS 204: ML-DSA

public enum MLDSAParameterSet: Sendable {
    case mldsa44
    case mldsa65
    case mldsa87

    public var pkBytes: Int {
        switch self {
        case .mldsa44: return 1312
        case .mldsa65: return 1952
        case .mldsa87: return 2592
        }
    }

    public var skBytes: Int {
        switch self {
        case .mldsa44: return 2560
        case .mldsa65: return 4032
        case .mldsa87: return 4896
        }
    }

    public var sigBytes: Int {
        switch self {
        case .mldsa44: return 2420
        case .mldsa65: return 3309
        case .mldsa87: return 4627
        }
    }

    public struct KeyPair: Sendable {
        public let publicKey: [UInt8]
        public let secretKey: [UInt8]
    }

    public func generateKeyPair() throws -> KeyPair {
        try keygenInternal(xi: randomBytes(32))
    }

    public func keygenInternal(xi: [UInt8]) throws -> KeyPair {
        guard xi.count == 32 else { throw CleverPQError.invalidLength(expected: 32, actual: xi.count) }
        var pk = [UInt8](repeating: 0, count: pkBytes)
        var sk = [UInt8](repeating: 0, count: skBytes)
        switch self {
        case .mldsa44: pq_mldsa44_keygen_internal(&pk, &sk, xi)
        case .mldsa65: pq_mldsa65_keygen_internal(&pk, &sk, xi)
        case .mldsa87: pq_mldsa87_keygen_internal(&pk, &sk, xi)
        }
        return KeyPair(publicKey: pk, secretKey: sk)
    }

    public func sign(secretKey: [UInt8], message: [UInt8], context: [UInt8] = [], deterministic: Bool = false) throws -> [UInt8] {
        guard secretKey.count == skBytes else { throw CleverPQError.invalidLength(expected: skBytes, actual: secretKey.count) }
        guard context.count <= 255 else { throw CleverPQError.contextTooLong(context.count) }
        let rnd = deterministic ? [UInt8](repeating: 0, count: 32) : try randomBytes(32)
        var sig = [UInt8](repeating: 0, count: sigBytes)
        let ok: Bool = withNonNullPointer(message) { mp in
            withNonNullPointer(context) { cp in
                switch self {
                case .mldsa44:
                    return pq_mldsa44_sign(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd)
                case .mldsa65:
                    return pq_mldsa65_sign(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd)
                case .mldsa87:
                    return pq_mldsa87_sign(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd)
                }
            }
        }
        guard ok else { throw CleverPQError.signingFailed }
        return sig
    }

    public func verify(publicKey: [UInt8], message: [UInt8], signature: [UInt8], context: [UInt8] = []) -> Bool {
        guard publicKey.count == pkBytes, signature.count == sigBytes, context.count <= 255 else { return false }
        return withNonNullPointer(message) { mp in
            withNonNullPointer(context) { cp in
                switch self {
                case .mldsa44:
                    return pq_mldsa44_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .mldsa65:
                    return pq_mldsa65_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .mldsa87:
                    return pq_mldsa87_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                }
            }
        }
    }
}

// MARK: - FIPS 205: SLH-DSA

public enum SLHDSAParameterSet: UInt8, CaseIterable, Sendable {
    case sha2_128s = 1
    case sha2_128f = 2
    case sha2_192s = 3
    case sha2_192f = 4
    case sha2_256s = 5
    case sha2_256f = 6
    case shake_128s = 7
    case shake_128f = 8
    case shake_192s = 9
    case shake_192f = 10
    case shake_256s = 11
    case shake_256f = 12

    public var n: Int {
        switch self {
        case .sha2_128s, .sha2_128f, .shake_128s, .shake_128f: return 16
        case .sha2_192s, .sha2_192f, .shake_192s, .shake_192f: return 24
        case .sha2_256s, .sha2_256f, .shake_256s, .shake_256f: return 32
        }
    }

    public var pkBytes: Int { 2 * n }
    public var skBytes: Int { 4 * n }

    public var sigBytes: Int {
        switch self {
        case .sha2_128s, .shake_128s: return 7856
        case .sha2_128f, .shake_128f: return 17088
        case .sha2_192s, .shake_192s: return 16224
        case .sha2_192f, .shake_192f: return 35664
        case .sha2_256s, .shake_256s: return 29792
        case .sha2_256f, .shake_256f: return 49856
        }
    }

    public struct KeyPair: Sendable {
        public let publicKey: [UInt8]
        public let secretKey: [UInt8]
    }

    public func generateKeyPair() throws -> KeyPair {
        try keygenInternal(skSeed: randomBytes(n), skPrf: randomBytes(n), pkSeed: randomBytes(n))
    }

    public func keygenInternal(skSeed: [UInt8], skPrf: [UInt8], pkSeed: [UInt8]) throws -> KeyPair {
        guard skSeed.count == n else { throw CleverPQError.invalidLength(expected: n, actual: skSeed.count) }
        guard skPrf.count == n else { throw CleverPQError.invalidLength(expected: n, actual: skPrf.count) }
        guard pkSeed.count == n else { throw CleverPQError.invalidLength(expected: n, actual: pkSeed.count) }
        var pk = [UInt8](repeating: 0, count: pkBytes)
        var sk = [UInt8](repeating: 0, count: skBytes)
        switch self {
        case .sha2_128s: pq_slhdsa_sha2_128s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .sha2_128f: pq_slhdsa_sha2_128f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .sha2_192s: pq_slhdsa_sha2_192s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .sha2_192f: pq_slhdsa_sha2_192f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .sha2_256s: pq_slhdsa_sha2_256s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .sha2_256f: pq_slhdsa_sha2_256f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_128s: pq_slhdsa_shake_128s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_128f: pq_slhdsa_shake_128f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_192s: pq_slhdsa_shake_192s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_192f: pq_slhdsa_shake_192f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_256s: pq_slhdsa_shake_256s_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        case .shake_256f: pq_slhdsa_shake_256f_keygen_internal(&pk, &sk, skSeed, skPrf, pkSeed)
        }
        return KeyPair(publicKey: pk, secretKey: sk)
    }

    /// Fault-hardened SLH-DSA signing (FIPS 205 Algorithm 22 + self-verification).
    public func sign(secretKey: [UInt8], message: [UInt8], context: [UInt8] = [], deterministic: Bool = false) throws -> [UInt8] {
        guard secretKey.count == skBytes else { throw CleverPQError.invalidLength(expected: skBytes, actual: secretKey.count) }
        guard context.count <= 255 else { throw CleverPQError.contextTooLong(context.count) }
        let rnd = deterministic ? [UInt8](repeating: 0, count: n) : try randomBytes(n)
        let hedged = !deterministic
        var sig = [UInt8](repeating: 0, count: sigBytes)
        let ok: Bool = withNonNullPointer(message) { mp in
            withNonNullPointer(context) { cp in
                switch self {
                case .sha2_128s: return pq_slhdsa_sha2_128s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .sha2_128f: return pq_slhdsa_sha2_128f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .sha2_192s: return pq_slhdsa_sha2_192s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .sha2_192f: return pq_slhdsa_sha2_192f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .sha2_256s: return pq_slhdsa_sha2_256s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .sha2_256f: return pq_slhdsa_sha2_256f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_128s: return pq_slhdsa_shake_128s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_128f: return pq_slhdsa_shake_128f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_192s: return pq_slhdsa_shake_192s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_192f: return pq_slhdsa_shake_192f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_256s: return pq_slhdsa_shake_256s_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                case .shake_256f: return pq_slhdsa_shake_256f_sign_hardened(&sig, secretKey, mp, UInt64(message.count), cp, UInt64(context.count), rnd, hedged)
                }
            }
        }
        guard ok else { throw CleverPQError.faultDetected }
        return sig
    }

    public func verify(publicKey: [UInt8], message: [UInt8], signature: [UInt8], context: [UInt8] = []) -> Bool {
        guard publicKey.count == pkBytes, signature.count == sigBytes, context.count <= 255 else { return false }
        return withNonNullPointer(message) { mp in
            withNonNullPointer(context) { cp in
                switch self {
                case .sha2_128s: return pq_slhdsa_sha2_128s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .sha2_128f: return pq_slhdsa_sha2_128f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .sha2_192s: return pq_slhdsa_sha2_192s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .sha2_192f: return pq_slhdsa_sha2_192f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .sha2_256s: return pq_slhdsa_sha2_256s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .sha2_256f: return pq_slhdsa_sha2_256f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_128s: return pq_slhdsa_shake_128s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_128f: return pq_slhdsa_shake_128f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_192s: return pq_slhdsa_shake_192s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_192f: return pq_slhdsa_shake_192f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_256s: return pq_slhdsa_shake_256s_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                case .shake_256f: return pq_slhdsa_shake_256f_verify(publicKey, mp, UInt64(message.count), cp, UInt64(context.count), signature)
                }
            }
        }
    }
}

/// Multi-threaded, top-layer-cached SLH-DSA Signer.
public final class SLHDSASigner {
    public let parameterSet: SLHDSAParameterSet
    private var handle: OpaquePointer?

    public static func heapBytes(for set: SLHDSAParameterSet, cachedLayers: UInt8) -> Int {
        Int(clever_slhdsa_signer_bytes(set.rawValue, cachedLayers))
    }

    public init(parameterSet: SLHDSAParameterSet, secretKey: [UInt8], threads: UInt32 = 4, cachedLayers: UInt32 = 1) throws {
        guard secretKey.count == parameterSet.skBytes else {
            throw CleverPQError.invalidLength(expected: parameterSet.skBytes, actual: secretKey.count)
        }
        var raw: OpaquePointer?
        let rc = clever_slhdsa_signer_new(&raw, parameterSet.rawValue, secretKey, secretKey.count, threads, cachedLayers)
        guard rc == 0, let valid = raw else {
            throw CleverPQError.signerError(rc)
        }
        self.parameterSet = parameterSet
        self.handle = valid
    }

    deinit {
        if let h = handle {
            clever_slhdsa_signer_free(h)
        }
    }

    public func sign(message: [UInt8], context: [UInt8] = [], deterministic: Bool = false) throws -> [UInt8] {
        guard context.count <= 255 else { throw CleverPQError.contextTooLong(context.count) }
        guard let h = handle else { throw CleverPQError.signingFailed }
        let rnd: [UInt8] = deterministic ? [] : try randomBytes(parameterSet.n)
        var sig = [UInt8](repeating: 0, count: parameterSet.sigBytes)
        var written: Int = 0
        let rc: Int32 = message.withUnsafeBufferPointer { mp in
            context.withUnsafeBufferPointer { cp in
                rnd.withUnsafeBufferPointer { rp in
                    clever_slhdsa_signer_sign(
                        h,
                        mp.baseAddress,
                        mp.count,
                        cp.baseAddress,
                        cp.count,
                        rp.baseAddress,
                        rp.count,
                        &sig,
                        sig.count,
                        &written
                    )
                }
            }
        }
        guard rc == 0 else {
            if rc == -5 { throw CleverPQError.faultDetected }
            throw CleverPQError.signerError(rc)
        }
        return sig
    }
}
