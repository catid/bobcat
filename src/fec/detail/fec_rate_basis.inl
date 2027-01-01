// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace rates {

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
            for (int j = 0; j < words(remaining); ++j)
                for (Word bits = matrix[i * stride + j]; bits; bits &= bits - 1)
                    delta[1 + 64 * j + first_set64(bits)] += cost;
        }
    }
};

// The short extension graph has 64 lanes and at most 18 copies of
// each observed bit. Fold in wire order before clipping and rounding.
// Use the edge buffer only before the first check message is written.
template <class D> inline bool short_eighth(const D &d) {
    const auto &in = d.in;
    return !D::small && !D::doubled && &d.b == &eighth && d.z == 64 &&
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
            return int16_t((v * gain + 8 + (v >> 31)) >> 4);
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
__attribute__((noinline)) bool retry_eighth(const D &d, const P &t, Byte *out, G &gate, bool closed) {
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
    if (!fold_eighth(d, 36))
        d.reset(t.scale, 36);
    bool exact = d.advance(t, 12, D::Order::alternating, 1);
    if (!exact && !gate.opts.verify_cb && !closed)
        exact = d.advance(t, 84, D::Order::alternating, 1);
    else if (!exact && d.residual(440) < 440) {
        // Keep the long verified retry for a nearly closed word.
        if (gate.opts.verify_cb) {
            exact = d.advance(t, 8, D::Order::alternating, 1);
            if (!exact && d.residual(160) < 160)
                exact = d.advance(t, 28, D::Order::alternating, 1);
        } else
            exact = d.advance(t, 36, D::Order::alternating, 1);
    }
    Byte trial[33];
    d.pack(trial);
    if (gate.opts.verify_cb)
        return gate.offer(trial);
    if (!exact || !memcmp(out, trial, bytes(in.k)))
        return false;
    // The posterior is dead. One period fits in 481 bytes.
    auto first = reinterpret_cast<Byte *>(d.x);
    auto other = first + 512;
    auto scratch = reinterpret_cast<Word *>(first + 1024);
    encode_into(in.m, in.length, in.k, out, first, in.p, scratch);
    encode_into(in.m, in.length, in.k, trial, other, in.p, scratch);
    int delta = 0;
    for (int j = 0; j < in.length; ++j)
        if (get(first, j) != get(other, j))
            delta += get(other, j) ? in.raw_sum(j) : -in.raw_sum(j);
    return delta < 0 && gate.offer(trial);
}
} // namespace rates
