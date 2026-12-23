// swift-tools-version: 5.9
// Bobcat (BOBCAT_2.0) — Swift Package Manager manifest (zero unsafeFlags per SwiftPM remote-dependency rules;
// per-function SIMD target attributes activate via src/core/simd_defaults.hpp; for strict -fno-exceptions/-fno-rtti
// and -mgeneral-regs-only/-mno-sse baseline TU isolation, build via CMake / audited XCFramework)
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
            exclude: [
                "AGENTS.md",
                "BENCHMARKS.md",
                "CMakeLists.txt",
                "LICENSE",
                "PATENTS.md",
                "README.md",
                "abi",
                "bench",
                "bindings",
                "cmake",
                "code_math.md",
                "data",
                "docs",
                "fuzz",
                "math.md",
                "math_details.md",
                "proofs",
                "results",
                "scripts",
                "tests",
                "tools",
                "src/bobcat.exports",
                "src/bobcat.map",
                "src/golay/simd.cmake",
                "src/golay/sources.cmake",
                "src/golay/tests.cmake",
                "src/ldpc/simd.cmake",
                "src/ldpc/sources.cmake",
                "src/ldpc/tests.cmake",
                "src/osd/simd.cmake",
                "src/osd/sources.cmake",
                "src/osd/tests.cmake",
                "src/rs1b/simd.cmake",
                "src/rs1b/sources.cmake",
                "src/rs1b/tests.cmake",
                "src/vara_hf/simd.cmake",
                "src/vara_hf/sources.cmake",
                "src/vara_hf/tests.cmake",
                "src/viterbi/simd.cmake",
                "src/viterbi/sources.cmake",
                "src/viterbi/tests.cmake",
                "src/wireless/simd.cmake",
                "src/wireless/sources.cmake",
                "src/wireless/tests.cmake",
                "src/tpc/simd.cmake",
                "src/tpc/sources.cmake",
                "src/tpc/tests.cmake",
                "src/qr_model2/sources.cmake",
                "src/qr_model2/tests.cmake",
            ],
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
