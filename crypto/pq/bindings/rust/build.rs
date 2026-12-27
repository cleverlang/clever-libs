//! Links the clever-pq static library, compiled straight from LLVM IR (no C compiler).
//!
//! Environment:
//!
//! * `CLEVER_PQ_LIB`: the static library to link. Default: `lib/<target>/libclv_pq.a` in this
//!   crate (as `tools/ffi/ship.py` packages it), else `../../out/ffi/pq/lib/<target>/libclv_pq.a`
//!   (as `tools/ffi.sh` builds it in a repository checkout).
//! * `CLEVER_PQ_H`: its header, scanned for the exported algorithm families.
//!   Default: `../../include/clever_pq.h` if present, else every family is assumed.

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
// Prepared-key API (clever-pq 0.2+). Optional: older libraries simply lack these.
const MLKEM_PREPARED_OPS: [&str; 4] = ["prepare_ek", "prepare_dk", "encaps_prepared_internal", "decaps_prepared"];
const MLDSA_PREPARED_OPS: [&str; 4] = ["prepare_pk", "prepare_sk", "sign_prepared", "verify_prepared"];

fn env_path(name: &str) -> Option<PathBuf> {
    env::var_os(name).filter(|v| !v.is_empty()).map(PathBuf::from)
}

fn main() {
    for v in ["CLEVER_PQ_LIB", "CLEVER_PQ_H"] {
        println!("cargo:rerun-if-env-changed={v}");
    }
    let manifest = PathBuf::from(env::var_os("CARGO_MANIFEST_DIR").unwrap());
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();
    let target = match (os.as_str(), arch.as_str()) {
        ("macos", "aarch64") => "darwin-arm64",
        ("linux", "x86_64") => "linux-x86_64",
        ("linux", "aarch64") => "linux-arm64",
        _ => "unsupported",
    };
    let lib = env_path("CLEVER_PQ_LIB").unwrap_or_else(|| {
        let packaged = manifest.join("lib").join(target).join("libclv_pq.a");
        if packaged.is_file() {
            packaged
        } else {
            manifest.join("../../out/ffi/pq/lib").join(target).join("libclv_pq.a")
        }
    });
    println!("cargo:rerun-if-changed={}", lib.display());
    if !lib.is_file() {
        panic!(
            "clever-pq: {} does not exist. Run crypto/pq/tools/ffi.sh (Direct LLVM; needs clever \
             and LLVM), or point CLEVER_PQ_LIB at a libclv_pq.a for {os}-{arch}.",
            lib.display()
        );
    }

    let header = env_path("CLEVER_PQ_H").or_else(|| {
        let h = manifest.join("../../include/clever_pq.h");
        h.is_file().then_some(h)
    });
    let exported = header.as_ref().map(|h| {
        println!("cargo:rerun-if-changed={}", h.display());
        fs::read_to_string(h).unwrap_or_else(|e| panic!("clever-pq: {}: {e}", h.display()))
    });
    let exports = |s: &String| exported.as_ref().map_or(true, |t| t.contains(&format!("{s}(")));

    // Each enabled family that the header exports gets a `cpq_<family>` cfg, which gates its
    // module. An enabled but absent family is compiled out with a warning, so the crate also
    // builds against partial libraries (e.g. a standalone SLH-DSA build).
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
        let missing = symbols.iter().filter(|s| !exports(s)).count();
        if missing == 0 {
            println!("cargo:rustc-cfg={cfg}");
            built += 1;
        } else if missing == symbols.len() {
            println!(
                "cargo:warning=clever-pq: feature `{feature}` is enabled but {header:?} does not \
                 export it; its module is compiled out"
            );
        } else {
            panic!("clever-pq: {header:?} exports only {} of the {} `{feature}` functions",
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
        if symbols.iter().all(&exports) {
            println!("cargo:rustc-cfg={cfg}");
        } else {
            println!("cargo:warning=clever-pq: {header:?} has no `{feature}` prepared-key API; it is compiled out");
        }
    }
    if built == 0 {
        panic!(
            "clever-pq: none of the enabled algorithm families is exported by {header:?}. Point \
             CLEVER_PQ_LIB / CLEVER_PQ_H at a clever-pq library and its header."
        );
    }

    let name = lib
        .file_stem()
        .and_then(|n| n.to_str())
        .and_then(|n| n.strip_prefix("lib"))
        .expect("clever-pq: CLEVER_PQ_LIB must name a lib<name>.a file");
    // Link from a directory that holds only the archive: next to it, tools/ffi/ship.py writes a
    // dynamic library of the same name, which the macOS linker would prefer.
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    fs::copy(&lib, out.join(format!("lib{name}.a")))
        .unwrap_or_else(|e| panic!("clever-pq: {}: {e}", lib.display()));
    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static={name}");
}

fn cross(prefix: &str, sets: &[&str], ops: &[&str]) -> Vec<String> {
    sets.iter().flat_map(|s| ops.iter().map(move |o| format!("{prefix}{s}_{o}"))).collect()
}
