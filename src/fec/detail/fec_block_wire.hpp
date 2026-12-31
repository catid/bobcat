// SPDX-License-Identifier: BSD-3-Clause
// The same selector is compiled into the encoder and each private ISA.
#pragma once
#ifndef BOBCAT_FEC_TU_ISA
#define BOBCAT_FEC_TU_ISA 0
#endif
namespace block {
// C++20 memmove starts the lifetime of implicit-lifetime objects in
// caller storage. No initialization of the rest of the arena is needed.
template <class T> inline T *activate(void *storage) {
    static_assert(__is_trivially_copyable(T) && (__is_aggregate(T) || __is_trivial(T)));
    return static_cast<T *>(std::memmove(storage, storage, sizeof(T)));
}
#include "phi16.hpp"
#include "half/profile.hpp"
#include "low/low.hpp"
#include "rate/route.hpp"
#include "thin/wire.hpp"

enum class Family { general, sparse_graph, half_rate, high_rate, short_parity };
inline int parity_index(int n, int k) {
    for (unsigned i = 0; i < sizeof dense::shapes / sizeof *dense::shapes; ++i)
        if (n == dense::shapes[i].n && k == dense::shapes[i].k())
            return int(i);
    return -1;
}
inline Family select(int n, int k) {
    if (n > 4096)
        return Family::general;
    if (parity_index(n, k) >= 0)
        return Family::short_parity;
    if (n > 2048 || (n == 2048 && k == 1024))
        return Family::general;
    if (sparse::eligible(n, k))
        return Family::sparse_graph;
    if (k >= 2 * n / 3 && k <= 1792 && k <= (9 * n + 9) / 10 && n - k > 64)
        return Family::high_rate;
    if (std::max(k, n - k) <= 1024 && 3 * k < 2 * n)
        return Family::half_rate;
    return Family::general;
}
inline int permute(int i, int n, int stride) {
    return i / 8 == n / 8 ? i : ((i / 8 * stride) % (n / 8)) * 8 + (i & 7);
}
inline int half_index(int n, int k) {
    if (n == 1024 && k == 552)
        return 0;
    int side = std::max(k, n - k);
    return side <= 384 ? 1 : side <= 512 ? 2 : side <= 768 ? 3 : 4;
}
inline void make_half(half_core::Plan &p, int n, int k) {
    assert(half_core::prepare(p, half::shapes[half_index(n, k)], n, k));
}
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize"))) inline void make_rate(rate_core::Plan &p, int n,
                                                                               int k) {
#else
__attribute__((noinline)) inline void make_rate(rate_core::Plan &p, int n, int k) {
#endif
    for (const auto &s : rate::custom)
        if (n == s.n && k == s.k) {
            assert(unpack(p, s));
            return;
        }
    for (const auto &s : rate_core::shapes)
        if (n == s.n && k == s.k) {
            assert(unpack(p, s));
            return;
        }
    rate_core::Build b;
    assert(b.generate(p, n, k));
}
inline void sparse_word(int n, int k, const uint8_t *m, uint8_t *out) {
    sparse::Plan p;
    assert(sparse::graph(p, n, k));
    sparse::transmit(p, m, out);
}
inline int sparse_stride(int n) {
    return n / 8 % 5 ? 5 : n / 8 % 3 ? 3 : 1;
}
inline constexpr int strides[] = {17, 3, 3, 15, 3, 5, 15, 3, 3};
__attribute__((noinline)) inline void encode(Family family, int n, int k, const uint8_t *m, uint8_t *cw) {
    if (family == Family::sparse_graph)
        return sparse_word(n, k, m, cw);
    if (family == Family::half_rate) {
        half_core::Plan p;
        make_half(p, n, k);
        return half_core::encode(p, m, cw);
    }
    if (family == Family::high_rate) {
        rate_core::Plan p;
        make_rate(p, n, k);
        assert(rate_core::transmit(p, m, cw, rate::byte_stride(p), true));
        return;
    }
    int index = parity_index(n, k);
    assert(index >= 0);
    const auto &s = dense::shapes[index];
    uint8_t word[512];
    if (s.p <= 64)
        dense::Code<1>{s, s.z != 0, nullptr}.encode(m, word);
    else if (s.p == 128)
        dense::Code<2>{s, true, nullptr}.encode(m, word);
    else
        dense::Code<4>{s, true, nullptr}.encode(m, word);
    dense::Wire{strides[index]}.map(word, cw, n);
}
template <class F> void fingerprint(Family family, int n, int k, F add) {
    // Hash the complete linear map, including the physical interleaver.
    uint8_t unit[512]{}, encoded[512];
    for (int j = 0; j < k; ++j) {
        ldpc::flip(unit, j);
        encode(family, n, k, unit, encoded);
        for (int b = 0; b < ldpc::bytes(n); b += 8) {
            uint64_t word = 0;
            memcpy(&word, encoded + b, std::min(8, ldpc::bytes(n) - b));
            add(word);
        }
        ldpc::flip(unit, j);
    }
}
} // namespace block
