// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Theorem (Tight Active-Coordinate Bound):
//   Let 0 <= d_0 <= d_1 <= ... <= d_{U-1} be the flip costs of the U unconstrained
//   coordinates of an SPC codeword of length n (parity S in {0,1}).
//   Any parity-valid subset F containing a coordinate of rank r >= L is weakly
//   dominated by L distinct parity-valid subsets within {0, ..., L-1}:
//     - S = 1: {0}, {1}, ..., {L-1} each have cost d_a <= d_r <= cost(F).
//     - S = 0: {} (cost 0) and {0,1}, ..., {0,L-1} (cost d_0 + d_a <= d_b + d_r <= cost(F)).
//   Hence the exact global top-L (L <= 64) SPC codewords depend ONLY on the
//   M = min(U, L) <= 64 weakest unconstrained coordinates, and every candidate
//   flip-set fits in a single uint64_t mask.
//

namespace spc_list {
using namespace ::bobcat::fec_detail::v2short;
#if BOBCAT_MAX_BLOCK > 256
static inline uint32_t modinv_u32(uint32_t a, uint32_t m) noexcept {
    if (m <= 1u) return 0u;
    if ((m & (m - 1u)) == 0u) {
        uint32_t inv = a;
        inv *= 2u - a * inv;
        inv *= 2u - a * inv;
        inv *= 2u - a * inv;
        return inv & (m - 1u);
    }
    int32_t t = 0, nt = 1;
    int32_t r = int32_t(m), nr = int32_t(a);
    while (nr != 0) {
        int32_t q = r / nr;
        int32_t tmp = t - q * nt; t = nt; nt = tmp;
        tmp = r - q * nr; r = nr; nr = tmp;
    }
    if (t < 0) t += int32_t(m);
    return uint32_t(t);
}

static inline uint8_t clamp_abs_i8(int8_t v) noexcept {
    int x = int(v);
    if (x < 0) return (x == -128) ? uint8_t(127) : uint8_t(-x);
    return uint8_t(x);
}

static inline void maxheap_sift_down(uint32_t *h, int len, int idx, uint32_t val) noexcept {
    for (;;) {
        int c = idx * 2 + 1;
        if (c >= len) break;
        if (c + 1 < len && h[c + 1] > h[c]) ++c;
        if (h[c] <= val) break;
        h[idx] = h[c];
        idx = c;
    }
    h[idx] = val;
}

static inline void maxheap_build(uint32_t *h, int len) noexcept {
    for (int i = len / 2 - 1; i >= 0; --i) {
        maxheap_sift_down(h, len, i, h[i]);
    }
}

static inline void maxheap_sort_asc(uint32_t *h, int len) noexcept {
    for (int end = len - 1; end > 0; --end) {
        uint32_t top = h[0];
        uint32_t last = h[end];
        h[end] = top;
        maxheap_sift_down(h, end, 0, last);
    }
}

// Extract the exact M = min(n, L) weakest wire positions sorted ascending by
// key = (clamped_|q[j]| << 16) | j.
// Cross-ISA bit-exact across AVX-512, AVX2, SSSE3, NEON (ARMv8.0-A), WASM SIMD128, Scalar.
static __attribute__((noinline)) int select_top_weak_soft(
    const int8_t *q, int n, int L, uint32_t *heap) noexcept {
    const int M = (n < L) ? n : L;
    for (int j = 0; j < M; ++j) {
        heap[j] = (uint32_t(clamp_abs_i8(q[j])) << 16) | uint32_t(j);
    }
    maxheap_build(heap, M);
    if (M == n) {
        maxheap_sort_asc(heap, M);
        return M;
    }

    uint32_t thresh = heap[0] >> 16;
    if (thresh == 0u) {
        maxheap_sort_asc(heap, M);
        return M;
    }

    int j = M;

#if defined(__AVX512BW__)
    {
        const __m512i v127 = _mm512_set1_epi8(127);
        __m512i v_th = _mm512_set1_epi8(int8_t(thresh));
        for (; j + 64 <= n; j += 64) {
            __m512i x = _mm512_loadu_si512(reinterpret_cast<const void *>(q + j));
            __m512i mag = _mm512_min_epu8(_mm512_abs_epi8(x), v127);
            uint64_t mask = _mm512_cmplt_epu8_mask(mag, v_th);
            if (__builtin_expect(mask != 0ULL, 0)) {
                do {
                    uint32_t lane = ctz64(mask);
                    mask &= mask - 1ULL;
                    uint32_t c = clamp_abs_i8(q[j + int(lane)]);
                    if (c < thresh) {
                        maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(j + int(lane)));
                        uint32_t nt = heap[0] >> 16;
                        if (nt != thresh) {
                            thresh = nt;
                            if (thresh == 0u) goto done_scan;
                            v_th = _mm512_set1_epi8(int8_t(thresh));
                        }
                    }
                } while (mask != 0ULL);
            }
        }
    }
#elif defined(__AVX2__)
    {
        const __m256i v127 = _mm256_set1_epi8(127);
        __m256i v_th = _mm256_set1_epi8(int8_t(thresh));
        for (; j + 32 <= n; j += 32) {
            __m256i x = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(q + j));
            __m256i mag = _mm256_min_epu8(_mm256_abs_epi8(x), v127);
            // Both v_th and mag are in [0, 127], so signed cmpgt(v_th, mag) == (mag < v_th).
            uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpgt_epi8(v_th, mag)));
            if (__builtin_expect(mask != 0u, 0)) {
                do {
                    uint32_t lane = ctz32(mask);
                    mask &= mask - 1u;
                    uint32_t c = clamp_abs_i8(q[j + int(lane)]);
                    if (c < thresh) {
                        maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(j + int(lane)));
                        uint32_t nt = heap[0] >> 16;
                        if (nt != thresh) {
                            thresh = nt;
                            if (thresh == 0u) goto done_scan;
                            v_th = _mm256_set1_epi8(int8_t(thresh));
                        }
                    }
                } while (mask != 0u);
            }
        }
    }
