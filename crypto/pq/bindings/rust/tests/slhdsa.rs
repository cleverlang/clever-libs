//! SLH-DSA: round trip and tamper rejection for every parameter set, plus NIST ACVP checks
//! against `<repo>/tests/vectors/slhdsa`.
//!
//! By default the ACVP check runs one sigGen case per (test group, hash) combination, which covers
//! every interface / pre-hash / deterministic combination, plus every keyGen and sigVer case.
//! Set `CLEVER_PQ_ACVP_FULL=1` to run every sigGen case.
#![cfg(all(cpq_slhdsa, feature = "os-rng"))]

use clever_pq::slh_dsa::{PreHash, SlhDsaParam};
use clever_pq::{Error, Randomness};
use std::collections::{HashMap, HashSet};
use std::path::PathBuf;

const ALL_CTX: [u8; 255] = [0x5a; 255];

fn flip(bytes: &[u8], i: usize) -> Vec<u8> {
    let mut v = bytes.to_vec();
    v[i] ^= 1;
    v
}

fn roundtrip(p: SlhDsaParam) {
    let n = p.n();
    let seed: Vec<u8> = (0..3 * n as u8).collect();
    let (pk, sk) = p.keygen_internal(&seed[..n], &seed[n..2 * n], &seed[2 * n..]).unwrap();
    assert_eq!(pk.len(), p.public_key_len());
    assert_eq!(sk.len(), p.secret_key_len());
    assert_eq!(&sk[2 * n..], &pk[..], "sk = SK.seed || SK.prf || PK.seed || PK.root");

    let msg = b"clever-pq SLH-DSA binding test";
    let ctx = b"ctx";
    let addrnd = vec![0xa5u8; n];

    // Pure, deterministic: reproducible and verifiable.
    let sig = p.sign(&sk, msg, ctx, Randomness::Deterministic).unwrap();
    assert_eq!(sig.len(), p.signature_len());
    assert_eq!(sig, p.sign(&sk, msg, ctx, Randomness::Deterministic).unwrap());
    assert!(p.verify(&pk, msg, ctx, &sig));

    // Tamper rejection.
    assert!(!p.verify(&pk, b"clever-pq SLH-DSA binding tesT", ctx, &sig), "message");
    assert!(!p.verify(&pk, msg, b"ctX", &sig), "context");
    assert!(!p.verify(&pk, msg, b"", &sig), "empty context");
    assert!(!p.verify(&flip(&pk, 0), msg, ctx, &sig), "PK.seed");
    assert!(!p.verify(&flip(&pk, pk.len() - 1), msg, ctx, &sig), "PK.root");
    for i in [0, n, sig.len() / 2, sig.len() - 1] {
        assert!(!p.verify(&pk, msg, ctx, &flip(&sig, i)), "signature byte {i}");
    }
    assert!(!p.verify(&pk, msg, ctx, &sig[..sig.len() - 1]), "short signature");
    assert!(!p.verify(&pk, msg, ctx, &[&sig[..], &[0]].concat()), "long signature");
    assert!(!p.verify(&pk[..pk.len() - 1], msg, ctx, &sig), "short public key");
    assert!(!p.verify_internal(&pk, msg, &sig), "pure signature must not verify as internal");

    // Hedged signatures differ from deterministic ones but still verify.
    let hedged = p.sign(&sk, msg, ctx, Randomness::Hedged(&addrnd)).unwrap();
    assert_ne!(hedged, sig);
    assert!(p.verify(&pk, msg, ctx, &hedged));
    let os = p.sign(&sk, msg, ctx, Randomness::Os).unwrap();
    assert!(p.verify(&pk, msg, ctx, &os));

    // Fault-hardened signer is bit-identical to the plain one.
    assert_eq!(p.sign_hardened(&sk, msg, ctx, Randomness::Hedged(&addrnd)).unwrap(), hedged);
    // ... and refuses to release a signature for an inconsistent key (corrupted PK.root).
    let bad_sk = flip(&sk, sk.len() - 1);
    assert_eq!(p.sign_hardened(&bad_sk, msg, ctx, Randomness::Deterministic), Err(Error::FaultDetected));

    // Internal interface.
    let isig = p.sign_internal(&sk, msg, Randomness::Hedged(&addrnd)).unwrap();
    assert!(p.verify_internal(&pk, msg, &isig));
    assert!(!p.verify_internal(&pk, b"other", &isig));
    assert!(!p.verify(&pk, msg, b"", &isig));

    // Pre-hash: one hash per set (rotating), all 12 are covered by the ACVP test.
    let ph = PreHash::ALL[SlhDsaParam::ALL.iter().position(|&q| q == p).unwrap()];
    let psig = p.sign_prehash(&sk, msg, ctx, ph, Randomness::Deterministic).unwrap();
    assert!(p.verify_prehash(&pk, msg, ctx, ph, &psig));
    let other = PreHash::from_id(ph.id() % 12 + 1).unwrap();
    assert!(!p.verify_prehash(&pk, msg, ctx, other, &psig), "wrong pre-hash");
    assert!(!p.verify_prehash(&pk, b"x", ctx, ph, &psig), "wrong message");
    assert!(!p.verify(&pk, msg, ctx, &psig), "HashSLH-DSA signature must not verify as pure");

    // Edge cases: empty message and context, maximal context, over-long context.
    let esig = p.sign(&sk, b"", b"", Randomness::Deterministic).unwrap();
    assert!(p.verify(&pk, b"", b"", &esig));
    let lsig = p.sign(&sk, msg, &ALL_CTX, Randomness::Deterministic).unwrap();
    assert!(p.verify(&pk, msg, &ALL_CTX, &lsig));
    let long_ctx = [0u8; 256];
    assert_eq!(p.sign(&sk, msg, &long_ctx, Randomness::Deterministic), Err(Error::ContextTooLong(256)));
    assert!(!p.verify(&pk, msg, &long_ctx, &lsig));

    // Length validation.
    assert!(matches!(p.sign(&sk[1..], msg, ctx, Randomness::Deterministic), Err(Error::InvalidLength { .. })));
    assert!(matches!(p.sign(&sk, msg, ctx, Randomness::Hedged(&addrnd[1..])), Err(Error::InvalidLength { .. })));
    assert!(matches!(p.keygen_internal(&seed[..n - 1], &seed[..n], &seed[..n]), Err(Error::InvalidLength { .. })));

    // OS-random key generation.
    let (pk2, sk2) = p.keygen().unwrap();
    assert_ne!(pk2, pk);
    let sig2 = p.sign(&sk2, msg, b"", Randomness::default()).unwrap();
    assert!(p.verify(&pk2, msg, b"", &sig2));
    assert!(!p.verify(&pk, msg, b"", &sig2), "signature under another key");
}

