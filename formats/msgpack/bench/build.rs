//! Links the library under test: dist/clever_msgpack.c built with `clang -O3`, or the object
//! file named by MSGPACK_OBJ.
use std::{env, path::PathBuf, process::Command};

fn run(c: &mut Command) {
    assert!(c.status().expect("cannot run").success(), "{c:?} failed");
}

fn main() {
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let obj = env::var("MSGPACK_OBJ").map(PathBuf::from).unwrap_or_else(|_| {
        let o = out.join("msgpack.o");
        run(Command::new("clang").args(["-std=c11", "-O3", "-c", "../dist/clever_msgpack.c", "-o"]).arg(&o));
        o
    });
    let lib = out.join("libmsgpack_bench.a");
    let _ = std::fs::remove_file(&lib);
    run(Command::new("ar").arg("rcs").arg(&lib).arg(obj));
    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static=msgpack_bench");
    println!("cargo:rerun-if-changed=../dist/clever_msgpack.c");
    println!("cargo:rerun-if-env-changed=MSGPACK_OBJ");
}
