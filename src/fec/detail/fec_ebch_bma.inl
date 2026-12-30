/*
 * Bobcat (BOBCAT_1.0) — Short Family (`2 <= k < n <= 96`) Zero-Table `eBCH-BMA` Solver
 * Included strictly inside `namespace { ... }` of each isolated ISA TU (`0` COMDATs!).
 * Fits natively inside `<= 25,600 B << 32,768 B` L1 across ALL 4 effort levels!
 */

namespace ebch_impl {

inline constexpr uint8_t kShortExpLut[256] = {
    200,165,149,138,130,124,119,115,111,107,104,101, 99, 97, 94, 92,
     90, 89, 87, 85, 84, 82, 81, 80, 79, 77, 76, 75, 74, 73, 72, 71,
     70, 69, 68, 67, 67, 66, 65, 64, 63, 63, 62, 61, 60, 60, 59, 58,
     58, 57, 57, 56, 55, 55, 54, 54, 53, 52, 52, 51, 51, 50, 50, 49,
     49, 48, 48, 47, 47, 46, 46, 46, 45, 45, 44, 44, 43, 43, 42, 42,
     42, 41, 41, 40, 40, 40, 39, 39, 38, 38, 38, 37, 37, 37, 36, 36,
     35, 35, 35, 34, 34, 34, 33, 33, 33, 32, 32, 32, 31, 31, 31, 30,
     30, 30, 29, 29, 29, 29, 28, 28, 28, 27, 27, 27, 26, 26, 26, 26,
     25, 25, 25, 24, 24, 24, 24, 23, 23, 23, 22, 22, 22, 22, 21, 21,
     21, 21, 20, 20, 20, 20, 19, 19, 19, 19, 18, 18, 18, 18, 17, 17,
     17, 17, 16, 16, 16, 16, 16, 15, 15, 15, 15, 14, 14, 14, 14, 14,
     13, 13, 13, 13, 12, 12, 12, 12, 12, 11, 11, 11, 11, 10, 10, 10,
     10, 10,  9,  9,  9,  9,  9,  8,  8,  8,  8,  8,  7,  7,  7,  7,
      7,  6,  6,  6,  6,  6,  6,  5,  5,  5,  5,  5,  4,  4,  4,  4,
      4,  3,  3,  3,  3,  3,  3,  2,  2,  2,  2,  2,  1,  1,  1,  1,
      1,  1,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
};

struct ShortBinomInv {
    uint8_t p2[4096];
    uint8_t p3[4096];
    consteval ShortBinomInv() noexcept : p2{}, p3{} {
        for (int j = 1; j < 96; ++j) {
            const int lo = (j * (j - 1)) / 2;
            const int hi = (j * (j + 1)) / 2;
            for (int r = lo; r < hi && r < 4096; ++r) p2[r] = static_cast<uint8_t>(j);
        }
        for (int j = 2; j < 32; ++j) {
            const int lo = (j * (j - 1) * (j - 2)) / 6;
            const int hi = ((j + 1) * j * (j - 1)) / 6;
            for (int r = lo; r < hi && r < 4096; ++r) p3[r] = static_cast<uint8_t>(j);
        }
    }
    static constexpr int c2(int n) noexcept { return (n * (n - 1)) >> 1; }
    static constexpr int c3(int n) noexcept { return (n * (n - 1) * (n - 2)) / 6; }
};
inline constexpr ShortBinomInv kShortBinom{};

#if BOBCAT_FEC_TU_ISA == 3
// Pure Skylake-X AVX-512BW/VL 64-bit lane popcount (`0` vpopcntq / `0` AVX-512VPOPCNTDQ!)
__attribute__((always_inline)) inline __m512i popcnt64_avx512bw(__m512i v) noexcept {
    const __m512i lut = _mm512_broadcast_i32x4(_mm_setr_epi8(0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4));
    const __m512i m0f = _mm512_set1_epi8(0x0F);
    const __m512i c8  = _mm512_add_epi8(
        _mm512_shuffle_epi8(lut, _mm512_and_si512(v, m0f)),
        _mm512_shuffle_epi8(lut, _mm512_and_si512(_mm512_srli_epi16(v, 4), m0f)));
    return _mm512_sad_epu8(c8, _mm512_setzero_si512());
}
__attribute__((always_inline)) inline __m256i popcnt64_avx256(__m256i v) noexcept {
    const __m256i lut = _mm256_broadcastsi128_si256(_mm_setr_epi8(0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4));
    const __m256i m0f = _mm256_set1_epi8(0x0F);
    const __m256i c8  = _mm256_add_epi8(
        _mm256_shuffle_epi8(lut, _mm256_and_si256(v, m0f)),
        _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(v, 4), m0f)));
    return _mm256_sad_epu8(c8, _mm256_setzero_si256());
}
#endif

// Portable SWAR 64-bit popcount (`0` hardware popcnt instruction on `-mno-popcnt` x86 TUs!)
__attribute__((always_inline)) inline int popcnt_u64_swar(uint64_t x) noexcept {
    x = x - ((x >> 1u) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2u) & 0x3333333333333333ULL);
    x = (x + (x >> 4u)) & 0x0F0F0F0F0F0F0F0FULL;
    return static_cast<int>((x * 0x0101010101010101ULL) >> 56u);
}

__attribute__((always_inline)) inline uint64_t mov_u64_scalar(uint64_t v) noexcept {
#if defined(__aarch64__) && defined(__clang__)
    __asm__("" : "+r"(v));
#endif
    return v;
}