#elif defined(__ARM_NEON)
    {
        auto process_16 = [&](uint8x16_t a, int base) -> bool {
            if (vminvq_u8(a) >= thresh) return false;
            uint8x16_t lt = vcltq_u8(a, vdupq_n_u8(uint8_t(thresh)));
            const uint8x16_t w = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            uint8x16_t p = vpaddq_u8(vandq_u8(lt, w), vandq_u8(lt, w));
            p = vpaddq_u8(p, p);
            uint32_t mask = vgetq_lane_u16(vreinterpretq_u16_u8(vpaddq_u8(p, p)), 0);
            while (mask != 0u) {
                uint32_t lane = ctz32(mask);
                mask &= mask - 1u;
                uint32_t c = clamp_abs_i8(q[base + int(lane)]);
                if (c < thresh) {
                    maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(base + int(lane)));
                    thresh = heap[0] >> 16;
                    if (thresh == 0u) return true;
                }
            }
            return false;
        };
        for (; j + 64 <= n; j += 64) {
            uint8x16_t a0 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j)));
            uint8x16_t a1 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 16)));
            uint8x16_t a2 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 32)));
            uint8x16_t a3 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 48)));
            uint8x16_t mn = vminq_u8(vminq_u8(a0, a1), vminq_u8(a2, a3));
            if (__builtin_expect(vminvq_u8(mn) < thresh, 0)) {
                if (process_16(a0, j)) goto done_scan;
                if (process_16(a1, j + 16)) goto done_scan;
                if (process_16(a2, j + 32)) goto done_scan;
                if (process_16(a3, j + 48)) goto done_scan;
            }
        }
        for (; j + 16 <= n; j += 16) {
            uint8x16_t a0 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j)));
            if (__builtin_expect(vminvq_u8(a0) < thresh, 0)) {
                if (process_16(a0, j)) goto done_scan;
            }
        }
    }
