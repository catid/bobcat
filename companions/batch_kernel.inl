// SPDX-License-Identifier: BSD-3-Clause
#include "batch_impl.hpp"
#include "wire.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#if defined(__SSSE3__)
#include <immintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace {
using i8 = int8_t;
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
struct LeeThorpeInt4Lut {
    u8 q4_to_nib_pos[128]{};   // 0..127 -> 0..7 (positive nibbles); negative -> 15 - q4_to_nib_pos[-q]
    alignas(16) i8 lut_q4[16]{};  // 16-entry Q4 reconstruction LUT for vpshufb
    alignas(16) i8 lut_q3[16]{};  // 16-entry Q3 (half-step) reconstruction LUT for int8 SoA batch kernel!
    i8 cut[7]{};

    explicit LeeThorpeInt4Lut(double design_es_n0_db) {
        const double var = 0.5 * std::pow(10.0, -design_es_n0_db / 10.0);
        const double mu  = 16.0 / var;
        const double sd  = 16.0 / std::sqrt(var);
        auto tail = [&](double x) { return 0.5 * std::erfc(x / (sd * std::sqrt(2.0))); };

        double p0_pref[129]{}, p1_pref[129]{};
        for (int i = 0; i < 128; ++i) {
            const double lo = (i == 0) ? 0.0 : (double(i) - 0.5);
            const double hi = (i == 127) ? 1e9 : (double(i) + 0.5);
            const double p0 = tail(lo - mu) - tail(hi - mu);
            const double p1 = tail(lo + mu) - tail(hi + mu);
            p0_pref[i + 1] = p0_pref[i] + p0;
            p1_pref[i + 1] = p1_pref[i] + p1;
        }

        double dp[9][129]{};
        int pred[9][129]{};
        for (int b = 1; b <= 8; ++b) {
            for (int j = b; j <= 128; ++j) {
                dp[b][j] = -1.0;
                for (int i = b - 1; i < j; ++i) {
                    if (b == 1 && i != 0) continue;
                    const double a0 = p0_pref[j] - p0_pref[i];
                    const double a1 = p1_pref[j] - p1_pref[i];
                    const double tot = a0 + a1;
                    double gain = 0.0;
                    if (tot > 1e-300) {
                        if (a0 > 1e-300) gain += a0 * std::log2(2.0 * a0 / tot);
                        if (a1 > 1e-300) gain += a1 * std::log2(2.0 * a1 / tot);
                    }
                    if (dp[b - 1][i] + gain > dp[b][j]) {
                        dp[b][j] = dp[b - 1][i] + gain;
                        pred[b][j] = i;
                    }
                }
            }
        }
        int cur_j = 128;
        for (int b = 8; b >= 1; --b) {
            const int prev_i = pred[b][cur_j];
            const double a0 = std::max(p0_pref[cur_j] - p0_pref[prev_i], 1e-100);
            const double a1 = std::max(p1_pref[cur_j] - p1_pref[prev_i], 1e-100);
            const int q4_val = std::clamp(static_cast<int>(std::lround(8.0 * std::log(a0 / a1))), 1, 127);
            const int q3_val = std::clamp((q4_val + 1) >> 1, 1, 63);
            lut_q4[b - 1]  = static_cast<i8>(q4_val);
            lut_q4[16 - b] = static_cast<i8>(-q4_val);
            lut_q3[b - 1]  = static_cast<i8>(q3_val);
            lut_q3[16 - b] = static_cast<i8>(-q3_val);
            for (int m = prev_i; m < cur_j; ++m) q4_to_nib_pos[m] = static_cast<u8>(b - 1);
            if (b > 1) cut[b-2] = i8(prev_i-1);
            cur_j = prev_i;
        }
    }

    inline u8 encode_nibble(i8 q4, int idx) const noexcept {
        if (q4 > 0) return q4_to_nib_pos[int(q4)];
        if (q4 < 0) return static_cast<u8>(15u - q4_to_nib_pos[std::min(127, -int(q4))]);
        // Deterministic dither on exact 0 so symmetric 16-level code has zero DC bias!
        return (idx & 1) ? static_cast<u8>(15u - q4_to_nib_pos[0]) : q4_to_nib_pos[0];
    }

