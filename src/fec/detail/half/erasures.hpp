// SPDX-License-Identifier: BSD-3-Clause
#pragma once
namespace half {
// Shortening fixes the omitted information bits to zero. Punctures,
// hidden columns and weak observations all enter the same binary solve.
// Keep the upper triangle in 64-column blocks to fit the small arena.
template <int blocks> struct Binary {
    using Word = uint64_t;
    static constexpr int capacity = 64 * blocks;
    int16_t index[34 * 64];
    Word rows[64 * blocks * (blocks + 1) / 2], rhs[blocks];
    Word equation[blocks];

    Word *row(int i) {
        int b = i / 64;
        return rows + 64 * (b * blocks - b * (b - 1) / 2) + (i % 64) * (blocks - b);
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    QC_HALF_KERNEL
#endif
    bool solve(const Plan &p, const int8_t *q, uint8_t *out, int cutoff) {
        const int z = p.g.z;
        std::fill_n(index, 34 * z, int16_t(0));
        std::fill_n(index + p.k, 16 * z - p.k, int16_t(-1));
        for (int i = 0; i < p.n; ++i) {
            int j = i / 8 == p.n / 8 ? i : (i / 8 * p.stride % (p.n / 8)) * 8 + i % 8;
            if (mag(q[i]) > cutoff)
                index[pos(p, j)] = q[i] < 0 ? -2 : -1;
        }
        int unknown = 0;
        for (int j = 0; j < 34 * z; ++j)
            if (!index[j])
                index[j] = int16_t(unknown++);
        if (unknown > capacity || unknown > 18 * z)
            return false;
        if (factor(p, unknown) != unknown)
            return false;
        Word bits[blocks];
        for (int b = 0; b < blocks; ++b) {
            Word z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            bits[b] = z0;
        }
        substitute(unknown, bits);
        memset(out, 0, (p.k + 7) / 8);
        for (int j = 0; j < p.k; ++j) {
            int i = index[j];
            set(out, j, i < 0 ? i == -2 : (bits[i / 64] >> (i % 64)) & 1);
        }
        return true;
    }
    // With a posterior, solve for changes relative to the hard decision.
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    QC_HALF_KERNEL
#endif
    int factor(const Plan &p, int unknown, const S *post = nullptr) {
        const int z = p.g.z;
        memset(rows, 0, sizeof rows);
        memset(rhs, 0, sizeof rhs);
        int rank = 0;
        const int width = (unknown + 63) / 64;
        for (auto &check : p.g.row)
            for (int j = 0; j < z; ++j) {
                auto *v = equation;
                for (int b = 0; b < blocks; ++b) {
                    Word z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
                    asm("" : "+r"(z0));
#endif
                    v[b] = z0;
                }
                bool value = false;
                for (auto edge : check) {
                    int col = edge.c * z + (j + edge.s) % z;
                    int i = index[col];
                    if (post)
                        value ^= post[col] < 0;
                    if (i < 0)
                        value ^= i == -2;
                    else
                        v[i / 64] ^= Word(1) << (i % 64);
                }
                for (int b = 0; b < width; ++b) {
                    while (v[b]) {
                        int t = first_set64(v[b]);
                        Word *r = row(b * 64 + t);
                        if (!*r) {
                            memcpy(r, v + b, sizeof(Word) * (width - b));
                            rhs[b] |= Word(value) << t;
                            ++rank;
                            value = false;
                            b = width;
                            break;
                        }
                        value ^= (rhs[b] >> t) & 1;
                        for (int h = b; h < width; ++h)
                            v[h] ^= r[h - b];
                    }
                }
                if (value)
                    return -1;
            }
        return rank;
    }
    QC_HALF_KERNEL void substitute(int unknown, Word *bits) {
        const int width = (unknown + 63) / 64;
        for (int i = unknown - 1; i >= 0; --i) {
            int b = i / 64;
            auto *r = row(i);
            Word x = 0;
            for (int h = b; h < width; ++h)
                x ^= r[h - b] & bits[h];
            bits[b] |= Word(((rhs[b] >> (i % 64)) ^ std::popcount(x)) & 1) << (i % 64);
        }
    }
};
using Erasures = Binary<10>;
static_assert(sizeof(Erasures) <= 32768);

// Order two on the least reliable independent coordinates of a restricted
// system. Keep the prior decisions for the other free coordinates. The
// cost of a change is the signed channel LLR, zero for a puncture.
struct Projection {
    using System = Binary<8>;
    static constexpr int size = 34 * Checkpoint::lift;
    S post[size], hist[512], cost[System::capacity];
    I channel[size];
    W chosen_buf[System::capacity / 64], bits_buf[System::capacity / 64];

    void capture(const Plan &p, const Work &w) {
        for (int i = 0; i < size; ++i) {
            post[i] = w.x[addr(p, 0, i)];
            channel[i] = i < 32 * Checkpoint::lift ? w.q[i] : 0;
        }
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    QC_HALF_KERNEL
#endif
    bool solve(const Plan &p, System &eq, U *out) {
        constexpr int count = System::capacity;
        auto key = [&](int i) { return std::min(511, mag(post[i])); };
        memset(hist, 0, sizeof hist);
        for (int i = 0; i < size; ++i) {
            if (i < p.k || i >= 16 * Checkpoint::lift)
                ++hist[key(i)];
            else
                post[i] = 0;
        }
        int offset = 0;
        for (auto &h : hist) {
            int n = h;
            h = S(offset);
            offset += n;
        }
        for (int i = 0; i < size; ++i) {
            int rank = i < p.k || i >= 16 * Checkpoint::lift ? hist[key(i)]++ : count;
            eq.index[i] = rank < count ? S(rank) : S(-1);
            if (rank < count)
                cost[rank] = post[i] < 0 ? -channel[i] : channel[i];
        }
        if (eq.factor(p, count, post) < 0)
            return false;
        int free[12], n = 0;
        for (int i = 0; i < count && n < 12; ++i)
            if (!*eq.row(i))
                free[n++] = i;
        int best = 1 << 30;
        for (int j = 0; j < count / 64; ++j) {
            W z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            chosen_buf[j] = z0;
        }
        for (int a = -1; a < n; ++a)
            for (int b = -1; b < std::max(a, 0); ++b) {
                for (int j = 0; j < count / 64; ++j) {
                    W z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
                    asm("" : "+r"(z0));
#endif
                    bits_buf[j] = z0;
                }
                if (a >= 0)
                    bits_buf[free[a] / 64] |= W(1) << (free[a] % 64);
                if (b >= 0)
                    bits_buf[free[b] / 64] |= W(1) << (free[b] % 64);
                eq.substitute(count, bits_buf);
                int score = 0;
                for (int j = 0; j < count / 64; ++j)
                    for (W v = bits_buf[j]; v; v &= v - 1)
                        score += cost[64 * j + first_set64(v)];
                if (score < best) {
                    best = score;
                    memcpy(chosen_buf, bits_buf, sizeof chosen_buf);
                }
            }
        memset(out, 0, (p.k + 7) / 8);
        for (int i = 0; i < p.k; ++i) {
            int j = eq.index[i];
            set(out, i, (post[i] < 0) ^ (j >= 0 && (chosen_buf[j / 64] >> (j % 64) & 1)));
        }
        return true;
    }
};
static_assert(sizeof(Projection::System) >= sizeof(Work));
static_assert(sizeof(Projection::System) + sizeof(Projection) <= 32768);
} // namespace half
