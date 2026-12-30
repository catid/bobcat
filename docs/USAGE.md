# Bobcat 1.0.0 bit FEC guide

Start with two numbers. **n** is the number of bits you can transmit, and **k** is the number you want back, including any check bits you supply. Both endpoints agree on these sizes before transmission.

[Build](#build-and-link) · [C99](#c99-quick-start) · [C++20](#c20-quick-start) · [Buffers](#buffers-and-readings) · [Effort](#max-effort) · [Verification](#verification-and-diagnostics) · [Long frames](#long-frames) · [Helpers](#framing-and-channel-helpers)

## Build and link

The [C99 API](../include/bobcat/bobcat.h) has [18 exports](../abi/exports.txt) under `BOBCAT_1.0`. The [C++20 wrapper](../include/bobcat/bobcat.hpp) calls that same ABI. Use CMake 3.22 or newer with C and C++20 compilers.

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

Use `target_link_libraries(receiver PRIVATE bobcat::bobcat)`. For shared linkage on Linux use `-lbobcat` or the `bobcat` pkg-config file. The primary `libbobcat` static archive emits `0 B` of `.bss` across x86-64, ARM64 and WebAssembly (the optional `libbobcat_soft_decision` companion keeps an `8 B` dispatch cache). Set `BOBCAT_BUILD_SHARED=OFF` for static only, `BOBCAT_BUILD_SOFT_DECISION=OFF` to omit the 67-export companion, and `BOBCAT_SLIM_ZT=ON` for an opt-in static-only short-code Zero-Tail build (`97 ≤ n ≤ 1,024` with `k ≤ 896`, plus `k == 1` and `k == n` up to `n ≤ 1,024`; compiles freestanding zero-import WASM SIMD128 to `208.3 KiB` raw and `52.8 KiB` Brotli-11 at `-Oz`).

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

`bobcat_params_valid(n, k)` accepts any 1 ≤ k ≤ n ≤ 65,536 (`k` message bits encoded into `n` transmitted channel bits). `bobcat_packed_bytes(bits)` rounds up to whole bytes. The C interface trusts the caller's buffer lengths, while the C++ spans check them.

| Argument | Required length | Representation |
| --- | --- | --- |
| `msg_bytes`, `msg_out`, candidate | `ceil(k/8)` bytes each | Bit i is `(p[i/8] >> (i%8)) & 1` |
| `known_mask`, `known_bits` | Both absent or each `ceil(k/8)` bytes | Set mask bits constrain the corresponding message bits |
| `codeword_bytes` | `ceil(n/8)` bytes | Packed LSB first, same convention as the message |
| `llr_q4` | n signed bytes | One observation per transmitted bit, in wire order |
| `scratch` | Query below | 64-byte aligned and exclusive to this call |

For 13 bits, positions 0 through 7 occupy the first byte and positions 8 through 12 occupy the low five bits of the second. Unused high bits are ignored on input and zero on output. Use disjoint buffers for input, output, diagnostics, known bits and scratch.

Pass one reading per wire bit to `bobcat_decode_soft(n, k, llr_q4, &opts, scratch, scratch_bytes, msg_out, &diag)`. The Q4 reading is the nearest integer to `8 × ln(P(0)/P(1))`, clipped to −127…127.

Positive favors zero, negative favors one, and zero is an erasure. For example, +8 means odds of about 2.72 to 1 for zero, and clean links with mean `|llr_q4| ≥ 42` qualify for the zero-disagreement clean shortcut before trellis or list expansion. The decoder handles −128 as −127.

Use `bobcat_decode_hard` for packed decisions. It assigns equal strength to the bits. The [companion](SOFT_DECISION.md) uses MSB-first bit strings and **base-two** likelihood units, so convert both order and scale when crossing APIs.

### Allocate once

Call `bobcat_scratch_bytes(n, k, opts.effort, opts.flags)` with the options you will use. A zero result means invalid parameters, flags or effort. The returned size covers decoder scratch, excluding inputs, outputs and the call stack.

| Condition | Bytes | C++ storage |
| --- | ---: | --- |
| Single-block `97 ≤ n ≤ 1,024`, `k == 1` or `k == n` with `BOBCAT_FLAG_GREEDY_ONLY` | 8,192 | 64-byte-aligned 8 KiB buffer or `bobcat::WorkspaceL1` |
| `n ≤ 96`, `k == 1` or `k == n` | 32,768 | `bobcat::WorkspaceL1` |
| Any valid shape with `BOBCAT_FLAG_LOW_RAM_32K`, or `BOBCAT_SLIM_ZT=ON` | 32,768 | `bobcat::WorkspaceL1` |
| `n ≤ 96` or `n > 1,024` with `BOBCAT_FLAG_GREEDY_ONLY` | 32,768 | `bobcat::WorkspaceL1` |
| Other shapes | 524,288 | `bobcat::WorkspaceL2` |

Use `bobcat::WorkspaceView` to borrow aligned storage. Keep large buffers off small thread stacks and give concurrent calls separate scratch. Encoding needs only the message and wire buffers.

## Max effort

Initialize with `bobcat_decode_opts_default()`. The increasing ceilings trade search time for recovery opportunities. Changing the ceiling or RAM limit needs no change at the transmitter.

| `bobcat_effort_t` | C++ `Effort` | When to choose it |
| --- | --- | --- |
| `BOBCAT_EFFORT_ULTRA_FAST` | `UltraFast` | Shortest search on a clean link |
| `BOBCAT_EFFORT_FAST` | `Fast` | More candidates under a tight time budget |
| `BOBCAT_EFFORT_BALANCED` | `Balanced` | More time for weaker signals |
| `BOBCAT_EFFORT_DEEP` | `Deep` | Default, widest search |

The ceiling permits an early return. For a typical single-block deep search with 64 checks, the early and intermediate stages may spend up to 4 and 16 checks **cumulatively**. The last stage can spend the balance. When `max_verify_calls ≤ 8`, `DEEP` reserves its budget for final rescue escalation after running the zero-disagreement clean shortcut when mean `|llr_q4| ≥ 42`.

Single-attempt `ULTRA_FAST` (`max_verify_calls = 1`) requires zero soft-decision disagreements before testing a direct greedy codeword, falling back to full trellis recovery when disagreements exist so speculative guesses never burn the sole check; give `ULTRA_FAST` at least `max_verify_calls = 2` to enable sequential trellis search before escalating. Set `BOBCAT_FLAG_GREEDY_ONLY` (`bobcat::kFlagGreedyOnly`) for an `O(n)` clean-link pre-pass that accepts only exact zero-disagreement hard decisions (plus single-flip Wagner on parity-only profiles) without building a trellis or candidate graph.

The [measured recovery curves](../BENCHMARKS.md) describe populations of frames. Search limits, memory mode and the check function all influence the result on a particular frame. Use `max_verify_calls` to bound calls to your verifier, independent of the effort ceiling. Zero selects the default of 64.

## Verification and diagnostics

Provide `verify_cb(candidate, k_bits, verify_ctx)` on every coded decode. Return true only when the complete candidate passes. The pointer is borrowed during the callback. Make the check deterministic and keep side effects such as acknowledgements outside the search.

- **Known bits** constrain the search before verification. To require the low nibble of the first message byte to be five, start with zero-filled arrays and set `known_mask[0] = 0x0f` and `known_bits[0] = 5`. For Sip40 these positions refer to the whitened frame.
- **Uncoded identity** at `k == n` has no parity. A callback is optional. A successful slice without a callback has no verification guarantee.
- **Unverified output** requires an explicit `BOBCAT_FLAG_ALLOW_UNVERIFIED` when decoding a coded frame without a callback. Check `BOBCAT_DIAG_FLAG_UNVERIFIED_BEST`. In C++, `result.ok()` tests status and `result.verified()` also tests the verified flag.

Read `msg_out` only on `BOBCAT_OK`. Rejection, exhaustion and errors preserve it byte for byte. Initialize the optional `bobcat_diag_t` before the call since argument errors may return before diagnostics are written.

| Diagnostic field | Interpretation |
| --- | --- |
| `verify_calls` | Checks spent across the call, including progressive escalation |
| `subblocks`, `subblocks_verified` | Partition count and coverage by the accepted frame |
| `effort_used`, `isa_used` | Reported stage and actual implementation |
| `flags_out` | `BOBCAT_DIAG_FLAG_` followed by `VERIFIED`, `UNVERIFIED_BEST`, `LOW_RAM_32K` or `BUDGET_HIT` |

| Status suffix after `BOBCAT_ERR_` | What to check |
| --- | --- |
| `INVALID_ARG`, `BUFFER_TOO_SMALL` | Dimensions, option flags, callback, paired masks and span lengths |
| `OVERLAP`, `UNALIGNED_WORKSPACE`, `WORKSPACE_TOO_SMALL` | Addresses, alignment and the exact size query |
| `UNSUPPORTED_ISA`, `UNSUPPORTED_PROFILE` | Select `BOBCAT_ISA_AUTO` or a supported tier; in `BOBCAT_SLIM_ZT` builds keep coded shapes within `97 ≤ n ≤ 1,024` and `k ≤ 896` |
| `BUDGET_EXHAUSTED` | No acceptance within the check budget |
| `REJECTED_UNVERIFIED`, `UNCORRECTABLE` | No acceptable message. Discard the frame or collect better observations. |

Use `bobcat_status_string` for diagnostics. `bobcat_abi_version`, `bobcat_version_string`, `bobcat_detected_isa`, `bobcat_isa_name` and `bobcat_workspace_alignment` report the runtime configuration.

## Long frames

Pass the full lengths to `bobcat_encode` and either decoder. For example, `(2049, 1000)` uses three 683-bit blocks carrying 333, 333 and 334 message bits. A coprime permutation spreads neighboring wire errors across the frame.

The receiver can combine alternate block candidates and passes the **whole 1,000-bit message** to your callback. Scratch stays bounded as n grows. For messages beyond 65,536 transmitted bits, define independent application frames with their own lengths, identifiers and checks.

## Framing and channel helpers

These seven optional functions have C++ equivalents without the `bobcat_` prefix. None changes `bobcat_encode`.

| C function | Purpose |
| --- | --- |
| `bobcat_sip40_seal` | With k > 40, append 40 tag bits to k − 40 payload bits, then whiten the k bits. Supply n, k, a 32-bit frame ID and two 16-byte keys. |
| `bobcat_sip40_open` | Use the same parameters to verify. Pass a null payload pointer for verification only. |
| `bobcat_boxplus_q4_i8` | Combine two independent soft bits into evidence about their XOR. For example, +8 and +8 give +3. |
| `bobcat_boxplus_q4_array` | Apply the same operation to corresponding elements of two signed arrays. |
| `bobcat_combine_xor_q4` | Use a known packed partner to sign-correct XOR observations. Add optional direct readings and rescale the whole array if its peak exceeds 60. |
| `bobcat_glare_filter_q4` | Map signed 16-bit Q3 samples to Q4 readings. Attenuate magnitudes above 96 and erase magnitudes above 192 or positions marked in the packed saturation mask. |
| `bobcat_glare_filter_quads224_q4` | Spatial `2×2`-quad Bayesian glare filter over up to 56 quads (`4 ≤ valid_symbols ≤ 224`, multiple of four, cyclic partial-tile padding) mapping signed 16-bit Q3 samples and an optional LSB-first packed saturation mask `sat_lsb` (`ceil(valid_symbols/8)` bytes) to symmetric-rounded Q4 readings (`bobcat::filter_quads` in C++). |

## Other languages

[Python](../bindings/python/README.md), [Rust](../bindings/rust/README.md) and [Go](../bindings/go/README.md) provide reusable scratch and Sip40 helpers. The [WebAssembly declarations](../bindings/wasm/bobcat.d.ts) describe the JavaScript interface.

[Wire and search equations](math/08-general-bit-fec-and-list-search.md) · [Memory layout](../code_math.md) · [Companion guide](SOFT_DECISION.md)