    void pack_nibbles(const i8 *llr_q4, int n, u8 *packed_out) const noexcept {
        int i = 0;
#if defined(__SSSE3__) || defined(__ARM_NEON)
        // Count the seven crossed boundaries. The comparison masks are
        // -1 for true. Treat zero as negative on odd positions only.
#if defined(__AVX512BW__)
        constexpr int width = 64;
#elif defined(__AVX2__)
        constexpr int width = 32;
#else
        constexpr int width = 16;
#endif
        using V = i8 __attribute__((vector_size(width)));
        using Pairs = u16 __attribute__((vector_size(width)));
        const V odd = (V)(Pairs{} + u16(0x0100));
        for (; i + width <= n; i += width) {
            V q;
            __builtin_memcpy(&q,llr_q4+i,width);
            V neg = q < odd;
            // Clamp before negation so -128 follows the scalar LUT.
            q = q == i8(-128) ? i8(-127) : q;
            V a = q < i8(0) ? -q : q;
            V bin{};
            for (int j = 0; j < 7; ++j) bin -= a > cut[j];
            V v = bin ^ (neg & i8(15));
            auto *dst = packed_out + i/2;
#if defined(__AVX512BW__)
            auto pairs = _mm512_maddubs_epi16((__m512i)v,_mm512_set1_epi16(0x1001));
            _mm256_storeu_si256((__m256i*)dst,_mm512_cvtepi16_epi8(pairs));
#elif defined(__AVX2__)
            auto pairs = _mm256_maddubs_epi16((__m256i)v,_mm256_set1_epi16(0x1001));
            _mm_storeu_si128((__m128i*)dst,_mm_packus_epi16(_mm256_castsi256_si128(pairs),
                                                           _mm256_extracti128_si256(pairs,1)));
#elif defined(__SSSE3__)
            auto pairs = _mm_maddubs_epi16((__m128i)v,_mm_set1_epi16(0x1001));
            _mm_storel_epi64((__m128i*)dst,_mm_packus_epi16(pairs,pairs));
#else
            auto pairs = vreinterpretq_u16_s8((int8x16_t)v);
            vst1_u8(dst,vmovn_u16(vorrq_u16(pairs,vshrq_n_u16(pairs,4))));
#endif
        }
#endif
        for (; i + 1 < n; i += 2) {
            packed_out[i >> 1] = static_cast<u8>(encode_nibble(llr_q4[i], i) | (encode_nibble(llr_q4[i + 1], i + 1) << 4));
        }
        if (i < n) packed_out[i >> 1] = encode_nibble(llr_q4[i], i);
    }

#if defined(__AVX2__)
    static inline __m256i unpack32(const u8 *src, const i8 *levels) {
        auto raw = _mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)src));
        auto pair = _mm256_or_si256(raw,_mm256_slli_epi16(raw,4));
        auto nib = _mm256_and_si256(pair,_mm256_set1_epi8(15));
        return _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)levels)),nib);
    }
#endif

    void unpack_nibbles_q4(const u8 *packed_in, int n, i8 *llr_out) const noexcept {
        int i = 0;
#if defined(__AVX512BW__) && defined(__AVX512VL__)
        const __m512i vlut = _mm512_broadcast_i32x4(_mm_load_si128(reinterpret_cast<const __m128i *>(lut_q4)));
        const __m512i mask15 = _mm512_set1_epi8(0x0F);
        for (; i + 64 <= n; i += 64) {
            // Load 32 packed bytes -> 64 nibbles -> 64 reconstructed Q4 bytes in 4 instructions!
            const __m256i raw32 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(packed_in + (i >> 1)));
            // Expand each 128b lane via 256b unpack so byte order stays strictly sequential!
            const __m256i lo_nib = _mm256_and_si256(raw32, _mm256_set1_epi8(0x0F));
            const __m256i hi_nib = _mm256_and_si256(_mm256_srli_epi16(raw32, 4), _mm256_set1_epi8(0x0F));
            const __m256i pair0 = _mm256_unpacklo_epi8(lo_nib, hi_nib);
            const __m256i pair1 = _mm256_unpackhi_epi8(lo_nib, hi_nib);
            // Re-order 64-bit chunks: unpacklo/hi within 128b lanes puts [0..7, 16..23] in pair0 and [8..15, 24..31] in pair1
            const __m256i ord_lo = _mm256_permute2x128_si256(pair0, pair1, 0x20);
            const __m256i ord_hi = _mm256_permute2x128_si256(pair0, pair1, 0x31);
            const __m512i nibs64 = _mm512_and_si512(_mm512_inserti64x4(_mm512_castsi256_si512(ord_lo), ord_hi, 1), mask15);
            const __m512i rec = _mm512_shuffle_epi8(vlut, nibs64);
            _mm512_storeu_si512(reinterpret_cast<__m512i *>(llr_out + i), rec);
        }
#endif
#if defined(__AVX2__)
        for (; i + 32 <= n; i += 32)
            _mm256_storeu_si256((__m256i*)(llr_out+i), unpack32(packed_in+i/2,lut_q4));
#elif defined(__ARM_NEON)
        for (; i + 32 <= n; i += 32) {
            auto raw = vld1q_u8(packed_in+i/2);
            auto lo = vandq_u8(raw,vdupq_n_u8(15)), hi = vshrq_n_u8(raw,4);
            vst1q_s8(llr_out+i,vqtbl1q_s8(vld1q_s8(lut_q4),vzip1q_u8(lo,hi)));
            vst1q_s8(llr_out+i+16,vqtbl1q_s8(vld1q_s8(lut_q4),vzip2q_u8(lo,hi)));
        }
#endif
        for (; i < n; ++i) {
            const u8 nib = (packed_in[i >> 1] >> ((i & 1) * 4)) & 0x0Fu;
            llr_out[i] = lut_q4[nib];
        }
    }
};

