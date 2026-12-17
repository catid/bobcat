# Bobcat (`BOBCAT_1.0`)

**Zero-allocation, multi-ISA SIMD short-frame soft-decision forward error correction (`BSD-3-Clause`)**

`catid/bobcat` is the physical-layer and 2D optical short-frame error-correction engine (`S = 1 bit .. 1 byte`, `n <= 255` bytes / `n <= 8,192` bits) in the [purrfec.com](https://purrfec.com) library suite. It provides bounded-distance hard algebraic decoders and calibrated Bayesian-verified soft-decision decoders behind a frozen `50`-function C99 ABI (`include/bobcat/bobcat.h`, `@@BOBCAT_1.0`).

## Core Capabilities & Architectural Guarantees

- **Calibrated Posterior & Neyman–Pearson Acceptance (`bobcat_verify`):** Every soft, maximum-likelihood, list, erasure, trellis, and belief-propagation decode path re-encodes its candidate and passes a pure-integer outward-rounded Bayesian posterior, Forney erasure, and no-signal ($`H_0`$) likelihood gate with explicit omitted-mass accounting (`0` platform `libm`, `0` floating-point wire decisions).
- **Strict Verify-Then-Commit (`VTC`):** Any uncorrectable, ambiguous, or unverified call leaves all caller output buffers, reports, lengths, ACK frames, and persistent HARQ state byte-identical (`0` speculative writes).
- **Zero Hot-Path Allocations:** All scratch memory and stateful HARQ accumulators live in `64`-byte-aligned caller-owned spans sized deterministically via `bobcat_*_workspace_bytes()`.
- **Per-TU Multi-ISA SIMD Isolation:** Runtime-dispatched per-context kernel tables across `Scalar`, `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512` (`F+BW+VL`), `AVX512_GFNI`, and baseline `ARMv8.0-A NEON` (`-march=armv8-a+simd+nocrypto`), compiled with `-fno-exceptions -fno-rtti -fno-lto` and zero baseline SIMD leaks.
- **100% Classical Patent-Clean Algorithms:** Built strictly on public-domain and expired-patent algebraic, syndrome-trellis, convolutional/WAVA, ordered-statistics, and layered min-sum parity-graph foundations.

## Supported Inputs & Limitations

- **Observation Convention:** Signed log-base-2 likelihood ratios $`L_i = \log_2(P(c_i = 0) / P(c_i = 1))`$ where positive values favor wire bit `0` and `0` denotes an erasure (`width = 8` in $`\mathrm{Q3}`$ `1/8`-bit units; `width = 16` in $`\mathrm{Q8}`$ `1/256`-bit units). Chronological bits pack MSB-first with zero low padding.
- **Boundary Scope:** `Bobcat` operates on deinterleaved codewords, coded bit spans, and matched-filter symbol observations. Carrier/timing synchronization searches, RF hardware control, multi-packet streaming erasure coding (`catid/serval`), and cryptographic peer authentication belong above this layer.

## Minimal C99 Example

```c
#include "bobcat/bobcat.h"
#include <assert.h>
#include <stdint.h>

int main(void) {
    bobcat_context_t ctx;
    bobcat_verify_policy_t policy;
    _Alignas(64) uint8_t scratch[512];

    bobcat_status_t st = bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u);
    assert(st == BOBCAT_OK);

    st = bobcat_verify_policy_init(&policy, sizeof(policy));
    assert(st == BOBCAT_OK);
    policy.odds_bits = 19u;

    const int16_t samples_q12[4] = { 4096, -4096, 256, 0 };
    int8_t llrs_q3[4] = { 0 };
    bobcat_ro_t rx_in = { samples_q12, sizeof(samples_q12) };
    bobcat_rw_t llr_out = { llrs_q3, sizeof(llrs_q3) };
    st = bobcat_quantize(&ctx, &policy, rx_in, 8u, llr_out);
    assert(st == BOBCAT_OK);

    const bobcat_candidate_t list[2] = {
        { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u }
    };
    const bobcat_evidence_t ev = {
        sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u,
        BOBCAT_LOG_ZERO, 1310720
    };
    bobcat_verify_result_t res;
    bobcat_rw_t ws = { scratch, 384u };
    st = bobcat_verify(&ctx, &policy, &ev, list, 2u, ws, &res);
    assert(st == BOBCAT_OK && res.accepted == 1u && res.winner == 0u);
    return 0;
}
```

## Building & Testing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## License

`BSD-3-Clause` — see [LICENSE](LICENSE).
