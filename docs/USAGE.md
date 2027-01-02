# Bobcat 2.0.0 in C99 and C++20

Use `libbobcat` when you choose both ends of a bit link. Agree on `n` transmitted bits and `k` message bits, including any application check. Send those dimensions out of band or fix them in your protocol. Bobcat adds no length header.

The [C header](../include/bobcat/bobcat.h) and [C++ wrapper](../include/bobcat/bobcat.hpp) use the same wire. For an existing standard, use the [standards guide](SOFT_DECISION.md). For a queue of independent frames, see [batch and GPU decoding](CUDA_AND_COMPANIONS.md).

## Build and link

Use CMake 3.22 or newer and a C++20 compiler. The commands below build both libraries on Linux and install their headers, archives, shared objects and CMake targets under `stage`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBOBCAT_BUILD_SHARED=ON \
  -DBOBCAT_BUILD_SOFT_DECISION=ON -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_ENABLE_PGO=OFF
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix ./stage
```

In a consuming CMake project, supply the absolute install prefix via `CMAKE_PREFIX_PATH`. For a C-only consumer using the static archive, enable the C++ linker in the project.

```cmake
cmake_minimum_required(VERSION 3.22)
project(receiver LANGUAGES C CXX)
find_package(Bobcat 2 CONFIG REQUIRED)
add_executable(receive receive.c)
target_link_libraries(receive PRIVATE bobcat::bobcat)
```

Choose `bobcat::bobcat_shared` for dynamic linking. On Linux, `-lbobcat` selects the installed shared library when present. The [C99 loopback](../README.md#quick-start-in-c99) links the build-tree static archive directly.

| CMake setting | Effect |
| --- | --- |
| `BOBCAT_MAX_BLOCK=256` | AirGap, all lengths through 256 bits |
| `BOBCAT_MAX_BLOCK=2048` | Caracal, all lengths through 2,048 bits |
| `BOBCAT_MAX_BLOCK=65536` | Full, the default |
| `BOBCAT_BUILD_SOFT_DECISION=OFF` | Build the general bit library alone |
| `BOBCAT_BUILD_SHARED=OFF` | Omit shared targets |

Both libraries use `BOBCAT_ABI_VERSION = 0x00020000`, ELF symbol version `BOBCAT_2.0` and `VERSION 2.0.0 SOVERSION 2`. When loading dynamically, compare `bobcat_abi_version()` and, if linked, `bobcat_sd_abi_version()` with the header constant. Log the release with `bobcat_version_string()` or `bobcat_sd_version_string()`.

### WebAssembly

For a zero-import SIMD128 module with a 256-bit cap, run the following with Clang and LLD 20. Use `scalar` as the final argument for a scalar build. The output in this example is `build/airgap/bobcat.wasm`.

```sh
BOBCAT_MAX_BLOCK=256 bash scripts/build_freestanding.sh build/airgap simd128
```

Instantiate this module directly with `WebAssembly.instantiate(bytes, {})`. Lay out buffers in exported memory starting at `__heap_base`, rounding scratch and plan addresses up to 64 bytes. The [Node probe](../tests/fec/freestanding_probe.js) shows the layout. See [module sizes and checks](../BENCHMARKS.md#download-size).

The [JavaScript loader](../bindings/wasm/bobcat.mjs) requires allocator exports. To use it, configure a WASI sysroot, run `bash scripts/build_wasm.sh build/js` and pass the bytes of `build/js/bobcat_simd128.wasm` to `loadBobcatWasm`. Use `codec.paramsValid(n, k)` to check the cap and `codec.createFecPlan(n, k)` for a fixed shape. Allocate buffers through the instance, release them and the plan with `free()`, then call `codec.dispose()`. Avoid reentering an instance from a callback.

## Buffers and readings

Check `bobcat_params_valid(n, k)` before computing sizes. A valid shape has `1 ≤ k ≤ n` and fits the build cap. `bobcat_packed_bytes(bits)` rounds up to whole bytes.

| Buffer | Minimum extent | Convention |
| --- | --- | --- |
| Message, candidate, output, each known-bit array | `ceil(k/8)` bytes | Bit `i` is `(buf[i >> 3] >> (i & 7)) & 1` |
| Codeword or hard input | `ceil(n/8)` bytes | Same low-bit-first packing |
| Q4 input | `n` signed `int8_t` samples | `round(8 × ln(P(0)/P(1)))` clipped to ±127 |
| Q8 input | `n` naturally aligned `int16_t` samples | `round(128 × ln(P(0)/P(1)))` clipped to ±32,767 |

A 13-bit message occupies two bytes. Only the low five bits of the second byte matter. Encoders and decoders ignore unused high input bits and clear them on output. C pointers carry no lengths, so check all extents before calling.

Positive log-likelihood ratios favor zero, negative values favor one and zero is an erasure. Both widths clamp the most negative integer to the negative of the largest positive value. For BPSK with zero sent as +1 and noise variance `σ²`, quantize `16y/σ²` for Q4 or `256y/σ²` for Q8. Quantizing directly to Q8 can preserve distinctions lost by rounding to Q4. Identity and repetition use the full symmetric samples. Other decoders [choose one scale per frame](../math.md#what-does-a-reading-mean) and narrow to signed bytes. Greedy decoding preserves every nonzero sign.

## Send and receive

1. Pack the message and call `bobcat_encode(n, k, msg, wire)` with disjoint arrays. Transmit exactly `n` bits in order. Codeword positions need not start with the original message.
2. Initialize `bobcat_decode_opts_t opt = bobcat_decode_opts_default()`. Install a verifier and optional context. A zero-initialized struct selects the lowest effort.
3. Query scratch after choosing flags. Provide separate channel input, scratch, options, known bits, output, diagnostics and plan storage. Keep all inputs alive through the call.
4. Choose one input row below. Each decoder takes `(n, k, input, &opt, scratch, bytes, out, diag)`. Pass `NULL` for optional diagnostics.
5. Read `out` only on `BOBCAT_OK`. Every error, including verification failure or a spent budget, preserves its bytes.

| Input | C99 | C++20 in `bobcat` |
| --- | --- | --- |
| Packed decisions | `bobcat_decode_hard` | `decode_hard` |
| Q4 | `bobcat_decode_soft` | `decode_soft` |
| Q8 | `bobcat_decode_soft_q8` | `decode_soft_q8` |

### Verify before delivery

`verify_cb(candidate, k_bits, verify_ctx)` returns true to accept. The candidate is a temporary packed message. Inspect it during the callback and commit application state only after successful decode. Use a check that can distinguish other plausible messages, such as the packet’s CRC or a keyed tag.

For coded frames a missing callback gives `BOBCAT_ERR_INVALID_ARG` unless you explicitly set `BOBCAT_FLAG_ALLOW_UNVERIFIED`. That flag permits an estimate without a verifier. Check `BOBCAT_DIAG_FLAG_UNVERIFIED_BEST`. Uncoded identity (`k == n`) can deliver without a callback and provides no error detection by itself.

For a known header, set both `known_mask` and `known_bits`. A one in the mask fixes that message bit to the corresponding value. For example, to require low bits `101` set byte zero to `0x07` in the mask and `0x05` in the values, with the remaining bytes zero. Supply both arrays at full message size or leave both null. Pins constrain the search independently of the verifier.

### Control the work

`effort` sets the highest search tier. Use `BOBCAT_EFFORT_ULTRA_FAST` (0), `BOBCAT_EFFORT_FAST` (1), `BOBCAT_EFFORT_BALANCED` (2) or `BOBCAT_EFFORT_DEEP` (3, default). A successful check can stop the search early. A higher tier changes the work available to the receiver. The [wire selection](DISPATCH_TABLE.md) stays fixed.

`max_verify_calls` counts distinct candidate checks across the entire call, including escalation. Zero selects 64. The search offers at most 64 and may finish with fewer. A limit of one is useful for a single proposal. `BOBCAT_FLAG_GREEDY_ONLY` restricts decoding to a consistent hard decision. An erasure rules it out.

## Allocate once

`bobcat_scratch_bytes(n, k, opt.effort, opt.flags)` returns zero for invalid dimensions, effort or flag bits. Apply the first matching row. All input formats use the same sizes.

| Condition | Scratch |
| --- | ---: |
| Greedy only, identity, repetition or single parity | 8,192 B |
| `BOBCAT_FLAG_LOW_RAM_32K` or `n ≤ 96` | 32,768 B |
| Otherwise | 524,288 B |

Align to `bobcat_workspace_alignment()`, currently 64 bytes. In C99 reserve 63 extra bytes and advance to the next aligned address as in the loopback. Retain the original allocation for disposal. Reuse scratch across sequential calls. Concurrent calls need separate writable buffers.

### Cache a shape

For repeated dimensions, allocate `bobcat_plan_bytes(n, k)` bytes at the same alignment. Zero means unavailable. Initialize with `bobcat_fec_plan_init(n, k, storage, size)`. Use this spelling even when both libraries are included, as `bobcat_plan_init` belongs to the standards API.

`bobcat_plan_info(storage, &info)` reports `n_bits`, `k_bits`, `wire_id`, `engine_id`, `plan_bytes`, `scratch_bytes`, `scratch_bytes_low_ram`, `scratch_bytes_greedy` and `wire_fingerprint_u64`. On failure the output structure is untouched. The fingerprint equals `bobcat_wire_fingerprint(n, k)`, which returns zero for unsupported shapes. Use it as a configuration check only.

Replace the first two arguments with the initialized storage pointer in `bobcat_encode_with_plan`, `bobcat_decode_soft_with_plan` and `bobcat_decode_soft_q8_with_plan`. Use the direct call for packed hard input. Keep plans immutable and local to the build. Share them between threads and free the backing memory after the last use.

## C++20 with a reusable plan

Save as `plan.cpp`. The example verifies a 12-byte payload plus a five-byte tag, using distinct test keys. `sip40_open` with a null payload pointer checks the candidate without extracting data.

```cpp
#include <bobcat/bobcat.hpp>
#include <array>