struct CompactInt4BatchSoA final : bobcat_batch_plan {
    int n, k, sub_w = 16;
    Wire g;
    LeeThorpeInt4Lut lut;
    int n_rows = 0, n_edges = 0;
    size_t max_degree = 0;
    std::vector<int> row_start{0}, edge_node;
    std::vector<u8> scratch, staged, fallback;
    static inline void transpose_8x8_u64(u64 x[8]) noexcept {
        auto swap_step = [&](int i, int j, int sh, u64 m) {
            const u64 t = ((x[i] >> sh) ^ x[j]) & m;
            x[j] ^= t;
            x[i] ^= (t << sh);
        };
        for (int i = 0; i < 8; i += 2) swap_step(i, i + 1, 8,  0x00FF00FF00FF00FFULL);
        for (int i = 0; i < 8; i += 4) {
            swap_step(i,     i + 2, 16, 0x0000FFFF0000FFFFULL);
            swap_step(i + 1, i + 3, 16, 0x0000FFFF0000FFFFULL);
        }
        for (int i = 0; i < 4; ++i) swap_step(i, i + 4, 32, 0x00000000FFFFFFFFULL);
    }

#if defined(__ARM_NEON)
    static inline uint8x16_t neon_expand_mask16(u16 m) noexcept {
        alignas(16) static constexpr u8 kBits[16] = {1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128};
        const uint8x16_t bmask = vld1q_u8(kBits);
        const uint8x16_t lo_hi = vcombine_u8(vdup_n_u8(u8(m & 0xFFu)), vdup_n_u8(u8(m >> 8)));
        return vtstq_u8(lo_hi, bmask);
    }
    static inline u16 neon_movemask_s8(int8x16_t v) noexcept {
        alignas(16) static constexpr u8 kBits[16] = {1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128};
        const uint8x16_t msb = vshrq_n_u8(vreinterpretq_u8_s8(v), 7);
        const uint8x16_t weighted = vmulq_u8(msb, vld1q_u8(kBits));
        return static_cast<u16>(vaddlv_u8(vget_low_u8(weighted)) | (vaddlv_u8(vget_high_u8(weighted)) << 8));
    }
#endif

    size_t compute_scratch_for_w(int w) const noexcept {
        const size_t sign_elem = (w == 64) ? sizeof(u64) : ((w == 32) ? sizeof(u32) : sizeof(u16));
        return ((std::max(size_t(n), g.input.size() * size_t(w))
               + size_t(n_rows) * size_t(w) * 3u
               + size_t(n_edges) * sign_elem
               + std::max(W_max_tile_bytes(), max_degree * size_t(w)) + 256u + 63u) & ~size_t(63u));
    }


    CompactInt4BatchSoA(int n_, int k_, double db)
        : n(n_), k(k_), g(n,k), lut(db) {
        for (size_t r = 1; r < g.row.size(); ++r) {
            for (int lane = 0; lane < g.z; ++lane) {
                for (int j = g.row[r-1]; j < g.row[r]; ++j) {
                    const auto e = g.edge[j];
                    int v = e.base + (e.shift + lane) % g.z;
                    if (g.input[v] != -2) edge_node.push_back(v);
                }
                auto degree = edge_node.size() - row_start.back();
                if (degree < 2 || degree > 255) throw std::logic_error("check degree");
                max_degree = std::max(max_degree,degree);
                row_start.push_back(int(edge_node.size()));
            }
        }
        n_rows = int(row_start.size()) - 1;
        n_edges = int(edge_node.size());
#if defined(__AVX512BW__) && defined(__AVX512VL__)
        for (int w : {64,32,16}) {
            if (compute_scratch_for_w(w) <= 5u*1024*1024) { sub_w = w; break; }
        }
#elif defined(__AVX2__)
        if (compute_scratch_for_w(32) <= 5u*1024*1024) sub_w = 32;
#endif
        scratch_bytes = compute_scratch_for_w(sub_w);
        if (!n_rows || scratch_bytes > 5u*1024*1024) throw std::logic_error("workspace");
        scratch.resize(scratch_bytes);
        staged.resize(sub_w * bobcat_packed_bytes(k));
        fallback.resize(63 + bobcat_scratch_bytes(n,k,BOBCAT_EFFORT_DEEP,0));
    }

    static constexpr size_t W_max_tile_bytes() noexcept { return 64u * 64u; }

    template <int W>
    using SubMaskT = std::conditional_t<W == 64, u64, std::conditional_t<W == 32, u32, u16>>;

    template <int W>
    bool syndrome_clear(const i8 *post) const noexcept {
        using V64S = i8 __attribute__((vector_size(64)));
        using V32S = i8 __attribute__((vector_size(32)));
        using V16S = i8 __attribute__((vector_size(16)));
        using VecT  = std::conditional_t<W == 64, V64S, std::conditional_t<W == 32, V32S, V16S>>;
        auto vload_s = [](const void *p) -> VecT { VecT v; __builtin_memcpy(&v, p, W); return v; };
        for (int r = 0; r < n_rows; ++r) {
            const int b0 = row_start[r], b1 = row_start[r + 1];
            VecT acc{};
            for (int e = b0; e < b1; ++e) {
                acc = acc ^ vload_s(post + size_t(edge_node[e]) * W);
            }
#if defined(__AVX512BW__) && defined(__AVX512VL__)
            SubMaskT<W> pm = 0;
            if constexpr (W == 64)      pm = _mm512_movepi8_mask((__m512i)(acc));
            else if constexpr (W == 32) pm = _mm256_movepi8_mask((__m256i)(acc));
            else                        pm = _mm_movepi8_mask((__m128i)(acc));
            if (pm != 0) return false;
#elif defined(__AVX2__)
            if constexpr (W == 32) {
                if (_mm256_movemask_epi8((__m256i)acc)) return false;
            } else if (_mm_movemask_epi8((__m128i)acc)) return false;
#elif defined(__SSSE3__)
            if (_mm_movemask_epi8((__m128i)acc)) return false;
#elif defined(__ARM_NEON)
            uint8x16_t msb_any = vdupq_n_u8(0);
            for (int q = 0; q < W / 16; ++q) {
                msb_any = vorrq_u8(msb_any, vshrq_n_u8(vld1q_u8(reinterpret_cast<const u8 *>(&acc) + q * 16), 7));
            }
            if (vmaxvq_u8(msb_any) != 0) return false;
#else
            bool row_bad = false;
            for (int l = 0; l < W; ++l) if (acc[l] < 0) row_bad = true;
            if (row_bad) return false;
#endif
        }
        return true;
    }

