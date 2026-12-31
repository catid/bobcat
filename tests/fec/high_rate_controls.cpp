// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
// Offline controls only. Compile separately with the reference library.
// These experiments use dynamic storage for the entire Tanner graph,
// field arithmetic and stripe lists. None is part of libbobcat.
#include "bobcat/bobcat.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <queue>
#include <utility>
#include <vector>

namespace {
void require(bool ok) {
    if (!ok) {
        std::fprintf(stderr, "Control measurement invariant failed\n");
        std::exit(2);
    }
}

static inline uint64_t splitmix64(uint64_t &x) {
    uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static inline int get_bit(const uint8_t *p, int i) {
    return (p[i >> 3] >> (i & 7)) & 1;
}
static inline void set_bit(uint8_t *p, int i, int v) {
    if (v)
        p[i >> 3] |= uint8_t(1u << (i & 7));
    else
        p[i >> 3] &= uint8_t(~(1u << (i & 7)));
}
static inline void flip_bit(uint8_t *p, int i) {
    p[i >> 3] ^= uint8_t(1u << (i & 7));
}

// The one-call control produces one unassisted output. Only the caller
// checks it. At cap 64 each distinct whole payload may be verified once.
struct VerifyGate {
    const uint8_t *truth;
    int k_bits, k_bytes;
    uint32_t cap, calls = 0;
    bool accepted = false;
    uint8_t *out;
    std::vector<std::vector<uint8_t>> seen;

    bool matches_truth(const uint8_t *msg) const { return !std::memcmp(msg, truth, k_bytes); }

    bool offer(const uint8_t *msg) {
        require(calls < cap && !accepted);
        std::vector<uint8_t> word(msg, msg + k_bytes);
        if (k_bits % 8)
            word.back() &= (1u << (k_bits % 8)) - 1u;
        if (cap > 1) {
            if (std::find(seen.begin(), seen.end(), word) != seen.end())
                return false;
            ++calls;
            if (!matches_truth(word.data())) {
                seen.push_back(std::move(word));
                return calls == cap;
            }
        }
        std::memcpy(out, word.data(), k_bytes);
        accepted = true;
        return true;
    }
};

static void gen_msg_and_noise(uint64_t seed, uint32_t n, uint32_t k, double esn0_db,
                              const std::function<void(const uint8_t *, uint8_t *)> &encode_fn,
                              std::vector<uint8_t> &msg, std::vector<uint8_t> &cw, std::vector<int8_t> &llr) {
    require(seed >= 140000000ULL);
    uint32_t kb = (k + 7u) >> 3u, nb = (n + 7u) >> 3u;
    msg.assign(kb, 0);
    cw.assign(nb, 0);
    llr.resize(n);
    uint64_t s = seed * 0xd1342543de82ef95ULL + n * 193ULL + k * 53ULL;
    for (uint32_t i = 0; i < kb; ++i)
        msg[i] = static_cast<uint8_t>(splitmix64(s) >> 56);
    if (k & 7u)
        msg[kb - 1] &= static_cast<uint8_t>((1u << (k & 7u)) - 1u);
    encode_fn(msg.data(), cw.data());

    double es_n0 = std::pow(10.0, esn0_db / 10.0);
    double ratio = std::sqrt(2.0 * es_n0);
    for (uint32_t i = 0; i < n; i += 2) {
        double u1 = (double)((splitmix64(s) >> 11) + 0.5) * 0x1p-53;
        double u2 = ((splitmix64(s) >> 11) + 0.5) * 0x1p-53;
        double r = std::sqrt(-2.0 * std::log(u1));
        double g0 = r * std::cos(6.28318530717958647693 * u2);
        double g1 = r * std::sin(6.28318530717958647693 * u2);
        for (uint32_t j = 0; j < 2 && i + j < n; ++j) {
            uint32_t bit = (cw[(i + j) >> 3u] >> ((i + j) & 7u)) & 1u;
            double y = (bit ? -1.0 : 1.0) * ratio + (j == 0 ? g0 : g1);
            long q = std::lround(16 * ratio * y);
            if (q > 127)
                q = 127;
            if (q < -127)
                q = -127;
            llr[i + j] = static_cast<int8_t>(q);
        }
    }
}

namespace strict_reg_qcldpc {

struct Edge {
    int col, shift;
};

struct RegularStaircase {
    int n = 0, k = 0, p = 0;
    int R = 4, dv = 3, Z = 0, K_cols = 0, N_cols = 0;
    int total_edges = 0, max_d = 0;
    uint64_t circuits4 = 0;
    std::vector<std::vector<Edge>> rows;
    std::vector<int> row_off;

    void init(int n_, int k_, int R_req, int dv_req, bool exact = false) {
        n = n_;
        k = k_;
        p = n - k;
        R = R_req;
        dv = dv_req;
        Z = (p + R - 1) / R;
        K_cols = (k + Z - 1) / Z;
        N_cols = K_cols + R;

        rows.assign(R, {});
        if (exact) {
            require(R == 4 && p == Z * R && (Z & (Z - 1)) == 0);
            // For degree three, the alternating sequence h+1,1,h,2,...
            // has consecutive differences of distinct magnitudes 1..h.
            // Adjacent row pairs use two disjoint sets of nonzero shifts.
            int h = K_cols / 4;
            if (dv == 3)
                require(Z >= 2 * (h + 1) && (K_cols % 4 == 0 || (K_cols == 61 && Z == 32)));
            if (dv == 4)
                require(Z >= 2 * K_cols);
            auto path = [&](int j) { return (j % 2) ? 1 + j / 2 : h + 1 - j / 2; };
            for (int c = 0; c < K_cols; c++) {
                if (dv == 3) {
                    int a = c / 4;
                    int x = path(a);
                    int y = a == h ? x : Z - path(a + 1);
                    rows[c % 4].push_back({c, 0});
                    rows[(c + 1) % 4].push_back({c, x});
                    rows[(c + 2) % 4].push_back({c, (x + y) % Z});
                } else {
                    for (int j = 0; j < 4; j++)
                        rows[j].push_back({c, j * (c + 1) % Z});
                }
            }
        } else {
            uint64_t rng = 0x243f6a8885a308d3ULL ^ (uint64_t(n) << 24) ^ (uint64_t(k) << 8) ^
                           (uint64_t(R) << 4) ^ uint64_t(dv);
            std::vector<int> row_deg(R, 0);
            std::vector<std::vector<int>> diff_cnt(R * R, std::vector<int>(Z, 0));
            for (int row = 1; row < R; row++)
                ++diff_cnt[(row - 1) * R + row][0];
            std::vector<int> pair_load(R * R, 0);

            for (int c = 0; c < K_cols; ++c) {
                std::vector<int> chosen_r;
                for (int j = 0; j < dv; ++j) {
                    int best_r = -1;
                    long long best_cost = (1LL << 60);
                    for (int r = 0; r < R; ++r) {
                        if (std::find(chosen_r.begin(), chosen_r.end(), r) != chosen_r.end())
                            continue;
                        long long cost = 1000LL * row_deg[r];
                        for (int prev_r : chosen_r) {
                            int a = std::min(prev_r, r), b = std::max(prev_r, r);
                            cost += 25LL * pair_load[a * R + b];
                        }
                        cost += (splitmix64(rng) & 7ULL);
                        if (cost < best_cost) {
                            best_cost = cost;
                            best_r = r;
                        }
                    }
                    chosen_r.push_back(best_r);
                }
                std::sort(chosen_r.begin(), chosen_r.end());

                std::vector<int> best_s(dv, 0);
                int best_c4 = 1e9;
                for (int trial = 0; trial < 128; ++trial) {
                    std::vector<int> cand_s(dv, 0);
                    for (int j = 1; j < dv; ++j)
                        cand_s[j] = (Z == 1) ? 0 : int(splitmix64(rng) % uint64_t(Z));
                    int c4 = 0;
                    for (int a = 0; a < dv; ++a)
                        for (int b = a + 1; b < dv; ++b) {
                            int r1 = chosen_r[a], r2 = chosen_r[b];
                            int d = (cand_s[a] - cand_s[b] + Z) % Z;
                            c4 += diff_cnt[r1 * R + r2][d];
                        }
                    if (c4 < best_c4) {
                        best_c4 = c4;
                        best_s = cand_s;
                        if (c4 == 0)
                            break;
                    }
                }
                for (int a = 0; a < dv; ++a) {
                    int r1 = chosen_r[a], s1 = best_s[a];
                    rows[r1].push_back({c, s1});
                    row_deg[r1]++;
                    for (int b = a + 1; b < dv; ++b) {
                        int r2 = chosen_r[b], s2 = best_s[b];
                        int d = (s1 - s2 + Z) % Z;
                        diff_cnt[r1 * R + r2][d]++;
                        pair_load[r1 * R + r2]++;
                    }
                }
            }
        }
        for (int r = 0; r < R; ++r) {
            rows[r].push_back({K_cols + r, 0});
            if (r > 0)
                rows[r].push_back({K_cols + r - 1, 0});
        }
        row_off.assign(R + 1, 0);
        total_edges = 0;
        max_d = 0;
        for (int r = 0; r < R; ++r) {
            row_off[r] = total_edges;
            int d = (int)rows[r].size();
            max_d = std::max(max_d, d);
            total_edges += d * Z;
        }
        row_off[R] = total_edges;

        // Exact undirected 4-loop count in active Tanner graph (uint32_t overlap safe at n=65536, p=16!)
        const int M_chk = R * Z;
        std::vector<std::vector<int>> var_checks(N_cols * Z);
        for (int r = 0; r < R; ++r) {
            for (const auto &e : rows[r]) {
                for (int l = 0; l < Z; ++l) {
                    int u_var = e.col * Z + ((l + e.shift) % Z);
                    if (e.col < K_cols && u_var >= k)
                        continue;
                    var_checks[u_var].push_back(r * Z + l);
                }
            }
        }
        std::vector<uint32_t> pair_overlap(size_t(M_chk) * M_chk, 0);
        for (int u = 0; u < N_cols * Z; ++u) {
            const auto &adj = var_checks[u];
            for (size_t a = 0; a < adj.size(); ++a)
                for (size_t b = a + 1; b < adj.size(); ++b) {
                    int c1 = std::min(adj[a], adj[b]), c2 = std::max(adj[a], adj[b]);
                    pair_overlap[size_t(c1) * M_chk + c2]++;
                }
        }
        uint64_t c4_total = 0;
        for (int c1 = 0; c1 < M_chk; ++c1)
            for (int c2 = c1 + 1; c2 < M_chk; ++c2) {
                uint64_t ov = pair_overlap[size_t(c1) * M_chk + c2];
                if (ov >= 2)
                    c4_total += ov * (ov - 1) / 2;
            }
        circuits4 = c4_total;
        require(!exact || !circuits4);
    }

    void encode(const uint8_t *msg, uint8_t *cw) const {
        int nb = (n + 7) >> 3, kb = (k + 7) >> 3;
        std::memset(cw, 0, nb);
        std::memcpy(cw, msg, kb);
        if (k & 7)
            cw[kb - 1] &= uint8_t((1u << (k & 7)) - 1u);
        std::vector<uint8_t> rhs(R * Z, 0);
        for (int r = 0; r < R; ++r) {
            for (const auto &e : rows[r]) {
                if (e.col >= K_cols)
                    continue;
                int base = e.col * Z;
                for (int l = 0; l < Z; ++l) {
                    int bit_idx = base + ((l + e.shift) % Z);
                    if (bit_idx < k && get_bit(msg, bit_idx))
                        rhs[r * Z + l] ^= 1;
                }
            }
        }
        std::vector<uint8_t> par(R * Z, 0);
        for (int l = 0; l < Z; ++l)
            par[l] = rhs[l];
        for (int r = 1; r < R; ++r)
            for (int l = 0; l < Z; ++l)
                par[r * Z + l] = rhs[r * Z + l] ^ par[(r - 1) * Z + l];
        for (int i = 0; i < p; ++i)
            if (par[i])
                set_bit(cw, k + i, 1);
    }

    void decode(const int8_t *llr, VerifyGate &gate) const {
        const int kb = (k + 7) >> 3, nb = (n + 7) >> 3;
        std::vector<int16_t> x2(size_t(2 * Z) * N_cols, 0);
        std::vector<int16_t> msg_mem(total_edges, 0);

        auto set_col = [&](int c, int l, int16_t v) {
            x2[c * 2 * Z + l] = v;
            x2[c * 2 * Z + Z + l] = v;
        };
        auto init_state = [&]() {
            std::fill(msg_mem.begin(), msg_mem.end(), 0);
            for (int i = 0; i < k; ++i)
                set_col(i / Z, i % Z, int16_t(2 * int(llr[i])));
            for (int i = k; i < K_cols * Z; ++i)
                set_col(i / Z, i % Z, 12000);
            for (int i = 0; i < p; ++i)
                set_col(K_cols + i / Z, i % Z, int16_t(2 * int(llr[k + i])));
            for (int i = p; i < R * Z; ++i)
                set_col(K_cols + i / Z, i % Z, 0);
        };
        auto check_syndrome = [&](std::vector<uint8_t> *votes) -> int {
            if (votes)
                std::fill(votes->begin(), votes->end(), 0);
            int bad = 0;
            for (int r = 0; r < R; ++r) {
                const auto &erow = rows[r];
                const int d = (int)erow.size();
                for (int l = 0; l < Z; ++l) {
                    int syn = 0;
                    for (int j = 0; j < d; ++j)
                        syn ^= (x2[erow[j].col * 2 * Z + erow[j].shift + l] < 0);
                    if (syn) {
                        ++bad;
                        if (votes)
                            for (int j = 0; j < d; ++j)
                                (*votes)[erow[j].col * Z + ((l + erow[j].shift) % Z)]++;
                    }
                }
            }
            return bad;
        };
        auto pack_sys = [&](uint8_t *out_m) {
            std::memset(out_m, 0, kb);
            for (int i = 0; i < k; ++i)
                if (x2[(i / Z) * 2 * Z + (i % Z)] < 0)
                    set_bit(out_m, i, 1);
        };
        auto soft_cost_of_msg = [&](const uint8_t *cand_m) -> int {
            std::vector<uint8_t> cw(nb, 0);
            encode(cand_m, cw.data());
            int cost = 0;
            for (int i = 0; i < n; ++i)
                if (get_bit(cw.data(), i) != (llr[i] < 0))
                    cost += std::abs(int(llr[i]));
            return cost;
        };

        init_state();
        if (p == R * Z && check_syndrome(nullptr) == 0) {
            std::vector<uint8_t> m0(kb, 0);
            pack_sys(m0.data());
            if (gate.offer(m0.data()))
                return;
        }

        std::vector<int16_t> v_row(size_t(max_d) * Z);
        std::vector<int16_t> min1(Z), min2(Z), min3(Z), sgn_xor(Z);

        auto run_sweeps = [&](int count) -> int {
            int bad = 1;
            for (int it = 0; it < count; ++it) {
                for (int r = 0; r < R; ++r) {
                    const auto &erow = rows[r];
                    const int d = (int)erow.size();
                    const int base_e = row_off[r];
                    if (Z >= 32) {
                        std::fill(min1.begin(), min1.end(), int16_t(16384));
                        std::fill(min2.begin(), min2.end(), int16_t(16384));
                        std::fill(min3.begin(), min3.end(), int16_t(16384));
                        std::fill(sgn_xor.begin(), sgn_xor.end(), int16_t(0));

                        for (int j = 0; j < d; ++j) {
                            const int16_t *__restrict src = &x2[erow[j].col * 2 * Z + erow[j].shift];
                            const int16_t *__restrict mprev = &msg_mem[base_e + j * Z];
                            int16_t *__restrict vdst = &v_row[j * Z];
                            for (int l = 0; l < Z; ++l) {
                                int16_t v = src[l] - mprev[l];
                                vdst[l] = v;
                                sgn_xor[l] ^= v;
                                int16_t m = v < 0 ? int16_t(-v) : v;
                                int16_t e = m > min1[l] ? m : min1[l];
                                int16_t f = e > min2[l] ? e : min2[l];
                                min3[l] = f < min3[l] ? f : min3[l];
                                min2[l] = e < min2[l] ? e : min2[l];
                                min1[l] = m < min1[l] ? m : min1[l];
                            }
                        }
                    } else {
                        for (int l = 0; l < Z; ++l) {
                            int16_t m1 = 16384, m2 = 16384, m3 = 16384, sx = 0;
                            for (int j = 0; j < d; ++j) {
                                int16_t v =
                                    x2[erow[j].col * 2 * Z + erow[j].shift + l] - msg_mem[base_e + j * Z + l];
                                v_row[j * Z + l] = v;
                                sx ^= v;
                                int16_t m = v < 0 ? int16_t(-v) : v;
                                int16_t e = m > m1 ? m : m1;
                                int16_t f = e > m2 ? e : m2;
                                m3 = f < m3 ? f : m3;
                                m2 = e < m2 ? e : m2;
                                m1 = m < m1 ? m : m1;
                            }
                            min1[l] = m1;
                            min2[l] = m2;
                            min3[l] = m3;
                            sgn_xor[l] = sx;
                        }
                    }
                    for (int j = 0; j < d; ++j) {
                        const int col = erow[j].col, shift = erow[j].shift;
                        int16_t *__restrict col_base = &x2[col * 2 * Z];
                        int16_t *__restrict mcur = &msg_mem[base_e + j * Z];
                        const int16_t *__restrict vsrc = &v_row[j * Z];
                        for (int l = 0; l < Z; ++l) {
                            int16_t v = vsrc[l], m = v < 0 ? int16_t(-v) : v;
                            int16_t a = min1[l], b = min2[l], c = min3[l];
                            int16_t d12 = 44 - (b - a);
                            int16_t out1 = a - ((d12 > 0 ? d12 : 0) >> 2);
                            int16_t d13 = 36 - (c - a);
                            out1 = std::clamp<int16_t>(out1 - ((d13 > 0 ? d13 : 0) >> 2), 0, 511);
                            int16_t d23 = 44 - (c - b);
                            int16_t out2 = std::clamp<int16_t>(b - ((d23 > 0 ? d23 : 0) >> 2), 0, 511);
                            int16_t d13b = 44 - (c - a);
                            int16_t out3 = std::clamp<int16_t>(a - ((d13b > 0 ? d13b : 0) >> 2), 0, 511);

                            int16_t h = (m == a) ? out2 : ((m == b) ? out3 : out1);
                            int16_t prev = mcur[l], neg = (sgn_xor[l] ^ v) >> 15;
                            if ((prev ^ neg) < neg)
                                h = int16_t(h - (h >> 2));
                            h = int16_t((h ^ neg) - neg);
                            mcur[l] = h;
                            int16_t nv = int16_t(std::clamp(int(v) + int(h), -4096, 4096));
                            int lane = (l + shift < Z) ? (l + shift) : (l + shift - Z);
                            col_base[lane] = nv;
                            col_base[lane + Z] = nv;
                        }
                    }
                    if (k < K_cols * Z)
                        for (int i = k; i < K_cols * Z; ++i)
                            set_col(i / Z, i % Z, 12000);
                }
                bad = check_syndrome(nullptr);
                if (bad == 0)
                    return 0;
            }
            return bad;
        };

        std::vector<uint8_t> m_tmp(kb, 0);
        if (run_sweeps(16) == 0) {
            pack_sys(m_tmp.data());
            if (gate.offer(m_tmp.data()))
                return;
        }
        std::vector<int16_t> saved_x2 = x2, saved_msg = msg_mem;
        std::vector<uint8_t> votes16(N_cols * Z, 0);
        check_syndrome(&votes16);
        if (run_sweeps(24) == 0) {
            pack_sys(m_tmp.data());
            if (gate.offer(m_tmp.data()))
                return;
        }

        pack_sys(m_tmp.data());
        std::vector<uint8_t> fallback_m = m_tmp;
        if (gate.cap > 1 && gate.offer(m_tmp.data()))
            return;

        std::vector<int> suspects;
        suspects.reserve(N_cols * Z);
        for (int i = 0; i < N_cols * Z; ++i) {
            if (i >= k && i < K_cols * Z)
                continue;
            suspects.push_back(i);
        }
        int K_sus = std::min(6, (int)suspects.size());
        std::partial_sort(suspects.begin(), suspects.begin() + K_sus, suspects.end(), [&](int a, int b) {
            int ma = std::abs(int(saved_x2[(a / Z) * 2 * Z + (a % Z)]));
            int mb = std::abs(int(saved_x2[(b / Z) * 2 * Z + (b % Z)]));
            int sa = int(votes16[a]) * 96 - ma, sb = int(votes16[b]) * 96 - mb;
            return sa != sb ? sa > sb : a < b;
        });

        int best_cost = 1e9;
        std::vector<uint8_t> best_valid;
        for (int pr = 0; pr < K_sus / 2; ++pr) {
            int u0 = suspects[2 * pr], u1 = suspects[2 * pr + 1];
            for (int sg = 0; sg < 4; ++sg) {
                x2 = saved_x2;
                msg_mem = saved_msg;
                int16_t v0 = int16_t(
                    std::clamp(int(x2[(u0 / Z) * 2 * Z + (u0 % Z)]) + ((sg & 1) ? -360 : 360), -4096, 4096));
                int16_t u_next = int16_t(
                    std::clamp(int(x2[(u1 / Z) * 2 * Z + (u1 % Z)]) + ((sg & 2) ? -360 : 360), -4096, 4096));
                set_col(u0 / Z, u0 % Z, v0);
                set_col(u1 / Z, u1 % Z, u_next);
                int b_res = run_sweeps(12);
                pack_sys(m_tmp.data());
                if (b_res == 0) {
                    if (gate.cap > 1) {
                        if (gate.offer(m_tmp.data()))
                            return;
                    } else {
                        int c = soft_cost_of_msg(m_tmp.data());
                        if (c < best_cost) {
                            best_cost = c;
                            best_valid = m_tmp;
                        }
                    }
                } else if (gate.cap > 1) {
                    if (gate.offer(m_tmp.data()))
                        return;
                }
            }
        }
        if (gate.cap == 1 && !gate.accepted)
            gate.offer(best_valid.empty() ? fallback_m.data() : best_valid.data());
    }
};

} // namespace strict_reg_qcldpc

namespace bch_large {

struct GF {
    int m = 0, N = 0;
    uint32_t poly = 0;
    std::vector<uint16_t> exp_tbl;
    std::vector<int32_t> log_tbl;
    std::vector<int8_t> trace_ok;
    std::vector<uint16_t> quad_z;

    void init(int m_) {
        m = m_;
        N = (1 << m) - 1;
        switch (m) {
        case 12:
            poly = 0x1053u;
            break;
        case 13:
            poly = 0x201Bu;
            break;
        case 14:
            poly = 0x402Bu;
            break;
        case 15:
            poly = 0x8003u;
            break;
        case 16:
            poly = 0x1002Du;
            break;
        default:
            __builtin_trap();
        }
        exp_tbl.assign(2 * N + 4, 0);
        log_tbl.assign(1 << m, -1);
        uint32_t x = 1;
        for (int i = 0; i < N; ++i) {
            exp_tbl[i] = exp_tbl[i + N] = uint16_t(x);
            require(x && log_tbl[x] == -1);
            log_tbl[x] = i;
            x <<= 1;
            if (x & (1u << m))
                x ^= poly;
        }
        require(x == 1);
        exp_tbl[2 * N] = 1;
        trace_ok.assign(1 << m, 0);
        quad_z.assign(1 << m, 0);
        for (int z = 0; z < (1 << m); ++z) {
            uint16_t z2 = (z == 0) ? 0 : exp_tbl[2 * log_tbl[z]];
            uint16_t u = uint16_t(z2 ^ z);
            trace_ok[u] = 1;
            quad_z[u] = uint16_t(z);
        }
    }
    inline uint16_t mul(uint16_t a, uint16_t b) const {
        return (!a || !b) ? 0 : exp_tbl[log_tbl[a] + log_tbl[b]];
    }
};

static const GF &get_gf(int m) {
    static GF gfs[17];

    if (gfs[m].m == 0)
        gfs[m].init(m);
    return gfs[m];
}

struct BchFixedLarge {
    int n = 0, k = 0, p = 0, n_cyc = 0, m = 0, t = 0, deg_g = 0, r_extra = 0, W = 0;
    const GF *gf = nullptr;
    std::vector<uint8_t> g_full;
    std::vector<uint64_t> g_words, lfsr_tbl;
    std::vector<uint16_t> step_lo, step_hi;

    void init(int n_, int k_) {
        n = n_;
        k = k_;
        p = n - k;
        m = 12;
        while ((1 << m) < n)
            ++m;
        gf = &get_gf(m);
        n_cyc = n - 1;
        int budget = p - 1;
        std::vector<uint8_t> used_coset(gf->N, 0), g_bch = {1};
        t = 0;

        auto mul_poly_gf = [&](const std::vector<uint16_t> &a, uint16_t root) {
            std::vector<uint16_t> res(a.size() + 1, 0);
            for (size_t i = 0; i < a.size(); ++i) {
                res[i + 1] ^= a[i];
                res[i] ^= gf->mul(a[i], root);
            }
            return res;
        };
        auto mul_poly_bin = [](const std::vector<uint8_t> &a, const std::vector<uint8_t> &b) {
            std::vector<uint8_t> c(a.size() + b.size() - 1, 0);
            for (size_t i = 0; i < a.size(); ++i)
                if (a[i])
                    for (size_t j = 0; j < b.size(); ++j)
                        c[i + j] ^= b[j];
            return c;
        };

        for (int e = 1; e < gf->N; e += 2) {
            if (used_coset[e]) {
                t = (e + 1) / 2;
                continue;
            }
            std::vector<int> coset;
            int cur = e;
            do {
                coset.push_back(cur);
                cur = (cur * 2) % gf->N;
            } while (cur != e);
            if ((int)(g_bch.size() - 1 + coset.size()) > budget)
                break;
            std::vector<uint16_t> mp = {1};
            for (int ce : coset) {
                used_coset[ce] = 1;
                mp = mul_poly_gf(mp, gf->exp_tbl[ce]);
            }
            std::vector<uint8_t> mp_bin(mp.size(), 0);
            for (size_t i = 0; i < mp.size(); ++i)
                mp_bin[i] = uint8_t(mp[i]);
            g_bch = mul_poly_bin(g_bch, mp_bin);
            t = (e + 1) / 2;
            while (2 * t + 1 < gf->N && used_coset[2 * t + 1])
                ++t;
        }
        deg_g = (int)g_bch.size() - 1;
        r_extra = budget - deg_g;
        if (r_extra == 0)
            g_full = g_bch;
        else {
            std::vector<uint8_t> h_ext(r_extra + 1, 0);
            h_ext[0] = 1;
            h_ext[r_extra] = 1;
            if (r_extra >= 2)
                h_ext[1] = 1;
            g_full = mul_poly_bin(g_bch, h_ext);
        }
        int D = budget;
        W = std::max(1, (D + 63) / 64);
        require(W <= 64 && t <= 260);
        g_words.assign(W, 0);
        for (int j = 0; j < D; ++j)
            if (g_full[j])
                g_words[j >> 6] |= (1ULL << (j & 63));

        lfsr_tbl.assign(256 * W, 0);
        if (D >= 8) {
            const int top_pos = D - 8;
            for (int top8 = 0; top8 < 256; ++top8) {
                std::vector<uint64_t> rem(W, 0);
                rem[top_pos >> 6] |= (uint64_t(top8) << (top_pos & 63));
                if ((top_pos & 63) > 56 && (top_pos >> 6) + 1 < W)
                    rem[(top_pos >> 6) + 1] |= (uint64_t(top8) >> (64 - (top_pos & 63)));
                for (int b = 0; b < 8; ++b) {
                    int top_bit = int((rem[(D - 1) >> 6] >> ((D - 1) & 63)) & 1ULL);
                    uint64_t carry = 0;
                    for (int w = 0; w < W; ++w) {
                        uint64_t nc = rem[w] >> 63;
                        rem[w] = (rem[w] << 1) | carry;
                        carry = nc;
                    }
                    if (D & 63)
                        rem[W - 1] &= (1ULL << (D & 63)) - 1ULL;
                    if (top_bit)
                        for (int w = 0; w < W; ++w)
                            rem[w] ^= g_words[w];
                }
                for (int w = 0; w < W; ++w)
                    lfsr_tbl[top8 * W + w] = rem[w];
            }
        }
        step_lo.assign((t + 1) * 256, 0);
        step_hi.assign((t + 1) * 256, 0);
        for (int j = 1; j <= t; ++j) {
            uint16_t factor = gf->exp_tbl[gf->N - (j % gf->N)];
            for (int b = 0; b < 256; ++b) {
                step_lo[j * 256 + b] = gf->mul(uint16_t(b), factor);
                if (m > 8 && (b << 8) < (1 << m))
                    step_hi[j * 256 + b] = gf->mul(uint16_t(b << 8), factor);
            }
        }
    }

    void poly_rem(const uint8_t *wire_bits, int len, uint64_t *rem_out) const {
        int D = p - 1;
        for (int w = 0; w < W; ++w)
            rem_out[w] = 0;
        if (D == 0)
            return;
        int u = 0;
        if (D >= 8) {
            static constexpr uint8_t rev8[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
            const int top_pos = D - 8;
            for (; u + 8 <= len; u += 8) {
                uint8_t in_byte = wire_bits[u >> 3];
                uint8_t rev_in = uint8_t((rev8[in_byte & 15] << 4) | rev8[(in_byte >> 4) & 15]);
                uint64_t top8 = rem_out[top_pos >> 6] >> (top_pos & 63);
                if ((top_pos & 63) > 56 && (top_pos >> 6) + 1 < W)
                    top8 |= rem_out[(top_pos >> 6) + 1] << (64 - (top_pos & 63));
                top8 &= 0xFFULL;
                uint64_t carry = 0;
                for (int w = 0; w < W; ++w) {
                    uint64_t nc = rem_out[w] >> 56;
                    rem_out[w] = (rem_out[w] << 8) | carry;
                    carry = nc;
                }
                if (D & 63)
                    rem_out[W - 1] &= (1ULL << (D & 63)) - 1ULL;
                rem_out[0] ^= uint64_t(rev_in);
                const uint64_t *tab = &lfsr_tbl[top8 * W];
                for (int w = 0; w < W; ++w)
                    rem_out[w] ^= tab[w];
            }
        }
        for (; u < len; ++u) {
            int in_bit = get_bit(wire_bits, u);
            int top_bit = int((rem_out[(D - 1) >> 6] >> ((D - 1) & 63)) & 1ULL);
            uint64_t carry = 0;
            for (int w = 0; w < W; ++w) {
                uint64_t nc = rem_out[w] >> 63;
                rem_out[w] = (rem_out[w] << 1) | carry;
                carry = nc;
            }
            if (D & 63)
                rem_out[W - 1] &= (1ULL << (D & 63)) - 1ULL;
            rem_out[0] ^= uint64_t(in_bit);
            if (top_bit)
                for (int w = 0; w < W; ++w)
                    rem_out[w] ^= g_words[w];
        }
    }

    void encode(const uint8_t *msg, uint8_t *cw) const {
        int nb = (n + 7) >> 3, kb = (k + 7) >> 3;
        std::memset(cw, 0, nb);
        std::memcpy(cw, msg, kb);
        if (k & 7)
            cw[kb - 1] &= uint8_t((1u << (k & 7)) - 1u);
        int D = p - 1;
        if (D > 0) {
            uint64_t rem[72]{};
            poly_rem(cw, k + D, rem);
            for (int j = 0; j < D; ++j)
                if ((rem[j >> 6] >> (j & 63)) & 1ULL)
                    set_bit(cw, k + (D - 1 - j), 1);
        }
        int par = 0;
        for (int b = 0; b < nb; ++b)
            par ^= __builtin_parity(cw[b]);
        if (par)
            flip_bit(cw, n - 1);
    }

    int berlekamp_massey(const uint16_t *S, uint16_t *C) const {
        if (t == 0) {
            C[0] = 1;
            return 0;
        }
        uint16_t B[264]{}, T[264]{};
        for (int i = 0; i <= t + 2; ++i)
            C[i] = 0;
        C[0] = 1;
        B[0] = 1;
        int L = 0, m_shift = 1;
        for (int n_step = 0; n_step < 2 * t; n_step += 2) {
            uint16_t d = S[n_step + 1];
            for (int i = 1; i <= L; ++i)
                if (C[i] && S[n_step + 1 - i])
                    d ^= gf->exp_tbl[gf->log_tbl[C[i]] + gf->log_tbl[S[n_step + 1 - i]]];
            if (d == 0) {
                m_shift += 2;
            } else {
                int log_d = gf->log_tbl[d];
                int new_max = std::max(L, n_step + 1 - L);
                if (new_max > t)
                    return t + 1;
                for (int i = 0; i <= new_max; ++i)
                    T[i] = (i <= L) ? C[i] : 0;
                for (int i = 0; i + m_shift <= new_max; ++i)
                    if (B[i])
                        C[i + m_shift] ^= gf->exp_tbl[log_d + gf->log_tbl[B[i]]];
                if (2 * L <= n_step) {
                    L = new_max;
                    int inv_log = (log_d == 0) ? 0 : (gf->N - log_d);
                    for (int i = 0; i <= L; ++i)
                        B[i] = T[i] ? gf->exp_tbl[gf->log_tbl[T[i]] + inv_log] : 0;
                    m_shift = 2;
                } else {
                    m_shift += 2;
                }
            }
        }
        return L;
    }

    bool find_roots(const uint16_t *C, int L, int *err_wire) const {
        if (L == 0)
            return true;
        if (!C[L])
            return false;
        if (L == 1) {
            int exp_i = gf->log_tbl[C[1]];
            if (exp_i >= n_cyc)
                return false;
            err_wire[0] = n_cyc - 1 - exp_i;
            return true;
        }
        if (L == 2) {
            if (!C[1])
                return false;
            int lc1 = gf->log_tbl[C[1]], lc2 = gf->log_tbl[C[2]];
            int lu = (lc2 - 2 * lc1) % gf->N;
            if (lu < 0)
                lu += gf->N;
            uint16_t u = gf->exp_tbl[lu];
            if (!gf->trace_ok[u])
                return false;
            uint16_t z0 = gf->quad_z[u], z1 = z0 ^ 1u;
            uint16_t y0 = gf->mul(C[1], z0), y1 = gf->mul(C[1], z1);
            if (!y0 || !y1)
                return false;
            int i0 = gf->log_tbl[y0], i1 = gf->log_tbl[y1];
            if (i0 >= n_cyc || i1 >= n_cyc || i0 == i1)
                return false;
            err_wire[0] = n_cyc - 1 - i0;
            err_wire[1] = n_cyc - 1 - i1;
            return true;
        }
        uint16_t T[264];
        for (int j = 1; j <= L; ++j)
            T[j] = C[j];
        int found = 0;
        for (int i = 0; i < n_cyc; ++i) {
            uint16_t acc = 1;
            for (int j = 1; j <= L; ++j) {
                uint16_t v = T[j];
                acc ^= v;
                T[j] = step_lo[j * 256 + (v & 255u)] ^ step_hi[j * 256 + (v >> 8)];
            }
            if (acc == 0) {
                err_wire[found++] = n_cyc - 1 - i;
                if (found == L)
                    return true;
            }
            if (n_cyc - 1 - i < L - found)
                return false;
        }
        return found == L;
    }

    // All subsets of four or six least reliable positions in numerical order.
    // Two extended words differ in at least 2t+2 bits. If trial zero
    // has at most t-l changes then no trial on l positions can reach
    // a different word within t cyclic errors plus the extension bit.
    void decode_fixed_chase(const int8_t *llr, int lrb_bits, VerifyGate &gate) const {
        const int nb = (n + 7) >> 3, D = p - 1;
        std::vector<uint8_t> hard(nb, 0);
        int hard_parity = 0;
        for (int u = 0; u < n; ++u)
            if (llr[u] < 0) {
                set_bit(hard.data(), u, 1);
                hard_parity ^= 1;
            }

        uint64_t base_rem[72]{};
        poly_rem(hard.data(), n_cyc, base_rem);
        bool rem_zero = true;
        for (int w = 0; w < W; ++w)
            if (base_rem[w]) {
                rem_zero = false;
                break;
            }
        if (hard_parity == 0 && rem_zero) {
            if (gate.offer(hard.data()))
                return;
        }

        uint16_t S_base[524]{};
        if (t > 0) {
            for (int exp_i = 0; exp_i < D; ++exp_i) {
                if (!((base_rem[exp_i >> 6] >> (exp_i & 63)) & 1ULL))
                    continue;
                for (int j = 1; j <= 2 * t; j += 2)
                    S_base[j] ^= gf->exp_tbl[(int64_t(exp_i) * j) % gf->N];
            }
            for (int j = 2; j <= 2 * t; j += 2)
                S_base[j] = S_base[j / 2] ? gf->exp_tbl[2 * gf->log_tbl[S_base[j / 2]]] : 0;
        }

        int lrb_u[6] = {0, 1, 2, 3, 4, 5}, lrb_c[6] = {999, 999, 999, 999, 999, 999};
        if (lrb_bits > 0) {
            for (int u = 0; u < n; ++u) {
                int mag = std::abs(int(llr[u]));
                if (mag >= lrb_c[lrb_bits - 1])
                    continue;
                int at = lrb_bits - 1;
                while (at > 0 && lrb_c[at - 1] > mag) {
                    lrb_c[at] = lrb_c[at - 1];
                    lrb_u[at] = lrb_u[at - 1];
                    --at;
                }
                lrb_c[at] = mag;
                lrb_u[at] = u;
            }
        }
        uint16_t lrb_syn[6][264];
        for (int r = 0; r < lrb_bits; ++r) {
            int u = lrb_u[r];
            for (int j = 0; j < t; ++j)
                lrb_syn[r][j] = (u < n_cyc) ? gf->exp_tbl[(int64_t(n_cyc - 1 - u) * (2 * j + 1)) % gf->N] : 0;
        }

        struct Cand {
            int cost;
            std::vector<int> flips;
        };
        std::vector<Cand> cands;
        uint16_t S[524]{}, C_loc[264]{};
        int roots[264]{};
        uint64_t rem_buf[72]{};

        const uint32_t num_masks = 1u << lrb_bits;
        for (uint32_t mask = 0; mask < num_masks; ++mask) {
            int pat_par = hard_parity ^ (__builtin_popcount(mask) & 1);
            for (int j = 0; j < t; ++j)
                S[2 * j + 1] = S_base[2 * j + 1];
            for (int r = 0; r < lrb_bits; ++r)
                if ((mask >> r) & 1u)
                    for (int j = 0; j < t; ++j)
                        S[2 * j + 1] ^= lrb_syn[r][j];
            for (int j = 2; j <= 2 * t; j += 2)
                S[j] = S[j / 2] ? gf->exp_tbl[2 * gf->log_tbl[S[j / 2]]] : 0;

            int deg_L = berlekamp_massey(S, C_loc);
            if (deg_L > t || !find_roots(C_loc, deg_L, roots))
                continue;

            std::vector<int> flips;
            for (int r = 0; r < lrb_bits; ++r)
                if ((mask >> r) & 1u)
                    flips.push_back(lrb_u[r]);
            for (int j = 0; j < deg_L; ++j)
                flips.push_back(roots[j]);
            if (pat_par ^ (deg_L & 1))
                flips.push_back(n - 1);
            std::sort(flips.begin(), flips.end());
            std::vector<int> net;
            for (size_t i = 0; i < flips.size();) {
                if (i + 1 < flips.size() && flips[i] == flips[i + 1])
                    i += 2;
                else
                    net.push_back(flips[i++]);
            }
            for (int u : net)
                flip_bit(hard.data(), u);
            bool ok = true;
            if (r_extra > 0) {
                poly_rem(hard.data(), n_cyc, rem_buf);
                for (int w = 0; w < W; ++w)
                    if (rem_buf[w]) {
                        ok = false;
                        break;
                    }
            }
            if (ok) {
                int sc = 0;
                for (int u : net)
                    sc += std::abs(int(llr[u]));
                cands.push_back({sc, net});
                for (int u : net)
                    flip_bit(hard.data(), u);
                if (mask == 0 && (int)net.size() <= t - lrb_bits)
                    break;
            } else {
                for (int u : net)
                    flip_bit(hard.data(), u);
            }
        }

        std::stable_sort(cands.begin(), cands.end(),
                         [](const Cand &a, const Cand &b) { return a.cost < b.cost; });
        for (auto &c : cands) {
            for (int u : c.flips)
                flip_bit(hard.data(), u);
            bool stop = gate.offer(hard.data());
            for (int u : c.flips)
                flip_bit(hard.data(), u);
            if (stop)
                return;
        }
        if (lrb_bits && !gate.accepted)
            gate.offer(hard.data());
    }
};

} // namespace bch_large

namespace plotkin_ctrl64 {

struct StripeGeom {
    int n_b, k_b, n_off, k_off;
};

static std::vector<StripeGeom> make_stripes(int n, int k) {
    int B = (n + 2047) / 2048;
    std::vector<StripeGeom> st(B);
    int no = 0, ko = 0;
    for (int b = 0; b < B; ++b) {
        int nb = n / B + (b < (n % B));
        int kb = k / B + (b < (k % B));
        st[b] = {nb, kb, no, ko};
        no += nb;
        ko += kb;
    }
    return st;
}

static void encode(int n, int k, const uint8_t *msg, uint8_t *cw) {
    std::memset(cw, 0, (n + 7) >> 3);
    auto st = make_stripes(n, k);
    for (const auto &s : st) {
        std::vector<uint8_t> m_b((s.k_b + 7) >> 3, 0), c_b((s.n_b + 7) >> 3, 0);
        for (int i = 0; i < s.k_b; ++i)
            if (get_bit(msg, s.k_off + i))
                set_bit(m_b.data(), i, 1);
        require(bobcat_encode(s.n_b, s.k_b, m_b.data(), c_b.data()) == BOBCAT_OK);
        for (int i = 0; i < s.n_b; ++i)
            if (get_bit(c_b.data(), i))
                set_bit(cw, s.n_off + i, 1);
    }
}

struct StripeCand {
    int cost;
    std::vector<uint8_t> msg;
};
struct CollectCtx {
    int n_b, k_b;
    const int8_t *llr_b;
    std::vector<StripeCand> *list;
};

static bool collect_cb(const uint8_t *cand_msg, uint32_t k_bits, void *ctx_p) {
    auto *ctx = static_cast<CollectCtx *>(ctx_p);
    int kb = (k_bits + 7u) >> 3u;
    std::vector<uint8_t> m(cand_msg, cand_msg + kb);
    if (k_bits & 7u)
        m[kb - 1] &= uint8_t((1u << (k_bits & 7u)) - 1u);
    std::vector<uint8_t> cw((ctx->n_b + 7) >> 3, 0);
    require(k_bits == uint32_t(ctx->k_b) &&
            bobcat_encode(ctx->n_b, ctx->k_b, m.data(), cw.data()) == BOBCAT_OK);
    int cost = 0;
    for (int i = 0; i < ctx->n_b; ++i)
        if (get_bit(cw.data(), i) != (ctx->llr_b[i] < 0))
            cost += std::abs(int(ctx->llr_b[i]));
    ctx->list->push_back({cost, std::move(m)});
    return false;
}

static void decode(int n, int k, const int8_t *llr, void *scratch64, VerifyGate &gate) {
    auto st = make_stripes(n, k);
    const int B = (int)st.size();
    std::vector<std::vector<StripeCand>> lists(B);

    for (int b = 0; b < B; ++b) {
        auto &s = st[b];
        // The identity API also produces a list when all local proposals are declined.
        CollectCtx ctx{s.n_b, s.k_b, llr + s.n_off, &lists[b]};
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.effort = BOBCAT_EFFORT_DEEP;
        opts.max_verify_calls = 64;
        opts.verify_cb = collect_cb;
        opts.verify_ctx = &ctx;
        std::vector<uint8_t> dummy((s.k_b + 7) / 8, 0);
        bobcat_diag_t diag{};
        int rc = bobcat_decode_soft(s.n_b, s.k_b, llr + s.n_off, &opts, scratch64,
                                    BOBCAT_SCRATCH_MAX_DEFAULT_BYTES, dummy.data(), &diag);
        require(rc == BOBCAT_ERR_BUDGET_EXHAUSTED || rc == BOBCAT_ERR_UNCORRECTABLE ||
                rc == BOBCAT_ERR_REJECTED_UNVERIFIED);
        require(!lists[b].empty() && diag.verify_calls == lists[b].size() && diag.verify_calls <= 64);
        if (s.k_b == s.n_b)
            require(lists[b].front().cost == 0);
        std::stable_sort(lists[b].begin(), lists[b].end(),
                         [](const StripeCand &a, const StripeCand &c) { return a.cost < c.cost; });
    }

    auto assemble = [&](const std::vector<int> &idx, uint8_t *out_msg) {
        std::memset(out_msg, 0, (k + 7) >> 3);
        for (int b = 0; b < B; ++b) {
            const auto &mb = lists[b][idx[b]].msg;
            for (int i = 0; i < st[b].k_b; ++i)
                if (get_bit(mb.data(), i))
                    set_bit(out_msg, st[b].k_off + i, 1);
        }
    };

    std::vector<uint8_t> whole_msg((k + 7) >> 3, 0);
    if (gate.cap == 1) {
        std::vector<int> zeros(B, 0);
        assemble(zeros, whole_msg.data());
        gate.offer(whole_msg.data());
        return;
    }

    struct Combo {
        int delta_cost, last_b;
        std::vector<int> idx;
        bool operator>(const Combo &o) const {
            return delta_cost != o.delta_cost ? delta_cost > o.delta_cost : idx > o.idx;
        }
    };
    std::priority_queue<Combo, std::vector<Combo>, std::greater<Combo>> pq;
    pq.push({0, 0, std::vector<int>(B, 0)});
    int emitted = 0;
    while (!pq.empty() && emitted < 64) {
        auto cur = pq.top();
        pq.pop();
        ++emitted;
        assemble(cur.idx, whole_msg.data());
        if (gate.offer(whole_msg.data()))
            return;
        for (int b = cur.last_b; b < B; ++b) {
            if (b > cur.last_b && cur.idx[b] != 0)
                continue;
            int r = cur.idx[b];
            if (r + 1 < (int)lists[b].size()) {
                auto nxt = cur.idx;
                nxt[b] = r + 1;
                int add = lists[b][r + 1].cost - lists[b][r].cost;
                pq.push({cur.delta_cost + add, b, std::move(nxt)});
            }
        }
    }
}

} // namespace plotkin_ctrl64
struct ExactCbCtx {
    const uint8_t *truth;
    uint32_t kb;
};
static bool bobcat_exact_cb(const uint8_t *cand, uint32_t, void *p) {
    auto *c = static_cast<ExactCbCtx *>(p);
    return std::memcmp(cand, c->truth, c->kb) == 0;
}

enum class Kind {
    REG_R4_DV3,
    REG_R4_DV4,
    REG_R6_DV3,
    REG_R6_DV4,
    BCH_CHASE16,
    BCH_CHASE64,
    PLOTKIN_STRIPE,
    BOBCAT_REF,
    SLOPE3,
    SLOPE4
};

static const char *kind_name(Kind k) {
    switch (k) {
    case Kind::SLOPE3:
        return "No4_R4_dv3";
    case Kind::SLOPE4:
        return "No4_R4_dv4";
    case Kind::REG_R4_DV3:
        return "RegQC_R4_dv3_Stair";
    case Kind::REG_R4_DV4:
        return "RegQC_R4_dv4_Stair";
    case Kind::REG_R6_DV3:
        return "RegQC_R6_dv3_Stair";
    case Kind::REG_R6_DV4:
        return "RegQC_R6_dv4_Stair";
    case Kind::BCH_CHASE16:
        return "eBCH_FixedChase2_16";
    case Kind::BCH_CHASE64:
        return "eBCH_FixedChase2_64";
    case Kind::PLOTKIN_STRIPE:
        return "Plotkin2048_Stripe";
    case Kind::BOBCAT_REF:
        return "Bobcat_7203e8f";
    }
    return "?";
}

struct Eng {
    Kind kind;
    int n, k;
    std::unique_ptr<strict_reg_qcldpc::RegularStaircase> reg;
    std::unique_ptr<bch_large::BchFixedLarge> bch;

    void init(Kind kind_, int n_, int k_) {
        kind = kind_;
        n = n_;
        k = k_;
        if (kind == Kind::SLOPE3 || kind == Kind::SLOPE4) {
            reg = std::make_unique<strict_reg_qcldpc::RegularStaircase>();
            reg->init(n, k, 4, kind == Kind::SLOPE3 ? 3 : 4, true);
        } else if (kind == Kind::REG_R4_DV3) {
            reg = std::make_unique<strict_reg_qcldpc::RegularStaircase>();
            reg->init(n, k, 4, 3);
        } else if (kind == Kind::REG_R4_DV4) {
            reg = std::make_unique<strict_reg_qcldpc::RegularStaircase>();
            reg->init(n, k, 4, 4);
        } else if (kind == Kind::REG_R6_DV3) {
            reg = std::make_unique<strict_reg_qcldpc::RegularStaircase>();
            reg->init(n, k, 6, 3);
        } else if (kind == Kind::REG_R6_DV4) {
            reg = std::make_unique<strict_reg_qcldpc::RegularStaircase>();
            reg->init(n, k, 6, 4);
        } else if (kind == Kind::BCH_CHASE16 || kind == Kind::BCH_CHASE64) {
            bch = std::make_unique<bch_large::BchFixedLarge>();
            bch->init(n, k);
        }
    }
    void encode(const uint8_t *msg, uint8_t *cw) const {
        if (reg)
            reg->encode(msg, cw);
        else if (bch)
            bch->encode(msg, cw);
        else if (kind == Kind::PLOTKIN_STRIPE)
            plotkin_ctrl64::encode(n, k, msg, cw);
        else
            require(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
    }
    bool decode_one(const int8_t *llr, const uint8_t *truth, uint32_t cap, void *sc64, uint8_t *out) const {
        int kb = (k + 7) >> 3;
        if (kind == Kind::BOBCAT_REF) {
            ExactCbCtx ctx{truth, uint32_t(kb)};
            bobcat_decode_opts_t opts{};
            opts.effort = BOBCAT_EFFORT_DEEP;
            opts.flags = (cap == 1) ? BOBCAT_FLAG_ALLOW_UNVERIFIED : 0u;
            opts.max_verify_calls = cap;
            opts.isa = BOBCAT_ISA_AUTO;
            opts.verify_cb = (cap == 1) ? nullptr : bobcat_exact_cb;
            opts.verify_ctx = (cap == 1) ? nullptr : &ctx;
            bobcat_diag_t diag{};
            int rc = bobcat_decode_soft(n, k, llr, &opts, sc64, BOBCAT_SCRATCH_MAX_DEFAULT_BYTES, out, &diag);
            require(rc == BOBCAT_OK || rc == BOBCAT_ERR_BUDGET_EXHAUSTED || rc == BOBCAT_ERR_UNCORRECTABLE ||
                    rc == BOBCAT_ERR_REJECTED_UNVERIFIED);
            require(diag.verify_calls <= cap);
            return rc == BOBCAT_OK;
        }
        VerifyGate gate{truth, k, kb, cap, 0, false, out, {}};
        if (reg)
            reg->decode(llr, gate);
        else if (kind == Kind::BCH_CHASE16)
            bch->decode_fixed_chase(llr, 4, gate);
        else if (kind == Kind::BCH_CHASE64)
            bch->decode_fixed_chase(llr, 6, gate);
        else
            plotkin_ctrl64::decode(n, k, llr, sc64, gate);
        require(gate.calls <= cap && (cap != 1 || gate.accepted));
        return gate.accepted;
    }
};

} // namespace

int main(int argc, char **argv) {
    if (argc != 8) {
        std::fprintf(stderr, "n k engine cap centidB start frames\n");
        return 1;
    }
    int n = std::atoi(argv[1]), k = std::atoi(argv[2]), cap = std::atoi(argv[4]), db = std::atoi(argv[5]);
    int start = std::atoi(argv[6]), frames = std::atoi(argv[7]);
    require(2048 <= n && n <= 65536 && k > 0 && k < n && (n - k) * 16 <= n + 7);
    require((cap == 1 || cap == 64) && db >= 0 && db <= 2000 && start > 140000000 && start <= 2000000000 &&
            frames >= 1 && frames <= 100000);
    int option = 0;
    while (option <= 9 && std::strcmp(argv[3], kind_name(Kind(option))))
        ++option;
    require(option <= 9);
    auto kind = Kind(option);
    if (n - k < 16 || n == 2048)
        require(kind == Kind::BOBCAT_REF || kind == Kind::PLOTKIN_STRIPE);
    // The control label and the short stripe decoder refer to this
    // exact build. Reject accidental linkage to the candidate archive.
    if (bobcat_wire_fingerprint(4096, 3968) != 0xe6ed950308391e60ULL) {
        std::fprintf(stderr, "Build the controls against the 7203e8f archive\n");
        return 2;
    }
    Eng e;
    e.init(kind, n, k);
    alignas(64) static uint8_t sc[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES];
    std::vector<uint8_t> msg, cw, out((k + 7) / 8);
    std::vector<int8_t> llr;
    auto enc = [&](const uint8_t *m, uint8_t *c) { e.encode(m, c); };
    auto decode = [&]() { return e.decode_one(llr.data(), msg.data(), cap, sc, out.data()); };
    auto correct = [&](bool delivered) {
        bool ok = delivered && out == msg;
        require(cap == 1 || !delivered || ok);
        return ok;
    };
    // Exercise a nonzero message, and the BCH radius including the
    // extension bit, before timing the independent noisy packet run.
    gen_msg_and_noise(140000000, n, k, 12., enc, msg, cw, llr);
    require(std::any_of(msg.begin(), msg.end(), [](uint8_t v) { return v != 0; }));
    for (int i = 0; i < n; i++)
        llr[i] = get_bit(cw.data(), i) ? -127 : 127;
    require(correct(decode()));
    if (e.bch) {
        uint64_t rem[64]{};
        e.bch->poly_rem(cw.data(), n - 1, rem);
        for (int j = 0; j < e.bch->W; ++j)
            require(!rem[j]);
        int parity = 0;
        for (auto v : cw)
            parity ^= __builtin_parity(v);
        require(parity == 0);
        for (int i = 0; i < e.bch->t; i++) {
            int j = i * (n - 1) / e.bch->t;
            llr[j] = -llr[j];
        }
        llr.back() = -llr.back();
        int kb = (k + 7) / 8;
        VerifyGate bdd{msg.data(), k, kb, 1, 0, false, out.data(), {}};
        e.bch->decode_fixed_chase(llr.data(), 0, bdd);
        require(bdd.accepted && bdd.matches_truth(out.data()));
        require(correct(decode()));
    }
    bool trace = std::getenv("BOBCAT_HR_TRACE") != nullptr;
    std::vector<uint8_t> loss(trace ? frames : 0);
    int lost = 0;
    uint64_t digest = 14695981039346656037ULL;
    std::vector<uint64_t> times(frames);
    for (int i = 0; i < frames; i++) {
        gen_msg_and_noise(start + i, n, k, db / 100., enc, msg, cw, llr);
        std::fill(out.begin(), out.end(), 0);
        auto a = std::chrono::steady_clock::now();
        bool delivered = decode();
        auto b = std::chrono::steady_clock::now();
        bool ok = correct(delivered);
        times[i] = std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count();
        lost += !ok;
        if (trace)
            loss[i] = uint8_t(!ok);
        digest = (digest ^ uint64_t(ok)) * 1099511628211ULL;
    }
    if (trace)
        for (int i = 0; i < frames; ++i)
            std::fprintf(stderr, "%d,%llu,%d\n", start + i, static_cast<unsigned long long>(times[i]),
                         int(loss[i]));
    std::sort(times.begin(), times.end());
    auto r = e.reg.get();
    auto b = e.bch.get();
    int stripes = kind == Kind::PLOTKIN_STRIPE ? (n + 2047) / 2048 : 0;
    std::printf("%d,%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%llu,%d,%d,%d,%d,%.3f,%.3f,%016llx\n", n, k,
                kind_name(kind), cap, db, start, frames, lost, r ? r->R : 0, r ? r->dv : 0, r ? r->Z : 0,
                r ? r->R * r->Z - (n - k) : 0, r ? static_cast<unsigned long long>(r->circuits4) : 0ULL,
                b ? b->m : 0, b ? b->t : 0, b ? b->r_extra : 0, stripes, times[frames / 2] / 1e3,
                times[frames * 99 / 100] / 1e3, static_cast<unsigned long long>(digest));
}
