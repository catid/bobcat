// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ebch_impl {

// Universal consteval packed-syndrome + 4-step odd Berlekamp-Massey +
// closed-form degree 1..4 Cardano/Ferrari locator + disjoint Taipale-Pursley
// soft ML optimality certificate for all 256 short eBCH codes
// (33 <= n <= 96, t in {1, 2, 3, 4}: 3,456 B total .rodata, 0 ns setup).
template <int Deg, int Poly>
struct ShortEbchFast {
    static constexpr int Q = 1 << Deg;
    static constexpr int QM1 = Q - 1;
    static constexpr U32 kMaskField = static_cast<U32>(Q - 1);

    U32 raw_col[Q]{};
    U8 exp_tbl[2 * Q]{};
    U8 log_tbl[Q]{};
    U8 inv_tbl[Q]{};
    U8 sqrt_tbl[Q]{};
    U8 quad_root[Q]{};
    U8 cube_roots[2][Q][4]{};

    static constexpr U8 ce_mul(U8 a, U8 b) noexcept {
        U8 p = 0u;
        for (int i = 0; i < Deg; ++i) {
            if ((b >> i) & 1u)
                p ^= a;
            a = static_cast<U8>(((a << 1u) ^ ((a & (1u << (Deg - 1))) ? static_cast<unsigned>(Poly) : 0u)) &
                                static_cast<unsigned>(Q - 1));
        }
        return p;
    }

    consteval ShortEbchFast() {
        int x = 1;
        for (int i = 0; i < QM1; ++i) {
            exp_tbl[i] = exp_tbl[i + QM1] = static_cast<U8>(x);
            log_tbl[x] = static_cast<U8>(i);
            x = ((x << 1) ^ ((x & (1 << (Deg - 1))) ? Poly : 0)) & (Q - 1);
        }
        exp_tbl[2 * QM1] = 1u;
        inv_tbl[0] = 0u;
        for (int i = 1; i < Q; ++i)
            inv_tbl[i] = exp_tbl[QM1 - log_tbl[i]];
        for (int i = 0; i < Q; ++i)
            quad_root[i] = 0xFFu;
        for (int i = 0; i < Q; ++i) {
            const U8 sq = ce_mul(static_cast<U8>(i), static_cast<U8>(i));
            sqrt_tbl[sq] = static_cast<U8>(i);
            if ((i & 1) == 0)
                quad_root[sq ^ static_cast<U8>(i)] = static_cast<U8>(i);
            for (int nz = 0; nz < 2; ++nz) {
                const U8 rhs = ce_mul(static_cast<U8>(sq ^ static_cast<U8>(nz)), static_cast<U8>(i));
                auto &slot = cube_roots[nz][rhs];
                slot[++slot[0]] = static_cast<U8>(i);
            }
        }
        for (int i = 0; i < QM1; ++i) {
            const U32 s1 = exp_tbl[i];
            const U32 s3 = exp_tbl[(3 * i) % QM1];
            const U32 s5 = exp_tbl[(5 * i) % QM1];
            const U32 s7 = exp_tbl[(7 * i) % QM1];
            raw_col[i] = s1 | (s3 << Deg) | (s5 << (2 * Deg)) | (s7 << (3 * Deg)) | (1u << (4 * Deg));
        }
        raw_col[QM1] = (1u << (4 * Deg));
    }

    constexpr U8 mul(U8 a, U8 b) const noexcept {
        return (a && b) ? exp_tbl[static_cast<int>(log_tbl[a]) + static_cast<int>(log_tbl[b])] : 0u;
    }

    constexpr bool solve_quad(U8 b, U8 c, U8 *r) const noexcept {
        if (!b || !c)
            return false;
        const U8 bi = inv_tbl[b];
        const U8 u = quad_root[mul(c, mul(bi, bi))];
        if (u == 0xFFu)
            return false;
        r[0] = mul(b, u);
        r[1] = static_cast<U8>(r[0] ^ b);
        return r[0] != 0u && r[1] != 0u && r[0] != r[1];
    }