__attribute__((always_inline)) inline uint64_t xor_u64_scalar(uint64_t a, uint64_t b) noexcept {
    return mov_u64_scalar(a ^ b);
}

struct ShortTopList64 {
    static constexpr int kCap = 64;
    int      cnt;
    int      cut;
    int      cost[kCap];
    uint64_t u[kCap][2];

    void init() noexcept {
        cnt = 0;
        cut = 1000000000;
    }

    void offer(int c, uint64_t u0, uint64_t u1) noexcept {
        u0 = mov_u64_scalar(u0);
        u1 = mov_u64_scalar(u1);
        if (c >= cut) return;
        for (int i = 0; i < cnt; ++i) {
            if (cost[i] == c && u[i][0] == u0 && u[i][1] == u1) return;
            if (u[i][0] == u0 && u[i][1] == u1) {
                if (c >= cost[i]) return;
                for (int j = i; j > 0 && c < cost[j - 1]; --j) {
                    cost[j] = cost[j - 1];
                    copy_u64_n_novec(u[j], u[j - 1], 2);
                    i = j - 1;
                }
                cost[i] = c;
                u[i][0] = mov_u64_scalar(u0);
                u[i][1] = mov_u64_scalar(u1);
                if (cnt == kCap) cut = cost[kCap - 1];
                return;
            }
        }
        int pos = cnt;
        if (cnt < kCap) ++cnt;
        else pos = kCap - 1;
        while (pos > 0 && c < cost[pos - 1]) {
            cost[pos] = cost[pos - 1];
            copy_u64_n_novec(u[pos], u[pos - 1], 2);
            --pos;
        }
        cost[pos] = c;
        u[pos][0] = mov_u64_scalar(u0);
        u[pos][1] = mov_u64_scalar(u1);
        if (cnt == kCap) cut = cost[kCap - 1];
    }
};

struct alignas(64) EbchShortWorkspaceL1 {
    static constexpr int S   = 11;
    static constexpr int CAP = 3840;

    wire::EbchShortCode code;
    ShortTopList64      top;
    int8_t              y_log[96];
    uint8_t             abs_y[96];
    uint64_t            sign_y[2];
    int16_t             llr_free[96];
    int16_t             llr_pert[96];

    int                 n_act;
    int                 k_act;
    int                 m;
    int                 pw;
    int                 s_eff;
    int                 length;
    int                 box_size;
    int                 remaining;
    int                 pivot_base_cost;
    uint16_t            target;
    uint16_t            extra_valid_mask;
    uint16_t            swapped_np_cnt;
    uint8_t             act_orig_col[96];
    uint64_t            pinned_u[2];
    uint64_t            pinned_par[2];
    uint64_t            act_parity[96][2];
    uint64_t            mat_pool[96 * 2];
    uint64_t            base_np[2];
    uint64_t            np_sign[2];
    alignas(64) uint64_t np_plane[2][8];
    uint64_t            base_sys_u[2];
    uint16_t            piv_col[96];
    uint16_t            nonpiv_col[96];
    uint16_t            swapped_np_slot[96];
    uint16_t            extra_slot[S];
    int16_t             index[112];
    uint16_t            label[112];
    int16_t             delta_cost[112];

    uint16_t            head[(1 << S) + 1];
    uint16_t            link[CAP + 2];
    uint16_t            first[112];
    uint8_t             outer_i[CAP + 2];

    inline uint64_t *row_ptr(int r) noexcept { return mat_pool + r * pw; }
    inline const uint64_t *row_ptr(int r) const noexcept { return mat_pool + r * pw; }

    inline uint16_t sig_of(const uint64_t *np_vec) const noexcept {
        unsigned v = 0u;
        for (int t = 0; t < s_eff; ++t) {
            const unsigned c = extra_slot[t];
            v |= static_cast<unsigned>((np_vec[c >> 6] >> (c & 63)) & 1ULL) << t;
        }
        return static_cast<uint16_t>(v & extra_valid_mask);
    }