#elif defined(__wasm_simd128__)
    {
        const v128_t v127 = wasm_i8x16_splat(127);
        v128_t v_th = wasm_i8x16_splat(int8_t(thresh));
        auto process_16 = [&](v128_t a, int base) -> bool {
            uint32_t mask = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_u8x16_lt(a, v_th)));
            while (mask != 0u) {
                uint32_t lane = ctz32(mask);
                mask &= mask - 1u;
                uint32_t c = clamp_abs_i8(q[base + int(lane)]);
                if (c < thresh) {
                    maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(base + int(lane)));
                    uint32_t nt = heap[0] >> 16;
                    if (nt != thresh) {
                        thresh = nt;
                        if (thresh == 0u) return true;
                        v_th = wasm_i8x16_splat(int8_t(thresh));
                    }
                }
            }
            return false;
        };
        for (; j + 64 <= n; j += 64) {
            v128_t a0 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j)), v127);
            v128_t a1 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 16)), v127);
            v128_t a2 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 32)), v127);
            v128_t a3 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 48)), v127);
            v128_t mn = wasm_u8x16_min(wasm_u8x16_min(a0, a1), wasm_u8x16_min(a2, a3));
            if (__builtin_expect(wasm_v128_any_true(wasm_u8x16_lt(mn, v_th)), 0)) {
                if (process_16(a0, j)) goto done_scan;
                if (process_16(a1, j + 16)) goto done_scan;
                if (process_16(a2, j + 32)) goto done_scan;
                if (process_16(a3, j + 48)) goto done_scan;
            }
        }
        for (; j + 16 <= n; j += 16) {
            v128_t a0 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j)), v127);
            if (__builtin_expect(wasm_v128_any_true(wasm_u8x16_lt(a0, v_th)), 0)) {
                if (process_16(a0, j)) goto done_scan;
            }
        }
    }
#elif defined(__SSSE3__)
    {
        const __m128i v127 = _mm_set1_epi8(127);
        __m128i v_th = _mm_set1_epi8(int8_t(thresh));
        for (; j + 16 <= n; j += 16) {
            __m128i x = _mm_loadu_si128(reinterpret_cast<const __m128i *>(q + j));
            __m128i mag = _mm_min_epu8(_mm_abs_epi8(x), v127);
            uint32_t mask = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpgt_epi8(v_th, mag)));
            if (__builtin_expect(mask != 0u, 0)) {
                do {
                    uint32_t lane = ctz32(mask);
                    mask &= mask - 1u;
                    uint32_t c = clamp_abs_i8(q[j + int(lane)]);
                    if (c < thresh) {
                        maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(j + int(lane)));
                        uint32_t nt = heap[0] >> 16;
                        if (nt != thresh) {
                            thresh = nt;
                            if (thresh == 0u) goto done_scan;
                            v_th = _mm_set1_epi8(int8_t(thresh));
                        }
                    }
                } while (mask != 0u);
            }
        }
    }
#endif

    for (; j < n; ++j) {
        uint32_t c = clamp_abs_i8(q[j]);
        if (c < thresh) {
            maxheap_sift_down(heap, M, 0, (c << 16) | uint32_t(j));
            thresh = heap[0] >> 16;
            if (thresh == 0u) break;
        }
    }

#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__ARM_NEON) || defined(__wasm_simd128__) || defined(__SSSE3__)
done_scan:
#endif
    maxheap_sort_asc(heap, M);
    return M;
}

#if BOBCAT_MAX_BLOCK > 2048 && BOBCAT_FEC_TU_ISA != 0
// Any position omitted from a chunk's first L already has L predecessors.
// Merge the local lists by (cost, wire index) without a frame-sized copy.
static __attribute__((noinline)) int select_top_weak_q8(
    const Channel &y, int n, int L, uint32_t *heap) noexcept {
    constexpr int span = 2048;
    alignas(64) int8_t chunk[span]{};
    uint32_t local[64];
    const int first = smaller(n, span);
    y.copy(0, first, chunk);
    const int count = select_top_weak_soft(chunk, first, L, heap);
    if (first == n) return count;
    maxheap_build(heap, count);
    for (int base = first; base < n && (heap[0] >> 16); base += span) {
        const int size = smaller(n - base, span);
        y.copy(base, size, chunk);
        const int used = select_top_weak_soft(chunk, size, L, local);
        for (int j = 0; j < used; ++j) {
            const uint32_t key = local[j] + uint32_t(base);
            if (key >= heap[0]) break;
            maxheap_sift_down(heap, count, 0, key);
        }
    }
    maxheap_sort_asc(heap, count);
    return count;
}
#endif

