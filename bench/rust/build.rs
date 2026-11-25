fn main() {
    let protos = ["telemetry", "orderbook", "addressbook", "conformance"].map(|n| format!("../../proto/{n}.proto"));
    for p in &protos { println!("cargo:rerun-if-changed={p}"); }
    prost_build::Config::new().compile_protos(&protos, &["../../proto"]).unwrap();
}