int main() {
    constexpr uint32_t n = 256, k = 136, id = 7;
    std::array<uint8_t, 16> mac{1}, whitening{2};
    std::array<uint8_t, 12> payload{42}, received{};
    std::array<uint8_t, 17> framed{}, out{};
    std::array<uint8_t, 32> wire{};
    std::array<int16_t, n> llr{};
    static bobcat::WorkspaceL2 storage;
    static bobcat::WorkspaceL1 scratch;
    if (bobcat::plan_bytes(n, k) > storage.capacity() ||
        bobcat::plan_init(n, k, storage.view()) != BOBCAT_OK) return 1;
    bobcat::PlanView plan(storage.view());
    bobcat::PlanInfo info{};
    if (plan.info(info) != BOBCAT_OK ||
        info.scratch_bytes_low_ram > scratch.capacity()) return 2;
    if (bobcat::sip40_seal(n, k, id, mac, whitening, payload, framed) != BOBCAT_OK ||
        bobcat::encode_with_plan(plan, framed, wire) != BOBCAT_OK) return 3;
    for (unsigned i = 0; i < n; ++i)
        llr[i] = ((wire[i >> 3] >> (i & 7)) & 1) ? -384 : 384;
    auto check = [&](const uint8_t *p, uint32_t bits) noexcept {
        return bobcat_sip40_open(n, bits, id, mac.data(), whitening.data(),
                                 p, nullptr) == BOBCAT_OK;
    };
    bobcat::Options opt;
    opt.flags = bobcat::kFlagLowRam32K;
    auto result = bobcat::decode_soft_q8_with_plan(
        plan, llr, scratch.view(), out, check, opt);
    if (!result.verified()) return 4;
    if (bobcat::sip40_open(n, k, id, mac, whitening, out, received) != BOBCAT_OK)
        return 5;
    return received == payload ? 0 : 6;
}
```

```sh
c++ -std=c++20 -Wall -Wextra -Iinclude plan.cpp build/libbobcat_static.a -o build/plan
./build/plan
```

`Workspace<N>` owns aligned storage in multiples of 64. `WorkspaceL1` and `WorkspaceL2` hold 32 and 512 KiB. Keep large objects off small thread stacks. `WorkspaceView` and `PlanView` borrow their backing spans. A view does not realign memory.

The wrapper checks span lengths. A nonthrowing verifier takes either `(std::span<const uint8_t>, uint32_t)` or `(const uint8_t *, uint32_t)`. The second argument always counts bits. `DecodeOutcome` carries `status` and `diag`. Use `ok()` for success and `verified()` to test the verification flag on success.

## Diagnose a failure

`bobcat_status_string(status)` names the result. After a search, `bobcat_diag_t` records `verify_calls`, `subblocks`, `subblocks_verified`, `effort_used`, `isa_used` and `flags_out`. Argument validation failures leave diagnostics untouched. The other flags are `BOBCAT_DIAG_FLAG_VERIFIED`, `BOBCAT_DIAG_FLAG_LOW_RAM_32K` and `BOBCAT_DIAG_FLAG_BUDGET_HIT`.

| Status suffix after `BOBCAT_ERR_` | What to check |
| --- | --- |
| `REJECTED_UNVERIFIED` | Check the verifier, frame ID and bit order. Ask for another transmission if needed. |
| `UNCORRECTABLE` | Inspect input quality, erasures and known bits. |
| `BUDGET_EXHAUSTED` | Inspect the call count and decide whether to permit more work. |
| `INVALID_ARG`, `BUFFER_TOO_SMALL`, `OVERLAP` | Check dimensions, pointers, spans and disjointness. |
| `WORKSPACE_TOO_SMALL`, `UNALIGNED_WORKSPACE` | Repeat the size query with the actual flags and check alignment. |
| `UNSUPPORTED_ISA` | Select `BOBCAT_ISA_AUTO` or a supported compiled tier. |

Use `bobcat_detected_isa()` and `bobcat_isa_name()` for logs. The core has scalar, SSSE3, AVX2, AVX-512, NEON and WebAssembly SIMD128 implementations. The common enum also includes GFNI selectors for the standards library. Let `AUTO` choose unless testing a specific target.

## Channel and framing helpers

These seven optional functions complete the [26 exported C functions](../abi/exports.txt). `bobcat_packed_bytes` and `bobcat_decode_opts_default` are inline helpers.

| Function | Use |
| --- | --- |
| `bobcat_boxplus_q4_i8`, `bobcat_boxplus_q4_array` | Combine independent readings into evidence about their XOR. |
| `bobcat_combine_xor_q4` | Combine direct target readings with an XOR observation and a known packed partner codeword. |
| `bobcat_glare_filter_q4` | Convert signed Q3 raw samples and an optional packed saturation mask to Q4. |
| `bobcat_glare_filter_quads224_q4` | Process groups of four samples, with 4–224 valid symbols in multiples of four. |
| `bobcat_sip40_seal`, `bobcat_sip40_open` | Whiten and tag a message, then check and recover it. Use `k > 40` and exactly `k − 40` payload bits. |

Boxplus and XOR array output may exactly alias either Q4 input. Partial overlap and overlap with the packed partner are invalid. Keep glare output separate from the raw readings and mask.

With Sip40, agree on `n`, `k`, a 32-bit frame ID and two 16-byte keys. Seal before encoding, verify candidates, then open the accepted frame. Whitened bytes are still application data. Treat the 40-bit check and the protocol’s confidentiality requirements separately.