    template <int W>
    inline int np_metric_w(const uint64_t *np_vec) const noexcept {
#if BOBCAT_FEC_TU_ISA == 3
        __m512i acc = _mm512_setzero_si512();
        for (int w = 0; w < W; ++w) {
            const __m512i miss = _mm512_set1_epi64(static_cast<long long>(np_vec[w] ^ np_sign[w]));
            const __m512i pl   = _mm512_load_si512(&np_plane[w][0]);
            acc = _mm512_add_epi64(acc, popcnt64_avx512bw(_mm512_and_si512(pl, miss)));
        }
        const __m128i p16  = _mm512_cvtepi64_epi16(acc);
        const __m128i prod = _mm_madd_epi16(p16, _mm_set_epi16(128, 64, 32, 16, 8, 4, 2, 1));
        const __m128i s1   = _mm_add_epi32(prod, _mm_shuffle_epi32(prod, _MM_SHUFFLE(1, 0, 3, 2)));
        const __m128i s2   = _mm_add_epi32(s1,   _mm_shuffle_epi32(s1,   _MM_SHUFFLE(2, 3, 0, 1)));
        return _mm_cvtsi128_si32(s2);
#else
        uint64_t miss[W];
        BOBCAT_FEC_NOVEC_LOOP
        for (int w = 0; w < W; ++w) miss[w] = xor_u64_scalar(np_vec[w], np_sign[w]);
        int s = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 0; b < 7; ++b) {
            int d = 0;
            BOBCAT_FEC_NOVEC_LOOP
            for (int w = 0; w < W; ++w) d += popcnt_u64_swar(mov_u64_scalar(np_plane[w][b] & miss[w]));
            s += (d << b);
        }
        return s;
#endif
    }

    inline int np_metric(const uint64_t *np_vec) const noexcept {
        return (pw == 1) ? np_metric_w<1>(np_vec) : np_metric_w<2>(np_vec);
    }

    inline void pivot_row(int piv_r, int piv_c) noexcept {
        const int cw = piv_c >> 6;
        const uint64_t cbit = uint64_t{1} << (piv_c & 63);
        if (pw == 1) {
            const uint64_t p_orig = mat_pool[piv_r];
            const uint64_t p_clr  = p_orig & ~cbit;
            for (int r = 0; r < k_act; ++r) {
                if (mat_pool[r] & cbit) mat_pool[r] ^= p_clr;
            }
            mat_pool[piv_r] = p_orig;
        } else {
            const uint64_t p0 = mat_pool[2 * piv_r + 0], p1 = mat_pool[2 * piv_r + 1];
            uint64_t c0 = p0, c1 = p1;
            if (cw == 0) c0 &= ~cbit; else c1 &= ~cbit;
            for (int r = 0; r < k_act; ++r) {
                if (mat_pool[2 * r + cw] & cbit) {
                    mat_pool[2 * r + 0] ^= c0;
                    mat_pool[2 * r + 1] ^= c1;
                }
            }
            mat_pool[2 * piv_r + 0] = p0;
            mat_pool[2 * piv_r + 1] = p1;
        }
    }

    inline void offer_cand(int total_cost, const uint64_t *np_vec, const int *flips, int n_flips) noexcept {
        if (total_cost >= top.cut) return;
        uint64_t u0 = base_sys_u[0], u1 = base_sys_u[1];
        for (int f = 0; f < n_flips; ++f) {
            const int r = flips[f];
            if (r >= 0) {
                const int acol = piv_col[r];
                if (acol < k_act) {
                    const int ocol = act_orig_col[acol];
                    if (ocol < 64) u0 ^= (uint64_t{1} << ocol);
                    else           u1 ^= (uint64_t{1} << (ocol - 64));
                }
            }
        }
        for (uint16_t s = 0; s < swapped_np_cnt; ++s) {
            const unsigned c    = swapped_np_slot[s];
            const unsigned ocol = act_orig_col[nonpiv_col[c]];
            const bool on = ((np_vec[c >> 6] >> (c & 63)) & 1ULL) != 0ULL;
            if (ocol < 64u) {
                const uint64_t b = uint64_t{1} << ocol;
                if (on) u0 |= b; else u0 &= ~b;
            } else {
                const uint64_t b = uint64_t{1} << (ocol - 64u);
                if (on) u1 |= b; else u1 &= ~b;
            }
        }
        top.offer(total_cost, u0, u1);
    }

    BOBCAT_FEC_SCALAR_FN void finalize_basis(const int16_t *llr) noexcept {
        for (int w = 0; w < 2; ++w) {
            base_np[w] = 0ULL;
            np_sign[w] = 0ULL;
            for (int b = 0; b < 8; ++b) np_plane[w][b] = 0ULL;
        }
        swapped_np_cnt = 0;
        for (int c = 0; c < m; ++c) {
            const int acol = nonpiv_col[c];
            if (acol < k_act) swapped_np_slot[swapped_np_cnt++] = static_cast<uint16_t>(c);
            const uint64_t cbit = uint64_t{1} << (c & 63);
            const int cw = c >> 6;
            if ((sign_y[acol >> 6] >> (acol & 63)) & 1ULL) np_sign[cw] |= cbit;
            unsigned tmp = abs_y[acol];
            while (tmp) {
                np_plane[cw][ctz32_nb(tmp)] |= cbit;
                tmp &= (tmp - 1u);
            }
        }

        base_sys_u[0] = pinned_u[0];
        base_sys_u[1] = pinned_u[1];
        pivot_base_cost = 0;
        int16_t row_delta[96];
        for (int r = 0; r < k_act; ++r) {
            const int acol = piv_col[r];
            const int bval = (llr[acol] < 0) ? 1 : 0;
            if (bval) {
                const uint64_t *rp = row_ptr(r);
                for (int w = 0; w < pw; ++w) base_np[w] ^= rp[w];
                if (acol < k_act) {
                    const int ocol = act_orig_col[acol];
                    if (ocol < 64) base_sys_u[0] |= (uint64_t{1} << ocol);
                    else           base_sys_u[1] |= (uint64_t{1} << (ocol - 64));
                }
            }
            const int rx_neg = static_cast<int>((sign_y[acol >> 6] >> (acol & 63)) & 1ULL);
            const int w_rx   = static_cast<int>(abs_y[acol]);
            if (bval != rx_neg) {
                pivot_base_cost += w_rx;
                row_delta[r] = static_cast<int16_t>(-w_rx);
            } else {
                row_delta[r] = static_cast<int16_t>(w_rx);
            }
        }
        for (uint16_t s = 0; s < swapped_np_cnt; ++s) {
            const unsigned c    = swapped_np_slot[s];
            const unsigned ocol = act_orig_col[nonpiv_col[c]];
            if ((base_np[c >> 6] >> (c & 63)) & 1ULL) {
                if (ocol < 64u) base_sys_u[0] |= (uint64_t{1} << ocol);
                else            base_sys_u[1] |= (uint64_t{1} << (ocol - 64u));
            }
        }

        extra_valid_mask = 0u;
        for (int t = 0; t < s_eff; ++t) {
            const int acol = nonpiv_col[extra_slot[t]];
            if (abs_y[acol] > 0 || llr[acol] != 0) extra_valid_mask |= static_cast<uint16_t>(1u << t);
        }
        for (int j = 0; j < length; ++j) {
            const int r = index[j];
            if (r >= 0) {
                delta_cost[j] = row_delta[r];
                label[j]      = sig_of(row_ptr(r));
            } else {
                delta_cost[j] = 0;
                label[j]     &= extra_valid_mask;
            }
        }
        target = sig_of(base_np);
        for (int t = 0; t < s_eff; ++t) {
            if ((extra_valid_mask >> t) & 1u) {
                const int acol = nonpiv_col[extra_slot[t]];
                if (llr[acol] < 0) target ^= static_cast<uint16_t>(1u << t);
            }
        }
    }

    BOBCAT_FEC_SCALAR_FN static inline void sort_desc_abs(const int16_t *llr, int n, uint16_t *out_idx) noexcept {
        BOBCAT_FEC_NOVEC_LOOP
        for (int i = 0; i < n; ++i) out_idx[i] = static_cast<uint16_t>(i);
        for (int i = 1; i < n; ++i) {
            const uint16_t cur = out_idx[i];
            const int w_cur = mag(llr[cur]);
            int j = i;
            while (j > 0 && mag(llr[out_idx[j - 1]]) < w_cur) {
                out_idx[j] = out_idx[j - 1];
                --j;
            }
            out_idx[j] = cur;
        }
    }

    BOBCAT_FEC_SCALAR_FN void init_mrb(const int16_t *llr, int s_cap) noexcept {
        s_eff  = mn(m, mn(s_cap, S));
        length = k_act + s_eff;

        uint16_t sort_idx[96];
        sort_desc_abs(llr, n_act, sort_idx);

        int16_t  owner[96];
        uint16_t np_idx[96];
        uint8_t  free_row[96];
        int nsys = 0;
        for (int j = n_act - 1; j >= 0; --j) {
            const int x = sort_idx[j];
            if (x < k_act) {
                uint64_t *dst = row_ptr(nsys);
                for (int w = 0; w < pw; ++w) dst[w] = act_parity[x][w];
                piv_col[nsys] = static_cast<uint16_t>(x);
                owner[x]      = static_cast<int16_t>(nsys);
                free_row[nsys++] = 1u;
            } else {
                const int c = x - k_act;
                nonpiv_col[c] = static_cast<uint16_t>(x);
                owner[x]      = -1;
                np_idx[x]     = static_cast<uint16_t>(c);
            }
        }

        int good = 0, bad = 0, first_free = 0, sz = 0;
        for (int h = 0; h < n_act && (good < k_act || bad < s_eff); ++h) {
            const int x = sort_idx[h];
            int r = owner[x];
            if (r < 0 && good < k_act) {
                const int c = np_idx[x];
                const int cw = c >> 6;
                const uint64_t cbit = uint64_t{1} << (c & 63);
                r = first_free;
                while (r < k_act && (!free_row[r] || !(row_ptr(r)[cw] & cbit))) ++r;
                if (r == k_act) {
                    r = -1;
                } else {
                    pivot_row(r, c);
                    const uint16_t y = piv_col[r];
                    owner[y]      = -1;
                    np_idx[y]     = static_cast<uint16_t>(c);
                    nonpiv_col[c] = y;
                    piv_col[r]    = static_cast<uint16_t>(x);
                    owner[x]      = static_cast<int16_t>(r);
                }
            }
            const int j = length - 1 - sz;
            if (r >= 0) {
                ++good;
                free_row[r] = 0u;
                while (first_free < k_act && !free_row[first_free]) ++first_free;
                index[j] = static_cast<int16_t>(r);
            } else if (bad < s_eff) {
                extra_slot[bad] = np_idx[x];
                index[j]        = -1;
                label[j]        = static_cast<uint16_t>(1u << bad++);
            } else {
                continue;
            }
            ++sz;
        }
        finalize_basis(llr);
    }

    BOBCAT_FEC_SCALAR_FN void delta_mrb(const int16_t *llr, int s_cap) noexcept {
        s_eff  = mn(m, mn(s_cap, S));
        length = k_act + s_eff;

        uint16_t unrel[96];
        BOBCAT_FEC_NOVEC_LOOP
        for (int r = 0; r < k_act; ++r) unrel[r] = static_cast<uint16_t>(r);
        for (int i = 1; i < k_act; ++i) {
            const uint16_t cur = unrel[i];
            const int w_cur = mag(llr[piv_col[cur]]);
            int j = i;
            while (j > 0 && mag(llr[piv_col[unrel[j - 1]]]) > w_cur) {
                unrel[j] = unrel[j - 1];
                --j;
            }
            unrel[j] = cur;
        }
        uint16_t window[96];
        BOBCAT_FEC_NOVEC_LOOP
        for (int c = 0; c < m; ++c) window[c] = static_cast<uint16_t>(c);
        for (int i = 1; i < m; ++i) {
            const uint16_t cur = window[i];
            const int w_cur = mag(llr[nonpiv_col[cur]]);
            int j = i;
            while (j > 0 && mag(llr[nonpiv_col[window[j - 1]]]) < w_cur) {
                window[j] = window[j - 1];
                --j;
            }
            window[j] = cur;
        }

        uint64_t swapped_in[2] = {0ULL, 0ULL};
        int head_a = 0;
        for (int v = 0; v < m; ++v) {
            const int c  = window[v];
            const int rw = mag(llr[nonpiv_col[c]]);
            while (head_a < k_act && ((swapped_in[unrel[head_a] >> 6] >> (unrel[head_a] & 63)) & 1ULL)) ++head_a;
            if (head_a >= k_act || mag(llr[piv_col[unrel[head_a]]]) >= rw) break;
            const int cw = c >> 6;
            const uint64_t cbit = uint64_t{1} << (c & 63);
            for (int a = head_a; a < k_act; ++a) {
                const int r = unrel[a];
                if ((swapped_in[r >> 6] >> (r & 63)) & 1ULL) continue;
                if (mag(llr[piv_col[r]]) >= rw) break;
                if (row_ptr(r)[cw] & cbit) {
                    swapped_in[r >> 6] |= (uint64_t{1} << (r & 63));
                    pivot_row(r, c);
                    const uint16_t tmp = piv_col[r];
                    piv_col[r]    = nonpiv_col[c];
                    nonpiv_col[c] = tmp;
                    break;
                }
            }
        }

        uint16_t sort_idx[96];
        sort_desc_abs(llr, n_act, sort_idx);
        int16_t  owner[96];
        uint16_t np_idx[96];
        BOBCAT_FEC_NOVEC_LOOP
        for (int j = 0; j < n_act; ++j) owner[j] = -1;
        for (int r = 0; r < k_act; ++r) owner[piv_col[r]] = static_cast<int16_t>(r);
        for (int c = 0; c < m; ++c)     np_idx[nonpiv_col[c]] = static_cast<uint16_t>(c);

        int cnt = 0, z = length;
        for (int j = 0; j < n_act && z > 0; ++j) {
            const int x = sort_idx[j];
            const int r = owner[x];
            if (r < 0) {
                if (cnt >= s_eff) continue;
                extra_slot[cnt] = np_idx[x];
                --z;
                index[z] = -1;
                label[z] = static_cast<uint16_t>(1u << cnt++);
            } else {
                --z;
                index[z] = static_cast<int16_t>(r);
            }
        }
        finalize_basis(llr);
    }

    __attribute__((noinline)) void order_one() noexcept {
        offer_cand(pivot_base_cost + np_metric(base_np), base_np, nullptr, 0);
        uint64_t np[2];
        for (int j = 0; j < length; ++j) {
            const int r = index[j];
            if (r < 0) continue;
            const int sc = pivot_base_cost + delta_cost[j];
            if (sc >= top.cut) continue;
            const uint64_t *rp = row_ptr(r);
            for (int w = 0; w < pw; ++w) np[w] = xor_u64_scalar(base_np[w], rp[w]);
            offer_cand(sc + np_metric(np), np, &r, 1);
        }
    }

    __attribute__((noinline)) void order_two(int width) noexcept {
        if (width > length) width = length;
#if BOBCAT_FEC_TU_ISA == 3
        if (pw == 1) {
            const uint64_t sgn0 = np_sign[0];
            for (int i = 0; i < width; ++i) {
                const int ri = index[i];
                if (ri < 0) continue;
                const uint64_t np1_0 = base_np[0] ^ mat_pool[ri];
                const uint64_t bm1_0 = np1_0 ^ sgn0;
                const int c1 = pivot_base_cost + delta_cost[i];
                int j = i + 1;
                for (; j + 4 <= width; j += 4) {
                    const __m128i v_rj32 = _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(index + j)));
                    const unsigned valid = static_cast<unsigned>(_mm_cmpgt_epi32_mask(v_rj32, _mm_set1_epi32(-1)));
                    if (!valid) continue;
                    const __m256i v_dc = _mm256_cvtepi16_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(delta_cost + j)));
                    const __m256i v_sc = _mm256_add_epi64(_mm256_set1_epi64x(c1), v_dc);
                    const unsigned lt_cut = static_cast<unsigned>(_mm256_cmplt_epi64_mask(v_sc, _mm256_set1_epi64x(top.cut)));
                    const unsigned pre = valid & lt_cut;
                    if (!pre) continue;
                    const __m256i v_rows = _mm256_mmask_i32gather_epi64(_mm256_setzero_si256(), static_cast<__mmask8>(pre), v_rj32,
                                                                        reinterpret_cast<const long long *>(mat_pool), 8);
                    const __m256i v_miss = _mm256_xor_si256(_mm256_set1_epi64x(static_cast<long long>(bm1_0)), v_rows);
                    __m256i acc = popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][6]))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][5])))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][4])))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][3])))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][2])))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][1])))));
                    acc = _mm256_add_epi64(_mm256_slli_epi64(acc, 1), popcnt64_avx256(_mm256_and_si256(v_miss, _mm256_set1_epi64x(static_cast<long long>(np_plane[0][0])))));
                    const __m256i v_tot = _mm256_add_epi64(v_sc, acc);
                    unsigned hit = pre & static_cast<unsigned>(_mm256_cmplt_epi64_mask(v_tot, _mm256_set1_epi64x(top.cut)));
                    if (hit) {
                        alignas(32) int64_t tots[4];
                        int64_t *tp = tots;
#if defined(__GNUC__) || defined(__clang__)
                        __asm__("" : "+r"(tp));
#endif
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(tp), v_tot);
                        while (hit) {
                            const int at = ctz32_nb(hit);
                            hit &= (hit - 1u);
                            const int rj = index[j + at];
                            const uint64_t np2_0 = np1_0 ^ mat_pool[rj];
                            const int flips[2] = {ri, rj};
                            offer_cand(static_cast<int>(tp[at]), &np2_0, flips, 2);
                        }
                    }
                }
                for (; j < width; ++j) {
                    const int rj = index[j];
                    if (rj < 0) continue;
                    const int sc = c1 + delta_cost[j];
                    if (sc >= top.cut) continue;
                    const uint64_t np2_0 = np1_0 ^ mat_pool[rj];
                    const int flips[2] = {ri, rj};
                    offer_cand(sc + np_metric_w<1>(&np2_0), &np2_0, flips, 2);
                }
            }
            return;
        }
