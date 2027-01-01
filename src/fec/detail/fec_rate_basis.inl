// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace rates {

// Convert once, after summing all repeated observations. The largest
// possible product (65536 * 127 * 44) fits a signed 32-bit accumulator.
inline int scale_observation(int sum, int gain, int fraction, int limit) {
    int product = sum * gain;
    int rounded = (product + (1 << (fraction - 1)) + (product >> 31)) >> fraction;
    return smaller(limit, bounded_max(-limit, rounded));
}


// Each pivot appears before all the other variables in its equation.
// A missing pivot leaves a free sign. Start from its posterior decision.
struct Completion {
    int size, stride, remaining;
    Word *matrix, *initial, *solution, *row;

    // When requested, replace each consumed equation by the dependence
    // of this bit on the free signs. Later rows are already in that form.
    void substitute(unsigned trial, bool expand) const {
        int left = remaining, span = words(remaining);
        memset(solution, 0, stride * 8);
        for (int i = size - 1; i >= 0; --i) {
            auto pivot = matrix + i * stride;
            if (expand)
                memset(row, 0, span * 8);
            int value;
            if (pivot[i / 64]) {
                Word v = (pivot[size / 64] >> (size % 64)) & 1;
                for (int j = i / 64; j < stride; ++j) {
                    v ^= pivot[j] & solution[j];
                    if (expand)
                        for (Word bits = pivot[j]; bits; bits &= bits - 1) {
                            int at = j * 64 + first_set64(bits);
                            if (at > i && at < size)
                                for (int w = 0; w < span; ++w)
                                    row[w] ^= matrix[at * stride + w];
                        }
                }
                value = __builtin_parityll(v);
            } else {
                int id = --left;
                value = int(initial[i / 64] >> (i % 64)) & 1;
                if (expand)
                    row[id / 64] |= Word(1) << (id % 64);
                else if (id < 3)
                    value ^= (trial >> id) & 1;
            }
            if (value)
                solution[i / 64] |= Word(1) << (i % 64);
            if (expand)
                memcpy(pivot, row, span * 8);
        }
        assert(!left);
    }

    // Solve the original eight trial assignments together. Each bit
    // of a byte is one right-hand side, including its initial signs.
    void enumerate(int *values) const {
        int left = remaining;
        for (int i = size - 1; i >= 0; --i) {
            auto *pivot = matrix + i * stride;
            if (!pivot[i / 64]) {
                int id = --left;
                int changes = id == 0 ? 0xaa : id == 1 ? 0xcc : id == 2 ? 0xf0 : 0;
                values[i] = changes ^ (((initial[i / 64] >> (i % 64)) & 1) ? 255 : 0);
                continue;
            }
            int v = ((pivot[size / 64] >> (size % 64)) & 1) ? 255 : 0;
            for (int j = i / 64; j < stride; ++j) {
                Word bits = pivot[j];
                if (j == i / 64)
                    bits &= bits - 1;
                for (; bits; bits &= bits - 1) {
                    int col = 64 * j + first_set64(bits);
                    if (col < size)
                        v ^= values[col];
                }
            }
            values[i] = v;
        }
    }

    int value(int i, int choice) const {
        int v = int(solution[i / 64] >> (i % 64)) & 1;
        if (choice) {
            int id = choice - 1;
            v ^= int(matrix[i * stride + id / 64] >> (id % 64)) & 1;
        }
        return v;
    }

    // Score every adjacent solution in a single scan of the observations.
    // Index zero is the starting solution. A changed bit adds its signed
    // channel value if it was zero, and subtracts it if it was one.
    template <class Observation> void score(int *delta, Observation observation) const {
        memset(delta, 0, (remaining + 1) * sizeof(int));
        for (int i = 0; i < size; ++i) {
            int cost = observation(i);
            if (!cost)
                continue;
            if (value(i, 0))
                cost = -cost;
            for (int j = 0; j < words(remaining); ++j) {
                Word bits = matrix[i * stride + j];
#ifdef WIDE
                // Score full dependency words with masked additions.
                // Leave the last partial word to the sparse walk.
                if (!bits)
                    continue;
                if (64 * j + 64 <= remaining) {
                    auto add = _mm512_set1_epi32(cost);
                    for (int l = 0; l < 64; l += 16) {
                        int *dst = delta + 1 + 64 * j + l;
                        auto a = _mm512_loadu_si512(dst);
                        _mm512_storeu_si512(dst, _mm512_mask_add_epi32(a, (bits >> l) & 65535, a, add));
                    }
                    continue;
                }
#endif
                for (; bits; bits &= bits - 1)
                    delta[1 + 64 * j + first_set64(bits)] += cost;
            }
        }
    }
};

