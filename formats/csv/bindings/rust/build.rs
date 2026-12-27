//! Finds libclever_csv.a: in $CLEVER_CSV_LIB_DIR, in the crate, or where tools/dist.sh put it.
use std::{env, path::PathBuf};

fn main() {
    println!("cargo:rerun-if-env-changed=CLEVER_CSV_LIB_DIR");
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap();
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let target = match (os.as_str(), arch.as_str()) {
        ("macos", "aarch64") => "darwin-arm64",
        ("linux", "x86_64") => "linux-x86_64",
        ("linux", "aarch64") => "linux-arm64",
        _ => "",
    };
    let root = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let mut places: Vec<PathBuf> = env::var_os("CLEVER_CSV_LIB_DIR").map(PathBuf::from).into_iter().collect();
    if places.is_empty() {
        if !target.is_empty() {
            places.push(root.join("lib").join(target));
        }
        // built for this machine only
        if env::var("HOST") == env::var("TARGET") {
            places.push(root.join("../../out/dist"));
        }
    }
    let Some(dir) = places.iter().find(|d| d.join("libclever_csv.a").is_file()) else {
        panic!("no libclever_csv.a for {os}-{arch} in {places:?}; set CLEVER_CSV_LIB_DIR");
    };
    println!("cargo:rerun-if-changed={}", dir.join("libclever_csv.a").display());
    // a copy with no shared library beside it, which the linker would prefer
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    std::fs::copy(dir.join("libclever_csv.a"), out.join("libclever_csv.a")).unwrap();
    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static=clever_csv");
}
