// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// All kernels read the same immutable tables defined in api.cpp.
// Keep channel processing and dispatch local to each ISA.
namespace bobcat::fec_detail::graphs {
constexpr int Columns = 72, Rows = 54, Edges = 228, Degree = 11;
struct Edge {
    uint8_t col, shift;
};
struct Graph {
    int K, P, H, Z, map;
    uint16_t start[Rows + 1];
    Edge edge[Edges];
    uint64_t inverse[2];
    __attribute__((always_inline)) constexpr int ncol() const { return K + P + H; }
    __attribute__((always_inline)) constexpr int rows() const { return P + H; }
    __attribute__((always_inline)) constexpr int size() const { return start[rows()]; }
    __attribute__((always_inline)) constexpr int pos(int i, int k) const {
        if (!map || k == K * Z)
            return i;
        if (map == 1)
            return (i % K) * Z + i / K;
        if (map == 2)
            return i * K * Z / k;
        return ((K - 1 - i / Z) * Z + i % Z);
    }
};
extern const Graph bank[];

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
extern const Base eighth, eighth_80, long_eighth, sixth;
extern const Base quarter, quarter_36, quarter_44, quarter_52, long_quarter;
extern const Base half, five_eighths, three_quarters, long_three_quarters;
extern const Base five_sixths, long_five_sixths, ten_elevenths;
extern const Base seven_eighths, seven_eighths_extra, long_seven_eighths;
} // namespace variable
} // namespace bobcat::fec_detail::graphs