#if defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
// Deinterleave the wire signs and return the parity of the whole word.
// Leave this frame before starting a list search so its storage is reusable.
static __attribute__((noinline, aligned(64))) int pack_planes(
    unsigned n, unsigned step, const Channel &y, uint8_t *m) noexcept {
    const unsigned plane = n / 8u;
    const int shift = int(ctz32(plane));
#if defined(__AVX512BW__)
    constexpr int width = 64;
#elif defined(__AVX2__)
    constexpr int width = 32;
#else
    constexpr int width = 16;
#endif
    using V = int8_t __attribute__((vector_size(width)));
    using U = uint8_t __attribute__((vector_size(width)));
#if defined(__ARM_NEON)
    alignas(64) uint8_t signs[8192];
    int8_t lane[width];
#else
    alignas(64) uint8_t signs[8192 + width];
    auto *lane = reinterpret_cast<int8_t *>(signs + plane);
#endif
    uint64_t sum = 0;
#if BOBCAT_MAX_BLOCK > 2048 && BOBCAT_FEC_TU_ISA != 0
    if (y.q8) {
        // A negative half-unit rounds away from zero. Smaller magnitudes
        // become erasures and have a clear sign bit.
        const int s = y.llr_frac_bits;
        const int16_t cut = s < 8 ? int16_t(1 - (1 << (7 - s))) : int16_t(0);
        using Bits = uint8_t __attribute__((vector_size(bf::lanes)));
        for (unsigned i = 0; i < plane; i += bf::lanes) {
            Bits packed{};
            for (unsigned t = 0; t < 8; ++t) {
                bf::Wide v;
                __builtin_memcpy(&v, y.q8 + i + ((step * t) & 7u) * plane, sizeof v);
                packed |= Bits(__builtin_convertvector(v < cut, bf::Bytes)) & uint8_t(1u << t);
            }
            __builtin_memcpy(signs + i, &packed, sizeof packed);
        }
    } else
#endif
    {
        const int8_t *q = y.soft;
        for (unsigned i = 0; i < plane; i += width) {
            U packed{};
            for (int t = 0; t < 8; ++t) {
                V v;
                memcpy(&v, q + i + ((step * unsigned(t)) & 7u) * plane, width);
                uint8_t bit = uint8_t(1u << t);
                packed |= U(v < 0) & bit;
            }
            __builtin_memcpy(signs + i, &packed, width);
        }
    }
    for (unsigned a = 0; a < plane; a += width) {
#if defined(__ARM_NEON)
        for (unsigned l = 0; l < width; ++l)
            lane[l] = int8_t(signs[(step * (a + l)) & (plane - 1u)]);
        const uint16x8_t index = {0, 1, 2, 3, 4, 5, 6, 7};
        auto carry = [&](unsigned base) {
            auto pos = vmulq_n_u16(vaddq_u16(index, vdupq_n_u16(uint16_t(base))), uint16_t(step));
            return vmovn_u16(vshlq_u16(pos, vdupq_n_s16(int16_t(-shift))));
        };
        auto count = vmulq_u8(vcombine_u8(carry(a), carry(a + 8)), vdupq_n_u8(uint8_t(-step)));
        auto left = vreinterpretq_s8_u8(vandq_u8(count, vdupq_n_u8(7)));
        auto bytes = vreinterpretq_u8_s8(vld1q_s8(lane));
        auto x = vreinterpretq_u64_u8(vorrq_u8(vshlq_u8(bytes, left),
                                               vshlq_u8(bytes, vsubq_s8(left, vdupq_n_s8(8)))));
        auto swap_bits = [&]<int sh>(uint64_t mask) {
            auto t = vandq_u64(veorq_u64(x, vshrq_n_u64(x, sh)), vdupq_n_u64(mask));
            x = veorq_u64(x, veorq_u64(t, vshlq_n_u64(t, sh)));
        };
        swap_bits.template operator()<7>(0x00aa00aa00aa00aaULL);
        swap_bits.template operator()<14>(0x0000cccc0000ccccULL);
        swap_bits.template operator()<28>(0x00000000f0f0f0f0ULL);
        auto rows = vreinterpretq_u8_u64(x);
        auto pairs = vzip1q_u8(rows, vextq_u8(rows, rows, 8));
        sum ^= vgetq_lane_u64(x, 0) ^ vgetq_lane_u64(x, 1);
        for (int t = 0; t < 8; ++t)
            memcpy(m + (a + unsigned(t) * plane) / 8u, reinterpret_cast<const uint8_t *>(&pairs) + 2 * t, 2);
#else
        for (unsigned l = 0; l < width; ++l) {
            unsigned j = step * (a + l), turn = (step * (j >> shift)) & 7u;
            unsigned v = signs[j & (plane - 1u)];
            lane[l] = int8_t((v >> turn) | (v << (8u - turn)));
        }
        U u;
        memcpy(&u, lane, width);
        for (int t = 7; t >= 0; --t) {
            auto *dst = m + (a + unsigned(t) * plane) / 8u;
#if defined(__AVX512BW__)
            uint64_t mask = _mm512_movepi8_mask((__m512i)u);
#elif defined(__AVX2__)
            uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8((__m256i)u));
#elif defined(__wasm_simd128__)
            uint16_t mask = static_cast<uint16_t>(wasm_i8x16_bitmask((v128_t)u));
#else
            uint16_t mask = static_cast<uint16_t>(_mm_movemask_epi8((__m128i)u));
#endif
            memcpy(dst, &mask, sizeof(mask));
            sum ^= mask;
            u += u;
        }
#endif
    }
    m[plane - 1u] &= 127u;
    return __builtin_parityll(sum);
}

