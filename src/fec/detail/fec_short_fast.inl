// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ebch_impl {

// The two distance-six codes have check coordinates (x, x^3, 1).
// Keep one power period. A pair with sum a != 0 is obtained from
// u^2 + u = 1 + b/a^3, where b is the sum of the cubes.
struct TinyLocator {
    uint16_t col[96]{};
    uint8_t pos[128]{}, cube[128]{}, log[128]{}, power[128]{}, root[128]{};
    int n, q, degree;

    constexpr int product(int x, int y) const {
        if (!x || !y)
            return 0;
        int i = log[x] + log[y];
        return power[i >= q - 1 ? i - (q - 1) : i];
    }

    consteval explicit TinyLocator(int size)
        : n(size), q(size == 64 ? 64 : 128), degree(size == 64 ? 6 : 7) {
        int x = 1;
        for (int i = 0; i < q - 1; i++) {
            log[x] = i;
            power[i] = x;
            x <<= 1;
            if (x & q)
                x ^= q | 3;
        }
        power[q - 1] = 1;
        for (int j = 0; j < q; ++j)
            pos[j] = root[j] = 255;
        for (int j = 0; j < q; ++j) {
            const int sq = product(j, j);
            cube[j] = product(sq, j);
            root[sq ^ j] = j;
        }
        for (int i = 0; i < n; ++i) {
            const int j = i * wire::formula::stride(n) % n;
            const int a = i == q - 1 ? 0 : power[i];
            pos[a] = j;
            col[j] = a | (cube[a] << degree) | (q * q);
        }
    }

    // Return the physical discrepancies in i and j. A missing position
    // denotes either no discrepancy or a shortened coordinate.
    bool locate(const I8 *y, int &i, int &j) const {
        int s = 0;
        for (int t = 0; t < n; t += 8)
            for (int r = 0; r < 8; ++r)
                s ^= col[t + r] & -int(y[t + r] < 0);
        i = j = -1;
        if (!s)
            return true;
        const int a = s & (q - 1), b = (s >> degree) & (q - 1);
        if (s & (q * q)) {
            i = pos[a];
            return b == cube[a] && i != 255;
        }
        if (!a)
            return false;
        const int u = root[1 ^ product(b, power[q - 1 - log[cube[a]]])];
        if (u == 255)
            return false;
        const int x = product(a, u);
        i = pos[x];
        j = pos[x ^ a];
        return i != 255 && j != 255;
    }

    // Inputs have already been clamped to [-127,127]. A competitor must
    // disagree with the slice in at least 6-w other positions. Ties fall
    // through to the general search.
    bool certified(const I8 *y, int i, int j, int zeros) const {
        const int need = 6 - (i >= 0) - (j >= 0);
        const int loss = (i < 0 ? 0 : mag(y[i])) + (j < 0 ? 0 : mag(y[j]));
        if (!loss)
            return zeros < 6;
#if BOBCAT_FEC_TU_ISA != 0
        // Lower-bound the outside sum by counting every deficit below
        // 16, including ones that may not be among the smallest terms.
        // A lane accumulates at most 6 * 16 and the final sum fits in int.
        int deficit = 0;
#if defined(__SSSE3__)
        __m128i acc = _mm_setzero_si128();
        for (int t = 0; t < n; t += 16) {
            auto a = _mm_abs_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(y + t)));
            acc = _mm_add_epi8(acc, _mm_subs_epu8(_mm_set1_epi8(16), a));
        }
        auto d = _mm_sad_epu8(acc, _mm_setzero_si128());
        deficit = _mm_cvtsi128_si32(_mm_add_epi64(d, _mm_srli_si128(d, 8)));
#elif defined(__ARM_NEON)
        auto acc = vdupq_n_u8(0);
        for (int t = 0; t < n; t += 16) {
            auto a = vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(y + t)));
            acc = vaddq_u8(acc, vqsubq_u8(vdupq_n_u8(16), a));
        }
        deficit = vaddlvq_u8(acc);
#elif defined(__wasm_simd128__)
        auto acc = wasm_i8x16_splat(0);
        for (int t = 0; t < n; t += 16) {
            auto a = wasm_i8x16_abs(wasm_v128_load(y + t));
            acc = wasm_i8x16_add(acc, wasm_u8x16_sub_sat(wasm_i8x16_splat(16), a));
        }
        auto d = wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_extadd_pairwise_u8x16(acc));
        deficit = wasm_i32x4_extract_lane(d, 0) + wasm_i32x4_extract_lane(d, 1) +
                  wasm_i32x4_extract_lane(d, 2) + wasm_i32x4_extract_lane(d, 3);
#else
#error Missing byte deficit reduction
#endif
        if (i >= 0)
            deficit -= mx(0, 16 - mag(y[i]));
        if (j >= 0)
            deficit -= mx(0, 16 - mag(y[j]));
        if (16 * need - deficit > loss)
            return true;
