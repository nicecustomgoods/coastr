// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "Coastr",
    platforms: [.macOS(.v13)],
    products: [
        .executable(name: "Coastr", targets: ["Coastr"])
    ],
    targets: [
        .target(
            name: "CoastrCore",
            path: "Sources/CoastrCore",
            publicHeadersPath: "include",
            cxxSettings: [.headerSearchPath(".")]
        ),
        .target(
            name: "CoastrUI",
            dependencies: ["CoastrCore"],
            path: "Sources/CoastrUI"
        ),
        .executableTarget(
            name: "Coastr",
            dependencies: ["CoastrUI"],
            path: "Sources/Coastr"
        ),
        .testTarget(
            name: "CoastrCoreTests",
            dependencies: ["CoastrUI", "CoastrCore"],
            path: "Tests/CoastrCoreTests"
        )
    ],
    cxxLanguageStandard: .cxx17
)