// ---------------------------------------------------------------- ACVP

type Vector = HashMap<String, String>;

fn vectors(p: SlhDsaParam, op: &str) -> Vec<Vector> {
    let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../tests/vectors/slhdsa");
    let path = dir.join(format!("{}_{op}.vec", p.tag()));
    let text = std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
    let mut out = Vec::new();
    let mut cur = Vector::new();
    for line in text.lines().chain(std::iter::once("")) {
        if line.starts_with('#') {
            continue;
        }
        if line.trim().is_empty() {
            if !cur.is_empty() {
                out.push(std::mem::take(&mut cur));
            }
            continue;
        }
        let (k, v) = line.split_once('=').expect("key=value");
        cur.insert(k.to_owned(), v.to_owned());
    }
    assert!(!out.is_empty(), "no vectors in {}", path.display());
    out
}

fn hex(v: &Vector, k: &str) -> Vec<u8> {
    let s = &v[k];
    assert!(s.len() % 2 == 0, "odd hex in {k}");
    (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect()
}

fn acvp(p: SlhDsaParam) {
    let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../tests/vectors/slhdsa");
    if !dir.join(format!("{}_keygen.vec", p.tag())).is_file() {
        eprintln!("{p}: skipping SLH-DSA ACVP (tests/vectors/slhdsa not imported)");
        return;
    }
    let n = p.n();
    let full = std::env::var("CLEVER_PQ_ACVP_FULL").as_deref() == Ok("1");

    let mut keygen = 0;
    for v in vectors(p, "keygen") {
        let (pk, sk) = p.keygen_internal(&hex(&v, "skSeed"), &hex(&v, "skPrf"), &hex(&v, "pkSeed")).unwrap();
        assert_eq!(pk, hex(&v, "pk"), "{p} keyGen tcId={}", v["tcId"]);
        assert_eq!(&sk[..], &hex(&v, "sk")[..], "{p} keyGen tcId={}", v["tcId"]);
        keygen += 1;
    }

    let mut seen = HashSet::new();
    let mut siggen = 0;
    for v in vectors(p, "siggen") {
        if !full && !seen.insert((v["tgId"].clone(), v["hashAlg"].clone())) {
            continue;
        }
        let sk = hex(&v, "sk");
        let msg = hex(&v, "message");
        let addrnd = hex(&v, "addrnd");
        let rnd = if v["deterministic"] == "1" { Randomness::Deterministic } else { Randomness::Hedged(&addrnd) };
        let sig = match (v["interface"].as_str(), v["preHash"].as_str()) {
            ("internal", _) => p.sign_internal(&sk, &msg, rnd).unwrap(),
            ("external", "pure") => p.sign(&sk, &msg, &hex(&v, "context"), rnd).unwrap(),
            ("external", "preHash") => {
                let ph: PreHash = v["hashAlg"].parse().unwrap();
                p.sign_prehash(&sk, &msg, &hex(&v, "context"), ph, rnd).unwrap()
            }
            other => panic!("unexpected {other:?}"),
        };
        assert!(sig == hex(&v, "signature"), "{p} sigGen tcId={} ({} {})", v["tcId"], v["interface"], v["hashAlg"]);
        // The secret key embeds the public key: sk = SK.seed || SK.prf || PK.seed || PK.root.
        let pk = &sk[2 * n..];
        let ok = match (v["interface"].as_str(), v["preHash"].as_str()) {
            ("internal", _) => p.verify_internal(pk, &msg, &sig),
            ("external", "pure") => p.verify(pk, &msg, &hex(&v, "context"), &sig),
            _ => p.verify_prehash(pk, &msg, &hex(&v, "context"), v["hashAlg"].parse().unwrap(), &sig),
        };
        assert!(ok, "{p} sigGen tcId={} does not verify", v["tcId"]);
        siggen += 1;
    }

    let mut sigver = 0;
    let mut length_gated = 0;
    for v in vectors(p, "sigver") {
        let (pk, msg, sig) = (hex(&v, "pk"), hex(&v, "message"), hex(&v, "signature"));
        if sig.len() != p.signature_len() {
            length_gated += 1;
        }
        let got = match (v["interface"].as_str(), v["preHash"].as_str()) {
            ("internal", _) => p.verify_internal(&pk, &msg, &sig),
            ("external", "pure") => p.verify(&pk, &msg, &hex(&v, "context"), &sig),
            ("external", "preHash") => {
                p.verify_prehash(&pk, &msg, &hex(&v, "context"), v["hashAlg"].parse().unwrap(), &sig)
            }
            other => panic!("unexpected {other:?}"),
        };
        assert_eq!(got, v["testPassed"] == "1", "{p} sigVer tcId={} ({})", v["tcId"], v["reason"]);
        sigver += 1;
    }
    assert!(length_gated > 0, "expected wrong-length sigVer cases");
    eprintln!("{p}: ACVP keyGen {keygen}, sigGen {siggen}, sigVer {sigver} ({length_gated} wrong-length) OK");
}

macro_rules! per_set {
    ($($name:ident => $p:ident),* $(,)?) => {
        mod roundtrip { use super::*; $( #[test] fn $name() { roundtrip(SlhDsaParam::$p) } )* }
        mod acvp { use super::*; $( #[test] fn $name() { acvp(SlhDsaParam::$p) } )* }
    };
}

per_set! {
    sha2_128s => Sha2_128s, sha2_128f => Sha2_128f, sha2_192s => Sha2_192s,
    sha2_192f => Sha2_192f, sha2_256s => Sha2_256s, sha2_256f => Sha2_256f,
    shake_128s => Shake_128s, shake_128f => Shake_128f, shake_192s => Shake_192s,
    shake_192f => Shake_192f, shake_256s => Shake_256s, shake_256f => Shake_256f,
}

#[test]
fn all_prehash_functions_roundtrip() {
    let p = SlhDsaParam::Sha2_128f;
    let (pk, sk) = p.keygen().unwrap();
    for ph in PreHash::ALL {
        let sig = p.sign_prehash(&sk, b"m", b"c", ph, Randomness::Os).unwrap();
        assert!(p.verify_prehash(&pk, b"m", b"c", ph, &sig), "{}", ph.name());
    }
}