    template <int W>
    __attribute__((noinline)) void bp_kernel_only(
        i8 *post, u8 *cn_min1, u8 *cn_min2, u8 *cn_idx1,
        SubMaskT<W> *edge_sign,
        i8 *v_extr_buf) noexcept {
        using MaskT = SubMaskT<W>;
        using V64S = i8 __attribute__((vector_size(64)));
        using V64U = u8 __attribute__((vector_size(64)));
        using V32S = i8 __attribute__((vector_size(32)));
        using V32U = u8 __attribute__((vector_size(32)));
        using V16S = i8 __attribute__((vector_size(16)));
        using V16U = u8 __attribute__((vector_size(16)));
        using VecT  = std::conditional_t<W == 64, V64S, std::conditional_t<W == 32, V32S, V16S>>;
        using UVecT = std::conditional_t<W == 64, V64U, std::conditional_t<W == 32, V32U, V16U>>;


        const u8 beta_off = (100*k >= 78*n) ? 1u : 2u;
        const int max_iters = std::clamp(12 + (20*(n-k)+n)/(2*n), 12, 20);

        auto vload_s = [](const void *p) -> VecT  { VecT v;  __builtin_memcpy(&v, p, W); return v; };
        auto vload_u = [](const void *p) -> UVecT { UVecT v; __builtin_memcpy(&v, p, W); return v; };
        auto vstore_s = [](void *p, VecT v)  { __builtin_memcpy(p, &v, W); };
        auto vstore_u = [](void *p, UVecT v) { __builtin_memcpy(p, &v, W); };

#if defined(__AVX2__) && !defined(__AVX512BW__)
        auto load = [](const void *ptr) {
            if constexpr (W == 16)
                return _mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)ptr));
            else
                return _mm256_loadu_si256((const __m256i*)ptr);
        };
        auto signed_message = [&](UVecT magnitude, MaskT mask) {
            const auto index = _mm256_setr_epi64x(0,0x0101010101010101LL,
                0x0202020202020202LL,0x0303030303030303LL);
            auto signs = _mm256_shuffle_epi8(_mm256_set1_epi32(int(mask)),index);
            auto bits = _mm256_set1_epi64x(0x8040201008040201ULL);
            auto positive = _mm256_cmpeq_epi8(_mm256_and_si256(signs,bits),_mm256_setzero_si256());
            return _mm256_sub_epi8(positive,_mm256_xor_si256(load(&magnitude),positive));
        };
#endif
#if defined(__SSSE3__) && !defined(__AVX512BW__)
        auto signed16 = [](__m128i magnitude, unsigned mask) {
            auto index = _mm_set_epi64x(0x0101010101010101LL,0);
            auto signs = _mm_shuffle_epi8(_mm_cvtsi32_si128(mask),index);
            auto bits = _mm_set1_epi64x(0x8040201008040201ULL);
            auto positive = _mm_cmpeq_epi8(_mm_and_si128(signs,bits),_mm_setzero_si128());
            return _mm_sub_epi8(positive,_mm_xor_si128((__m128i)magnitude,positive));
        };
        auto clamp = [](__m128i x) {
            return _mm_sub_epi8(x,_mm_cmpeq_epi8(x,_mm_set1_epi8(-128)));
        };
