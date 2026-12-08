// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "BSN",
    platforms: [.macOS(.v14), .iOS(.v17)],
    products: [
        .library(name: "BSNCore", targets: ["BSNCore"]),
        .library(name: "BSNKit", targets: ["BSNKit"]),
    ],
    targets: [
        // The portable C++ core. Swift sees only core/include/module.modulemap -> bsn/c_api.h.
        .target(
            name: "BSNCore",
            path: "core",
            exclude: ["CMakeLists.txt", "tests"],
            sources: ["src"],
            publicHeadersPath: "include",
            cxxSettings: [.headerSearchPath("include")]
        ),
        .target(
            name: "BSNKit",
            dependencies: ["BSNCore"],
            path: "swift/BSNKit"
        ),
        .testTarget(
            name: "BSNKitTests",
            dependencies: ["BSNKit", "BSNCore"],
            path: "swift/BSNKitTests"
        ),
    ],
    cxxLanguageStandard: .cxx17
)
