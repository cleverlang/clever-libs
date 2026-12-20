//! Compiles the clever-pq C amalgamation with the system C compiler.
//!
//! Environment:
//!
//! * `CLEVER_PQ_C`: C source(s) to build (a `PATH`-style list).
//!   Default: `../../dist/clever_pq.c`.
//! * `CLEVER_PQ_H`: matching header(s), scanned for the exported algorithm families.
//!   Default: each source with its extension replaced by `.h`.
//! * `CLEVER_PQ_NATIVE`: `1` adds `-mcpu=native` (aarch64) / `-march=native` (others) when
//!   building for the host. Otherwise rustc's enabled x86 target features
//!   (e.g. `-C target-cpu=native`, `-C target-feature=+avx2`) are mirrored to the C compiler.

use std::env;
use std::fs;
use std::path::PathBuf;

const SLH_SETS: [&str; 12] = [
    "sha2_128s", "sha2_128f", "sha2_192s", "sha2_192f", "sha2_256s", "sha2_256f",
    "shake_128s", "shake_128f", "shake_192s", "shake_192f", "shake_256s", "shake_256f",
];
const SLH_OPS: [&str; 8] = [
    "keygen_internal", "sign_internal", "sign", "sign_hardened", "sign_prehash",
    "verify_internal", "verify", "verify_prehash",
];
const MLKEM_SETS: [&str; 2] = ["768", "1024"];
const MLKEM_OPS: [&str; 5] = ["keygen_internal", "encaps_internal", "decaps", "check_ek", "check_dk"];
const MLDSA_SETS: [&str; 3] = ["44", "65", "87"];
const MLDSA_OPS: [&str; 7] = [
    "keygen_internal", "sign_internal", "sign", "sign_mu", "verify_internal", "verify", "verify_mu",
];
// Prepared-key API (clever-pq 0.2+). Optional: older amalgamations simply lack these.
const MLKEM_PREPARED_OPS: [&str; 4] = ["prepare_ek", "prepare_dk", "encaps_prepared_internal", "decaps_prepared"];
const MLDSA_PREPARED_OPS: [&str; 4] = ["prepare_pk", "prepare_sk", "sign_prepared", "verify_prepared"];

fn env_paths(name: &str) -> Option<Vec<PathBuf>> {
    let v = env::var_os(name)?;
    if v.is_empty() {
        return None;
    }
    Some(env::split_paths(&v).filter(|p| !p.as_os_str().is_empty()).collect())
}

fn flag(name: &str) -> bool {
    matches!(env::var(name).as_deref(), Ok("1") | Ok("true") | Ok("TRUE") | Ok("yes"))
}

