// SPDX-License-Identifier: BSD-3-Clause
#pragma once

namespace bobcat_soft_rs {
// Inputs are finite, in [0,1], with the largest first. Compare the sum
// of the supplied binary64 values exactly, including sub-ulp excess.
#ifdef __CUDACC__
__host__ __device__
#endif
inline bool valid_mass(const double *p, int width, double *parts) {
    if (p[0] == 0) return false;
    if (width == 1) return true;
    // For a leading value >= 1/2, subtraction from one is exact.
    if (width == 2) return p[0] < 0.5 || p[1] <= 1 - p[0];

    // Accumulate non-overlapping partials in increasing magnitude.
    // FastTwoSum retains the rounding error of each addition.
    int count = 0;
    for (int i = 0; i < width; ++i) {
        double x = p[i];
        int kept = 0;
        for (int j = 0; j < count; ++j) {
            double y = parts[j];
            if ((x < 0 ? -x : x) < (y < 0 ? -y : y)) {
                double tmp = x;
                x = y;
                y = tmp;
            }
            double hi = x + y;
            double lo = y - (hi - x);
            if (lo != 0) parts[kept++] = lo;
            x = hi;
        }
        parts[kept] = x;
        count = kept + 1;
    }
    double top = parts[count - 1];
    return top < 1 || (top == 1 && (count == 1 || parts[count - 2] < 0));
}
}