    constexpr bool solve_cubic(U8 a, U8 b, U8 c, U8 *r) const noexcept {
        if (!c)
            return false;
        const U8 p = static_cast<U8>(b ^ mul(a, a));
        const U8 q = static_cast<U8>(c ^ mul(a, b));
        if (!q)
            return false;
        if (p == 0u) {
            const auto &cb = cube_roots[0][q];
            if (cb[0] != 3u)
                return false;
            r[0] = static_cast<U8>(a ^ cb[1]);
            r[1] = static_cast<U8>(a ^ cb[2]);
            r[2] = static_cast<U8>(a ^ cb[3]);
        } else {
            const U8 v = sqrt_tbl[p];
            const U8 rhs = mul(q, inv_tbl[mul(p, v)]);
            const auto &cb = cube_roots[1][rhs];
            if (cb[0] != 3u)
                return false;
            r[0] = static_cast<U8>(a ^ mul(v, cb[1]));
            r[1] = static_cast<U8>(a ^ mul(v, cb[2]));
            r[2] = static_cast<U8>(a ^ mul(v, cb[3]));
        }
        return r[0] && r[1] && r[2] && r[0] != r[1] && r[0] != r[2] && r[1] != r[2];
    }

    constexpr bool solve_quartic(U8 a, U8 b, U8 c, U8 e, U8 *r) const noexcept {
        if (!e)
            return false;
        const U8 rc1 = mul(a, c);
        const U8 rc0 = static_cast<U8>(mul(mul(a, a), e) ^ mul(c, c));
        U8 gam = 0u;
        if (rc0 == 0u) {
            if (!b)
                return false;
            if (!rc1) {
                gam = b;
            } else {
                U8 g2[2];
                if (!solve_quad(b, rc1, g2))
                    return false;
                gam = g2[0];
            }
        } else {
            U8 g3[3];
            if (!solve_cubic(b, rc1, rc0, g3))
                return false;
            gam = g3[0];
        }
        if (!gam)
            return false;
        U8 u12[2];
        if (!solve_quad(gam, e, u12))
            return false;
        const U8 s1 = mul(static_cast<U8>(c ^ mul(a, u12[0])), inv_tbl[gam]);
        const U8 s2 = static_cast<U8>(s1 ^ a);
        if (!s1 || !s2 || mul(s1, s2) != static_cast<U8>(b ^ gam))
            return false;
        if (!solve_quad(s1, u12[0], r) || !solve_quad(s2, u12[1], r + 2))
            return false;
        return r[0] != r[2] && r[0] != r[3] && r[1] != r[2] && r[1] != r[3];
    }

