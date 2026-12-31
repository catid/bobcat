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

// Stride 3 is invertible modulo 256 and all 97-byte
// erasure windows peel on the expanded graph.
inline constexpr Graph half_z64_graph =
#include "fec_half_z64_graph.inl"
;

struct Orientation {
    uint8_t shift[34]{}, delta[108]{};
};
inline constexpr Orientation half_z64_layout = [] {
    Orientation layout{};
    for (int i = 0; i < 108; ++i)
        layout.shift[half_z64_graph.edge[i].col] = half_z64_graph.edge[i].shift;
    for (int i = 0; i < 108; ++i) {
        auto [c, s] = half_z64_graph.edge[i];
        layout.delta[i] = (s - layout.shift[c]) & 63;
        layout.shift[c] = s;
    }
    return layout;
}();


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