#endif
        uint64_t np1[2], np2[2];
        for (int i = 0; i < width; ++i) {
            const int ri = index[i];
            if (ri < 0) continue;
            const uint64_t *rpi = row_ptr(ri);
            for (int w = 0; w < pw; ++w) np1[w] = xor_u64_scalar(base_np[w], rpi[w]);
            const int c1 = pivot_base_cost + delta_cost[i];
            for (int j = i + 1; j < width; ++j) {
                const int rj = index[j];
                if (rj < 0) continue;
                const int sc = c1 + delta_cost[j];
                if (sc >= top.cut) continue;
                const uint64_t *rpj = row_ptr(rj);
                for (int w = 0; w < pw; ++w) np2[w] = xor_u64_scalar(np1[w], rpj[w]);
                const int flips[2] = {ri, rj};
                offer_cand(sc + np_metric(np2), np2, flips, 2);
            }
        }
    }

    __attribute__((noinline)) void order_three(int width) noexcept {
        if (width > length) width = length;
        uint64_t np1[2], np2[2], np3[2];
        for (int i = 0; i < width; ++i) {
            const int ri = index[i];
            if (ri < 0) continue;
            const uint64_t *rpi = row_ptr(ri);
            for (int w = 0; w < pw; ++w) np1[w] = xor_u64_scalar(base_np[w], rpi[w]);
            const int c1 = pivot_base_cost + delta_cost[i];
            for (int j = i + 1; j < width; ++j) {
                const int rj = index[j];
                if (rj < 0) continue;
                const uint64_t *rpj = row_ptr(rj);
                for (int w = 0; w < pw; ++w) np2[w] = xor_u64_scalar(np1[w], rpj[w]);
                const int c2 = c1 + delta_cost[j];
                for (int l = j + 1; l < width; ++l) {
                    const int rl = index[l];
                    if (rl < 0) continue;
                    const int sc = c2 + delta_cost[l];
                    if (sc >= top.cut) continue;
                    const uint64_t *rpl = row_ptr(rl);
                    for (int w = 0; w < pw; ++w) np3[w] = xor_u64_scalar(np2[w], rpl[w]);
                    const int flips[3] = {ri, rj, rl};
                    offer_cand(sc + np_metric(np3), np3, flips, 3);
                }
            }
        }
    }

    inline void box_insert(int bucket, uint8_t i_idx) noexcept {
        const int z = ++box_size;
        outer_i[z] = i_idx;
        link[z] = head[bucket];
        head[bucket] = static_cast<uint16_t>(z);
    }

    template <int A>
    void box_add(int i) noexcept {
        const int h = label[i];
        const uint8_t ui = static_cast<uint8_t>(i);
        first[i] = static_cast<uint16_t>(box_size + 1);
        for (int j = 0; j < i; ++j) {
            const int h1 = h ^ label[j];
            if constexpr (A == 2) {
                box_insert(h1, ui);
            } else {
                for (int k_i = 0; k_i < j; ++k_i) {
                    const int h2 = h1 ^ label[k_i];
                    if constexpr (A == 3) {
                        box_insert(h2, ui);
                    } else {
                        for (int l_i = 0; l_i < k_i; ++l_i) box_insert(h2 ^ label[l_i], ui);
                    }
                }
            }
        }
        first[i + 1] = static_cast<uint16_t>(box_size + 1);
    }

    inline void xor_item(uint64_t *dst, int idx_j) const noexcept {
        const int r = index[idx_j];
        if (r >= 0) {
            const uint64_t *rp = row_ptr(r);
            for (int w = 0; w < pw; ++w) dst[w] = xor_u64_scalar(dst[w], rp[w]);
        }
    }

    template <int A>
    void box_hit(const uint64_t *right_np, int right_cost, const int *right_flips, int n_right, int h) noexcept {
        uint64_t np[2];
        int flips[8];
        for (int f = 0; f < n_right; ++f) flips[f] = right_flips[f];

        for (int z = head[h]; z != 0; z = link[z]) {
            if (--remaining < 0) return;
            const int i = outer_i[z];
            const int r = z - first[i];
            int sc = right_cost + delta_cost[i];
            if constexpr (A == 2) {
                sc += delta_cost[r];
                if (sc >= top.cut) continue;
                for (int w = 0; w < pw; ++w) np[w] = mov_u64_scalar(right_np[w]);
                xor_item(np, i); xor_item(np, r);
                flips[n_right] = index[i]; flips[n_right + 1] = index[r];
                offer_cand(sc + np_metric(np), np, flips, n_right + 2);
            } else if constexpr (A == 3) {
                const int j = kShortBinom.p2[r];
                const int k_i = r - ShortBinomInv::c2(j);
                sc += delta_cost[j] + delta_cost[k_i];
                if (sc >= top.cut) continue;
                for (int w = 0; w < pw; ++w) np[w] = mov_u64_scalar(right_np[w]);
                xor_item(np, i); xor_item(np, j); xor_item(np, k_i);
                flips[n_right] = index[i]; flips[n_right + 1] = index[j]; flips[n_right + 2] = index[k_i];
                offer_cand(sc + np_metric(np), np, flips, n_right + 3);
            } else if constexpr (A == 4) {
                const int j = kShortBinom.p3[r];
                const int rem = r - ShortBinomInv::c3(j);
                const int k_i = kShortBinom.p2[rem];
                const int l_i = rem - ShortBinomInv::c2(k_i);
                sc += delta_cost[j] + delta_cost[k_i] + delta_cost[l_i];
                if (sc >= top.cut) continue;
                for (int w = 0; w < pw; ++w) np[w] = mov_u64_scalar(right_np[w]);
                xor_item(np, i); xor_item(np, j); xor_item(np, k_i); xor_item(np, l_i);
                flips[n_right] = index[i]; flips[n_right + 1] = index[j];
                flips[n_right + 2] = index[k_i]; flips[n_right + 3] = index[l_i];
                offer_cand(sc + np_metric(np), np, flips, n_right + 4);
            }
        }
    }

    template <int A>
    __attribute__((noinline)) void box_pass(int left_width, int width, int max_right, int min_right, int max_hits) noexcept {
        remaining = max_hits;
        if (width > length) width = length;
        if (left_width > width) left_width = width;
        if (A == 2 && left_width > 88) left_width = 88;
        if (A == 3 && left_width > 29) left_width = 29;
        if (A == 4 && left_width > 18) left_width = 18;

        if constexpr (A == 2) {
            if (min_right == 0) {
                uint64_t np[2];
                for (int i = 0; i < 2 && i < width; ++i) {
                    for (int j = i + 1; j < width; ++j) {
                        if ((label[i] ^ label[j]) == target) {
                            const int sc = pivot_base_cost + delta_cost[i] + delta_cost[j];
                            if (sc >= top.cut) continue;
                            for (int w = 0; w < pw; ++w) np[w] = mov_u64_scalar(base_np[w]);
                            xor_item(np, i); xor_item(np, j);
                            const int flips[2] = {index[i], index[j]};
                            offer_cand(sc + np_metric(np), np, flips, 2);
                        }
                    }
                }
            }
        }

        int start_p = A - 1;
        uint64_t r_np[2], p_np[2], q_np[2];
        zero_bytes_novec(r_np, sizeof(r_np));
        zero_bytes_novec(p_np, sizeof(p_np));
        zero_bytes_novec(q_np, sizeof(q_np));
        while (start_p < left_width && (start_p + min_right) < width) {
            int end_p = start_p;
            box_size = 0;
            __builtin_memset(head, 0, sizeof(uint16_t) * (static_cast<size_t>(1u << s_eff) + 1u));
            bool full = false;

            for (int i = start_p + 1; i < width; ++i) {
                if (remaining < 0) return;
                const int u_idx = i - 1;
                const int cnt = (A == 2) ? u_idx : ((A == 3) ? ShortBinomInv::c2(u_idx) : ShortBinomInv::c3(u_idx));
                if (!full && u_idx < left_width) {
                    if (box_size + cnt <= CAP) { box_add<A>(u_idx); end_p = i; }
                    else full = true;
                }
                const int h = target ^ label[i];
                for (int w = 0; w < pw; ++w) r_np[w] = mov_u64_scalar(base_np[w]);
                xor_item(r_np, i);
                const int r_cost = pivot_base_cost + delta_cost[i];
                const int r_flips[1] = {index[i]};

                if (min_right <= 1 && head[h]) {
                    box_hit<A>(r_np, r_cost, r_flips, 1, h);
                    if (remaining < 0) return;
                }
                if (max_right <= 1) continue;

                for (int j = i + 1; j < width; ++j) {
                    const int h1 = h ^ label[j];
                    const bool need_p = (min_right <= 2 && head[h1]) || (max_right > 2) ||
                                        (A == 2 && !h1 && min_right == 0 && start_p == 1);
                    if (!need_p) continue;
                    for (int w = 0; w < pw; ++w) p_np[w] = mov_u64_scalar(r_np[w]);
                    xor_item(p_np, j);
                    const int p_cost = r_cost + delta_cost[j];
                    const int p_flips[2] = {index[i], index[j]};
                    if constexpr (A == 2) {
                        if (!h1 && min_right == 0 && start_p == 1 && p_cost < top.cut) {
                            offer_cand(p_cost + np_metric(p_np), p_np, p_flips, 2);
                        }
                    }
                    if (min_right <= 2 && head[h1]) {
                        box_hit<A>(p_np, p_cost, p_flips, 2, h1);
                        if (remaining < 0) return;
                    }
                    if (max_right <= 2) continue;
                    for (int k_i = j + 1; k_i < width; ++k_i) {
                        const int h2 = h1 ^ label[k_i];
                        if (head[h2]) {
                            for (int w = 0; w < pw; ++w) q_np[w] = mov_u64_scalar(p_np[w]);
                            xor_item(q_np, k_i);
                            const int q_cost = p_cost + delta_cost[k_i];
                            const int q_flips[3] = {index[i], index[j], index[k_i]};
                            box_hit<A>(q_np, q_cost, q_flips, 3, h2);
                            if (remaining < 0) return;
                        }
                    }
                }
            }
            if (end_p == start_p) break;
            start_p = end_p;
        }
    }

    void exact_gray_codebook_ml() noexcept {
        uint64_t np_cur[2];
        zero_bytes_novec(np_cur, sizeof(np_cur));
        for (int c = 0; c < m; ++c) nonpiv_col[c] = static_cast<uint16_t>(k_act + c);
        for (int w = 0; w < 2; ++w) {
            np_sign[w] = 0ULL;
            for (int b = 0; b < 8; ++b) np_plane[w][b] = 0ULL;
        }
        for (int c = 0; c < m; ++c) {
            const int acol = k_act + c;
            const uint64_t cbit = uint64_t{1} << (c & 63);
            const int cw = c >> 6;
            if ((sign_y[acol >> 6] >> (acol & 63)) & 1ULL) np_sign[cw] |= cbit;
            unsigned tmp = abs_y[acol];
            while (tmp) {
                np_plane[cw][ctz32_nb(tmp)] |= cbit;
                tmp &= (tmp - 1u);
            }
        }

        int sys_cost = 0;
        for (int i = 0; i < k_act; ++i) {
            if ((sign_y[i >> 6] >> (i & 63)) & 1ULL) sys_cost += static_cast<int>(abs_y[i]);
        }
        uint64_t u0 = pinned_u[0], u1 = pinned_u[1];
        top.offer(sys_cost + np_metric(np_cur), u0, u1);

        const uint32_t total = (uint32_t{1} << static_cast<unsigned>(k_act));
        uint32_t prev_gray = 0u;
        for (uint32_t step = 1u; step < total; ++step) {
            const uint32_t gray = step ^ (step >> 1u);
            const int flip_i    = ctz32_nb(gray ^ prev_gray);
            prev_gray = gray;

            const bool now_one = ((gray >> static_cast<unsigned>(flip_i)) & 1u) != 0u;
            const bool rx_neg  = ((sign_y[flip_i >> 6] >> (flip_i & 63)) & 1ULL) != 0ULL;
            const int w_i      = static_cast<int>(abs_y[flip_i]);
            if (now_one) sys_cost += (rx_neg ? -w_i : +w_i);
            else         sys_cost += (rx_neg ? +w_i : -w_i);

            np_cur[0] = xor_u64_scalar(np_cur[0], act_parity[flip_i][0]);
            np_cur[1] = xor_u64_scalar(np_cur[1], act_parity[flip_i][1]);

            const int ocol = act_orig_col[flip_i];
            if (ocol < 64) u0 ^= (uint64_t{1} << ocol);
            else           u1 ^= (uint64_t{1} << (ocol - 64));

            if (sys_cost < top.cut) {
                top.offer(sys_cost + np_metric(np_cur), u0, u1);
            }
        }
    }
};
static_assert(sizeof(EbchShortWorkspaceL1) <= 26624, "EbchShortWorkspaceL1 must fit in <= 26 KiB L1!");

