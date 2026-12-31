// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace native_ldpc {
namespace {

struct Builder {
    Graph g;
    int used = 0;
    template <int N> consteval void inverse(const uint64_t (&v)[N]) {
        if (N * 64 != g.Z)
            __builtin_trap();
        for (int i = 0; i < N; ++i)
            g.inverse[i] = v[i];
    }
    template <int N> consteval void append(const Edge (&row)[N]) {
        if (used >= g.rows() || (g.half() && N != 6))
            __builtin_trap();
        int at = g.start[used];
        for (int i = 0; i < N; ++i) {
            auto [c, s] = row[i];
            if (c >= g.cols() || s >= 512)
                __builtin_trap();
            for (int j = 0; j < i; ++j)
                if (row[j].col == c)
                    __builtin_trap();
            g.edge[at++] = {c, uint16_t(s & (g.Z - 1))};
        }
        g.start[++used] = at;
    }
    consteval Graph complete() {
        if (used != g.rows())
            __builtin_trap();
        const int chain = g.P - g.extra;
        for (int r = 0; r < used; ++r) {
            int pivot = r < chain ? g.K + r : r < chain + g.H ? g.K + g.P + r - chain : g.K + r - g.H;
            bool found = false;
            for (int e = g.start[r]; e < g.start[r + 1]; ++e)
                if (g.edge[e].col == pivot && g.edge[e].shift == 0)
                    found = true;
            if (r != chain && !found)
                __builtin_trap();
        }
        return g;
    }
};

#include "fec_ldpc_native_graphs.inl"

// Orient checks so both ends of each degree-two column have the
// same shift. These columns form a tree on the half-rate checks.
struct Orient {
    uint16_t bias[max_rows]{};
    bool rigid[max_cols]{};
    consteval explicit Orient(const Graph &g) {
        int degree[max_cols]{}, touched[max_cols][2]{}, shift[max_cols][2]{};
        for (int r = 0; r < g.rows(); ++r)
            for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
                auto [c, s] = g.edge[e];
                int d = degree[c]++;
                if (d < 2) {
                    touched[c][d] = r;
                    shift[c][d] = s;
                }
            }
        for (int c = 0; c < g.cols(); ++c) {
            if (!degree[c] || degree[c] > (g.half() ? 15 : 17))
                __builtin_trap();
            rigid[c] = degree[c] == 1 || (g.half() && degree[c] == 2);
        }
        if (!g.half())
            return;
        bool seen[max_rows]{true};
        int queue[max_rows]{}, size = 1;
        for (int i = 0; i < size; ++i) {
            int r = queue[i];
            for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
                auto [c, s] = g.edge[e];
                if (!rigid[c])
                    continue;
                int side = touched[c][0] == r;
                int other = touched[c][side];
                int delta = (bias[r] + s - shift[c][side]) & (g.Z - 1);
                if (!seen[other]) {
                    seen[other] = true;
                    bias[other] = delta;
                    queue[size++] = other;
                } else if (bias[other] != delta)
                    __builtin_trap();
            }
        }
        if (size != g.rows())
            __builtin_trap();
    }
};

constexpr int row_number(int i, int hubs, bool spread) {
    return spread ? (i < hubs ? 64 + i : ((i - hubs) * 7 & 63)) : i;
}

// Reuse a slot until the next read of its occupant, provided its owner
// cannot need it earlier. No row may overwrite a different source.
struct Allocation {
    uint8_t dest[max_edges]{};
    int slots;
    consteval Allocation(const Graph &g, const Orient &orient, bool spread) : slots(g.cols()) {
        int last[max_cols]{}, cursor[max_cols]{}, next[max_edges]{};
        for (int i = g.rows() - 1; i >= 0; --i) {
            int r = row_number(i, g.H, spread);
            for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
                int c = g.edge[e].col;
                if (!cursor[c])
                    last[c] = i;
                next[e] = cursor[c] - 1;
                cursor[c] = i + 1;
            }
        }
        bool busy[256]{};
        for (int c = 0; c < g.cols(); ++c) {
            cursor[c] = c;
            busy[c] = true;
        }
        for (int i = 0; i < g.rows(); ++i) {
            int r = row_number(i, g.H, spread);
            for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
                int c = g.edge[e].col, d = c;
                if (!orient.rigid[c] && next[e] >= 0) {
                    int best = g.rows() + 1;
                    d = slots;
                    for (int j = 0; j < slots; ++j)
                        if (!busy[j]) {
                            int end = j < g.cols() ? last[j] : g.rows();
                            if (end > next[e] && end < best) {
                                best = end;
                                d = j;
                            }
                        }
                    if (d == slots)
                        ++slots;
                }
                if (busy[d] && !(orient.rigid[c] && d == cursor[c]))
                    __builtin_trap();
                busy[d] = true;
                dest[e] = d;
            }
            for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
                int c = g.edge[e].col;
                if (cursor[c] != dest[e])
                    busy[cursor[c]] = false;
                cursor[c] = dest[e];
            }
        }
        for (int c = 0; c < g.cols(); ++c)
            if (cursor[c] != c)
                __builtin_trap();
    }
};

