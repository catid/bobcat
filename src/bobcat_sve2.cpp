// SPDX-License-Identifier: BSD-3-Clause
#include "bobcat_sve2.hpp"
#include <arm_sve.h>

namespace bobcat_sve2 {

bool failed(const int16_t* x, const uint16_t* offsets, size_t z) noexcept {
    for (size_t i = 0; i < z; i += svcnth()) {
        const auto pg = svwhilelt_b16(i,z);
        const auto a = sveor3_s16(svld1_s16(pg,x+i+offsets[0]), svld1_s16(pg,x+i+offsets[1]),
                                  svld1_s16(pg,x+i+offsets[2]));
        const auto b = sveor3_s16(svld1_s16(pg,x+i+offsets[3]), svld1_s16(pg,x+i+offsets[4]),
                                  svld1_s16(pg,x+i+offsets[5]));
        if (svptest_any(pg, svcmplt_n_s16(pg,sveor_s16_x(pg,a,b),0))) return true;
    }
    return false;
}

// Each 64-bit lane holds four Q4 values. BEXT packs their sign bits
// into a nibble. Sliding each nibble into place needs no scratch buffer.
void decide(const int16_t* x, uint64_t* out, const uint8_t* rotation, int cols, unsigned z) noexcept {
    const auto shift = svindex_u64(0,4);
    const auto all = svptrue_b64();
    for (int c = 0; c < cols; ++c) {
        uint64_t m = 0;
        if (z == 64 && svcntb() == 16) {
            // Pair adjacent halfword vectors, then pack all 16 signs at once.
            #pragma GCC unroll 4
            for (unsigned j = 0; j < 64; j += 16) {
                const auto p = x + 128*c + j;
                const auto v = svuzp2_u8(svreinterpret_u8_s16(svld1_s16(svptrue_b16(),p)),
                                         svreinterpret_u8_s16(svld1_s16(svptrue_b16(),p+8)));
                const auto packed = svbext_n_u64(svreinterpret_u64_u8(v),0x8080808080808080ULL);
                m |= svorv_u64(all,svlsl_u64_x(all,packed,svindex_u64(0,8))) << j;
            }
        } else for (size_t i = 0; i < z; i += svcnth()) {
            const auto pg = svwhilelt_b16(i,size_t(z));
            const auto v = svreinterpret_u64_s16(svld1_s16(pg,x+2*z*c+i));
            const auto nibbles = svbext_n_u64(v,0x8000800080008000ULL);
            m |= svorv_u64(all,svlsl_u64_x(all,nibbles,shift)) << i;
        }
        const unsigned r = rotation[c] & (z-1);
        out[c] = ((m << r) | (m >> ((z-r) & (z-1)))) & (~uint64_t(0) >> (64-z));
    }
}

void forward(const uint8_t* input, uint8_t* output, const uint8_t* labels,
             const uint8_t* table, int8_t mag, size_t h) noexcept {
    const auto lut = svld1rq_u8(svptrue_b8(),table);
    const auto a = reinterpret_cast<const int8_t*>(input);
    for (size_t i = 0; i < h; i += svcntb()) {
        const auto pg = svwhilelt_b8(i,h);
        const auto x = svreinterpret_s8_u8(svtbl_u8(lut,svld1_u8(pg,labels+i)));
        const auto y = svsub_s8_x(pg,svdup_s8(mag),x);
        const auto l = svld1_s8(pg,a+i), r = svld1_s8(pg,a+h+i);
        const auto u = svmin_s8_x(pg,svqsub_s8(l,x),svqsub_s8(r,y));
        const auto v = svmin_s8_x(pg,svqsub_s8(l,y),svqsub_s8(r,x));
        auto out = reinterpret_cast<int8_t*>(output)+2*i;
        if (h-i >= svcntb()) {
            svst1_s8(pg,out,svzip1_s8(u,v));
            svst1_s8(pg,out+svcntb(),svzip2_s8(u,v));
        } else {
            svst2_s8(pg,out,svcreate2_s8(u,v));
        }
    }
}
}
