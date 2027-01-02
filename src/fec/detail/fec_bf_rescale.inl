// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Included in the private namespace of each ISA translation unit.
namespace bf {

// For a signed Q8 channel, the largest s with M * 2^s <= 120 * 256.
// The Q4 floor keeps the resolution of weak samples on loud frames.
constexpr int8_t scale(int peak) noexcept {
    return !peak || peak > 960 ? 4 : peak > 480 ? 5 : peak > 240 ? 6 :
           peak > 120 ? 7 : peak > 60 ? 8 : peak > 30 ? 9 : 10;
}

constexpr int rescale(int x, int shift) noexcept {
    if (!shift)
        return x;
    // Round half away from zero without adding a bias to a possibly
    // full-width accumulator. Arithmetic right shift rounds toward -inf.
    const int unit = 1 << shift;
    return (x >> shift) + ((x & (unit - 1)) >= (unit / 2 + int(x < 0)));
}

constexpr int8_t narrow(int16_t sample, int8_t s) noexcept {
    const int x = sample == INT16_MIN ? -32767 : sample;
    const int v = s >= 8 ? x * (1 << (s - 8)) : rescale(x, 8 - s);
    return int8_t(v > 127 ? 127 : v < -127 ? -127 : v);
}

#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_MAX_BLOCK > 256
constexpr int lanes = BOBCAT_FEC_TU_ISA == 3 ? 32 : BOBCAT_FEC_TU_ISA == 2 ? 16 : 8;
using Wide = int16_t __attribute__((vector_size(lanes * 2)));
using Bytes = int8_t __attribute__((vector_size(lanes)));
#endif

static int8_t select_scale(const int16_t *src, int n) noexcept {
    int peak = 0, i = 0;
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_MAX_BLOCK > 256
    // Two independent reductions avoid abs(INT16_MIN) in a signed lane.
    Wide hi{}, lo{};
    for (; i + lanes <= n; i += lanes) {
        Wide v;
        __builtin_memcpy(&v, src + i, sizeof v);
        hi = v > hi ? v : hi;
        lo = v < lo ? v : lo;
    }
#if BOBCAT_FEC_TU_ISA == 3
    // Keep both extrema in registers. An unsigned magnitude represents
    // abs(INT16_MIN) exactly, including when it wins the pair reduction.
    const __m512i mag = _mm512_max_epu16((__m512i)hi, _mm512_abs_epi16((__m512i)lo));
    const __m512i pairs = _mm512_max_epu32(_mm512_and_si512(mag, _mm512_set1_epi32(65535)),
                                           _mm512_maskz_srli_epi32(0xffff, mag, 16));
    peak = int(_mm512_reduce_max_epu32(pairs));
#elif BOBCAT_FEC_TU_ISA == 4
    // Widen the minimum before negating it so -32768 contributes 32768.
    peak = std::max(int(vmaxvq_s16(hi)), -int(vminvq_s16(lo)));
#else
    for (int j = 0; j < lanes; ++j)
        peak = std::max(peak, std::max(int(hi[j]), -int(lo[j])));
#endif
#endif
    for (; i < n; ++i)
        peak = std::max(peak, std::abs(int(src[i])));
    return scale(peak);
}

static void convert(const int16_t *src, int n, int8_t s, int8_t *dst) noexcept {
    int i = 0;
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_MAX_BLOCK > 256
    if (s >= 8) {
        // Pre-clamp so the shift fits in each signed lane. Saturate again
        // after shifting to match narrow() even at the signed rails.
        for (; i + lanes <= n; i += lanes) {
            Wide v;
            __builtin_memcpy(&v, src + i, sizeof v);
            v = v > int16_t(127) ? int16_t(127) : v;
            v = v < int16_t(-127) ? int16_t(-127) : v;
            if (s > 8) {
                v <<= s - 8;
                v = v > int16_t(127) ? int16_t(127) : v;
                v = v < int16_t(-127) ? int16_t(-127) : v;
            }
            Bytes b = __builtin_convertvector(v, Bytes);
            __builtin_memcpy(dst + i, &b, sizeof b);
        }
    } else {
        const int shift = 8 - s;
        const int16_t bound = int16_t(127 << shift), bias = int16_t(1 << (shift - 1));
        for (; i + lanes <= n; i += lanes) {
            Wide v;
            __builtin_memcpy(&v, src + i, sizeof v);
            // Saturate before adding the rounding bias, even on the rails.
            v = v > bound ? bound : v;
            v = v < int16_t(-bound) ? int16_t(-bound) : v;
            v = (v + bias + (v >> 15)) >> shift;
            Bytes b = __builtin_convertvector(v, Bytes);
            __builtin_memcpy(dst + i, &b, sizeof b);
        }
    }
#endif
    for (; i < n; ++i)
        dst[i] = narrow(src[i], s);
}

} // namespace bf