consteval Plan schedule(const Graph &g, const Orient &orient, const Allocation &alloc, bool spread) {
    Plan p{};
    const int z = g.Z;
    const bool packed = spread && z == 512;
    p.stride = packed ? z + 64 : 2 * z;
    p.row_stride = (packed ? 4 : 6) * z;
    p.elements = p.slot(g, alloc.slots);
    if (p.elements >= (1 << 18))
        __builtin_trap();
    auto address = [&](int c, int delta) {
        uint32_t base = p.slot(g, c), offset = delta & (z - 1);
        if (p.slot(g, c + 1) - int(base) == z && offset != 0)
            __builtin_trap();
        return packed ? base | (offset << 18) : base + offset;
    };
    auto shift = [&](int r, int e) { return (g.edge[e].shift + orient.bias[r]) & (z - 1); };
    for (int i = 0; i < g.rows(); ++i) {
        int r = row_number(i, g.H, spread);
        for (int e = g.start[r]; e < g.start[r + 1]; ++e)
            p.cut[g.edge[e].col] = shift(r, e);
    }
    for (int r = 0; r < g.rows(); ++r)
        for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
            int c = g.edge[e].col;
            p.check[e] = address(c, shift(r, e) - p.cut[c]);
        }
    int live[max_cols];
    for (int c = 0; c < g.cols(); c++)
        live[c] = c;
    int count = 0;
    for (int i = 0; i < g.rows(); ++i) {
        int r = row_number(i, g.H, spread);
        for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
            int c = g.edge[e].col, d = alloc.dest[e], s = shift(r, e);
            if ((live[c] == d && s != p.cut[c]) ||
                (g.half() && c >= 65 && c < 127 && !(r >= 1 && r < 64 && e < g.start[r] + 2)))
                __builtin_trap();
            p.link[count++] = {address(live[c], s - p.cut[c]), uint32_t(p.slot(g, d))};
            live[c] = d;
            p.cut[c] = s;
        }
    }
    return p;
}

constexpr auto short_lift = half_rate(128), mid_lift = half_rate(256), long_lift = half_rate(512);
constexpr Orient axis(long_lift);
constexpr Allocation sequential(long_lift, axis, false), scattered(long_lift, axis, true);
constexpr auto byte128 = schedule(short_lift, axis, sequential, false);
constexpr auto byte256 = schedule(mid_lift, axis, sequential, false);
constexpr auto byte512 = schedule(long_lift, axis, sequential, false);
constexpr auto word128 = schedule(short_lift, axis, scattered, true);
constexpr auto word256 = schedule(mid_lift, axis, scattered, true);
constexpr auto word512 = schedule(long_lift, axis, scattered, true);

static __attribute__((noinline)) bool evaluate(const Graph &g, const uint8_t *message, uint8_t *out) {
    const int words = g.Z / 64, chain = g.P - g.extra, cols = g.K + g.P;
    uint64_t data[max_cols * 8], rhs[8];
    __builtin_memcpy(data, message, g.k() / 8);
    __builtin_memset(data + g.K * words, 0, (g.P + g.H) * words * 8);
    auto add = [&](uint64_t *dst, const uint64_t *src, int s) {
        int a = s / 64, t = s % 64;
        for (int j = 0; j < words; ++j) {
            uint64_t u = src[(j + a) & (words - 1)] >> t;
            if (t)
                u |= src[(j + a + 1) & (words - 1)] << (64 - t);
            dst[j] ^= u;
        }
    };
    auto solve = [&](int r, int col, uint64_t *dst) {
        __builtin_memset(dst, 0, 8 * words);
        for (int e = g.start[r]; e < g.start[r + 1]; ++e)
            if (g.edge[e].col != col)
                add(dst, data + g.edge[e].col * words, g.edge[e].shift);
    };
    // Solve the subsidiary hubs and the open accumulator, then apply
    // the inverse of the closure coefficient to the residual.
    for (int i = 1; i < g.H; ++i)
        solve(chain + i, cols + i, data + (cols + i) * words);
    for (int i = 0; i < chain; ++i)
        solve(i, g.K + i, data + (g.K + i) * words);
    solve(chain, cols, rhs);
    for (int i = 0; i < words; i++)
        for (auto bits = g.inverse[i]; bits; bits &= bits - 1)
            add(data + cols * words, rhs, 64 * i + first_set64(bits));
    for (int i = 0; i < chain; ++i)
        solve(i, g.K + i, data + (g.K + i) * words);
    for (int i = 0; i < g.extra; ++i)
        solve(chain + g.H + i, g.K + chain + i, data + (g.K + chain + i) * words);
    if (!out)
        return !__builtin_memcmp(message + g.k() / 8, data + g.K * words, g.P * words * 8);
    __builtin_memcpy(out, data, g.n() / 8);
    return true;
}
} // namespace

