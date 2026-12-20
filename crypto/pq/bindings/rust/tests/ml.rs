//! ML-KEM and ML-DSA: round trip, tamper rejection and NIST ACVP keyGen / encapsulation checks
//! against `<repo>/tests/vectors`.

use std::collections::HashMap;
use std::path::PathBuf;

type Vector = HashMap<String, String>;

#[allow(dead_code)]
fn vectors(name: &str) -> Vec<Vector> {
    let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../tests/vectors").join(name);
    let text = std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
    let text = text.replace("\r\n", "\n");
    text.split("\n\n")
        .map(|stanza| {
            stanza
                .lines()
                .filter(|l| !l.starts_with('#') && l.contains('='))
                .map(|l| {
                    let (k, v) = l.split_once('=').unwrap();
                    (k.to_owned(), v.to_owned())
                })
                .collect::<Vector>()
        })
        .filter(|v| !v.is_empty())
        .collect()
}

#[allow(dead_code)]
fn hex(v: &Vector, k: &str) -> Vec<u8> {
    let s = &v[k];
    (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect()
}

#[cfg(all(cpq_mlkem, feature = "os-rng"))]
mod ml_kem {
    use super::*;
    use clever_pq::ml_kem::MlKemParam;
    use clever_pq::Error;

    #[test]
    fn roundtrip_and_tamper() {
        for p in MlKemParam::ALL {
            let (ek, dk) = p.keygen().unwrap();
            assert!(p.check_encaps_key(&ek) && p.check_decaps_key(&dk));
            let (ct, ss) = p.encaps(&ek).unwrap();
            assert_eq!(p.decaps(&dk, &ct).unwrap().as_bytes(), ss.as_bytes(), "{}", p.name());
            let mut bad = ct.clone();
            bad[0] ^= 1;
            assert_ne!(p.decaps(&dk, &bad).unwrap().as_bytes(), ss.as_bytes(), "implicit rejection");
            let mut bad_dk = dk.to_vec();
            bad_dk[p.decaps_key_len() - 40] ^= 1; // inside H(ek)
            assert_eq!(p.decaps(&bad_dk, &ct), Err(Error::InvalidKey));
            let bad_ek = vec![0xff; p.encaps_key_len()]; // coefficients >= q
            assert_eq!(p.encaps(&bad_ek).map(|_| ()), Err(Error::InvalidKey));
            assert!(matches!(p.decaps(&dk, &ct[1..]), Err(Error::InvalidLength { .. })));
        }
    }

    #[test]
    fn acvp() {
        for (p, tag) in [(MlKemParam::MlKem768, "768"), (MlKemParam::MlKem1024, "1024")] {
            for v in vectors(&format!("mlkem{tag}_keygen.vec")) {
                let (ek, dk) = p.keygen_internal(&hex(&v, "d"), &hex(&v, "z")).unwrap();
                assert_eq!(ek, hex(&v, "ek"));
                assert_eq!(dk.as_bytes(), &hex(&v, "dk")[..]);
            }
            let mut n = 0;
            for v in vectors(&format!("mlkem{tag}_encapdecap.vec")) {
                if v.get("function").map(String::as_str) == Some("encapsulation") {
                    let (ct, ss) = p.encaps_internal(&hex(&v, "ek"), &hex(&v, "m")).unwrap();
                    assert_eq!(ct, hex(&v, "c"), "tcId={}", v["tcId"]);
                    assert_eq!(ss.as_bytes(), &hex(&v, "k")[..]);
                    n += 1;
                }
            }
            assert!(n > 0);
        }
    }
}

#[cfg(all(cpq_mldsa, feature = "os-rng"))]
mod ml_dsa {
    use super::*;
    use clever_pq::ml_dsa::MlDsaParam;
    use clever_pq::{Error, Randomness};

    #[test]
    fn roundtrip_and_tamper() {
        for p in MlDsaParam::ALL {
            let (pk, sk) = p.keygen().unwrap();
            let sig = p.sign(&sk, b"msg", b"ctx", Randomness::Os).unwrap();
            assert!(p.verify(&pk, b"msg", b"ctx", &sig), "{}", p.name());
            assert!(!p.verify(&pk, b"msG", b"ctx", &sig));
            assert!(!p.verify(&pk, b"msg", b"", &sig));
            let mut bad = sig.clone();
            bad[7] ^= 1;
            assert!(!p.verify(&pk, b"msg", b"ctx", &bad));
            assert!(!p.verify(&pk, b"msg", b"ctx", &sig[1..]));
            let d1 = p.sign(&sk, b"", b"", Randomness::Deterministic).unwrap();
            assert_eq!(d1, p.sign(&sk, b"", b"", Randomness::Deterministic).unwrap());
            assert!(p.verify(&pk, b"", b"", &d1));
            let isig = p.sign_internal(&sk, b"raw", Randomness::Os).unwrap();
            assert!(p.verify_internal(&pk, b"raw", &isig));
            let mu = [7u8; 64];
            let msig = p.sign_mu(&sk, &mu, Randomness::Os).unwrap();
            assert!(p.verify_mu(&pk, &mu, &msig));
            assert!(!p.verify_mu(&pk, &[8u8; 64], &msig));
            assert_eq!(p.sign(&sk, b"m", &[0u8; 256], Randomness::Os), Err(Error::ContextTooLong(256)));
        }
    }

    #[test]
    fn acvp_keygen() {
        for (p, tag) in [(MlDsaParam::MlDsa44, "44"), (MlDsaParam::MlDsa65, "65"), (MlDsaParam::MlDsa87, "87")] {
            for v in vectors(&format!("mldsa{tag}_keygen.vec")) {
                let (pk, sk) = p.keygen_internal(&hex(&v, "seed")).unwrap();
                assert_eq!(pk, hex(&v, "pk"));
                assert_eq!(sk.as_bytes(), &hex(&v, "sk")[..]);
            }
        }
    }
}

#[cfg(all(cpq_mlkem_prepared, feature = "os-rng"))]
mod ml_kem_prepared {
    use super::*;
    use clever_pq::ml_kem::MlKemParam;
    use clever_pq::Error;

    #[test]
    fn matches_plain_api() {
        for p in MlKemParam::ALL {
            for _ in 0..20 {
                let (ek, dk) = p.keygen().unwrap();
                let pek = p.prepare_encaps_key(&ek).unwrap();
                let pdk = p.prepare_decaps_key(&dk).unwrap();
                assert_eq!(pdk.encaps_key(), &pek);
                let m = [0x5a; 32];
                let (ct, ss) = p.encaps_internal(&ek, &m).unwrap();
                let (ct2, ss2) = pek.encaps_internal(&m).unwrap();
                assert_eq!((ct.clone(), ss.as_bytes()), (ct2, ss2.as_bytes()), "{}", p.name());
                assert_eq!(pdk.decaps(&ct).unwrap().as_bytes(), ss.as_bytes());
                let (ct3, ss3) = pek.encaps().unwrap();
                assert_eq!(pdk.decaps(&ct3).unwrap().as_bytes(), ss3.as_bytes());
                let mut bad = ct.clone();
                bad[3] ^= 1;
                assert_eq!(pdk.decaps(&bad).unwrap().as_bytes(), p.decaps(&dk, &bad).unwrap().as_bytes());
                assert!(matches!(pdk.decaps(&ct[1..]), Err(Error::InvalidLength { .. })));
            }
            assert_eq!(p.prepare_encaps_key(&vec![0xff; p.encaps_key_len()]).map(|_| ()), Err(Error::InvalidKey));
            let (_, dk) = p.keygen().unwrap();
            let mut bad_dk = dk.to_vec();
            bad_dk[p.decaps_key_len() - 40] ^= 1;
            assert_eq!(p.prepare_decaps_key(&bad_dk).map(|_| ()), Err(Error::InvalidKey));
        }
    }

    #[test]
    fn acvp() {
        for (p, tag) in [(MlKemParam::MlKem768, "768"), (MlKemParam::MlKem1024, "1024")] {
            let mut n = 0;
            for v in vectors(&format!("mlkem{tag}_encapdecap.vec")) {
                match v.get("function").map(String::as_str) {
                    Some("encapsulation") => {
                        let pek = p.prepare_encaps_key(&hex(&v, "ek")).unwrap();
                        let (ct, ss) = pek.encaps_internal(&hex(&v, "m")).unwrap();
                        assert_eq!(ct, hex(&v, "c"), "tcId={}", v["tcId"]);
                        assert_eq!(ss.as_bytes(), &hex(&v, "k")[..]);
                        n += 1;
                    }
                    Some("decapsulation") => {
                        let pdk = p.prepare_decaps_key(&hex(&v, "dk")).unwrap();
                        assert_eq!(pdk.decaps(&hex(&v, "c")).unwrap().as_bytes(), &hex(&v, "k")[..], "tcId={}", v["tcId"]);
                        n += 1;
                    }
                    _ => {}
                }
            }
            assert!(n > 0);
        }
    }
}

#[cfg(all(cpq_mldsa_prepared, feature = "os-rng"))]
mod ml_dsa_prepared {
    use clever_pq::ml_dsa::MlDsaParam;
    use clever_pq::{Error, Randomness};

    #[test]
    fn matches_plain_api() {
        for p in MlDsaParam::ALL {
            for i in 0..10u8 {
                let (pk, sk) = p.keygen().unwrap();
                let ppk = p.prepare_public_key(&pk).unwrap();
                let psk = p.prepare_secret_key(&sk).unwrap();
                assert_eq!(psk.public_key(), &ppk);
                let msg = [i; 77];
                let sig = p.sign(&sk, &msg, b"ctx", Randomness::Deterministic).unwrap();
                assert_eq!(psk.sign(&msg, b"ctx", Randomness::Deterministic).unwrap(), sig, "{}", p.name());
                let hedged = [i; 32];
                assert_eq!(
                    psk.sign(&msg, b"", Randomness::Hedged(&hedged)).unwrap(),
                    p.sign(&sk, &msg, b"", Randomness::Hedged(&hedged)).unwrap()
                );
                assert!(ppk.verify(&msg, b"ctx", &sig));
                assert!(!ppk.verify(&msg, b"ctX", &sig));
                let mut bad = sig.clone();
                bad[11] ^= 1;
                assert!(!ppk.verify(&msg, b"ctx", &bad));
                assert!(!ppk.verify(&msg, b"ctx", &sig[1..]));
                let os = psk.sign(&msg, b"", Randomness::Os).unwrap();
                assert!(p.verify(&pk, &msg, b"", &os));
            }
            let (_, sk) = p.keygen().unwrap();
            let mut bad_sk = sk.to_vec();
            bad_sk[70] ^= 1; // inside tr
            assert_eq!(p.prepare_secret_key(&bad_sk).map(|_| ()), Err(Error::InvalidKey));
            let mut bad_sk = sk.to_vec();
            let n = bad_sk.len();
            bad_sk[n - 5] ^= 1; // inside t0
            assert_eq!(p.prepare_secret_key(&bad_sk).map(|_| ()), Err(Error::InvalidKey));
            let psk = p.prepare_secret_key(&sk).unwrap();
            assert_eq!(psk.sign(b"m", &[0u8; 256], Randomness::Os), Err(Error::ContextTooLong(256)));
        }
    }
}
