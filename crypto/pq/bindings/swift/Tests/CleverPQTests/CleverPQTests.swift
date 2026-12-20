import CleverPQ
import XCTest

final class CleverPQTests: XCTestCase {
    func testMLKEMRoundtrip() throws {
        for set in [MLKEMParameterSet.mlkem768, .mlkem1024] {
            let kp = try set.generateKeyPair()
            XCTAssertTrue(set.checkEK(kp.ek))
            XCTAssertTrue(set.checkDK(kp.dk))
            let enc = try set.encapsulate(ek: kp.ek)
            let ss = try set.decapsulate(dk: kp.dk, ciphertext: enc.ciphertext)
            XCTAssertEqual(enc.sharedSecret, ss)
        }
    }

    func testMLDSARoundtripAndTamper() throws {
        let msg = Array("clever-pq swift ml-dsa test".utf8)
        let ctx = Array("swift-ctx".utf8)
        for set in [MLDSAParameterSet.mldsa44, .mldsa65, .mldsa87] {
            let kp = try set.generateKeyPair()
            var sig = try set.sign(secretKey: kp.secretKey, message: msg, context: ctx)
            XCTAssertTrue(set.verify(publicKey: kp.publicKey, message: msg, signature: sig, context: ctx))
            sig[0] ^= 0x01
            XCTAssertFalse(set.verify(publicKey: kp.publicKey, message: msg, signature: sig, context: ctx))
        }
    }

    func testSLHDSARoundtripAndCachedSigner() throws {
        let msg = Array("clever-pq swift slh-dsa test".utf8)
        let ctx = Array("swift-slh".utf8)
        for set in [SLHDSAParameterSet.sha2_128f, .shake_128f, .sha2_128s] {
            let kp = try set.generateKeyPair()
            var sig = try set.sign(secretKey: kp.secretKey, message: msg, context: ctx)
            XCTAssertTrue(set.verify(publicKey: kp.publicKey, message: msg, signature: sig, context: ctx))
            sig[0] ^= 0x80
            XCTAssertFalse(set.verify(publicKey: kp.publicKey, message: msg, signature: sig, context: ctx))
        }

        let kp = try SLHDSAParameterSet.sha2_128f.generateKeyPair()
        XCTAssertGreaterThan(SLHDSASigner.heapBytes(for: .sha2_128f, cachedLayers: 1), 0)
        let signer = try SLHDSASigner(parameterSet: .sha2_128f, secretKey: kp.secretKey, threads: 4, cachedLayers: 1)
        let sig = try signer.sign(message: msg, context: ctx)
        XCTAssertTrue(SLHDSAParameterSet.sha2_128f.verify(publicKey: kp.publicKey, message: msg, signature: sig, context: ctx))
    }
}