#endif

        for (int it = 0; it < max_iters; ++it) {

            for (int r = 0; r < n_rows; ++r) {
                const int b0 = row_start[r], b1 = row_start[r + 1];
                const UVecT old_m1  = vload_u(cn_min1 + size_t(r) * W);
                const UVecT old_m2  = vload_u(cn_min2 + size_t(r) * W);
                const UVecT old_idx = vload_u(cn_idx1 + size_t(r) * W);

                UVecT new_m1 = UVecT{} + u8(28);
                UVecT new_m2 = UVecT{} + u8(28);
                UVecT new_idx = UVecT{};
                MaskT row_sign = 0;

                VecT *v_extr = reinterpret_cast<VecT *>(v_extr_buf);
                const int deg = b1 - b0;

                for (int j = 0; j < deg; ++j) {
                    const int e = b0 + j;
                    const int v = edge_node[e];
                    const VecT pv = vload_s(post + size_t(v) * W);
                    const UVecT j_vec = UVecT{} + u8(j);
                    const UVecT prev_mag = (old_idx == j_vec) ? old_m2 : old_m1;
                    const MaskT prev_s = edge_sign[e];

#if defined(__AVX512BW__) && defined(__AVX512VL__)
                    VecT prev_e, x;
                    UVecT ax, cand_m;
                    MaskT xs;
                    if constexpr (W == 64) {
                        __m512i pm = (__m512i)(prev_mag);
                        prev_e = (VecT)(_mm512_mask_sub_epi8(pm, prev_s, _mm512_setzero_si512(), pm));
                        __m512i xv = _mm512_max_epi8(_mm512_subs_epi8((__m512i)(pv), (__m512i)(prev_e)), _mm512_set1_epi8(-127));
                        x = (VecT)(xv);
                        ax = (UVecT)(_mm512_abs_epi8(xv));
                        xs = _mm512_movepi8_mask(xv);
                        cand_m = (UVecT)(_mm512_min_epu8(_mm512_subs_epu8((__m512i)(ax), _mm512_set1_epi8(beta_off)), _mm512_set1_epi8(28)));
                    } else if constexpr (W == 32) {
                        __m256i pm = (__m256i)(prev_mag);
                        prev_e = (VecT)(_mm256_mask_sub_epi8(pm, prev_s, _mm256_setzero_si256(), pm));
                        __m256i xv = _mm256_max_epi8(_mm256_subs_epi8((__m256i)(pv), (__m256i)(prev_e)), _mm256_set1_epi8(-127));
                        x = (VecT)(xv);
                        ax = (UVecT)(_mm256_abs_epi8(xv));
                        xs = _mm256_movepi8_mask(xv);
                        cand_m = (UVecT)(_mm256_min_epu8(_mm256_subs_epu8((__m256i)(ax), _mm256_set1_epi8(beta_off)), _mm256_set1_epi8(28)));
                    } else {
                        __m128i pm = (__m128i)(prev_mag);
                        prev_e = (VecT)(_mm_mask_sub_epi8(pm, prev_s, _mm_setzero_si128(), pm));
                        __m128i xv = _mm_max_epi8(_mm_subs_epi8((__m128i)(pv), (__m128i)(prev_e)), _mm_set1_epi8(-127));
                        x = (VecT)(xv);
                        ax = (UVecT)(_mm_abs_epi8(xv));
                        xs = _mm_movepi8_mask(xv);
                        cand_m = (UVecT)(_mm_min_epu8(_mm_subs_epu8((__m128i)(ax), _mm_set1_epi8(beta_off)), _mm_set1_epi8(28)));
                    }
                    v_extr[j] = x;
                    edge_sign[e] = xs;
                    row_sign ^= xs;
#elif defined(__SSSE3__)
                    UVecT cand_m;
#if defined(__AVX2__)
                    if constexpr (W == 32) {
                        auto x = _mm256_max_epi8(_mm256_subs_epi8(load(&pv),signed_message(prev_mag,prev_s)),
                                                 _mm256_set1_epi8(-127));
                        __builtin_memcpy(&v_extr[j],&x,W);
                        MaskT xs = MaskT(_mm256_movemask_epi8(x));
                        edge_sign[e] = xs;
                        row_sign ^= xs;
                        auto m = _mm256_min_epu8(_mm256_subs_epu8(_mm256_abs_epi8(x),_mm256_set1_epi8(beta_off)),
                                                 _mm256_set1_epi8(28));
                        __builtin_memcpy(&cand_m,&m,W);
                    } else
#endif
                    {
                        auto x = clamp(_mm_subs_epi8((__m128i)pv,signed16((__m128i)prev_mag,prev_s)));
                        v_extr[j] = (VecT)x;
                        MaskT xs = _mm_movemask_epi8(x);
                        edge_sign[e] = xs;
                        row_sign ^= xs;
                        cand_m = (UVecT)_mm_min_epu8(_mm_subs_epu8(_mm_abs_epi8(x),_mm_set1_epi8(beta_off)),
                                                           _mm_set1_epi8(28));
                    }
#elif defined(__ARM_NEON)
                    VecT x{};
                    UVecT cand_m{};
                    MaskT xs = 0;
                    const int8x16_t vmin127 = vdupq_n_s8(-127);
                    const uint8x16_t vboff = vdupq_n_u8(beta_off), v28 = vdupq_n_u8(28);
                    for (int q = 0; q < W / 16; ++q) {
                        const u16 m16 = static_cast<u16>((u64(prev_s) >> (q * 16)) & 0xFFFFu);
                        const uint8x16_t sm = neon_expand_mask16(m16);
                        const int8x16_t pm = vreinterpretq_s8_u8(vld1q_u8(reinterpret_cast<const u8 *>(&prev_mag) + q * 16));
                        const int8x16_t pe = vbslq_s8(sm, vnegq_s8(pm), pm);
                        const int8x16_t pvv = vld1q_s8(reinterpret_cast<const i8 *>(&pv) + q * 16);
                        const int8x16_t xv = vmaxq_s8(vqsubq_s8(pvv, pe), vmin127);
                        vst1q_s8(reinterpret_cast<i8 *>(&x) + q * 16, xv);
                        const uint8x16_t axv = vreinterpretq_u8_s8(vabsq_s8(xv));
                        vst1q_u8(reinterpret_cast<u8 *>(&cand_m) + q * 16, vminq_u8(vqsubq_u8(axv, vboff), v28));
                        xs |= static_cast<MaskT>(u64(neon_movemask_s8(xv)) << (q * 16));
                    }
                    v_extr[j] = x;
                    edge_sign[e] = xs;
                    row_sign ^= xs;
#else
                    VecT x{};
                    UVecT cand_m{};
                    MaskT xs = 0;
                    for (int l = 0; l < W; ++l) {
                        int pe = ((prev_s >> l) & 1) ? -int(prev_mag[l]) : int(prev_mag[l]);
                        int xv = std::clamp(int(pv[l]) - pe, -127, 127);
                        x[l] = i8(xv);
                        int ax = std::abs(xv);
                        if (xv < 0) xs |= (MaskT(1) << l);
                        cand_m[l] = u8(std::min(28, std::max(0, ax - int(beta_off))));
                    }
                    v_extr[j] = x;
                    edge_sign[e] = xs;
                    row_sign ^= xs;
#endif
                    const auto lt1 = (cand_m < new_m1);
                    new_m2 = lt1 ? new_m1 : ((cand_m < new_m2) ? cand_m : new_m2);
                    new_idx = lt1 ? j_vec : new_idx;
                    new_m1 = lt1 ? cand_m : new_m1;
                }


                vstore_u(cn_min1 + size_t(r) * W, new_m1);
                vstore_u(cn_min2 + size_t(r) * W, new_m2);
                vstore_u(cn_idx1 + size_t(r) * W, new_idx);

                for (int j = 0; j < deg; ++j) {
                    const int e = b0 + j;
                    const int v = edge_node[e];
                    const UVecT j_vec = UVecT{} + u8(j);
                    const UVecT mag = (new_idx == j_vec) ? new_m2 : new_m1;
                    const MaskT es = row_sign ^ edge_sign[e];
                    edge_sign[e] = es;

#if defined(__AVX512BW__) && defined(__AVX512VL__)
                    VecT np;
                    if constexpr (W == 64) {
                        __m512i mv = (__m512i)(mag);
                        __m512i ev = _mm512_mask_sub_epi8(mv, es, _mm512_setzero_si512(), mv);
                        np = (VecT)(_mm512_max_epi8(_mm512_adds_epi8((__m512i)(v_extr[j]), ev), _mm512_set1_epi8(-127)));
                    } else if constexpr (W == 32) {
                        __m256i mv = (__m256i)(mag);
                        __m256i ev = _mm256_mask_sub_epi8(mv, es, _mm256_setzero_si256(), mv);
                        np = (VecT)(_mm256_max_epi8(_mm256_adds_epi8((__m256i)(v_extr[j]), ev), _mm256_set1_epi8(-127)));
                    } else {
                        __m128i mv = (__m128i)(mag);
                        __m128i ev = _mm_mask_sub_epi8(mv, es, _mm_setzero_si128(), mv);
                        np = (VecT)(_mm_max_epi8(_mm_adds_epi8((__m128i)(v_extr[j]), ev), _mm_set1_epi8(-127)));
                    }
#elif defined(__SSSE3__)
                    VecT np;
#if defined(__AVX2__)
                    if constexpr (W == 32) {
                        auto x = _mm256_max_epi8(_mm256_adds_epi8(load(&v_extr[j]),signed_message(mag,es)),
                                                 _mm256_set1_epi8(-127));
                        __builtin_memcpy(&np,&x,W);
                    } else
#endif
                    {
                        np = (VecT)clamp(_mm_adds_epi8((__m128i)v_extr[j],signed16((__m128i)mag,es)));
                    }
#elif defined(__ARM_NEON)
                    VecT np{};
                    const int8x16_t vmin127 = vdupq_n_s8(-127);
                    for (int q = 0; q < W / 16; ++q) {
                        const u16 m16 = static_cast<u16>((u64(es) >> (q * 16)) & 0xFFFFu);
                        const uint8x16_t sm = neon_expand_mask16(m16);
                        const int8x16_t mv = vreinterpretq_s8_u8(vld1q_u8(reinterpret_cast<const u8 *>(&mag) + q * 16));
                        const int8x16_t ev = vbslq_s8(sm, vnegq_s8(mv), mv);
                        const int8x16_t xv = vld1q_s8(reinterpret_cast<const i8 *>(&v_extr[j]) + q * 16);
                        vst1q_s8(reinterpret_cast<i8 *>(&np) + q * 16, vmaxq_s8(vqaddq_s8(xv, ev), vmin127));
                    }
#else
                    VecT np{};
                    for (int l = 0; l < W; ++l) {
                        int ev = ((es >> l) & 1) ? -int(mag[l]) : int(mag[l]);
                        np[l] = i8(std::clamp(int(v_extr[j][l]) + ev, -127, 127));
                    }
#endif
                    vstore_s(post + size_t(v) * W, np);
                }
            }
            if (syndrome_clear<W>(post)) break;
        }
    }


    template <int W>
    void decode_subbatch(const u8 *packed_nib_aos, u8 *messages_out_aos) {
        static_assert(W == 64 || W == 32 || W == 16);
        using MaskT = SubMaskT<W>;
        const int packed_stride = (n + 1) >> 1;
        const int kb = bobcat_packed_bytes(k);

        i8 *post    = reinterpret_cast<i8 *>(scratch.data());
        u8 *cn_min1 = reinterpret_cast<u8 *>(post + size_t(g.input.size()) * W);
        u8 *cn_min2 = cn_min1 + size_t(n_rows) * W;
        u8 *cn_idx1 = cn_min2 + size_t(n_rows) * W;
        MaskT *edge_sign = reinterpret_cast<MaskT *>(
            (reinterpret_cast<uintptr_t>(cn_idx1 + size_t(n_rows) * W) + 63u) & ~uintptr_t(63u));
        i8 *tile_flat = reinterpret_cast<i8 *>(
            (reinterpret_cast<uintptr_t>(edge_sign + size_t(n_edges)) + 63u) & ~uintptr_t(63u));
        // The 64-byte aligned transpose tile is dead before BP starts.
        i8 *v_extr_buf = tile_flat;

        // Initialize punctured variables too. In the compact input layout
        // repeated symbols use the last transmitted sample.
        std::memset(post, 0, g.input.size() * W);

        for (int base_i = 0; base_i < n; base_i += 64) {
            const int blk = std::min(64, n - base_i);
            for (int f = 0; f < W; ++f) {
                const u8 *src_p = packed_nib_aos + size_t(f) * size_t(packed_stride) + (base_i >> 1);
                i8 *tf = tile_flat + f * 64;
#if defined(__AVX512BW__) && defined(__AVX512VL__)
                if (blk == 64) {
                    const __m512i vlut = _mm512_broadcast_i32x4(_mm_load_si128(reinterpret_cast<const __m128i *>(lut.lut_q3)));
                    const __m256i raw32 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src_p));
                    const __m256i lo = _mm256_and_si256(raw32, _mm256_set1_epi8(0x0F));
                    const __m256i hi = _mm256_and_si256(_mm256_srli_epi16(raw32, 4), _mm256_set1_epi8(0x0F));
                    const __m256i p0 = _mm256_unpacklo_epi8(lo, hi);
                    const __m256i p1 = _mm256_unpackhi_epi8(lo, hi);
                    const __m256i o0 = _mm256_permute2x128_si256(p0, p1, 0x20);
                    const __m256i o1 = _mm256_permute2x128_si256(p0, p1, 0x31);
                    const __m512i nibs = _mm512_inserti64x4(_mm512_castsi256_si512(o0), o1, 1);
                    _mm512_storeu_si512(reinterpret_cast<__m512i *>(tf), _mm512_shuffle_epi8(vlut, nibs));
                    continue;
                }
#elif defined(__AVX2__)
                if (blk == 64) {
                    _mm256_storeu_si256((__m256i*)tf,lut.unpack32(src_p,lut.lut_q3));
                    _mm256_storeu_si256((__m256i*)(tf+32),lut.unpack32(src_p+16,lut.lut_q3));
                    continue;
                }
#elif defined(__ARM_NEON)
                if (blk == 64) {
                    const int8x16_t vlut = vld1q_s8(lut.lut_q3);
                    const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
                    for (int h = 0; h < 2; ++h) {
                        const uint8x16_t raw = vld1q_u8(src_p + h * 16);
                        const uint8x16_t lo = vandq_u8(raw, m0f);
                        const uint8x16_t hi = vshrq_n_u8(raw, 4);
                        vst1q_s8(tf + h * 32 + 0,  vqtbl1q_s8(vlut, vzip1q_u8(lo, hi)));
                        vst1q_s8(tf + h * 32 + 16, vqtbl1q_s8(vlut, vzip2q_u8(lo, hi)));
                    }
                    continue;
                }
#endif
                for (int c = 0; c < blk; ++c) {
                    const int idx = base_i + c;
                    const u8 nib = (packed_nib_aos[size_t(f) * size_t(packed_stride) + (idx >> 1)] >> ((idx & 1) * 4)) & 0x0Fu;
                    tf[c] = lut.lut_q3[nib];
                }
            }
            if (blk == 64) {
                for (int c0 = 0; c0 < 64; c0 += 8) {
                    for (int f0 = 0; f0 < W; f0 += 8) {
                        u64 blk8[8];
                        for (int r = 0; r < 8; ++r) {
                            __builtin_memcpy(&blk8[r], tile_flat + (f0 + r) * 64 + c0, 8);
                        }
                        transpose_8x8_u64(blk8);
                        for (int r = 0; r < 8; ++r) {
                            __builtin_memcpy(post + size_t(g.tx[base_i + c0 + r]) * W + f0, &blk8[r], 8);
                        }
                    }
                }
            } else {
                for (int c = 0; c < blk; ++c) {
                    i8 *dst = post + size_t(g.tx[base_i + c]) * W;
                    for (int f = 0; f < W; ++f) dst[f] = tile_flat[f * 64 + c];
                }
            }
        }

        // Rates graphs have punctured variables. Only test the initial
        // syndrome when every variable is observed. Verification below
        // still gates each staged message.
        if (g.K || !syndrome_clear<W>(post)) {
            std::memset(cn_min1, 0, size_t(n_rows) * W * 3u);
            std::memset(edge_sign, 0, size_t(n_edges) * sizeof(MaskT));
            bp_kernel_only<W>(post, cn_min1, cn_min2, cn_idx1, edge_sign, v_extr_buf);
        }

        // Extract the candidate messages by transposing eight sign masks.

        const int full_bytes = k >> 3;
        for (int jb = 0; jb < full_bytes; ++jb) {
            MaskT sm[8];
            for (int b = 0; b < 8; ++b) {
                const i8 *p_row = post + size_t(g.info[jb * 8 + b]) * W;
#if defined(__AVX512BW__) && defined(__AVX512VL__)
                if constexpr (W == 64)      sm[b] = _mm512_movepi8_mask(_mm512_loadu_si512(reinterpret_cast<const __m512i *>(p_row)));
                else if constexpr (W == 32) sm[b] = _mm256_movepi8_mask(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(p_row)));
                else                        sm[b] = _mm_movepi8_mask(_mm_loadu_si128(reinterpret_cast<const __m128i *>(p_row)));
#elif defined(__AVX2__)
                if constexpr (W == 32) sm[b] = _mm256_movemask_epi8(_mm256_loadu_si256((const __m256i*)p_row));
                else sm[b] = _mm_movemask_epi8(_mm_loadu_si128((const __m128i*)p_row));
#elif defined(__SSSE3__)
                sm[b] = _mm_movemask_epi8(_mm_loadu_si128((const __m128i*)p_row));
#elif defined(__ARM_NEON)
                MaskT m = 0;
                for (int q = 0; q < W / 16; ++q) {
                    m |= static_cast<MaskT>(u64(neon_movemask_s8(vld1q_s8(p_row + q * 16))) << (q * 16));
                }
                sm[b] = m;
#else
                MaskT m = 0;
                for (int l = 0; l < W; ++l) if (p_row[l] < 0) m |= (MaskT(1) << l);
                sm[b] = m;
#endif
            }
            for (int f0 = 0; f0 < W; f0 += 8) {
                u64 w8 = 0;
                for (int b = 0; b < 8; ++b) {
                    w8 |= (u64((sm[b] >> f0) & 0xFFu) << (b * 8));
                }
                u64 t = (w8 ^ (w8 >> 7)) & 0x00AA00AA00AA00AAULL;
                w8 = w8 ^ t ^ (t << 7);
                t = (w8 ^ (w8 >> 14)) & 0x0000CCCC0000CCCCULL;
                w8 = w8 ^ t ^ (t << 14);
                t = (w8 ^ (w8 >> 28)) & 0x00000000F0F0F0F0ULL;
                w8 = w8 ^ t ^ (t << 28);
                for (int r = 0; r < 8; ++r) {
                    messages_out_aos[size_t(f0 + r) * size_t(kb) + size_t(jb)] = static_cast<u8>((w8 >> (r * 8)) & 0xFFu);
                }
            }
        }
        if ((k & 7) != 0) {
            for (int f = 0; f < W; ++f) messages_out_aos[size_t(f) * size_t(kb) + size_t(full_bytes)] = 0;
            for (int j = full_bytes * 8; j < k; ++j) {
                const i8 *p_row = post + size_t(g.info[j]) * W;
                const u8 bit_m = static_cast<u8>(1u << (j & 7));
                for (int f = 0; f < W; ++f) {
                    if (p_row[f] < 0) messages_out_aos[size_t(f) * size_t(kb) + size_t(full_bytes)] |= bit_m;
                }
            }
        }
    }

    void pack(const i8 *llr, u8 *packed) const override {
        lut.pack_nibbles(llr,n,packed);
    }

    void decode(const u8 *packed, bobcat_batch_verify verify, void *ctx,
                bool retry, u8 *out, u8 *accepted) override {
        const size_t kb = bobcat_packed_bytes(k);
        const size_t stride = (n+1)/2;
        struct Gate {
            bobcat_batch_verify verify;
            void *ctx;
            unsigned frame;
            const u8 *rejected;
        };
        auto opts = bobcat_decode_opts_default();
        opts.verify_cb = [](const u8 *m, uint32_t bits, void *v) {
            const auto &g = *static_cast<Gate *>(v);
            return std::memcmp(g.rejected,m,bobcat_packed_bytes(bits)) != 0 &&
                   g.verify(m,bits,g.frame,g.ctx);
        };
        for (int start = 0; start < 64; start += sub_w) {
            const u8 *src = packed + stride*start;
#if defined(__AVX512BW__) && defined(__AVX512VL__)
            if (sub_w == 64) decode_subbatch<64>(src,staged.data());
            else
#endif
#if defined(__AVX2__)
            if (sub_w == 32) decode_subbatch<32>(src,staged.data());
            else
#endif
                decode_subbatch<16>(src,staged.data());
            for (int i = 0; i < sub_w; ++i) {
                unsigned f = start+i;
                const auto *candidate = staged.data()+kb*i;
                accepted[f] = 0;
                if (verify(candidate,k,f,ctx)) {
                    std::memcpy(out+kb*f,candidate,kb);
                    accepted[f] = 1;
                } else if (retry) {
                    Gate gate{verify,ctx,f,candidate};
                    opts.verify_ctx = &gate;
                    // The completed tile no longer needs the BP workspace.
                    auto *llr = reinterpret_cast<i8 *>(scratch.data());
                    lut.unpack_nibbles_q4(src+stride*i,n,llr);
                    void *buf = reinterpret_cast<void *>((uintptr_t(fallback.data())+63) & ~uintptr_t(63));
                    if (bobcat_decode_soft(n,k,llr,&opts,buf,fallback.size()-63,out+kb*f,nullptr)==BOBCAT_OK)
                        accepted[f] = 2;
                }
            }
        }
    }
};
}