// Equal costs keep the earliest wire index.
static inline uint32_t weakest_soft(unsigned n, const int8_t *q) noexcept {
    uint32_t best_cost = 128u;
    uint32_t best_j = 0u;
#if defined(__AVX512BW__)
    const __m512i v127 = _mm512_set1_epi8(127);
    __m512i v_best = _mm512_set1_epi8(int8_t(128));
    for (unsigned j = 0; j < n; j += 64u) {
        __m512i mag = _mm512_min_epu8(_mm512_abs_epi8(_mm512_loadu_si512(q + j)), v127);
        uint64_t bits = _mm512_cmplt_epu8_mask(mag, v_best);
        if (__builtin_expect(bits != 0ULL, 0)) {
            do {
                uint32_t lane = ctz64(bits);
                bits &= bits - 1ULL;
                uint32_t c = clamp_abs_i8(q[j + lane]);
                if (c < best_cost) {
                    best_cost = c;
                    best_j = j + lane;
                    if (best_cost == 0u) return best_j;
                    v_best = _mm512_set1_epi8(int8_t(best_cost));
                }
            } while (bits != 0ULL);
        }
    }
#elif defined(__ARM_NEON)
    for (unsigned j = 0; j < n; j += 64u) {
        uint8x16_t a0 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j)));
        uint8x16_t a1 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 16)));
        uint8x16_t a2 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 32)));
        uint8x16_t a3 = vreinterpretq_u8_s8(vqabsq_s8(vld1q_s8(q + j + 48)));
        uint8x16_t mn = vminq_u8(vminq_u8(a0, a1), vminq_u8(a2, a3));
        if (__builtin_expect(vminvq_u8(mn) < best_cost, 0)) {
            for (unsigned k = 0; k < 64u; ++k) {
                uint32_t c = clamp_abs_i8(q[j + k]);
                if (c < best_cost) {
                    best_cost = c;
                    best_j = j + k;
                    if (best_cost == 0u) return best_j;
                }
            }
        }
    }
