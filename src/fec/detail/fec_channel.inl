// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Included in the private namespace of each ISA translation unit.
#include "fec_bf_rescale.inl"

struct Channel {
    const int8_t *soft;
    const uint8_t *hard;
    // Rate matching and the trellis each fold their own (different) periods.
    static constexpr int repeat = 0;
    int8_t llr_frac_bits = 4;
    const int16_t *q8 = nullptr;

    int raw(int i) const {
        if (soft)
            return bounded_max(-127, int(soft[i]));
#if BOBCAT_MAX_BLOCK > 2048
        if (q8)
            return bf::narrow(q8[i], llr_frac_bits);
#endif
        return v2short::bit_bytes(hard, i) ? -32 : 32;
    }
#if defined(BOBCAT_WASM_ONLY) && BOBCAT_MAX_BLOCK <= 2048
    __attribute__((noinline))
#endif
    int operator[](int i) const { return raw(i); }
    int to_q4(int x) const { return bf::rescale(x, llr_frac_bits - 4); }

    // Engines may request just the span they are about to fold. No channel
    // buffer overlaps a decoder arena or depends on the received length.
    void copy(int offset, int count, int8_t *dst) const {
        if (q8)
            return bf::convert(q8 + offset, count, llr_frac_bits, dst);
        for (int i = 0; i < count; ++i)
            dst[i] = int8_t((*this)[offset + i]);
    }
    void pack(int offset, int count, uint8_t *out) const {
        int i = 0;
        if (hard && offset % 8 == 0) {
            memcpy(out, hard + offset / 8, (count + 7) / 8);
            if (count % 8)
                out[count / 8] &= (1 << (count % 8)) - 1;
            return;
        }
        if (soft) {
            const auto *q = soft + offset;
#if defined(__AVX512BW__)
            for (; i + 64 <= count; i += 64) {
                uint64_t bits = _mm512_movepi8_mask(_mm512_loadu_si512(q + i));
                memcpy(out + i / 8, &bits, 8);
            }
#elif defined(__AVX2__)
            for (; i + 32 <= count; i += 32) {
                uint32_t bits =
                    _mm256_movemask_epi8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(q + i)));
                memcpy(out + i / 8, &bits, 4);
            }
#elif defined(__ARM_NEON)
            const uint8x16_t weights = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            auto signs = [&](const int8_t *p) {
                return vandq_u8(vcltq_s8(vld1q_s8(p), vdupq_n_s8(0)), weights);
            };
            for (; i + 64 <= count; i += 64) {
                auto lo = vpaddq_u8(signs(q + i), signs(q + i + 16));
                auto hi = vpaddq_u8(signs(q + i + 32), signs(q + i + 48));
                auto pairs = vpaddq_u8(lo, hi);
                vst1_u8(out + i / 8, vget_low_u8(vpaddq_u8(pairs, pairs)));
            }
#elif defined(__SSSE3__) || defined(__wasm_simd128__)
            for (; i + 16 <= count; i += 16) {
#ifdef __wasm_simd128__
                uint16_t bits = wasm_i8x16_bitmask(wasm_v128_load(q + i));
#else
                uint16_t bits =
                    _mm_movemask_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(q + i)));
#endif
                memcpy(out + i / 8, &bits, 2);
            }
#endif
            for (; i + 8 <= count; i += 8) {
                uint64_t word;
                memcpy(&word, q + i, 8);
                out[i / 8] = uint8_t(((word & 0x8080808080808080ull) * 0x0002040810204081ull) >> 56);
            }
        }
        for (; i < count; ++i) {
            if (i % 8 == 0)
                out[i / 8] = 0;
            if ((*this)[offset + i] < 0)
                out[i / 8] |= 1 << (i % 8);
        }
    }
};