// For the 16384 shapes orient both ends of degree-two columns alike.
// A message to either endpoint is then its observation plus the other
// check's contribution in the same lane. At 8192 the checks do not
// admit this orientation, so all posteriors are explicit.
template <class G> consteval LowMap low_map(const G &g) {
    LowMap m{g.K, g.P, g.H, g.Z, 0, 0};
    constexpr int unset = 255;
    int slot[max_cols]{}, degree[max_cols]{}, other[max_cols]{};
    int parent[max_rows]{}, bias[max_rows]{};
    for (int r = 0; r < m.rows(); ++r) {
        parent[r] = r;
        m.start[r] = g.start[r];
        const int count = g.start[r + 1] - g.start[r];
        if (m.K == 16) {
            if (count != 4 && count != 5)
                __builtin_trap();
            m.plane[r] = m.bytes;
            m.bytes += (count == 4 ? 7 : 9) * (m.Z / 8);
        } else if (m.K == 48 ? count > 13 : count != 6)
            __builtin_trap();
        for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
            int c = g.edge[e].col;
            if (!degree[c]++)
                m.first[c] = e;
            other[c] = e;
        }
    }
    m.start[m.rows()] = g.start[m.rows()];
    m.bytes += m.rows() * m.Z * (m.K == 16 ? 8 : m.K == 48 ? 26 : 18) / 8;
    m.bytes = (m.bytes + 63) & ~63;
    for (int c = 0; c < m.K + m.P + m.H; ++c) {
        if (c < m.K + m.P ? degree[c] < 1 || degree[c] > 4 : degree[c] < 5 || degree[c] > 21)
            __builtin_trap();
        const bool implicit = m.K != 32 && degree[c] == 2;
        slot[c] = implicit ? unset : m.posts++;
        if (!implicit)
            continue;
        int a = m.first[c], b = other[c], i = 0, j = 0;
        while (g.start[i + 1] <= a)
            ++i;
        while (g.start[j + 1] <= b)
            ++j;
        const int offset = bias[i] + g.edge[a].shift - bias[j] - g.edge[b].shift;
        if (parent[i] == parent[j]) {
            if (offset & (m.Z - 1))
                __builtin_trap();
            continue;
        }
        int from = parent[j], to = parent[i];
        for (int u = 0; u < m.rows(); ++u)
            if (parent[u] == from) {
                parent[u] = to;
                bias[u] = (bias[u] + offset) & (m.Z - 1);
            }
    }
    for (int r = 0; r < m.rows(); ++r) {
        for (int e = g.start[r]; e < g.start[r + 1]; ++e) {
            int c = g.edge[e].col;
            int peer = m.first[c] == e ? other[c] : m.first[c];
            int limit = c >= m.K + m.P   ? 0
                        : degree[c] == 4 ? 24
                        : degree[c] == 3 ? 33
                        : degree[c] == 2 ? 49
                                         : 56;
            m.edge[e] = {uint8_t(c), uint8_t(slot[c]), uint8_t(limit),
                         uint16_t((bias[r] + g.edge[e].shift) & (m.Z - 1)), uint16_t(peer)};
        }
    }
    for (int e = 0; e < m.start[m.rows()]; ++e) {
        auto a = m.edge[e];
        if (a.slot == unset && (a.peer == e || m.edge[a.peer].shift != a.shift))
            __builtin_trap();
    }
    if (m.storage() + 32 * (m.K == 16 ? 6 : m.K == 48 ? 14 : 8) > 32768 || m.k() / 8 > 2 * m.H * m.Z)
        __builtin_trap();
    return m;
}

constexpr LowMap small_low = low_map(ldpc::bank[5]), half_low = low_map(short_lift);
static_assert(half_low.storage() == 30528);
static_assert(small_low.storage() + 32 * 8 <= 22528);
static_assert(small_low.n() == 8192 && small_low.k() == 4096);

