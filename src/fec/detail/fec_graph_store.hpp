// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// All kernels read the same immutable tables defined in api.cpp.
// Keep channel processing and dispatch local to each ISA.
namespace bobcat::fec_detail::graphs {
namespace high_rate {
extern const uint8_t arcs_3584[];
extern const uint8_t arcs_5120[];
extern const uint8_t arcs_6144[];
extern const uint8_t arcs_8192[];
extern const uint8_t arcs_16384[];
extern const uint8_t arcs_65535[];
} // namespace high_rate
namespace variable {
struct Socket {
    uint8_t col, shift;
};
struct Base {
    int K, P, H, Z, E;
    const uint16_t *start;
    const Socket *edge;
    __attribute__((always_inline)) constexpr int rows() const { return P + H; }
    __attribute__((always_inline)) constexpr int cols() const { return K + P + H; }
    __attribute__((always_inline)) constexpr int size() const { return start[rows()]; }
};
const uint8_t *short_rotations(const Base &b, int z);
extern const Base eighth, eighth_80, long_eighth, sixth;
extern const Base quarter, quarter_36, quarter_44, quarter_52, long_quarter;
extern const Base half_16, half, half_kplus2, bridge_9_17, five_eighths, three_quarters, long_three_quarters;
extern const Base five_sixths, long_five_sixths, ten_elevenths;
extern const Base seven_eighths, seven_eighths_extra, long_seven_eighths;
} // namespace variable
} // namespace bobcat::fec_detail::graphs
