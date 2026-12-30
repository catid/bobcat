/*
 * Bobcat (BOBCAT_1.0) — 32 KiB L1 Checkpointed Zero-Graph First-Path Probe (`Quick32`)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace bobcat::fec_detail { namespace { ... } }` of each
 * isolated ISA TU (`0` `.text` COMDATs, `0` `%zmm` or ARM64 `Q` stack spills).
 */

namespace tree_trellis {

using Map = fast_u8::PlaceOnWire;
using Metric = fast_u8::StepMetric;
using Ops = fast_u8::WideOps;
constexpr int S = 2048;
constexpr int T = 1024; // Valid core trellis formats satisfy k + r + v <= n <= 1024.

struct Input {
    Map at[T];
    U8 pattern[S / 2];

    BOBCAT_FEC_SCALAR_FN void prepare(const wire::Format &c) noexcept {
        unsigned col = unsigned(c.r != 0);
        for (int t = c.length() - 1; t >= 0; --t) {
            at[t].col = t >= c.rows() ? 0 : U8(col);
            if (t >= c.rows()) continue;
            col <<= 1;
            if (col >> c.r) col ^= c.polynomial();
        }
        c.puncture_masks([&](int t, int j, unsigned omitted) noexcept {
            at[t].wire0 = U16(c.wire(j));
            at[t].omitted = U8(omitted);
        });
        pattern[0] = 0;
        for (int j = 1; j < (1 << (c.v - 1)); j <<= 1) {
            int p = 0;
            for (int b = 0; b < c.m; ++b) p |= int((2 * j & c.g.g[b]) != 0) << b;
            for (int i = 0; i < j; ++i) pattern[j + i] = U8(pattern[i] ^ p);
        }
    }
};

// After v forced zero inputs all states reach zero. Start at the terminal
// row with all costs zero and disallow the one branch on those v ticks.
// The two halves have complementary outputs for each input, and legal costs
// saturate at 254 with identical tie rules to `C2L1WorkspaceT`.
template<bool WideSymbol, bool Trace>
#if BOBCAT_FEC_TU_ISA == 4
__attribute__((noinline))
#else
inline
#endif
int reverse(const U8 *src, U8 *dst, int states, int offset, const U8 *pattern,
            const Metric &m, bool tail, U64 *decisions) noexcept {
    auto minimum = Ops::splat(255);
    const auto half = states / 2;
    BOBCAT_FEC_NOVEC_LOOP
    for (int i = 0; i < half; i += Ops::width) {
        Ops::W even, odd;
        Ops::deinterleave(Ops::load(src + 2 * i), Ops::load(src + 2 * i + Ops::width), even, odd);
        even = Ops::minus(even, Ops::splat(offset));
        odd = Ops::minus(odd, Ops::splat(offset));
        const auto p = Ops::load(pattern + i);
        const auto x = WideSymbol ? Ops::cost(m, p) : Ops::cost4(m, p);
        const auto y = Ops::minus(Ops::splat(m.total), x);
        auto a = Ops::add(even, x);
        auto b = Ops::add(even, y);
        if (!tail) {
            auto c = Ops::add(odd, y);
            auto d = Ops::add(odd, x);
            if constexpr (Trace) {
                Ops::store_mask(decisions, i, Ops::win(a, c));
                Ops::store_mask(decisions, half + i, Ops::win(b, d));
            }
            a = Ops::least(a, c);
            b = Ops::least(b, d);
        }
        Ops::store(dst + i, a);
        Ops::store(dst + half + i, b);
        minimum = Ops::least(minimum, Ops::least(a, b));
    }
    return Ops::reduce(minimum);
}

// Keep five complete suffix rows inside 32 KiB L1 scratch and trace forward in
// windows of 48 decisions, replaying from the nearest saved suffix checkpoint.
struct alignas(64) Quick32 {
    Input in;
    U8 saved[5][S], tmp[2][S];
    U64 pred[48][S / 64];
    int level[6];
    alignas(16) Metric cur_sm;

    template<bool WideSymbol>
    BOBCAT_FEC_SCALAR_FN bool solve(const wire::Format &c, const I8 *rx, U64 *msg) noexcept {
        in.prepare(c);
        const int length = c.length(), states = 1 << c.v;
        const int span = (length + 5) / 6;
        int base = 0;
        fast_u8::zero_bytes_u8(tmp[length & 1], static_cast<size_t>(states));
        auto tick = [&](int t, int from, int until) noexcept {
            fast_u8::build_step_metric_into(cur_sm, c, in.at[t], rx, 8, -1, 120);
            auto *src = tmp[(t + 1) & 1];
            auto *dst = tmp[t & 1];
            if (t < until) {
                base = reverse<WideSymbol, true>(src, dst, states, base, in.pattern, cur_sm, false, pred[t - from]);
            } else {
                base = reverse<WideSymbol, false>(src, dst, states, base, in.pattern, cur_sm, t >= c.rows(), nullptr);
            }
        };
        for (int t = length - 1; t >= span; --t) {
            tick(t, 0, 0);
            if (t % span == 0) {
                int j = t / span - 1;
                fast_u8::copy_bytes_u8(saved[j], tmp[t & 1], static_cast<size_t>(states));
                level[j] = base;
            }
        }
        int state = 0, syndrome = 0;
        for (int t = 0; t < c.rows();) {
            const int j = t / span;
            const int end = mn(length, (j + 1) * span);
            if (end == length) {
                fast_u8::zero_bytes_u8(tmp[end & 1], static_cast<size_t>(states));
                base = 0;
            } else {
                fast_u8::copy_bytes_u8(tmp[end & 1], saved[j], static_cast<size_t>(states));
                base = level[j];
            }
            const int until = mn(mn(c.rows(), end), t + 48);
            for (int i = end - 1; i >= t; --i) tick(i, t, until);
            BOBCAT_FEC_NOVEC_LOOP
            for (int i = 0; t < until; ++i, ++t) {
                int b = test(pred[i], state);
                syndrome ^= -b & in.at[t].col;
                if (t < c.k) msg[t >> 6] |= U64(b) << (t & 63);
                state = (state * 2 + b) & (states - 1);
            }
        }
        return !syndrome;
    }
};
static_assert(sizeof(Quick32) <= 32768u);

// The low-memory walk emits the all-best path first when its syndrome is zero.
// Compute that path first with identical scaling and tie rules before building the graph.
BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) inline bool first_path(
    const wire::Format &c, const I8 *rx, void *scratch, U64 *msg) noexcept {
    auto &q = create<Quick32>(scratch);
    zero_bytes_novec(msg, 16 * sizeof(U64));
    return c.m <= 4 ? q.solve<false>(c, rx, msg) : q.solve<true>(c, rx, msg);
}

} // namespace tree_trellis
