// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ldpc {
using Byte = uint8_t;
using Word = uint64_t;
using Llr = int8_t;
inline int bytes(int k) { return (k + 7) / 8; }
inline int words(int k) { return (k + 63) / 64; }
inline int get(const Byte *p, int i) { return p[i / 8] >> (i % 8) & 1; }
inline void flip(Byte *p, int i) { p[i / 8] ^= 1 << (i % 8); }
using namespace ::bobcat::fec_detail::graphs;
struct Params {
    int mode, cap, gap, damp, scale, order, branches = 0, length = 0, early = 0, cut = 0, budget = 0,
                                            amplitude = 200;
};

struct Link {
    uint16_t src, dst;
};
// The smaller fallback graphs need enough independent checks. Use the
// high-rate matrix for the narrow bridge just above the algebraic band.
inline bool tight(int n, int k) { return n <= 2048 ? n - k < std::max(65, n / 8) : 16 * (n - k) <= n + 7; }
#include "fec_high_rate_wire.hpp"
static inline __attribute__((noinline)) void encode_high(int n, int k, const Byte *msg, Byte *word) {
    if (word != msg)
        memcpy(word, msg, bytes(k));
    memset(word + bytes(k), 0, bytes(n) - bytes(k));
    if (k % 8)
        word[k / 8] &= (1 << (k % 8)) - 1;
    high::encode(n, k, msg, word);
}
} // namespace ldpc
#include "fec_rate_wire.hpp"