#elif defined(__wasm_simd128__)
    const v128_t v127 = wasm_i8x16_splat(127);
    v128_t v_best = wasm_i8x16_splat(int8_t(128));
    for (unsigned j = 0; j < n; j += 64u) {
        v128_t a0 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j)), v127);
        v128_t a1 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 16)), v127);
        v128_t a2 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 32)), v127);
        v128_t a3 = wasm_u8x16_min(wasm_i8x16_abs(wasm_v128_load(q + j + 48)), v127);
        v128_t mn = wasm_u8x16_min(wasm_u8x16_min(a0, a1), wasm_u8x16_min(a2, a3));
        if (__builtin_expect(wasm_v128_any_true(wasm_u8x16_lt(mn, v_best)), 0)) {
            for (unsigned k = 0; k < 64u; ++k) {
                uint32_t c = clamp_abs_i8(q[j + k]);
                if (c < best_cost) {
                    best_cost = c;
                    best_j = j + k;
                    if (best_cost == 0u) return best_j;
                    v_best = wasm_i8x16_splat(int8_t(best_cost));
                }
            }
        }
    }
#else
    for (unsigned j = 0; j < n; ++j) {
        uint32_t c = clamp_abs_i8(q[j]);
        if (c < best_cost) {
            best_cost = c;
            best_j = j;
            if (best_cost == 0u) break;
        }
    }
#endif
    return best_j;
}

// For a rejected first proposal, restore the original decisions for offer_list.
template <class OfferFn>
static __attribute__((noinline, aligned(64))) bool spc_planes_fast(
    unsigned n, unsigned step, const Channel &y, uint8_t *m, int &sum_out, OfferFn &&offer_fn) noexcept {
    sum_out = pack_planes(n, step, y, m);
    int flip_pos = -1;
    if (sum_out) {
        uint32_t best_j;
#if BOBCAT_MAX_BLOCK > 2048 && BOBCAT_FEC_TU_ISA != 0
        if (y.q8) {
            uint32_t key;
            select_top_weak_q8(y, int(n), 1, &key);
            best_j = key & 65535u;
        } else
#endif
            best_j = weakest_soft(n, y.soft);
        uint32_t inv = modinv_u32(step, n);
        flip_pos = int((inv * best_j) & (n - 1u));
        if (flip_pos < int(n - 1u))
            m[flip_pos >> 3] ^= uint8_t(1u << (flip_pos & 7));
    }
    if (offer_fn(m)) return true;
    if (flip_pos >= 0 && flip_pos < int(n - 1u))
        m[flip_pos >> 3] ^= uint8_t(1u << (flip_pos & 7));
    return false;
}
#endif

