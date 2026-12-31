// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

namespace bobcat::fec_detail::native_ldpc {
constexpr int max_cols = 137, max_rows = 73, max_edges = 438;

struct Edge {
    uint16_t col, shift;
};

struct Graph {
    int K, P, H, Z, extra;
    uint64_t inverse[8]{};
    uint16_t start[max_rows + 1]{};
    Edge edge[max_edges]{};
    constexpr int rows() const { return P + H; }
    constexpr int cols() const { return K + P + H; }
    constexpr int edges() const { return start[rows()]; }
    constexpr int n() const { return (K + P) * Z; }
    constexpr int k() const { return K * Z; }
    constexpr bool half() const { return K == P; }
};

struct Link {
    uint32_t src, dst;
};

// After each sweep every column is back in its original slot, rotated
// by cut[c]. The chain's interior variables need no mirrored suffix.
struct Plan {
    Link link[max_edges]{};
    uint32_t check[max_edges]{};
    uint16_t cut[max_cols]{};
    int stride, elements, row_stride;
    constexpr int slot(const Graph &g, int c) const {
        const int compact = !g.half() || c < 65 ? 0 : c < 127 ? c - 65 : 62;
        return c * stride - compact * (stride - g.Z);
    }
    constexpr int state_size(const Graph &g) const {
        return elements + (g.half() ? g.rows() * row_stride : g.edges() * g.Z);
    }
};

struct LowTap {
    uint8_t col, slot, limit;
    uint16_t shift, peer;
};
struct LowMap {
    int K, P, H, Z, bytes, posts;
    uint16_t start[max_rows + 1]{}, first[max_cols]{}, plane[max_rows]{};
    LowTap edge[max_edges]{};
    constexpr int rows() const { return P + H; }
    constexpr int k() const { return K * Z; }
    constexpr int n() const { return (K + P) * Z; }
    constexpr int storage() const { return bytes + (posts + H) * Z; }
};
extern const LowMap small_low, half_low;

struct Adjacent {
    uint16_t shift, edge;
};
struct Neighborhood {
    uint16_t start[max_cols + 1]{};
    Adjacent at[max_edges]{};
    uint16_t rotation[max_edges]{};
};
extern const Neighborhood neighbors;

struct Completion {
    int count = 0;
    uint16_t position[10]{};
};
extern const Completion (&completion)[37];

struct Profile {
    const Graph &graph;
    const Plan &regular, &deep;
    constexpr size_t scratch(bobcat_effort_t effort) const {
        const bool wide = effort == BOBCAT_EFFORT_DEEP || !graph.half();
        size_t bytes = wide ? 2 * deep.state_size(graph) : regular.state_size(graph);
        // One staged message and an exact history of at most one hard
        // decision plus one candidate per requested effort.
        return bytes + size_t(int(effort) + 3) * (graph.k() / 8);
    }
};

extern const Profile profiles[3];
inline const Profile *find(int n, int k) {
    if (n == 16384 && k == 8192)
        return &profiles[0];
    if (n == 32768 && k == 16384)
        return &profiles[1];
    if (n == 65536 && k == 32768)
        return &profiles[2];
    return nullptr;
}

void encode(const Graph &g, const uint8_t *message, uint8_t *output);
bool consistent(const Graph &g, const uint8_t *word);
} // namespace bobcat::fec_detail::native_ldpc