// One column combination in the 8192 graph has exactly one odd
// incidence, at row 8, lane 22. Propagate that unit syndrome across
// the degree-two columns to obtain one response for every row. Each
// circulant supplies the other 127 lanes by rotation. Check the base
// relation over the actual graph before discarding parity positions.
namespace {
struct CompletionTable {
    Completion path[37]{};
    consteval CompletionTable(const LowMap &m) {
        constexpr Edge unit[] = {{0, 0},   {4, 25},  {8, 65},  {25, 121}, {31, 119}, {33, 71},
                                 {37, 59}, {38, 87}, {39, 69}, {40, 91},  {49, 92}};
        int degree[69]{}, row[222]{};
        for (int r = 0; r < 37; ++r) {
            bool parity[128]{};
            for (int e = r * 6; e < r * 6 + 6; ++e) {
                auto a = m.edge[e];
                ++degree[a.col];
                row[e] = r;
                for (auto v : unit)
                    if (a.col == v.col)
                        parity[(v.shift - a.shift) & 127] ^= true;
            }
            for (int j = 0; j < 128; ++j)
                if (parity[j] != (r == 8 && j == 22))
                    __builtin_trap();
        }
        for (auto v : unit)
            if (v.col < 32)
                path[8].position[path[8].count++] = uint16_t(128 * v.col + ((v.shift - 22) & 127));
        int queue[37]{8}, size = 1;
        for (int at = 0; at < size; ++at) {
            int r = queue[at];
            for (int e = r * 6; e < r * 6 + 6; ++e) {
                auto a = m.edge[e];
                if (degree[a.col] != 2)
                    continue;
                int dst = row[a.peer];
                if (path[dst].count)
                    continue;
                int shift = m.edge[a.peer].shift;
                auto &out = path[dst];
                for (int j = 0; j < path[r].count; ++j) {
                    int b = path[r].position[j];
                    out.position[out.count++] = uint16_t((b & ~127) | ((b + shift - a.shift) & 127));
                }
                if (a.col < 32)
                    out.position[out.count++] = uint16_t(a.col * 128 + shift);
                queue[size++] = dst;
            }
        }
        if (size != 37)
            __builtin_trap();
    }
};
constexpr CompletionTable responses(small_low);
} // namespace
const Completion (&completion)[37] = responses.path;

// The lifts are nested. Reduce these offsets modulo Z on either
// compact solver. Column adjacency makes the other sockets directly
// accessible without storing a posterior for every variable.
constexpr Neighborhood neighbors = []() consteval {
    Neighborhood out{};
    for (int e = 0; e < long_lift.edges(); ++e)
        ++out.start[long_lift.edge[e].col + 1];
    int next[max_cols]{};
    for (int c = 0; c < max_cols; ++c) {
        int n = out.start[c + 1];
        if (c < 128 ? n != (c < 8 || c >= 64 ? 2 : 3) : n > 15)
            __builtin_trap();
        next[c] = out.start[c];
        out.start[c + 1] += out.start[c];
    }
    for (int e = 0; e < long_lift.edges(); ++e) {
        auto a = long_lift.edge[e];
        auto s = uint16_t((a.shift + axis.bias[e / 6]) & 511);
        out.rotation[e] = s;
        out.at[next[a.col]++] = {s, uint16_t(e)};
    }
    for (int i = 0; i < 64; ++i) {
        auto a = out.at + out.start[64 + i];
        if (a[0].edge / 6 != i || a[1].edge / 6 != i + 1)
            __builtin_trap();
    }
    // Projecting onto one lane removes the degree-two columns.
    // The remaining triples have three distinct positions on both
    // lifts. A systematic leaf can use only the other known columns.
    for (int c = 8; c < 64; ++c)
        for (int a = out.start[c]; a < out.start[c + 1]; ++a)
            for (int b = out.start[c]; b < a; ++b)
                if (!((out.at[a].shift ^ out.at[b].shift) & 255))
                    __builtin_trap();
    for (int c = 0; c < 8; ++c) {
        int hit = 0;
        for (int j = 0; j < 6; ++j) {
            int u = long_lift.edge[6 * (65 + c) + j].col;
            if (u == c)
                ++hit;
            else if (u < 8 || (u >= 64 && u < 128))
                __builtin_trap();
        }
        if (hit != 1)
            __builtin_trap();
    }
    return out;
}();

constexpr Profile profiles[] = {{short_lift, byte128, word128},
                                {mid_lift, byte256, word256},
                                {long_lift, byte512, word512}};
static_assert([] {
    for (int i = 0; i < 3; ++i) {
        const auto &profile = profiles[i];
        const int input = 6 * profile.graph.Z;
        if (2 * profile.deep.elements < profile.regular.elements + input ||
            2 * profile.deep.row_stride < input ||
            2 * profile.deep.state_size(profile.graph) < profile.regular.state_size(profile.graph))
            return false;
    }
    return true;
}());
static_assert(profiles[1].scratch(BOBCAT_EFFORT_DEEP) <= 360 * 1024);
static_assert(profiles[2].scratch(BOBCAT_EFFORT_DEEP) <= 472 * 1024);

void encode(const Graph &g, const uint8_t *message, uint8_t *output) {
    evaluate(g, message, output);
}
bool consistent(const Graph &g, const uint8_t *word) {
    return evaluate(g, word, nullptr);
}
} // namespace native_ldpc
