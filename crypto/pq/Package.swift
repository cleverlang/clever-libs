// swift-tools-version: 6.0
import PackageDescription

// The core, compiled straight from LLVM IR: run tools/ffi.sh once before `swift build`.
#if os(macOS)
let ffiTarget = "darwin-arm64"
#elseif arch(x86_64)
let ffiTarget = "linux-x86_64"
#else
let ffiTarget = "linux-arm64"
#endif
let core = "\(Context.packageDirectory)/out/ffi/pq/lib/\(ffiTarget)/libclv_pq.a"

let package = Package(
    name: "CleverPQ",
    platforms: [
        .macOS(.v13),
    ],
    products: [
        .library(name: "CleverPQ", targets: ["CleverPQ"]),
        .library(name: "CCleverPQ", targets: ["CCleverPQ"]),
    ],
    targets: [
        .target(
            name: "CCleverPQ",
            path: "bindings/swift/Sources/CCleverPQ",
            publicHeadersPath: "include",
            cSettings: [
                .define("NDEBUG", .when(configuration: .release)),
                .headerSearchPath("../../../../include"),
                .headerSearchPath("../../../../bindings/c"),
            ],
            linkerSettings: [.unsafeFlags([core])]
        ),
        .target(
            name: "CleverPQ",
            dependencies: ["CCleverPQ"],
            path: "bindings/swift/Sources/CleverPQ"
        ),
        .testTarget(
            name: "CleverPQTests",
            dependencies: ["CleverPQ"],
            path: "bindings/swift/Tests/CleverPQTests"
        ),
    ],
    cLanguageStandard: .c11
)