// The short extension graph has 64 lanes and at most 18 copies of
// each observed bit. Fold in wire order before clipping and rounding.
// Use the edge buffer only before the first check message is written.
template <class D> inline bool short_eighth(const D &d) {
    const auto &in = d.in;
    return !D::small && !D::doubled && (long_frames && &d.b == &eighth) && d.z == 64 &&
           in.k >= 161 && in.k <= 260 && 10 * in.k < in.n && !in.opts.known_mask &&
           in.opts.effort == BOBCAT_EFFORT_DEEP && !(in.opts.flags & BOBCAT_FLAG_LOW_RAM_32K);
}

template <class D> __attribute__((noinline)) bool fold_eighth_words(const D &d, int gain) {
    static_assert(!D::doubled);
    const auto &in = d.in;
    if (!in.y.soft || in.y.repeat)
        return false;
    if (in.length == in.n) {
        if (in.m.parts != 1)
            return false;
        // Punctured period. Advance floor(i * 3584 / kept) without
        // dividing for every transmitted parity observation.
        const int kept = in.n - in.k, step = 3584 / kept, rem = 3584 % kept;
        auto value = [&](int i) {
            int v = bounded_max(-127, int(in.y.soft[i]));
            return int16_t(scale_observation(v, gain, in.y.llr_frac_bits, 4095));
        };
        memset(d.x, 0, d.count);
        for (int i = 0; i < 512; ++i)
            d.x[(i / 64) * d.pitch + i % 64] = i < in.k ? value(i) : 12000;
        int pos = 0, acc = 0;
        for (int i = in.k; i < in.n; ++i) {
            d.x[(8 + pos / 64) * d.pitch + pos % 64] = value(i);
            acc += rem;
            pos += step + (acc >= kept);
            if (acc >= kept)
                acc -= kept;
        }
        for (int c = 0; c < 64; ++c) {
            auto dst = d.x + c * d.pitch;
            memcpy(dst + 64, dst, D::lanes * sizeof(*dst));
        }
        return true;
    }
    auto sum = reinterpret_cast<int16_t *>(d.msg);
    const int length = in.length;
    assert(length == in.k + 56 * 64 && 2 * length <= d.b.size() * 64);
    memset(sum, 0, 2 * length);
    for (int i = 0; i < in.n; i += length) {
        int limit = smaller(length, in.n - i);
        int j = 0;
#ifdef __AVX512BW__
        for (; j + 32 <= limit; j += 32) {
            auto y = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in.y.soft + i + j));
            auto v = _mm512_cvtepi8_epi16(_mm256_max_epi8(y, _mm256_set1_epi8(-127)));
            _mm512_storeu_si512(sum + j, _mm512_add_epi16(_mm512_loadu_si512(sum + j), v));
        }
#elif defined(__ARM_NEON)
        for (; j + 8 <= limit; j += 8) {
            auto v = vmax_s8(vld1_s8(in.y.soft + i + j), vdup_n_s8(-127));
            vst1q_s16(sum + j, vaddw_s8(vld1q_s16(sum + j), v));
        }