    // Inputs y[0..n-1] have already been clamped to [-127, 127] with `zeros`
    // zero entries counted. Any competing codeword disagrees with the
    // candidate in at least (2*t_bch + 2 - w) positions outside flips[0..w-1].
    BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) bool try_decode(
        const I8 *y, int n, int k, int t_bch, int zeros, U64 *u) const noexcept {
        const int stride = wire::formula::stride(n);
        U32 syn = 0u;
        U64 u_raw[2]{};
        for (int i = 0, p = 0; i < n; ++i) {
            const U32 b = static_cast<U32>(y[p] < 0);
            syn ^= raw_col[i] & (0u - b);
            u_raw[i >> 6] |= static_cast<U64>(b) << (i & 63);
            p += stride;
            if (p >= n)
                p -= n;
        }

        const U32 odd_mask = (1u << (t_bch * Deg)) - 1u;
        const U32 active_syn_mask = odd_mask | (1u << (4 * Deg));
        const U32 active_syn = syn & active_syn_mask;
        const U32 rx_par = (syn >> (4 * Deg)) & 1u;
        const U32 odd_only = active_syn & odd_mask;

        int flips[4]{};
        int raw_flips[4]{};
        int w = 0;

        if (odd_only == 0u) {
            if (rx_par != 0u) {
                if (n != Q)
                    return false;
                raw_flips[0] = Q - 1;
                flips[0] = ((Q - 1) * stride) % n;
                w = 1;
            }
        } else {
            U8 S[9]{};
            S[1] = static_cast<U8>(syn & kMaskField);
            if (t_bch >= 2)
                S[3] = static_cast<U8>((syn >> Deg) & kMaskField);
            if (t_bch >= 3)
                S[5] = static_cast<U8>((syn >> (2 * Deg)) & kMaskField);
            if (t_bch >= 4)
                S[7] = static_cast<U8>((syn >> (3 * Deg)) & kMaskField);
            for (int j = 1; j <= t_bch; ++j)
                S[2 * j] = mul(S[j], S[j]);

            U8 C[9]{1u}, B[9]{1u};
            int L = 0;
            int m_step = 1;
            U8 b_val = 1u;
            for (int ns = 0; ns < 2 * t_bch; ns += 2) {
                U8 d = S[ns + 1];
                for (int j = 1; j <= L; ++j)
                    d ^= mul(C[j], S[ns + 1 - j]);
                if (d == 0u) {
                    m_step += 2;
                } else {
                    U8 oldC[9];
                    BOBCAT_FEC_NOVEC_LOOP
                    for (int j = 0; j < 9; ++j)
                        oldC[j] = C[j];
                    const U8 coef = mul(d, inv_tbl[b_val]);
                    for (int j = 0; j + m_step <= 2 * t_bch; ++j) {
                        if (B[j])
                            C[j + m_step] ^= mul(coef, B[j]);
                    }
                    if (2 * L <= ns) {
                        L = ns + 1 - L;
                        BOBCAT_FEC_NOVEC_LOOP
                        for (int j = 0; j < 9; ++j)
                            B[j] = oldC[j];
                        b_val = d;
                        m_step = 2;
                    } else {
                        m_step += 2;
                    }
                }
            }
            if (L <= 0 || L > t_bch)
                return false;
            const int has_ext_zero = (static_cast<int>(rx_par) != (L & 1)) ? 1 : 0;
            if (has_ext_zero && n != Q)
                return false;
            if (L + has_ext_zero > t_bch)
                return false;

            U8 roots[4]{};
            if (L == 1) {
                if (!C[1])
                    return false;
                roots[0] = C[1];
            } else if (L == 2) {
                if (!solve_quad(C[1], C[2], roots))
                    return false;
            } else if (L == 3) {
                if (!solve_cubic(C[1], C[2], C[3], roots))
                    return false;
            } else {
                if (!solve_quartic(C[1], C[2], C[3], C[4], roots))
                    return false;
            }

            U32 chk_syn = active_syn;
            for (int r = 0; r < L; ++r) {
                const int raw_i = log_tbl[roots[r]];
                if (raw_i >= n)
                    return false;
                raw_flips[w] = raw_i;
                flips[w] = (raw_i * stride) % n;
                ++w;
                chk_syn ^= (raw_col[raw_i] & active_syn_mask);
            }
            if (has_ext_zero) {
                raw_flips[w] = Q - 1;
                flips[w] = ((Q - 1) * stride) % n;
                ++w;
                chk_syn ^= (raw_col[Q - 1] & active_syn_mask);
            }
            if (chk_syn != 0u)
                return false;
        }

        const int need = 2 * t_bch + 2 - w;
        int loss = 0;
        int zero_flips = 0;
        for (int r = 0; r < w; ++r) {
            const int m = mag(y[flips[r]]);
            loss += m;
            zero_flips += (m == 0);
        }
        if (loss == 0) {
            if (zeros - zero_flips >= need)
                return false;
        } else {
            bool fast_ok = false;
#if BOBCAT_FEC_TU_ISA != 0
            // Lower-bound the outside sum by counting every deficit below 16.
            // Over n <= 96 (at most 6 vectors), each byte lane sums <= 6 * 16 = 96.
            int deficit = 0;
            int t = 0;
#if defined(__SSSE3__)
            __m128i acc = _mm_setzero_si128();
            const __m128i c16 = _mm_set1_epi8(16);
            for (; t + 16 <= n; t += 16) {
                const __m128i a = _mm_abs_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(y + t)));
                acc = _mm_add_epi8(acc, _mm_subs_epu8(c16, a));
            }
            const __m128i d = _mm_sad_epu8(acc, _mm_setzero_si128());
            deficit = _mm_cvtsi128_si32(_mm_add_epi64(d, _mm_srli_si128(d, 8)));
#elif defined(__ARM_NEON)
            uint8x16_t acc = vdupq_n_u8(0);
            const uint8x16_t c16 = vdupq_n_u8(16);
            for (; t + 16 <= n; t += 16) {
                const uint8x16_t a = vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(y + t)));
                acc = vaddq_u8(acc, vqsubq_u8(c16, a));
            }
            deficit = static_cast<int>(vaddlvq_u8(acc));
