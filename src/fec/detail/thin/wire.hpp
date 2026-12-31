// SPDX-License-Identifier: BSD-3-Clause
// An odd multiplier permutes each such plane independently.
#pragma once
#include "compact.hpp"
namespace dense {
struct Wire {
    int stride, skew = 1;
    int index(int t, int n) const { return (((t & -8) * stride + 8 * (t & 7) * skew) & (n - 1)) + (t & 7); }
    void map(const B *w, B *out, int n) const {
        memset(out, 0, n / 8);
        for (int t = 0; t < n; t++)
            if (bit(w, index(t, n)))
                flip(out, t);
    }
    void receive(const I *in, I *q, int n) const {
        for (int t = 0; t < n; t++)
            q[index(t, n)] = in[t];
    }
};
} // namespace dense
