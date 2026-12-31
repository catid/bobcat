// SPDX-License-Identifier: BSD-3-Clause
// Pack independent circulants of a check layer into one vector.
#pragma once
#include "bp.hpp"

namespace parallel_checks {
using Vec = __m512i;
using short_t = int16_t;
inline Vec broadcast(int i) {
    return _mm512_set1_epi16(i);
}
inline Vec lookup(const short_t *t, Vec idx) {
    return _mm512_permutex2var_epi16(_mm512_loadu_si512(t), idx, _mm512_loadu_si512(t + 32));
}
inline Vec back(Vec r) {
    auto bucket = _mm512_min_epi16(r, broadcast(63));
    bucket = _mm512_min_epi16(bucket, _mm512_add_epi16(_mm512_srli_epi16(r, 2), broadcast(10)));
    bucket = _mm512_min_epi16(bucket, _mm512_add_epi16(_mm512_srli_epi16(r, 4), broadcast(21)));
    bucket = _mm512_min_epi16(bucket, _mm512_add_epi16(_mm512_srli_epi16(r, 6), broadcast(37)));
    auto v = lookup(dense::top, bucket);
    auto mask = _mm512_cmpge_epi16_mask(r, lookup(dense::cut, bucket));
    return _mm512_mask_sub_epi16(v, mask, v, broadcast(1));
}
template <int Z> struct Group {
    static_assert(Z == 4 || Z == 8 || Z == 16);
    static constexpr int fan = 32 / Z, blocks = 24576 / 32 + 16;
    struct Entry {
        int col[fan];
    };
    Entry at[blocks];
    alignas(64) short_t inward[blocks][32], outward[blocks][32];
    int begin[17];
    Vec msg[blocks], cost[4096 / 32], input[4096 / 32];
    alignas(64) short_t x[4096 + 32], history[4096];

    void prepare(const dense::Layer<Z> &layer) {
        int b = 0;
        for (int r = 0; r < 16; r++) {
            begin[r] = b;
            bool seen[4096 / Z]{};
            for (int i = layer.start[r]; i < layer.start[r + 1]; i += fan, b++) {
                assert(b < blocks && b - begin[r] < 4096 / 32);
                auto *f = inward[b], *g = outward[b];
                for (int j = 0; j < fan; j++) {
                    int e = i + j < layer.start[r + 1] ? layer.edge[i + j] : 4096 + j * Z;
                    at[b].col[j] = e & -Z;
                    if (e < 4096) {
                        assert(!seen[e / Z]);
                        seen[e / Z] = true;
                    }
                    for (int l = 0; l < Z; l++) {
                        f[j * Z + l] = j * Z + ((l - e) & (Z - 1));
                        g[j * Z + l] = j * Z + ((l + e) & (Z - 1));
                    }
                }
            }
        }
        begin[16] = b;
    }
    inline Vec collect(const Entry &a) const {
        if constexpr (Z == 16)
            return _mm512_inserti64x4(
                _mm512_castsi256_si512(_mm256_loadu_si256((const __m256i *)(x + a.col[0]))),
                _mm256_loadu_si256((const __m256i *)(x + a.col[1])), 1);
        if constexpr (Z == 8) {
            Vec v = _mm512_castsi128_si512(_mm_loadu_si128((const __m128i *)(x + a.col[0])));
            v = _mm512_inserti32x4(v, _mm_loadu_si128((const __m128i *)(x + a.col[1])), 1);
            v = _mm512_inserti32x4(v, _mm_loadu_si128((const __m128i *)(x + a.col[2])), 2);
            return _mm512_inserti32x4(v, _mm_loadu_si128((const __m128i *)(x + a.col[3])), 3);
        }
        return _mm512_i32gather_epi64(_mm256_loadu_si256((const __m256i *)a.col), x, 2);
    }
    inline void scatter(const Entry &a, Vec v) {
        if constexpr (Z == 16) {
            _mm256_storeu_si256((__m256i *)(x + a.col[0]), _mm512_castsi512_si256(v));
            _mm256_storeu_si256((__m256i *)(x + a.col[1]), _mm512_extracti64x4_epi64(v, 1));
        } else if constexpr (Z == 8) {
            _mm_storeu_si128((__m128i *)(x + a.col[0]), _mm512_castsi512_si128(v));
            _mm_storeu_si128((__m128i *)(x + a.col[1]), _mm512_extracti32x4_epi32(v, 1));
            _mm_storeu_si128((__m128i *)(x + a.col[2]), _mm512_extracti32x4_epi32(v, 2));
            _mm_storeu_si128((__m128i *)(x + a.col[3]), _mm512_extracti32x4_epi32(v, 3));
        } else
            _mm512_i32scatter_epi64(x, _mm256_loadu_si256((const __m256i *)a.col), v, 2);
    }
    template <int d> static inline void fold(Vec &total, Vec &signs) {
        auto swap = [](Vec a) {
            if constexpr (d == 16)
                return _mm512_shuffle_i32x4(a, a, 0x4e);
            if constexpr (d == 8)
                return _mm512_shuffle_i32x4(a, a, 0xb1);
            return _mm512_shuffle_epi32(a, (_MM_PERM_ENUM)0x4e);
        };
        total = _mm512_adds_epu16(total, swap(total));
        signs = _mm512_xor_si512(signs, swap(signs));
    }
    [[gnu::noinline]] void pass(int damp) {
        for (int r = 0; r < 16; r++) {
            Vec total{}, signs{};
            const int start = begin[r], end = begin[r + 1];
            // Dummy columns occupy the tail of the last group only. Reset
            // them before each row. A dummy input stays positive with zero cost.
            _mm512_store_si512(x + 4096, broadcast(2048));
            for (int b = start; b < end; b++) {
                auto v = _mm512_sub_epi16(
                    _mm512_permutexvar_epi16(_mm512_load_si512(inward[b]), collect(at[b])), msg[b]);
                auto f = lookup(dense::lut, _mm512_min_epu16(_mm512_abs_epi16(v), broadcast(63)));
                input[b - start] = v;
                cost[b - start] = f;
                total = _mm512_adds_epu16(total, f);
                signs = _mm512_xor_si512(signs, v);
            }
            fold<16>(total, signs);
            if constexpr (Z <= 8)
                fold<8>(total, signs);
            if constexpr (Z == 4)
                fold<4>(total, signs);
            total = _mm512_min_epu16(total, broadcast(16384));
            for (int b = start; b < end; b++) {
                Vec v = input[b - start], prev = msg[b];
                Vec m = back(_mm512_sub_epi16(total, cost[b - start]));
                auto neg = _mm512_movepi16_mask(_mm512_xor_si512(signs, v));
                m = _mm512_mask_sub_epi16(m, neg, _mm512_setzero_si512(), m);
                auto diff = _mm512_sub_epi16(m, prev);
                auto inc = _mm512_add_epi16(_mm512_mullo_epi16(diff, broadcast(damp)), broadcast(8));
                inc = _mm512_add_epi16(inc, _mm512_srai_epi16(diff, 15));
                auto next = _mm512_add_epi16(prev, _mm512_srai_epi16(inc, 4));
                msg[b] = next;
                scatter(at[b],
                        _mm512_permutexvar_epi16(_mm512_load_si512(outward[b]), _mm512_add_epi16(v, next)));
            }
        }
    }
    template <int W>
    int run(const dense::Code<W> &codec, const int8_t *q, uint8_t *word, short_t *post, int limit, int gain,
            int damp) {
        const int n = codec.s.n;
        std::memset(msg, 0, begin[16] * sizeof(Vec));
        std::memset(history, 0, n * sizeof(short_t));
        for (int i = 0; i < n; i++) {
            int a = q[i] * gain;
            x[i] = (a + 16 - (a < 0)) >> 5;
        }
        for (int s = 1; s <= limit; s++) {
            pass(damp);
            if (s <= 28)
                for (int i = 0; i < n; i++)
                    history[i] += x[i];
            if ((s & 1) == 0 || s == limit) {
                dense::hard(x, word, n);
                if (codec.syndrome(word).zero())
                    return s;
            }
        }
        for (int i = 0; i < n; i++)
            post[i] = int(history[i]) * 8 / std::min(28, limit);
        return 0;
    }
    // Unpack the final messages on a stall to initialize the search.
    void save(const dense::Layer<Z> &l, typename dense::Layer<Z>::State &ref, int n) const {
        std::memcpy(ref.x, x, 2 * n);
        for (int r = 0; r < 16; r++)
            for (int i = l.start[r]; i < l.start[r + 1]; i += fan) {
                int b = begin[r] + (i - l.start[r]) / fan;
                int count = Z * std::min(fan, int(l.start[r + 1]) - i);
                __mmask32 kept = count == 32 ? 0xffffffffu : __mmask32((1u << count) - 1u);
                _mm512_mask_storeu_epi16(&ref.msg[i], kept,
                                         _mm512_permutexvar_epi16(_mm512_load_si512(outward[b]), msg[b]));
            }
    }
};
} // namespace parallel_checks