#endif
static __attribute__((noinline)) bool offer_list(int k, int sum, int U, const u16 *weak_pos,
                    const u8 *weak_cost, u8 *m, Gate &gate) noexcept {

    // Exact 2-state parity-trellis K-best merge over W_0..W_{U-1}
    struct Item { u16 cost; u64 mask; };
    const int cap = int(smaller(gate.cap, 64u));
    Item buf[2][2][64];
    auto *cur = buf[0], *nxt = buf[1];
    int len[2] = {1, 0};
    cur[0][0] = {0, 0ULL};

    for (int i = 0; i < U; ++i) {
        const int w = weak_cost[i];
        if (len[0] == cap && len[1] == cap &&
            int(cur[0][0].cost) + w >= int(cur[1][cap - 1].cost) &&
            int(cur[1][0].cost) + w >= int(cur[0][cap - 1].cost)) {
            break;
        }
        const u64 bit_i = u64(1) << i;
        int nlen[2];
        for (int p = 0; p < 2; ++p) {
            const int q = p ^ 1;
            int a = 0, b = 0, out_n = 0;
            while (out_n < cap && (a < len[p] || b < len[q])) {
                const int ca = (a < len[p]) ? int(cur[p][a].cost) : 0x7fffffff;
                const int cb = (b < len[q]) ? (int(cur[q][b].cost) + w) : 0x7fffffff;
                if (ca <= cb) {
                    nxt[p][out_n++] = cur[p][a++];
                } else {
                    nxt[p][out_n++] = {u16(cb), cur[q][b++].mask | bit_i};
                }
            }
            nlen[p] = out_n;
        }
        len[0] = nlen[0]; len[1] = nlen[1];
        auto *tmp = cur; cur = nxt; nxt = tmp;
    }

    for (int idx = 1; idx < len[sum]; ++idx) {
        const u64 mask = cur[sum][idx].mask;
        for (u64 t = mask; t; t &= t - 1) {
            const int pos = weak_pos[ctz64(t)];
            if (pos < k) flip_bit(m, pos);
        }
        const bool stop = gate.offer(m);
        for (u64 t = mask; t; t &= t - 1) {
            const int pos = weak_pos[ctz64(t)];
            if (pos < k) flip_bit(m, pos);
        }
        if (stop) return true;
    }
    return false;

}
static __attribute__((noinline)) bool decode(int n, const Channel &y, u8 *m, Gate &gate, bool greedy) noexcept {
    const int k = n - 1, stride = stride_n(n);
    const int limit = int(gate.cap);
    int sum = 0;
#if BOBCAT_MAX_BLOCK > 256
    bool direct = y.soft && !gate.opts.known_mask;
#if BOBCAT_MAX_BLOCK > 2048 && BOBCAT_FEC_TU_ISA != 0
    direct = direct || (y.q8 && !gate.opts.known_mask);
#endif
#if defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
    if (direct && !greedy && n >= 512 && !(n & (n - 1))) {
        if (spc_planes_fast(n, stride, y, m, sum, [&](const u8 *v) { return gate.offer(v); }))
            return true;
    } else
#endif
#endif
    {
        u32 best = ~0u;
        int first = k;
        __builtin_memset(m, 0, (unsigned(k) + 7u) / 8u);
        for (int i = 0, j = 0; i < n; ++i) {
            const int q = y[j];
            int b = q < 0;
            if (greedy && !q) return false;
            if (i < k && gate.opts.known_mask && bit_bytes(gate.opts.known_mask, i)) {
                int fixed = bit_bytes(gate.opts.known_bits, i);
                if (greedy && b != fixed) return false;
                b = fixed;
            } else {
                u32 key = (u32(q < 0 ? -q : q) << 16) | u32(j);
                if (key < best) { best = key; first = i; }
            }
            sum ^= b;
            if (i < k && b) flip_bit(m, i);
            j += stride;
            if (j >= n) j -= n;
        }
        if (greedy) return !sum && gate.offer(m);
        if (sum && first < k) flip_bit(m, first);
        if (gate.offer(m)) return true;
        if (sum && first < k) flip_bit(m, first);
    }
    u16 pos[64];
    u8 cost[64];
    int count = 0;
#if BOBCAT_MAX_BLOCK > 256
    if (direct) {
        u32 heap[64];
#if BOBCAT_MAX_BLOCK > 2048 && BOBCAT_FEC_TU_ISA != 0
        if (y.q8)
            count = select_top_weak_q8(y, n, limit, heap);
        else
#endif
            count = select_top_weak_soft(y.soft, n, limit, heap);
        u32 inv = modinv_u32(stride, n);
        for (int i = 0; i < count; ++i) {
            pos[i] = u16((inv * (heap[i] & 65535u)) % u32(n));
            cost[i] = u8(heap[i] >> 16);
        }
    } else
#endif
    {
        u32 keys[64];
        for (int i = 0, j = 0; i < n; ++i) {
            if (i == k || !gate.opts.known_mask || !bit_bytes(gate.opts.known_mask, i)) {
                int q = y[j];
                u32 key = (u32(q < 0 ? -q : q) << 16) | u32(j);
                int at = count;
                while (at && keys[at - 1] > key) {
                    if (at < limit) { keys[at] = keys[at - 1]; pos[at] = pos[at - 1]; }
                    --at;
                }
                if (at < limit) { keys[at] = key; pos[at] = u16(i); count += count < limit; }
            }
            j += stride;
            if (j >= n) j -= n;
        }
        for (int i = 0; i < count; ++i) cost[i] = u8(keys[i] >> 16);
    }
    return offer_list(k, sum, count, pos, cost, m, gate);
}
} // namespace spc_list
