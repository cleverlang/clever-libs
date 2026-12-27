// swift-tools-version: 5.9
// The library itself is not in the package: swift build -Xlinker -L<directory of libclever_csv.a>
import Foundation
import PackageDescription

// tools/ffi/ship.py adds its own module of the C ABI, CCsv
let shipped = FileManager.default.fileExists(atPath: Context.packageDirectory + "/Sources/CCsv")

let package = Package(
  name: "CleverCsv",
  products: [.library(name: "CleverCsv", targets: ["CleverCsv"])],
  targets: [
    .systemLibrary(name: "CCleverCsv"),
    .target(name: "CleverCsv", dependencies: shipped ? ["CCleverCsv", "CCsv"] : ["CCleverCsv"]),
  ] + (shipped ? [.systemLibrary(name: "CCsv")] : [])
)