// Zero-error clean-frame hard-syndrome fast-path (`~0.3-0.7 us` on `N = 16..96`):
// Extracts hard decision on the `k` systematic positions (honoring `known_mask`/`known_bits`),
// bails immediately on any zero-LLR erasure or parity mismatch against `r_words`.
BOBCAT_FEC_SCALAR_FN inline bool try_clean_hard_ebch(
    const wire::EbchShortCode &code,
    const int8_t *clean_rx,
    const uint64_t *known_mask,
    const uint64_t *known_bits,
    uint64_t u_out[2]) noexcept {
    uint64_t u0 = 0ULL, u1 = 0ULL;
    uint64_t p0 = 0ULL, p1 = 0ULL;
    const bool has_pins = (known_mask != nullptr && known_bits != nullptr);
    const uint64_t (*rw)[2] = code.r_words;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(rw));
#endif
    for (int i = 0; i < code.k; ++i) {
        bool b_val = false;
        if (has_pins && (((known_mask[i >> 6] >> (i & 63)) & 1ULL) != 0ULL)) {
            b_val = (((known_bits[i >> 6] >> (i & 63)) & 1ULL) != 0ULL);
        } else {
            const int v = static_cast<int>(clean_rx[code.sys_perm[i]]);
            if (v == 0) return false;
            b_val = (v < 0);
        }
        if (b_val) {
            if (i < 64) u0 |= (uint64_t{1} << i);
            else        u1 |= (uint64_t{1} << (i - 64));
            p0 ^= rw[i][0];
            p1 ^= rw[i][1];
        }
    }
    for (int c = 0; c < code.m; ++c) {
        const int vp = static_cast<int>(clean_rx[code.sys_perm[code.k + c]]);
        if (vp == 0) return false;
        const uint64_t pw = (c < 64) ? p0 : p1;
        const bool p_bit = (((pw >> (c & 63)) & 1ULL) != 0ULL);
        if ((vp < 0) != p_bit) return false;
    }
    u_out[0] = u0;
    u_out[1] = u1;
    return true;
}

} // namespace ebch_impl