#endif
        int least[6] = {128, 128, 128, 128, 128, 128};
        int bound = 128 * need;
        for (int t = 0; t < n; ++t) {
            const int x = mag(y[t]);
            if (x >= least[need - 1] || t == i || t == j)
                continue;
            bound += x - least[need - 1];
            if (bound <= loss)
                return false;
            int at = need - 1;
            while (at && least[at - 1] > x) {
                least[at] = least[at - 1];
                --at;
            }
            least[at] = x;
        }
        return true;
    }
};
static_assert(sizeof(TinyLocator) == 844);

BOBCAT_FEC_SCALAR_FN static bool located_message(const I8 *y, int n, int k, int zeros, U64 *u) {
    static constexpr TinyLocator a(64), b(96);
    const auto &locator = n == 64 ? a : b;
    int i, j;
    if (!locator.locate(y, i, j) || !locator.certified(y, i, j, zeros))
        return false;
    // In both codes the first k powers are the systematic coordinates.
    const int stride = n == 64 ? wire::formula::stride(64) : wire::formula::stride(96);
    for (int t = 0, p = 0; t < k; ++t) {
        u[t >> 6] |= U64((y[p] < 0) ^ (p == i) ^ (p == j)) << (t & 63);
        p += stride;
        if (p >= n)
            p -= n;
    }
    return true;
}

struct WalshColumns {
    U16 col[96]{};
    consteval WalshColumns() {
        const auto c = wire::fixed_short_code<96, 11>();
        for (int i = 0; i < c.k; ++i) {
            col[c.sys_perm[i]] = 1u << i;
            for (int j = 0; j < c.m; ++j)
                if ((c.r_words[i][j >> 6] >> (j & 63)) & 1)
                    col[c.sys_perm[c.k + j]] |= 1u << i;
        }
    }
};

// For message u the signed correlation is the Walsh coefficient at u.
// Every intermediate sum has magnitude at most 96 * 127. Reuse caller
// scratch before the general short-code workspace becomes live.
static __attribute__((noinline)) int walsh11(const I8 *y, I16 *score) {
    static constexpr WalshColumns columns;
    __builtin_memset(score, 0, 2048 * sizeof(*score));
    for (int j = 0; j < 96; ++j)
        score[columns.col[j]] += y[j];
#if BOBCAT_FEC_TU_ISA == 0
    for (int h = 1; h < 2048; h *= 2)
        for (int i = 0; i < 2048; i += 2 * h)
            for (int j = i; j < i + h; ++j) {
                int a = score[j], b = score[j + h];
                score[j] = a + b;
                score[j + h] = a - b;
            }
#else
    using V = I16 __attribute__((vector_size(16)));
    auto load = [](const I16 *p) {
        V x;
        __builtin_memcpy(&x, p, sizeof(x));
        return x;
    };
    auto save = [](I16 *p, V x) { __builtin_memcpy(p, &x, sizeof(x)); };
    for (int i = 0; i < 2048; i += 8) {
        V a = load(score + i);
        V b = __builtin_shufflevector(a, a, 1, 0, 3, 2, 5, 4, 7, 6);
        a = __builtin_shufflevector(a + b, b - a, 0, 9, 2, 11, 4, 13, 6, 15);
        b = __builtin_shufflevector(a, a, 2, 3, 0, 1, 6, 7, 4, 5);
        a = __builtin_shufflevector(a + b, b - a, 0, 1, 10, 11, 4, 5, 14, 15);
        b = __builtin_shufflevector(a, a, 4, 5, 6, 7, 0, 1, 2, 3);
        save(score + i, __builtin_shufflevector(a + b, b - a, 0, 1, 2, 3, 12, 13, 14, 15));
    }
    for (int h = 8; h < 2048; h *= 2)
        for (int i = 0; i < 2048; i += 2 * h)
            for (int j = i; j < i + h; j += 8) {
                V a = load(score + j), b = load(score + j + h);
                save(score + j, a + b);
                save(score + j + h, a - b);
            }
#endif
    // Preserve the exhaustive Gray walk's stable order on equal costs.
    int best = 0;
    for (int t = 1; t < 2048; ++t) {
        int u = t ^ (t >> 1);
        if (score[u] > score[best])
            best = u;
    }
    return best;
}

static __attribute__((noinline)) bool fast_prefix(const SingleBlockDecodeReq &req, const I8 *y, int zeros, BlockJudge &judge) {
    if (req.greedy_only)
        return false;
    U64 u[2] = {};
    if ((req.n == 64 && req.k == 51) || (req.n == 96 && req.k == 81)) {
        if (!located_message(y, req.n, req.k, zeros, u))
            return false;
    } else if (req.n == 96 && req.k == 11 && !req.known_mask) {
        u[0] = walsh11(y, static_cast<I16 *>(req.scratch));
    } else {
        return false;
    }
    const auto effort = judge.live ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
    return judge.open(effort, judge.total_cap) &&
           (judge.verify_candidate_short2(u[0], u[1]) || !judge.remaining());
}
} // namespace ebch_impl
