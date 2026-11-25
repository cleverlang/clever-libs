// BoringTun's replay validator is private. This copies its text, verbatim, out of the
// boringtun 0.7.1 source cargo fetched (from `// Receiving buffer constants` up to
// `impl Session`) into OUT_DIR, where src/lib.rs includes it; nothing of it is kept in this
// repository.
use std::{env, fs, path::PathBuf};
fn main() {
    let home = env::var("CARGO_HOME").map(PathBuf::from).unwrap();
    let reg = home.join("registry/src");
    let dir = fs::read_dir(&reg).unwrap().flatten().map(|d| d.path().join("boringtun-0.7.1")).find(|p| p.is_dir()).expect("boringtun-0.7.1 source");
    let path = dir.join("src/noise/session.rs");
    let s = fs::read_to_string(&path).unwrap();
    let a = s.find("// Receiving buffer constants").unwrap();
    let b = s.find("impl Session {").unwrap();
    fs::write(PathBuf::from(env::var("OUT_DIR").unwrap()).join("validator.rs"), &s[a..b]).unwrap();
    println!("cargo:rerun-if-changed={}", path.display());
}
