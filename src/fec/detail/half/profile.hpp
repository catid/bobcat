// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "half_core.hpp"
namespace half {
using namespace half_core;
constexpr Graph shapes[] = {
#include "graphs.inc"
#include "wide.inc"
};
inline bool setup(Plan &p, int n, int k) {
    int t = n == 1024 && k == 552    ? 0
            : n == 768 && k == 384   ? 1
            : n == 1024 && k == 512  ? 2
            : n == 1536 && k == 768  ? 3
            : n == 2048 && k == 1024 ? 4
                                     : -1;
    return t >= 0 && prepare(p, shapes[t], n, k);
}
constexpr int N = 2176;
inline int mag(int i) {
    return i < 0 ? -i : i;
}
} // namespace half
