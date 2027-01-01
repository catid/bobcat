# Bobcat 1.0.0 bit FEC guide

Start with two numbers. **n** is the number of bits you can transmit, and **k** is the number you want back, including any check bits you supply. Both endpoints agree on these sizes before transmission.

[Build](#build-and-link) · [C99](#c99-quick-start) · [C++20](#c20-quick-start) · [Buffers](#buffers-and-readings) · [Effort](#max-effort) · [Verification](#verification-and-diagnostics) · [Long frames](#long-frames) · [Helpers](#framing-and-channel-helpers)

## Choose matching endpoints

For ordinary coded frames through 96 bits, Bobcat builds short codes and uses exact or bounded list search. Lengths 97–640 use a tail-biting convolutional code with memory 7, 9, 10, 11 or 12 depending on the shape. For lengths 641–2,048 the [extended trellis](../src/fec/internal.hpp) requires both `k ≤ 256` and `3k ≤ n`. With 256 message bits, a 767-bit frame uses the block decoder and a 768-bit frame uses the trellis.

In this length range, the low-rate lift-32 graph applies when `k > 256` and `n ≥ 3k`. For `k = 257` it starts at `n = 768`.

Above 2,048 bits, `2 ≤ k ≤ 160` and `10k < n` select a folded linear code through 16 message bits and a terminated memory-10 trellis above 16. Other shapes use [lifted graphs, polynomial checks or fixed short parity](../CODE_MANIFEST.md#block-selection). Repetition, single parity and identity take precedence at the boundaries.

Compare nonzero `bobcat_wire_fingerprint(n, k)` values at both ends. Zero means unavailable. This identifier checks wire compatibility and gives no authentication. The receiver handles the wire permutation. Pass samples in transmission order.

The freestanding build accepts `BOBCAT_MAX_BLOCK=256` for a small-block profile. This excludes the extended trellis and sparse graphs. Set `BOBCAT_ENABLE_REGIME_SHORT=OFF` for a trellis-only receiver.

For the JavaScript bindings, run `WASM_RELAXED_SIMD=ON bash scripts/build_wasm.sh` to add the optional `relaxed_simd128` modules. The [automatic loaders](../bindings/wasm/bobcat.mjs) try Relaxed SIMD, SIMD128 and scalar in order. Supply a function that returns the requested file’s bytes or `null` for an absent module. Use `wireFingerprint(n, k)` and `createFecPlan(n, k)` for repeated frames.

## Build and link

The [C99 API](../include/bobcat/bobcat.h) has [23 exports](../abi/exports.txt) under `BOBCAT_1.0`. The [C++20 wrapper](../include/bobcat/bobcat.hpp) calls that same ABI. Use CMake 3.22 or newer with C and C++20 compilers.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix ./local
```

From a parent CMake project use `add_subdirectory(bobcat)`. For an installed package use `find_package(Bobcat CONFIG REQUIRED)` or `find_package(bobcat CONFIG REQUIRED)` with the installation prefix on `CMAKE_PREFIX_PATH`.

| Library | In-tree targets, static / shared | Installed targets, static / shared |
| --- | --- | --- |
| Bit FEC | `bobcat::bobcat` / `bobcat::bobcat_shared` | `bobcat::bobcat` / `bobcat::bobcat_shared` |
| [Companion](SOFT_DECISION.md) | `bobcat::soft_decision` / `bobcat::soft_decision_shared` | `bobcat::soft_decision` / `bobcat::soft_decision_shared` (and `bobcat::bobcat_soft_decision` aliases) |

Use `target_link_libraries(receiver PRIVATE bobcat::bobcat)`. Link a shared Linux build with `-lbobcat`. Set `BOBCAT_BUILD_SHARED=OFF` for static linkage or `BOBCAT_BUILD_SOFT_DECISION=OFF` to omit the companion. The [freestanding script](../scripts/build_freestanding.sh) builds the primary WebAssembly module.

## C99 Quick Start

Save as `receive.c`. This example packs eight payload bytes and a 40-bit SipHash-2-4 tag into 104 message bits. It corrupts one transmitted bit, verifies candidates without writing payload bytes, then opens the accepted frame.

```c
#include <bobcat/bobcat.h>
#include <stdio.h>
#include <string.h>

enum { N = 208, K = 104 };
static const uint8_t mac[16] = {1}, whitening[16] = {2};

static bool check(const uint8_t *candidate, uint32_t k, void *context) {
    const uint32_t id = *(const uint32_t *)context;
    return k == K && bobcat_sip40_open(N, k, id, mac, whitening,
                                       candidate, NULL) == BOBCAT_OK;
}

int main(void) {
    static uint8_t storage[32768 + 63];
    size_t skip = (64u - ((uintptr_t)storage & 63u)) & 63u;
    uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t frame[13], wire[26], decoded[13], received[8];
    uint32_t id = 42;
    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    opts.verify_cb = check;
    opts.verify_ctx = &id;
    size_t need = bobcat_scratch_bytes(N, K, opts.effort, opts.flags);
    if (!need || need > sizeof(storage) - skip) return 1;

    if (bobcat_sip40_seal(N, K, id, mac, whitening, payload, frame)
        != BOBCAT_OK) return 2;
    if (bobcat_encode(N, K, frame, wire) != BOBCAT_OK) return 3;
    wire[5] ^= 4;

    bobcat_diag_t diag = {0};
    bobcat_status_t rc = bobcat_decode_hard(N, K, wire, &opts,
        storage + skip, need, decoded, &diag);
    if (rc != BOBCAT_OK) {
        puts(bobcat_status_string(rc));
        return 4;
    }
    if (!(diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED)) return 5;
    if (bobcat_sip40_open(N, K, id, mac, whitening, decoded, received)
        != BOBCAT_OK || memcmp(received, payload, sizeof(payload))) return 6;
    puts("verified");
    return 0;
}
```

Compile from the repository root on Linux. The keys above are test fixtures. Provision distinct keys in your application and agree on the frame ID outside Bobcat.

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude receive.c build/libbobcat_static.a -lstdc++ -lm -o build/receive
./build/receive
```

## C++20 Quick Start

A receiver may have a trusted copy of a small control word, for example during link training. Save this loopback test as `training.cpp`. The lambda compares all 13 meaningful bits with the expected pattern.

```cpp
#include <bobcat/bobcat.hpp>
#include <array>
#include <cstdint>
#include <span>

int main() {
    constexpr std::array<uint8_t, 2> pattern{0x35, 0x13};
    std::array<uint8_t, 8> wire{};
    if (bobcat::encode(64, 13, pattern, wire) != BOBCAT_OK) return 1;
    std::array<int8_t, 64> samples{};
    for (unsigned i = 0; i < samples.size(); ++i)
        samples[i] = (wire[i / 8] & (1u << (i % 8))) ? -24 : 24;
    samples[11] = 0;

    static bobcat::WorkspaceL1 scratch;
    bobcat::Options opts;
    opts.effort = bobcat::Effort::Balanced;
    auto match = [&](std::span<const uint8_t> p, uint32_t k) noexcept {
        return k == 13 && p[0] == pattern[0] && p[1] == pattern[1];
    };
    std::array<uint8_t, 2> out{};
    auto result = bobcat::decode_soft(64, 13, samples, scratch.view(), out,
                                      match, opts);
    return result.verified() && out == pattern ? 0 : 2;
}
```

```sh
c++ -std=c++20 -Wall -Wextra -Werror -Iinclude training.cpp build/libbobcat_static.a -o build/training
./build/training
```

For variable data see the [CRC-16 example](../README.md#quick-start). Both `decode_soft` and `decode_hard` accept a callable or `Options` with a C callback. Keep the verifier alive through the call and never throw across it.

## Buffers and readings

In a full build `bobcat_params_valid(n, k)` accepts any 1 ≤ k ≤ n ≤ 65,536 (`k` message bits encoded into `n` transmitted channel bits). `bobcat_packed_bytes(bits)` rounds up to whole bytes. The C interface trusts the caller's buffer lengths, while the C++ spans check them.

| Argument | Required length | Representation |
| --- | --- | --- |
| `msg_bytes`, `msg_out`, candidate | `ceil(k/8)` bytes each | Bit i is `(p[i/8] >> (i%8)) & 1` |
| `known_mask`, `known_bits` | Both absent or each `ceil(k/8)` bytes | Set mask bits constrain the corresponding message bits |
| `codeword_bytes` | `ceil(n/8)` bytes | Packed LSB first, same convention as the message |
| `llr_q4` | n signed bytes | One observation per transmitted bit, in wire order |
| `scratch` | Query below | 64-byte aligned and exclusive to this call |

For 13 bits, positions 0 through 7 occupy the first byte and positions 8 through 12 occupy the low five bits of the second. Unused high bits are ignored on input and zero on output. Use disjoint buffers for input, output, diagnostics, known bits and scratch.

Pass one reading per wire bit to `bobcat_decode_soft(n, k, llr_q4, &opts, scratch, scratch_bytes, msg_out, &diag)`. The Q4 reading is the nearest integer to `8 × ln(P(0)/P(1))`, clipped to −127…127.

Positive favors zero, negative favors one, and zero is an erasure. For example, +8 means odds of about 2.72 to 1 for zero. The clean shortcut depends on the code. For example, the short trellis checks for erasures and tests whether the hard decisions match a valid word. The decoder handles −128 as −127.

Use `bobcat_decode_hard` for packed decisions. It assigns equal strength to the bits. The [companion](SOFT_DECISION.md) uses MSB-first bit strings and **base-two** likelihood units, so convert both order and scale when crossing APIs.

### Allocate once

Call `bobcat_scratch_bytes(n, k, opts.effort, opts.flags)` with the options you will use. A zero result means invalid parameters, flags or effort. The returned size covers decoder scratch, excluding inputs, outputs and the call stack.

| Condition | Bytes | C++ storage |
| --- | ---: | --- |
| Greedy only or any repetition, single parity or identity | 8,192 | Aligned byte array |
| Remaining short words through 96 bits or any remaining low-memory request | 32,768 | `bobcat::WorkspaceL1` |
| Native half-rate frames of 16,384, 32,768 or 65,536 bits | [Varies by effort](../code_math.md#bit-fec-scratch-layout) | `bobcat::WorkspaceL2` |
| All other frames | 524,288 | `bobcat::WorkspaceL2` |

Use `bobcat::WorkspaceView` to borrow aligned storage. Keep large buffers off small thread stacks and give concurrent calls separate scratch. Encoding needs only the message and wire buffers.

For a fixed shape, reserve `bobcat_plan_bytes(n, k)` bytes at a 64-byte boundary. Call `bobcat_fec_plan_init(n, k, storage, bytes)` once. Share the immutable plan across `bobcat_encode_with_plan` and `bobcat_decode_soft_with_plan` calls in the same build. Each active decode still needs separate scratch and output.

For folded trellis payloads of 17 through 160 bits above 2,048 wire bits, `BOBCAT_FLAG_LOW_RAM_32K` preserves the exact search order of full memory by recomputing merge differences from stored decisions. For a single candidate on short frames through 96 bits, the decoder stops as soon as the channel metric proves a unique best codeword; keep a verifier enabled whenever corrupted frames must be withheld.

## Max effort

Initialize with `bobcat_decode_opts_default()`. The increasing ceilings trade search time for recovery opportunities. Changing the ceiling or RAM limit needs no change at the transmitter.

| `bobcat_effort_t` | C++ `Effort` | When to choose it |
| --- | --- | --- |
| `BOBCAT_EFFORT_ULTRA_FAST` | `UltraFast` | Shortest search on a clean link |
| `BOBCAT_EFFORT_FAST` | `Fast` | More candidates under a tight time budget |
| `BOBCAT_EFFORT_BALANCED` | `Balanced` | More time for weaker signals |
| `BOBCAT_EFFORT_DEEP` | `Deep` | Default, widest search |

A receiver can return after its first accepted candidate. Set `max_verify_calls` to limit attempts across the entire frame. Zero selects 64. A one-call budget can change which candidate a decoder proposes. With the default budget the [parity probe](../tests/fec/frame_probe.cpp) checks the ordered prefixes from one effort to the next.

## Verification and diagnostics

Provide `verify_cb(candidate, k_bits, verify_ctx)` on every coded decode. Return true only when the complete candidate passes. The pointer is borrowed during the callback. Make the check deterministic and keep side effects such as acknowledgements outside the search.

- **Known bits** constrain the search before verification. To require the low nibble of the first message byte to be five, start with zero-filled arrays and set `known_mask[0] = 0x0f` and `known_bits[0] = 5`. For Sip40 these positions refer to the whitened frame.
- **Uncoded identity** at `k == n` has no parity. A callback is optional. A successful slice without a callback has no verification guarantee.
- **Unverified output** requires an explicit `BOBCAT_FLAG_ALLOW_UNVERIFIED` when decoding a coded frame without a callback. Check `BOBCAT_DIAG_FLAG_UNVERIFIED_BEST`. In C++, `result.ok()` tests status and `result.verified()` also tests the verified flag.

Read `msg_out` only on `BOBCAT_OK`. Rejection, exhaustion and errors preserve it byte for byte. Initialize the optional `bobcat_diag_t` before the call since argument errors may return before diagnostics are written.

| Diagnostic field | Interpretation |
| --- | --- |
| `verify_calls` | Checks spent across the call, including progressive escalation |
| `subblocks`, `subblocks_verified` | One logical frame. The verified count becomes one on callback acceptance. |
| `effort_used`, `isa_used` | Reported stage and actual implementation |
| `flags_out` | `BOBCAT_DIAG_FLAG_` followed by `VERIFIED`, `UNVERIFIED_BEST`, `LOW_RAM_32K` or `BUDGET_HIT` |

| Status suffix after `BOBCAT_ERR_` | What to check |
| --- | --- |
| `INVALID_ARG`, `BUFFER_TOO_SMALL` | Dimensions, option flags, callback, paired masks and span lengths |
| `OVERLAP`, `UNALIGNED_WORKSPACE`, `WORKSPACE_TOO_SMALL` | Addresses, alignment and the exact size query |
| `UNSUPPORTED_ISA`, `UNSUPPORTED_PROFILE` | Select `BOBCAT_ISA_AUTO` or an implementation supported on the host |
| `BUDGET_EXHAUSTED` | No acceptance within the check budget |
| `REJECTED_UNVERIFIED`, `UNCORRECTABLE` | No acceptable message. Discard the frame or collect better observations. |

Use `bobcat_status_string` for diagnostics. `bobcat_abi_version`, `bobcat_version_string`, `bobcat_detected_isa`, `bobcat_isa_name` and `bobcat_workspace_alignment` report the runtime configuration.

## Long frames

Pass the full lengths to the encoder and either decoder. At `(2049, 1000)` each verifier call checks all 1,000 message bits. A rejection can lead to another proposal within the budget. All memory profiles receive the same packed bits. The callback always sees a complete message, even when the decoder processes several groups of parity checks.

## Framing and channel helpers

These seven optional functions have C++ equivalents without the `bobcat_` prefix. None changes `bobcat_encode`.

| C function | Purpose |
| --- | --- |
| `bobcat_sip40_seal` | With k > 40, append 40 tag bits to k − 40 payload bits, then whiten the k bits. Supply n, k, a 32-bit frame ID and two 16-byte keys. |
| `bobcat_sip40_open` | Use the same parameters to verify. The payload may overlap the input frame in either direction. Rejection leaves the output unchanged. Pass a null payload pointer for verification only. |
| `bobcat_boxplus_q4_i8` | Combine two independent soft bits into evidence about their XOR. For example, +8 and +8 give +3. |
| `bobcat_boxplus_q4_array` | Apply the same operation to corresponding elements of two signed arrays. |
| `bobcat_combine_xor_q4` | Use a known packed partner to sign-correct XOR observations. Add optional direct readings and rescale the whole array if its peak exceeds 60. |
| `bobcat_glare_filter_q4` | Map signed 16-bit Q3 samples to Q4 readings. Attenuate magnitudes above 96 and erase magnitudes above 192 or positions marked in the packed saturation mask. |
| `bobcat_glare_filter_quads224_q4` | Spatial `2×2`-quad Bayesian glare filter over up to 56 quads (`4 ≤ valid_symbols ≤ 224`, multiple of four, cyclic partial-tile padding) mapping signed 16-bit Q3 samples and an optional LSB-first packed saturation mask `sat_lsb` (`ceil(valid_symbols/8)` bytes) to symmetric-rounded Q4 readings (`bobcat::filter_quads` in C++). |

## Optional modules

For 64-frame batch decoding, incremental redundancy, an outer Reed–Solomon code or GPU acceleration, see [CUDA and companions](CUDA_AND_COMPANIONS.md). These four switches default to `OFF`. CPU Int4 and CUDA packed input use different nibble conventions. See [batch timings](../BENCHMARKS.md#batch-and-gpu-throughput) for what each measurement includes. The separate [standards library](SOFT_DECISION.md) builds by default and is optional for every Bit-FEC example here.

## Other languages

[Python](../bindings/python/README.md), [Rust](../bindings/rust/README.md) and [Go](../bindings/go/README.md) provide reusable scratch and Sip40 helpers. The [WebAssembly declarations](../bindings/wasm/bobcat.d.ts) describe the JavaScript interface.

[Wire and search equations](math/08-general-bit-fec-and-list-search.md) · [Memory layout](../code_math.md) · [Companion guide](SOFT_DECISION.md)
