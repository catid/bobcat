// SPDX-License-Identifier: BSD-3-Clause
// The same interleaver applies to every effort and both verification modes.
#pragma once
#include "decoder.hpp"
namespace sparse {
namespace {
struct alignas(64) Scratch {
    Work work;
    I natural[2048];
};
inline int stride(const Plan &p) {
    int n = p.n / 8;
    return n % 5 ? 5 : n % 3 ? 3 : 1;
}
QC_LOW_KERNEL void transmit(const Plan &p, const U *msg, U *wire) {
    U tmp[256];
    encode(p, msg, tmp);
    int count = p.n / 8, d = stride(p);
    for (int j = 0, i = 0; j < count; ++j) {
        wire[j] = tmp[i];
        i += d;
        if (i >= count)
            i -= count;
    }
    if (p.n & 7)
        wire[count] = tmp[count];
}
inline void deinterleave(const Plan &p, const I *y, I *natural) {
    int count = p.n / 8, d = stride(p);
    for (int j = 0, i = 0; j < count; ++j) {
        __builtin_memcpy(natural + 8 * i, y + 8 * j, 8);
        i += d;
        if (i >= count)
            i -= count;
    }
    if (p.n & 7)
        __builtin_memcpy(natural + 8 * count, y + 8 * count, p.n & 7);
}
} // namespace
} // namespace sparse
