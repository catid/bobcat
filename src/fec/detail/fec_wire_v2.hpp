// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#ifndef BOBCAT_FEC_WIRE_V2_HPP
#define BOBCAT_FEC_WIRE_V2_HPP

#include <stdint.h>

namespace bobcat::fec_detail::v2 {

// These values identify the wire family in bobcat_plan_info_t. The encoder,
// all decoder tiers and all build profiles share this dimension-only policy.
enum class Engine : uint8_t {
    Invalid, Identity, Repetition, Spc, Fwht, Algebraic, Trellis, Rates, High
};

// Exclusive parity cutoff. The algebraic construction for n <= 96 also
// applies above this cutoff, after the exact small-dimension paths.
static constexpr uint32_t p_alg(uint32_t n) noexcept {
    return n <= 640 ? 41 : n <= 3072 ? 65 : n <= 8192 ? 80 : n <= 32768 ? 96 : 112;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((always_inline))
#endif
static constexpr Engine classify(uint32_t n, uint32_t k) noexcept {
    if (!k || k > n || n > 65536)
        return Engine::Invalid;
    if (k == n)
        return Engine::Identity;
    if (k == 1)
        return Engine::Repetition;
    const uint32_t p = n - k;
    if (p == 1)
        return Engine::Spc;
    if (k <= 16)
        return Engine::Fwht;
    if (n <= 96 || p < p_alg(n))
        return Engine::Algebraic;
    if (n <= 640 || (k <= 256 && 3 * k <= n))
        return Engine::Trellis;
    // Short High extends through ceil(n / 5). The next band uses an
    // exclusive floor(n / 8) cutoff and the long band rounds to 1/16.
    if (n <= 1024 ? 5 * p <= n + 4 : n <= 2048 ? p < n / 8 : 16 * p <= n + 7)
        return Engine::High;
    return Engine::Rates;
}

static constexpr uint32_t engine_id(Engine e) noexcept {
    return e <= Engine::Spc ? 0 : e == Engine::Fwht ? 1 : e == Engine::Algebraic ? 2 :
           e == Engine::Trellis ? 3 : 4;
}

static constexpr bool use_short(Engine e, uint32_t n) noexcept {
    return e == Engine::Spc || e == Engine::Fwht || e == Engine::Trellis ||
           (e == Engine::Algebraic && n <= 640);
}

// Wire constructions refine a family. They never depend on scratch, CPU
// features, sample format or the selected decoder effort.
enum class Mode : uint8_t {
    Invalid, Identity, Repetition, Spc,
    Block422, Parent, Simplex, Hashed, Prefix,
    ShortAlgebraic, LongAlgebraic, Circular10, Terminated10, Circular12,
    SmallLift, LongLift, Generated, Peg3584, Peg5120, Peg6144, Peg8192, Peg16384, Peg65535
};

#if defined(__GNUC__) || defined(__clang__)
__attribute__((always_inline))
#endif
static constexpr Mode mode(Engine e, uint32_t n, uint32_t k) noexcept {
    const uint32_t p = n - k;
    switch (e) {
    case Engine::Identity: return Mode::Identity;
    case Engine::Repetition: return Mode::Repetition;
    case Engine::Spc: return Mode::Spc;
    case Engine::Fwht:
        if (n == 4) return Mode::Block422;
        if (n <= 48 && p <= 32) return Mode::Parent;
        if (n > 2048 || n >= (1u << k) - 1)
            return k <= 10 ? Mode::Simplex : Mode::Hashed;
        return Mode::Prefix;
    case Engine::Algebraic:
        return use_short(e, n) ? Mode::ShortAlgebraic : Mode::LongAlgebraic;
    case Engine::Trellis:
        if (k >= 80) return Mode::Circular12;
        return n > 256 ? Mode::Terminated10 : Mode::Circular10;
    case Engine::Rates:
        return n <= 2048 ? Mode::SmallLift : Mode::LongLift;
    case Engine::High:
        if (p == 192) {
            if (n == 5120) return Mode::Peg5120;
            if (n == 6144) return Mode::Peg6144;
            if (n == 8192) return Mode::Peg8192;
            if (n == 65535) return Mode::Peg65535;
        }
        if (n == 3584 && p == 112) return Mode::Peg3584;
        if (n == 16384 && p == 128) return Mode::Peg16384;
        return Mode::Generated;
    default: return Mode::Invalid;
    }
}

static constexpr uint32_t trellis_checks(uint32_t n, uint32_t k) noexcept {
    return n > 256 ? 4 : 3 * k >= 2 * n ? 2 : 0;
}

static constexpr uint32_t trellis_legs(uint32_t n, uint32_t ticks) noexcept {
    const uint32_t m = (n + ticks - 1) / ticks;
    return m < 2 ? 2 : m <= 4 ? m : n > 640 ? 8 : 4;
}

} // namespace bobcat::fec_detail::v2

#endif
