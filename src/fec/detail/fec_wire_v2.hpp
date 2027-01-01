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

} // namespace bobcat::fec_detail::v2

#endif