fn main() {
    for v in ["CLEVER_PQ_C", "CLEVER_PQ_H", "CLEVER_PQ_NATIVE"] {
        println!("cargo:rerun-if-env-changed={v}");
    }
    let manifest = PathBuf::from(env::var_os("CARGO_MANIFEST_DIR").unwrap());
    let sources = env_paths("CLEVER_PQ_C")
        .unwrap_or_else(|| vec![manifest.join("../../dist/clever_pq.c")]);
    let headers = env_paths("CLEVER_PQ_H")
        .unwrap_or_else(|| sources.iter().map(|c| c.with_extension("h")).collect());

    let mut exported = String::new();
    for path in sources.iter().chain(&headers) {
        println!("cargo:rerun-if-changed={}", path.display());
        if !path.is_file() {
            panic!(
                "clever-pq: {} does not exist. Point CLEVER_PQ_C / CLEVER_PQ_H at the clever-pq \
                 C amalgamation and its header (default: <repo>/dist/clever_pq.{{c,h}}).",
                path.display()
            );
        }
    }
    for h in &headers {
        exported.push_str(&fs::read_to_string(h).expect("read clever-pq header"));
    }

    // Each enabled family that the header(s) export gets a `cpq_<family>` cfg, which gates its
    // module. An enabled but absent family is compiled out with a warning, so the crate also
    // builds against partial sources (e.g. a standalone SLH-DSA build).
    println!("cargo:rustc-check-cfg=cfg(cpq_slhdsa, cpq_mlkem, cpq_mldsa, cpq_mlkem_prepared, cpq_mldsa_prepared)");
    let families = [
        ("slh-dsa", "SLH_DSA", "cpq_slhdsa", cross("pq_slhdsa_", &SLH_SETS, &SLH_OPS)),
        ("ml-kem", "ML_KEM", "cpq_mlkem", cross("pq_mlkem", &MLKEM_SETS, &MLKEM_OPS)),
        ("ml-dsa", "ML_DSA", "cpq_mldsa", cross("pq_mldsa", &MLDSA_SETS, &MLDSA_OPS)),
    ];
    let mut built = 0;
    for (feature, env_name, cfg, symbols) in &families {
        if env::var_os(format!("CARGO_FEATURE_{env_name}")).is_none() {
            continue;
        }
        let missing = symbols.iter().filter(|s| !exported.contains(&format!("{s}("))).count();
        if missing == 0 {
            println!("cargo:rustc-cfg={cfg}");
            built += 1;
        } else if missing == symbols.len() {
            println!(
                "cargo:warning=clever-pq: feature `{feature}` is enabled but {headers:?} does not \
                 export it; its module is compiled out"
            );
        } else {
            panic!("clever-pq: {headers:?} exports only {} of the {} `{feature}` functions",
                symbols.len() - missing, symbols.len());
        }
    }
    for (feature, env_name, cfg, symbols) in [
        ("ml-kem", "ML_KEM", "cpq_mlkem_prepared", cross("pq_mlkem", &MLKEM_SETS, &MLKEM_PREPARED_OPS)),
        ("ml-dsa", "ML_DSA", "cpq_mldsa_prepared", cross("pq_mldsa", &MLDSA_SETS, &MLDSA_PREPARED_OPS)),
    ] {
        if env::var_os(format!("CARGO_FEATURE_{env_name}")).is_none() {
            continue;
        }
        if symbols.iter().all(|s| exported.contains(&format!("{s}("))) {
            println!("cargo:rustc-cfg={cfg}");
        } else {
            println!("cargo:warning=clever-pq: {headers:?} has no `{feature}` prepared-key API; it is compiled out");
        }
    }
    if built == 0 {
        panic!(
            "clever-pq: none of the enabled algorithm families is exported by {headers:?}. Point \
             CLEVER_PQ_C / CLEVER_PQ_H at the clever-pq C amalgamation."
        );
    }

    let mut build = cc::Build::new();
    build
        .files(&sources)
        .opt_level(3)
        .debug(false)
        .warnings(false)
        .define("NDEBUG", None);

    let host = env::var("HOST").unwrap_or_default();
    let target = env::var("TARGET").unwrap_or_default();
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();
    if flag("CLEVER_PQ_NATIVE") && host == target {
        build.flag_if_supported(if arch == "aarch64" { "-mcpu=native" } else { "-march=native" });
    } else if arch == "x86_64" || arch == "x86" {
        // The amalgamation picks its SIMD paths from __SSSE3__ / __AVX2__ etc., so forward the
        // target features rustc is compiling with to the C compiler.
        let features = env::var("CARGO_CFG_TARGET_FEATURE").unwrap_or_default();
        for (rust, c) in [
            ("sse2", "-msse2"), ("ssse3", "-mssse3"), ("sse4.1", "-msse4.1"), ("sse4.2", "-msse4.2"),
            ("avx", "-mavx"), ("avx2", "-mavx2"), ("bmi1", "-mbmi"), ("bmi2", "-mbmi2"),
            ("aes", "-maes"), ("sha", "-msha"), ("popcnt", "-mpopcnt"),
        ] {
            if features.split(',').any(|f| f == rust) {
                build.flag_if_supported(c);
            }
        }
    }
    build.compile("clever_pq");
}

fn cross(prefix: &str, sets: &[&str], ops: &[&str]) -> Vec<String> {
    sets.iter().flat_map(|s| ops.iter().map(move |o| format!("{prefix}{s}_{o}"))).collect()
}
