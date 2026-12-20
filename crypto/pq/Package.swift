// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "CleverPQ",
    platforms: [
        .macOS(.v13),
        .iOS(.v16),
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
                .headerSearchPath("../../../../dist"),
                .headerSearchPath("../../../../bindings/c"),
            ]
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
