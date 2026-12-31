#!/usr/bin/env bash
# Build the measurement executables against the release library or freestanding objects.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build-channel
case "${1:-native}" in
    native)
        flags=(-std=c++20 -O3 -UNDEBUG -Iinclude)
        "${CXX:-g++}" "${flags[@]}" tests/fec/awgn_probe.cpp build/libbobcat_static.a -o build-channel/generate
        "${CXX:-g++}" "${flags[@]}" tests/fec/channel_latency.cpp build/libbobcat_static.a -o build-channel/replay
        ;;
    neon)
        "${CXX:-g++}" -march=armv8-a -O3 -std=c++20 -UNDEBUG -Iinclude \
            tests/fec/channel_latency.cpp build/libbobcat_static.a -o build-channel/replay
        ;;
    wasm)
        codec="${WASM_CODEC_DIR:-build-wasm}"
        "${CXX_WASM:-clang++-20}" --target=wasm32 -O3 -std=c++20 -Iinclude -ffreestanding -nostdinc++ \
            -fno-exceptions -fno-rtti -fno-lto -mbulk-memory -c tests/fec/channel_latency.cpp -o build-channel/replay.o
        "${WASM_LD:-wasm-ld-20}" --no-entry -z stack-size=131072 --strip-all --compress-relocations --initial-memory=2097152 \
            --export-memory --export=configure --export=reset_output --export=decode_one --export=validate \
            "$codec"/{api,simd}.o build-channel/replay.o -o build-channel/replay.wasm
        ;;
    *) echo 'Expected native, neon or wasm' >&2; exit 2 ;;
esac
