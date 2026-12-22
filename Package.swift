// swift-tools-version: 5.9
// Bobcat (BOBCAT_1.0) — Swift Package Manager manifest (zero unsafe compiler flags)
// Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

import PackageDescription

let package = Package(
    name: "Bobcat",
    platforms: [
        .iOS(.v14),
        .macOS(.v11),
        .tvOS(.v14),
        .watchOS(.v7),
    ],
    products: [
        .library(
            name: "Bobcat",
            targets: ["Bobcat"]
        ),
    ],
    targets: [
        .target(
            name: "Bobcat",
            path: ".",
            sources: ["src"],
            publicHeadersPath: "include",
            cxxSettings: [
                .headerSearchPath("include"),
                .headerSearchPath("src"),
                .define("BOBCAT_BUILDING"),
                .define("BOBCAT_STATIC"),
            ]
        ),
    ],
    cLanguageStandard: .c99,
    cxxLanguageStandard: .cxx20
)