#endif
        for (; j < limit; ++j)
            sum[j] += bounded_max(-127, int(in.y.soft[i + j]));
    }
    for (int c = 0; c < 64; ++c) {
        auto dst = d.x + c * d.pitch;
        int start = c < 8 ? c * 64 : in.k + (c - 8) * 64;
        int len = c >= 8 ? 64 : smaller(64, bounded_max(0, in.k - start));
        int j = 0;
        if (in.y.llr_frac_bits != 4) {
            for (; j < len; ++j)
                dst[j] = int16_t(scale_observation(sum[start + j], gain, in.y.llr_frac_bits, 4095));
        }
#ifdef __AVX512BW__
        for (; j + 32 <= len; j += 32) {
            auto v = _mm512_sra_epi16(_mm512_loadu_si512(sum + start + j), _mm_cvtsi32_si128(in.scale_shift));
            v = _mm512_min_epi16(_mm512_max_epi16(v, _mm512_set1_epi16(-127)), _mm512_set1_epi16(127));
            auto r = _mm512_add_epi16(_mm512_srai_epi16(v, 15), _mm512_set1_epi16(8));
            v = _mm512_add_epi16(_mm512_mullo_epi16(v, _mm512_set1_epi16(gain)), r);
            _mm512_storeu_si512(dst + j, _mm512_srai_epi16(v, 4));
        }
#endif
        for (; j < len; ++j) {
            int a = smaller(127, bounded_max(-127, sum[start + j] >> in.scale_shift));
            dst[j] = int16_t((a * gain + 8 + (a >> 31)) >> 4);
        }
        std::fill_n(dst + len, 64 - len, 12000);
        memcpy(dst + 64, dst, D::lanes * sizeof(*dst));
    }
    int used = 64 * d.pitch * int(sizeof(*d.x));
    memset(reinterpret_cast<Byte *>(d.x) + used, 0, d.count - used);
    return true;
}

template <class D> inline bool fold_eighth(const D &d, int gain) {
    if constexpr (D::doubled)
        return false;
    else
        return fold_eighth_words(d, gain);
}

// A different direction and channel gain can escape a divergent
// posterior. Only the public gate may spend another verification call.
// Without a verifier insist on closure and strict wire improvement.
template <class D, class P, class G>
__attribute__((noinline)) bool retry_eighth(const D &d, const P &t, Byte *out, G &gate, bool closed, int available) {
    const auto &in = d.in;
    if (closed) {
        // A single small decision is common even after a clean closure.
        // Require a cluster of weak decisions before restarting.
        int weak = 0;
        for (int i = 0; i < in.k; ++i)
            weak += std::abs(int(d.x[(i / 64) * d.pitch + i % 64])) <= 8;
        if (weak < 4)
            return false;
    }
    // Rank only valid alternatives, in discovery order. Re-encoding
    // includes the extension parity omitted by the completion system.
    auto compare = [&](const Byte *trial) {
        if (!memcmp(out, trial, bytes(in.k)))
            return;
        auto first = reinterpret_cast<Byte *>(d.x);
        auto other = first + 512;
        auto scratch = reinterpret_cast<Word *>(first + 1024);
        encode_into(in.m, in.length, in.k, out, first, in.p, scratch);
        encode_into(in.m, in.length, in.k, trial, other, in.p, scratch);
        int delta = 0;
        for (int j = 0; j < in.length; ++j)
            if (get(first, j) != get(other, j))
                delta += get(other, j) ? in.raw_sum(j) : -in.raw_sum(j);
        if (delta < 0)
            memcpy(out, trial, bytes(in.k));
    };
    Byte trial[33];
    if constexpr (!D::small && !D::doubled) {
        if (!closed) {
            // Stage the first completion privately. U1 accepts the
            // first public offer, so it must wait for the comparison.
            Byte result[33];
            bobcat_diag_t diag{};
            typename G::Digest prior[1];
            G stage(gate.opts, diag, result, in.k, prior);
            d.pack(trial);
            if (d.complete(available, trial, stage, false))
                compare(result);
        }
    }
    for (int gain : {36, 44}) {
        if (!fold_eighth(d, gain))
            d.reset(t.scale, gain);
        bool exact = d.advance(t, 12, D::Order::alternating, 1);
        if (!exact && (!closed || d.residual(440) < 440))
            exact = d.advance(t, closed ? 36 : 84, D::Order::alternating, 1);
        if (exact) {
            d.pack(trial);
            compare(trial);
        }
    }
    return gate.offer(out);
}
} // namespace rates