#elif defined(__wasm_simd128__)
            v128_t acc = wasm_i8x16_splat(0);
            const v128_t c16 = wasm_i8x16_splat(16);
            for (; t + 16 <= n; t += 16) {
                const v128_t a = wasm_i8x16_abs(wasm_v128_load(y + t));
                acc = wasm_i8x16_add(acc, wasm_u8x16_sub_sat(c16, a));
            }
            const v128_t d = wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_extadd_pairwise_u8x16(acc));
            deficit = wasm_i32x4_extract_lane(d, 0) + wasm_i32x4_extract_lane(d, 1) +
                      wasm_i32x4_extract_lane(d, 2) + wasm_i32x4_extract_lane(d, 3);
#else
#error Missing byte deficit reduction
#endif
            for (; t < n; ++t)
                deficit += mx(0, 16 - mag(y[t]));
            for (int r = 0; r < w; ++r)
                deficit -= mx(0, 16 - mag(y[flips[r]]));
            fast_ok = (16 * need - deficit > loss);
#endif
            if (!fast_ok) {
                int least[10];
                for (int i = 0; i < need; ++i)
                    least[i] = 128;
                int bound = 128 * need;
                for (int p = 0; p < n; ++p) {
                    const int x = mag(y[p]);
                    if (x >= least[need - 1])
                        continue;
                    bool is_flip = false;
                    for (int r = 0; r < w; ++r)
                        is_flip |= (p == flips[r]);
                    if (is_flip)
                        continue;
                    bound += x - least[need - 1];
                    if (bound <= loss)
                        return false;
                    int at = need - 1;
                    while (at > 0 && least[at - 1] > x) {
                        least[at] = least[at - 1];
                        --at;
                    }
                    least[at] = x;
                }
            }
        }

        // Across all 256 t <= 4 codes, the first k stride positions are systematic.
        U64 r0 = u_raw[0];
        U64 r1 = u_raw[1];
        for (int r = 0; r < w; ++r) {
            const int ri = raw_flips[r];
            if (ri < 64)
                r0 ^= 1ULL << ri;
            else
                r1 ^= 1ULL << (ri - 64);
        }
        if (k <= 64) {
            u[0] = (k == 64) ? r0 : (r0 & ((1ULL << k) - 1ULL));
            u[1] = 0ULL;
        } else {
            u[0] = r0;
            u[1] = r1 & ((1ULL << (k - 64)) - 1ULL);
        }
        return true;
    }
};
static_assert(sizeof(ShortEbchFast<6, 0x43>) == 1152);
static_assert(sizeof(ShortEbchFast<7, 0x83>) == 2304);
static_assert(sizeof(ShortEbchFast<6, 0x43>) + sizeof(ShortEbchFast<7, 0x83>) == 3456);

constexpr int short_ebch_tier(int n, int k) noexcept {
    const int m = n - k;
    if (n >= 33 && n <= 64)
        return m == 7 ? 1 : m == 13 ? 2 : m == 19 ? 3 : m == 25 ? 4 : 0;
    if (n >= 65 && n <= 96)
        return m == 8 ? 1 : m == 15 ? 2 : m == 22 ? 3 : m == 29 ? 4 : 0;
    return 0;
}

BOBCAT_FEC_SCALAR_FN static bool located_message(const I8 *y, int n, int k, int t_bch, int zeros, U64 *u) noexcept {
    alignas(64) static constexpr ShortEbchFast<6, 0x43> fast64{};
    alignas(64) static constexpr ShortEbchFast<7, 0x83> fast128{};
    return (n <= 64) ? fast64.try_decode(y, n, k, t_bch, zeros, u)
                     : fast128.try_decode(y, n, k, t_bch, zeros, u);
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

BOBCAT_FEC_SCALAR_FN static __attribute__((noinline)) bool fast_prefix(const SingleBlockDecodeReq &req, const I8 *y, int zeros, BlockJudge &judge) {
    if (req.greedy_only)
        return false;
    U64 u[2] = {};
    const int t_bch = short_ebch_tier(req.n, req.k);
    if (t_bch != 0) {
        if (!located_message(y, req.n, req.k, t_bch, zeros, u))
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
