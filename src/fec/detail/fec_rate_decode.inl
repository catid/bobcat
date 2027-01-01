// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_rate_basis.inl"

namespace rates {

// Each channel coordinate contributes once, before quantization. The
// maximum sum of absolute Q4 inputs is 65536 * 127, which fits in int.
struct FoldedSearch : Folded {
    using Folded::Folded;
    int observation(const Channel &y, int n, int i) const {
        if (partial(n)) {
            int j = copy_position(i);
            return y[i] + (j < n ? y[j] : 0);
        }
        int sum = 0;
        for (; i < n; i += length)
            sum += y[i];
        return sum;
    }
    bool clean(int n, const Channel &y, Byte *mem, Gate &gate) const {
        if (k >= 11 && k <= 16 && n > length && (!y[0] || (y[0] < 0) != (y[length] < 0)))
            return false;
        Byte msg[bytes_max]{};
        int x = 0;
        for (int i = 0; i < k; ++i) {
            int at = k <= 10 ? (1 << i) - 1 : k <= 16 ? i : 8 * i;
            x = (x & (states - 1)) << 1;
            int u = (y[at] < 0) ^ (k > 16 && __builtin_parity(x & taps[0]));
            x |= u;
            if (u)
                flip(msg, i);
        }
        encode(n, msg, mem);
        for (int i = 0; i < n; ++i)
            if (!y[i] || get(mem, i) != (y[i] < 0))
                return false;
        return gate.offer(msg);
    }

    static constexpr int bytes_max = maximum / 8, ticks = maximum + 8;
    struct Item {
        int score;
        Byte msg[bytes_max];
    };
    struct List {
        Item best[64];
        int count;
        void insert(int score, const Byte *msg, int size, int limit) {
            if (count == limit && score >= best[count - 1].score)
                return;
            int i = count == limit ? count - 1 : count++;
            while (i && best[i - 1].score > score) {
                best[i] = best[i - 1];
                --i;
            }
            best[i].score = score;
            memcpy(best[i].msg, msg, size);
        }
        bool offer(Gate &gate) const {
            for (int i = 0; i < count; ++i)
                if (gate.offer(best[i].msg))
                    return true;
            return false;
        }
    };

    struct Walsh {
        int value[1024], a[4096];
        uint16_t col[1024];
        List list;
    };
    static_assert(sizeof(Walsh) <= 32768);
#ifdef WIDE
    // For 11..16 bits the same 1024 observations repeat in wire order.
    // The largest folded magnitude is 64 * 127. Keep the transform in
    // 32 bits because its final bound is n * 127.
    __attribute__((noinline, aligned(32))) bool tiny_soft(int n, const Llr *q, Walsh &w, Gate &gate,
                                             int known, int target) const {
        const int limit = gate.opts.verify_cb ? 64 : 1;
        for (int i = 0; i < 1024; i += 32) {
            auto sum = _mm512_setzero_si512();
            for (int j = i; j < n; j += 1024) {
                auto v = j + 32 <= n ? _mm256_loadu_si256(reinterpret_cast<const __m256i *>(q + j))
                                     : _mm256_maskz_loadu_epi8((1u << (n - j)) - 1, q + j);
                v = _mm256_max_epi8(v, _mm256_set1_epi8(-127));
                sum = _mm512_add_epi16(sum, _mm512_cvtepi8_epi16(v));
            }
            _mm512_storeu_si512(w.value + i, _mm512_cvtepi16_epi32(_mm512_castsi512_si256(sum)));
            _mm512_storeu_si512(w.value + i + 16, _mm512_cvtepi16_epi32(_mm512_extracti64x4_epi64(sum, 1)));
        }
        for (int i = 0; i < 1024; ++i)
            w.col[i] = uint16_t(column(i));
        const int bins = smaller(4096, 1 << k);
        for (int base = 0; base < (1 << k); base += bins) {
            memset(w.a, 0, bins * sizeof(int));
            // Only bits 12..15 of base can be set. The parity of the
            // selected nibble supplies the sign of each folded column.
            for (int i = 0; i < 1024; ++i) {
                int sign = (0x6996 >> ((base & w.col[i]) >> 12)) & 1;
                w.a[w.col[i] & (bins - 1)] += (w.value[i] ^ -sign) + sign;
            }
            // XOR the lane number with 1, 2, 4 and 8. Join the two
            // transforms before storing to save a pass over the bins.
            auto transform = [](__m512i v) {
                auto stage = [&](__m512i other, __mmask16 high) {
                    v = _mm512_mask_sub_epi32(_mm512_add_epi32(other, v), high, other, v);
                };
                stage(_mm512_shuffle_epi32(v, _MM_PERM_CDAB), 0xaaaa);
                stage(_mm512_shuffle_epi32(v, _MM_PERM_BADC), 0xcccc);
                stage(_mm512_shuffle_i32x4(v, v, _MM_PERM_CDAB), 0xf0f0);
                stage(_mm512_shuffle_i32x4(v, v, _MM_PERM_BADC), 0xff00);
                return v;
            };
            for (int j = 0; j < bins; j += 32) {
                auto a = transform(_mm512_loadu_si512(w.a + j));
                auto b = transform(_mm512_loadu_si512(w.a + j + 16));
                _mm512_storeu_si512(w.a + j, _mm512_add_epi32(a, b));
                _mm512_storeu_si512(w.a + j + 16, _mm512_sub_epi32(a, b));
            }
            for (int h = 32; h < bins; h *= 2)
                for (int l = 0; l < bins; l += 2 * h)
                    for (int j = l; j < l + h; j += 16) {
                        auto a = _mm512_loadu_si512(w.a + j), b = _mm512_loadu_si512(w.a + j + h);
                        _mm512_storeu_si512(w.a + j, _mm512_add_epi32(a, b));
                        _mm512_storeu_si512(w.a + j + h, _mm512_sub_epi32(a, b));
                    }
            for (int i = 0; i < bins; i += 16) {
                // A full list can only improve. Keep the original word order for ties.
                unsigned candidates = 0xffff;
                if (w.list.count == limit)
                    candidates = _mm512_cmpgt_epi32_mask(_mm512_loadu_si512(w.a + i),
                                                         _mm512_set1_epi32(-w.list.best[limit - 1].score));
                // Keep the mask in a general register for the ordered bit scan.
                asm("" : "+r"(candidates));
                for (; candidates; candidates &= candidates - 1) {
                    int j = i + first_set32(candidates), word = base + j;
                    if ((word & known) == target) {
                        Byte msg[] = {Byte(word), Byte(word >> 8)};
                        w.list.insert(-w.a[j], msg, 2, limit);
                    }
                }
            }
        }
        return w.list.offer(gate);
    }
#endif
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool tiny(int n, const Channel &y, Byte *mem, Gate &gate) const {
        auto &w = *block::activate<Walsh>(mem);
        w.list.count = 0;
        const int words = 1 << k, bins = smaller(words, 4096);
        int known = 0, target = 0;
        if (gate.opts.known_mask)
            for (int j = 0; j < k; ++j)
                if (get(gate.opts.known_mask, j)) {
                    known |= 1 << j;
                    target |= get(gate.opts.known_bits, j) << j;
                }
#ifdef WIDE
        if (k >= 11 && y.soft && !y.repeat)
            return tiny_soft(n, y.soft, w, gate, known, target);
        for (int i = 0; i < length; ++i) {
            w.value[i] = observation(y, n, i);
            w.col[i] = uint16_t(column(i));
        }
#else
        // These columns repeat at most 64 times. Accumulate in wire
        // order, then widen before the unchanged Walsh transform.
        if (k >= 11 && y.soft && !y.repeat) {
            int16_t sums[1024];
            collect(n, y, sums);
            for (int i = 0; i < 1024; ++i)
                w.value[i] = sums[i];
        } else {
            for (int i = 0; i < length; ++i)
                w.value[i] = observation(y, n, i);
        }
        for (int i = 0; i < length; ++i)
            w.col[i] = uint16_t(column(i));
#endif
        for (int base = 0; base < words; base += bins) {
            memset(w.a, 0, sizeof(int) * bins);
            for (int i = 0; i < length; ++i)
                w.a[w.col[i] & (bins - 1)] += __builtin_parity(base & w.col[i]) ? -w.value[i] : w.value[i];
            for (int h = 1; h < bins; h *= 2)
                for (int l = 0; l < bins; l += 2 * h)
                    for (int j = l; j < l + h; ++j) {
                        int a = w.a[j], b = w.a[j + h];
                        w.a[j] = a + b;
                        w.a[j + h] = a - b;
                    }
            for (int i = 0; i < bins; ++i) {
                int word = base + i;
                if ((word & known) != target)
                    continue;
                Byte msg[] = {Byte(word), Byte(word >> 8)};
                w.list.insert(-w.a[i], msg, 2, gate.opts.verify_cb ? 64 : 1);
            }
        }
        return w.list.offer(gate);
    }

    // Add complete rows in wire order. A column has at most 249 inputs
    // after the Q4 clamp, so every partial sum also fits a signed word.
    __attribute__((noinline)) void collect(int n, const Channel &y, int16_t *dst) const {
        if (!y.soft || y.repeat || partial(n)) {
            for (int j = 0; j < length; ++j)
                dst[j] = int16_t(observation(y, n, j));
            return;
        }
        memset(dst, 0, length * sizeof(*dst));
        int i = 0;
#if defined(__AVX512BW__) || defined(__ARM_NEON)
        // Combine complete pairs before updating the accumulator.
        // Clamping each input separately preserves the -128 convention.
        for (; i + 2 * length <= n; i += 2 * length) {
            const Llr *p = y.soft + i;
            int j = 0;
#ifdef __AVX512BW__
            auto read = [](const Llr *src) {
                auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src));
                return _mm512_cvtepi8_epi16(_mm256_max_epi8(a, _mm256_set1_epi8(-127)));
            };
            for (; j + 32 <= length; j += 32) {
                auto v = _mm512_add_epi16(read(p + j), read(p + j + length));
                _mm512_storeu_si512(dst + j, _mm512_add_epi16(_mm512_loadu_si512(dst + j), v));
            }
#else
            for (; j + 8 <= length; j += 8) {
                auto a = vmax_s8(vld1_s8(p + j), vdup_n_s8(-127));
                auto b = vmax_s8(vld1_s8(p + j + length), vdup_n_s8(-127));
                vst1q_s16(dst + j, vaddq_s16(vld1q_s16(dst + j), vaddl_s8(a, b)));
            }
#endif
            for (; j < length; ++j)
                dst[j] += bounded_max(-127, int(p[j])) + bounded_max(-127, int(p[j + length]));
        }
#endif
        for (; i < n; i += length) {
            const int end = smaller(length, n - i);
            const Llr *p = y.soft + i;
            int j = 0;
#if defined(__AVX512BW__)
            for (; j + 32 <= end; j += 32) {
                auto x = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p + j));
                auto v = _mm512_cvtepi8_epi16(_mm256_max_epi8(x, _mm256_set1_epi8(-127)));
                _mm512_storeu_si512(dst + j, _mm512_add_epi16(_mm512_loadu_si512(dst + j), v));
            }
#elif defined(__AVX2__)
            for (; j + 16 <= end; j += 16) {
                auto x = _mm_loadu_si128(reinterpret_cast<const __m128i *>(p + j));
                auto v = _mm256_max_epi16(_mm256_cvtepi8_epi16(x), _mm256_set1_epi16(-127));
                auto d = reinterpret_cast<__m256i *>(dst + j);
                _mm256_storeu_si256(d, _mm256_add_epi16(_mm256_loadu_si256(d), v));
            }
#elif defined(__ARM_NEON)
            for (; j + 8 <= end; j += 8) {
                auto v = vmax_s8(vld1_s8(p + j), vdup_n_s8(-127));
                vst1q_s16(dst + j, vaddw_s8(vld1q_s16(dst + j), v));
            }
#endif
            for (; j < end; ++j)
                dst[j] += bounded_max(-127, int(p[j]));
        }
    }
    struct Work {
        int a[states], b[states], cost[256];
    };
    struct Lookup {
        Byte sym[states], check[maximum];
    };
    static int next(int s, int u) { return (2 * s + u) & (states - 1); }
    struct Compact : Lookup {
        Byte winner[ticks][states / 8];
        struct Replay {
            // At k >= 17 a folded coordinate contains at most 249
            // samples. A pair therefore costs at most 63246.
            uint16_t pair[ticks + memory][4][4];
            struct Entry {
                int tag, excess;
            } cache[256];
            List list;
            int cost(int i, int x) const {
                const auto &p = pair[i];
                return p[0][x & 3] + p[1][(x >> 2) & 3] + p[2][(x >> 4) & 3] + p[3][x >> 6];
            }
        };
        union {
            Work w;
            Replay replay;
        };
        int decision(int i, int s) const { return get(winner[i], s); }
        int forced(int i, int s, int u, int end) {
            return u != decision(i, s) ? excess(i, s, end) : 0;
        }
        int excess(int i, int s, int end) {
            int tag = i * states + s + 1;
            auto &entry = replay.cache[(i * 131 + s + (s >> 8)) & 255];
            if (entry.tag == tag)
                return entry.excess;
            int a = s, b = s, u = decision(i, s), v = 1 - u, delta = 0;
            do {
                delta += replay.cost(i, sym[b] ^ (255 * v)) - replay.cost(i, sym[a] ^ (255 * u));
                a = next(a, u);
                b = next(b, v);
                ++i;
                u = i < end ? decision(i, a) : 0;
                v = i < end ? decision(i, b) : 0;
            } while (a != b);
            entry = {tag, delta};
            return delta;
        }
    };
    struct Full : Lookup {
        int16_t samples[8 * (ticks + memory)];
        Work w;
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
        int16_t left[states], right[states];
        bool narrow_cost;
#endif
        uint16_t branch[(ticks - memory + 1) * states];
        Byte high[(ticks - memory + 1) * states];
        static int index(int i, int j) {
            return (i < memory ? (1 << i) - 1 : (i - memory + 1) * states - 1) + j;
        }
        List list;
        int decision(int i, int s) const { return branch[index(i, s)] & 1; }
        int forced(int i, int s, int u, int end) const {
            return excess(i, s, end) & -(u ^ decision(i, s));
        }
        int excess(int i, int s, int) const {
            int at = index(i, s);
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
            if (narrow_cost)
                return branch[at] >> 1;
#endif
            return (branch[at] >> 1) + (int(high[at]) << 15);
        }
    };
    static_assert(sizeof(Compact) <= 32768 && sizeof(Full) <= 524288);
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
#if !defined(__AVX512BW__)
    __attribute__((noinline)) void narrow_step(int i, const int16_t *q, int mag, const int16_t *prev,
                                               int16_t *curr, Full &f) const {
        // Each half-symbol selects a nonnegative cost. Split its
        // 16 word entries by byte so a single byte shuffle can
        // address all entries on each of the narrower targets.
        using Bytes = uint8_t __attribute__((vector_size(16)));
        using Half = uint16_t __attribute__((vector_size(16)));
        struct Table {
            Bytes lo, hi;
        };
        auto table = [](const int16_t *v) {
            Half sum{};
            for (int b = 0; b < 3; ++b) {
                const Half bits = {0, 1, 2, 3, 4, 5, 6, 7};
                const Half pos = Half{} + uint16_t(bounded_max(0, int(v[b])));
                const Half neg = Half{} + uint16_t(bounded_max(0, -v[b]));
                const uint16_t bit = uint16_t(1u << b);
                sum += (bits & bit) != 0 ? pos : neg;
            }
            auto l = Bytes(sum + uint16_t(bounded_max(0, -v[3])));
            auto h = Bytes(sum + uint16_t(bounded_max(0, int(v[3]))));
            return Table{__builtin_shufflevector(l, h, 0, 2, 4, 6, 8, 10, 12, 14,
                                                  16, 18, 20, 22, 24, 26, 28, 30),
                         __builtin_shufflevector(l, h, 1, 3, 5, 7, 9, 11, 13, 15,
                                                  17, 19, 21, 23, 25, 27, 29, 31)};
        };
        auto lookup = [](Bytes t, Bytes idx) {
#if defined(__AVX2__)
            return Bytes(_mm_shuffle_epi8((__m128i)t, (__m128i)idx));
#elif defined(__ARM_NEON)
            return vqtbl1q_u8(t, idx);
#else
            return Bytes(wasm_i8x16_swizzle((v128_t)t, (v128_t)idx));
#endif
        };
        const Table low = table(q), high = table(q + 4);
        for (int j = 0; j < states / 2; j += 16) {
            Bytes idx;
            memcpy(&idx, f.sym + j, sizeof idx);
            const Bytes l = idx & 15, h = idx >> 4;
            const Bytes ll = lookup(low.lo, l), lh = lookup(low.hi, l);
            const Bytes hl = lookup(high.lo, h), hh = lookup(high.hi, h);
#if defined(__AVX2__)
            using V = uint16_t __attribute__((vector_size(32)));
            auto join = [](Bytes a, Bytes b) {
                return V(__builtin_shufflevector(a, b, 0, 16, 1, 17, 2, 18, 3, 19,
                                                  4, 20, 5, 21, 6, 22, 7, 23,
                                                  8, 24, 9, 25, 10, 26, 11, 27,
                                                  12, 28, 13, 29, 14, 30, 15, 31));
            };
#else
            using V = Half;
#endif
            auto step = [&](int s, V x) {
                V a, b;
                memcpy(&a, prev + 2 * s, sizeof a);
                memcpy(&b, prev + 2 * s + sizeof a / 2, sizeof b);
#if defined(__AVX2__)
                const V p = __builtin_shufflevector(a, b, 0, 2, 4, 6, 8, 10, 12, 14,
                                                    16, 18, 20, 22, 24, 26, 28, 30);
                const V v = __builtin_shufflevector(a, b, 1, 3, 5, 7, 9, 11, 13, 15,
                                                    17, 19, 21, 23, 25, 27, 29, 31);
#else
                const V p = __builtin_shufflevector(a, b, 0, 2, 4, 6, 8, 10, 12, 14);
                const V v = __builtin_shufflevector(a, b, 1, 3, 5, 7, 9, 11, 13, 15);
#endif
                const V z = uint16_t(mag) - x;
                auto write = [&](int at, V first, V second) {
                    V best = first;
                    if (i < k + checks) {
                        // Both candidates fit signed words. Subtract the all-ones
                        // mask to set the low bit only on a strict win.
                        using Signed = int16_t __attribute__((vector_size(sizeof(V))));
                        const auto win = Signed(second) < Signed(first);
                        best = win ? second : first;
                        const V gap = win ? first - second : second - first;
                        const V data = (gap + gap) - V(win);
                        memcpy(f.branch + Full::index(i, at), &data, sizeof data);
                    }
                    memcpy(curr + at, &best, sizeof best);
                };
                write(s, p + x, v + z);
                write(s + states / 2, p + z, v + x);
            };
#if defined(__AVX2__)
            step(j, join(ll, lh) + join(hl, hh));
#else
            auto lower = [](Bytes a, Bytes b) {
                return V(__builtin_shufflevector(a, b, 0, 16, 1, 17, 2, 18, 3, 19,
                                                  4, 20, 5, 21, 6, 22, 7, 23));
            };
            auto upper = [](Bytes a, Bytes b) {
                return V(__builtin_shufflevector(a, b, 8, 24, 9, 25, 10, 26, 11, 27,
                                                  12, 28, 13, 29, 14, 30, 15, 31));
            };
            step(j, lower(ll, lh) + lower(hl, hh));
            step(j + 8, upper(ll, lh) + upper(hl, hh));
#endif
        }
    }
#endif
    // Any complete path pays at most the sum of the absolute folded
    // observations. On this path both the costs and their differences
    // fit signed words. Twice the gap plus the decision fits unsigned.
    __attribute__((noinline)) bool narrow(Full &f) const {
        // The sum cannot exceed 127*n. Accumulate in 32-bit lanes to
        // test the signed-word bound only once per frame.
        int bound = 0;
#if defined(__AVX512BW__)
        int j = 0;
        auto sum = _mm512_setzero_si512();
        for (; j + 32 <= length; j += 32) {
            auto a = _mm512_abs_epi16(_mm512_loadu_si512(f.samples + j));
            sum = _mm512_add_epi32(sum, _mm512_madd_epi16(a, _mm512_set1_epi16(1)));
        }
        bound = _mm512_reduce_add_epi32(sum);
        for (; j < length; ++j)
            bound += std::abs(f.samples[j]);
#elif defined(__ARM_NEON)
        auto sum = vdupq_n_s32(0);
        for (int j = 0; j < length; j += 8)
            sum = vpadalq_s16(sum, vabsq_s16(vld1q_s16(f.samples + j)));
        bound = vaddvq_s32(sum);
#else
        for (int j = 0; j < length; ++j)
            bound += std::abs(f.samples[j]);
#endif
        if (bound > 32767)
            return false;
        auto *prev = f.left, *curr = f.right;
        memset(prev, 0, sizeof f.left);
#if defined(__AVX512BW__)
        const auto even = _mm512_set_epi16(62, 60, 58, 56, 54, 52, 50, 48, 46, 44, 42, 40, 38, 36, 34, 32,
                                           30, 28, 26, 24, 22, 20, 18, 16, 14, 12, 10, 8, 6, 4, 2, 0);
        const auto one = _mm512_set1_epi16(1);
        const auto odd = _mm512_add_epi16(even, one);
#endif
        for (int i = length / 8 - 1; i >= 0; --i) {
            auto *q = f.samples + 8 * i;
            int mag = 0;
            for (int b = 0; b < 8; ++b)
                mag += std::abs(q[b]);
            if (i < memory) {
                int *cost = f.w.cost;
                int base = 0;
                for (int b = 0; b < 8; ++b)
                    base += bounded_max(0, -q[b]);
                cost[0] = base;
                for (int b = 0; b < 8; ++b)
                    for (int h = 0; h < (1 << b); ++h)
                        cost[h + (1 << b)] = cost[h] + q[b];
                for (int j = 0; j < (1 << i); ++j) {
                    int x = cost[f.sym[j]];
                    int a = prev[2 * j] + x, b = prev[2 * j + 1] + mag - x;
                    curr[j] = smaller(a, b);
                    f.branch[Full::index(i, j)] = 2 * std::abs(a - b) + (b < a);
                }
            } else {
#if defined(__AVX512BW__)
                // Each nibble selects a signed sum. Duplicate both tables
                // in the upper lanes so index bit four is immaterial.
                auto table = [](const int16_t *v) {
                    auto t = _mm512_setzero_si512();
                    for (int b = 0; b < 4; ++b) {
                        constexpr unsigned mask[] = {0xaaaaaaaa, 0xcccccccc, 0xf0f0f0f0, 0xff00ff00};
                        auto x = _mm512_set1_epi16(v[b]);
                        t = _mm512_add_epi16(t, _mm512_mask_sub_epi16(x, ~mask[b],
                                                                      _mm512_setzero_si512(), x));
                    }
                    return t;
                };
                auto lo = table(q), hi = table(q + 4);
                auto total = _mm512_set1_epi16(mag);
                for (int j = 0; j < states / 2; j += 32) {
                    auto l = _mm512_loadu_si512(prev + 2 * j);
                    auto r = _mm512_loadu_si512(prev + 2 * j + 32);
                    auto p = _mm512_permutex2var_epi16(l, even, r);
                    auto idx = _mm512_cvtepu8_epi16(_mm256_loadu_si256((const __m256i *)(f.sym + j)));
                    auto delta = _mm512_add_epi16(_mm512_permutexvar_epi16(idx, lo),
                                                  _mm512_permutexvar_epi16(_mm512_srli_epi16(idx, 4), hi));
                    // The top bit complements every output and drops out
                    // of the successor state. Twice the cost is in [0, 65534].
                    auto x = _mm512_srli_epi16(_mm512_add_epi16(total, delta), 1);
                    auto z = _mm512_sub_epi16(total, x);
                    if (i >= k + checks) {
                        _mm512_storeu_si512(curr + j, _mm512_add_epi16(p, x));
                        _mm512_storeu_si512(curr + j + states / 2, _mm512_add_epi16(p, z));
                        continue;
                    }
                    auto v = _mm512_permutex2var_epi16(l, odd, r);
                    auto write = [&](int s, __m512i a, __m512i b) {
                        auto gap = _mm512_abs_epi16(_mm512_sub_epi16(a, b));
                        auto twice = _mm512_add_epi16(gap, gap);
                        auto data = _mm512_mask_add_epi16(twice, _mm512_cmpgt_epi16_mask(a, b), twice, one);
                        _mm512_storeu_si512(curr + s, _mm512_min_epi16(a, b));
                        _mm512_storeu_si512(f.branch + Full::index(i, s), data);
                    };
                    write(j, _mm512_add_epi16(p, x), _mm512_add_epi16(v, z));
                    write(j + states / 2, _mm512_add_epi16(p, z), _mm512_add_epi16(v, x));
                }
#else
                narrow_step(i, q, mag, prev, curr, f);
#endif
            }
            std::swap(prev, curr);
        }
        return true;
    }
#endif
    template <bool low, class Store>
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    void build(int n, const Channel &y, Store &store, const Gate &gate) const {
        Work &w = store.w;
        if constexpr (!low)
            collect(n, y, store.samples);
        // The eight parity outputs are linear in the state bits.
        store.sym[0] = 0;
        for (int h = 1; h < states; h *= 2) {
            const Byte mask = Byte(symbol(2 * h));
            for (int j = 0; j < h; ++j)
                store.sym[h + j] = store.sym[j] ^ mask;
        }
        for (int j = 0; j < k; ++j)
            store.check[j] = Byte(column(j));
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
        if constexpr (!low) {
            store.narrow_cost = !gate.opts.known_mask && narrow(store);
            if (store.narrow_cost)
                return;
        }
#endif
        int *prev = w.a, *curr = w.b;
        memset(prev, 0, sizeof w.a);
        for (int i = length / 8 - 1; i >= 0; --i) {
            w.cost[0] = 0;
            for (int j = 0; j < 8; ++j) {
                int v;
                if constexpr (low)
                    v = observation(y, n, 8 * i + j);
                else
                    v = store.samples[8 * i + j];
                for (int t = 0; t < (1 << j); ++t) {
                    w.cost[t + (1 << j)] = w.cost[t] + bounded_max(0, v);
                    w.cost[t] += bounded_max(0, -v);
                }
            }
            bool fixed = i < k && gate.opts.known_mask && get(gate.opts.known_mask, i);
            int force = fixed ? get(gate.opts.known_bits, i) : 0;
            if constexpr (low)
                if (i < k + checks)
                    memset(store.winner[i], 0, states / 8);
            if constexpr (!low) {
                // Both halves have the same successors and complementary
                // outputs. Share the two costs and two suffix loads.
                if (i >= memory && i < k + checks && !fixed) {
                    for (int j = 0; j < states / 2; ++j) {
                        int p = prev[2 * j], v = prev[2 * j + 1];
                        int x = w.cost[store.sym[j]], z = w.cost[255 ^ store.sym[j]];
                        auto write = [&](int at, int a, int b) {
                            curr[at] = smaller(a, b);
                            int data = 2 * std::abs(b - a) + (b < a);
                            store.branch[Full::index(i, at)] = uint16_t(data);
                            store.high[Full::index(i, at)] = Byte(data >> 16);
                        };
                        write(j, p + x, v + z);
                        write(j + states / 2, p + z, v + x);
                    }
                    std::swap(prev, curr);
                    continue;
                }
            }
            int live = i < memory ? 1 << i : states;
            for (int j = 0; j < live; ++j) {
                int a = prev[next(j, 0)] + w.cost[store.sym[j]];
                if (i >= k + checks) {
                    curr[j] = a;
                    continue;
                }
                int b = prev[next(j, 1)] + w.cost[255 ^ store.sym[j]];
                int bit = fixed ? force : b < a;
                curr[j] = bit ? b : a;
                if constexpr (low) {
                    store.winner[i][j / 8] |= Byte(bit << (j % 8));
                } else {
                    int data = 2 * std::abs(b - a) + bit;
                    store.branch[Full::index(i, j)] = uint16_t(data);
                    store.high[Full::index(i, j)] = Byte(data >> 16);
                }
            }
            std::swap(prev, curr);
        }
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool compact(int n, const Channel &y, Byte *mem, Gate &gate) const {
        auto &c = *block::activate<Compact>(mem);
        block::activate<Work>(&c.w);
        build<true>(n, y, c, gate);
        auto &replay = *block::activate<Compact::Replay>(&c.replay);
        memset(replay.cache, 0, sizeof replay.cache);
        for (int i = 0; i < length / 8; ++i)
            for (int j = 0; j < 4; ++j) {
                int a = observation(y, n, 8 * i + 2 * j);
                int b = observation(y, n, 8 * i + 2 * j + 1);
                auto &p = replay.pair[i][j];
                p[0] = bounded_max(0, -a) + bounded_max(0, -b);
                p[1] = p[0] + a;
                p[2] = p[0] + b;
                p[3] = p[1] + b;
            }
        return search(c, replay.list, gate);
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool full(int n, const Channel &y, Byte *mem, Gate &gate) const {
        auto &f = *block::activate<Full>(mem);
        build<false>(n, y, f, gate);
        return search(f, f.list, gate, true);
    }

    template <class Store>
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool search(Store &f, List &list, Gate &gate, bool extend = false) const {
        // Follow the winning suffix in one pass. Only an alternative
        // within the current bound needs a return address.
        struct Fork {
            int tick, state, cost, check, pending;
        };
        Fork path[maximum];
        Byte msg[bytes_max]{};
        int previous = -1, bound = 0;
        constexpr int limits[] = {24000, 80000, 240000, 800000};
        int stage = gate.first_effort(), work = 0, limit = limits[stage];
        const bool verified = gate.opts.verify_cb != nullptr;
        auto stop = [&]() {
            gate.stage = static_cast<bobcat_effort_t>(stage);
            if (list.offer(gate))
                return true;
            if (stage < int(gate.opts.effort)) {
                limit = limits[++stage];
                return false;
            }
            // The original DEEP prefix, including any partial list, has
            // been offered. Continue only with unused verification calls.
            if (extend && verified && stage == 3 && limit == limits[3] && checks == 8 &&
                !gate.opts.known_mask) {
                limit += 520000;
                return false;
            }
            return true;
        };
        while (true) {
            list.count = 0;
            int next_cost = INT_MAX, depth = 0;
            int i = 0, state = 0, cost = 0, check = 0, pending = 0;
            for (;;) {
                // Charge the three original visits per internal node.
                // Two are pending on the first child, one on the second.
                // Only a leaf or the end of the pass can change the list.
                work += 3 * (k - i);
                for (; i < k; ++i) {
                    int u = f.decision(i, state);
                    int shift = i & 7;
                    msg[i / 8] = Byte((msg[i / 8] & ((1 << shift) - 1)) | (u << shift));
                    if (!gate.opts.known_mask || !get(gate.opts.known_mask, i)) {
                        int alt = cost + f.excess(i, state, k + checks);
                        if (alt <= bound)
                            path[depth++] = {i, next(state, u ^ 1), alt,
                                             check ^ (f.check[i] & (u - 1)), pending + 1};
                        else
                            next_cost = smaller(next_cost, alt);
                    }
                    state = next(state, u);
                    check ^= f.check[i] & -u;
                    pending += 2;
                }
                if (work - pending >= limit && stop())
                    return gate.accepted;
                ++work;
                for (int j = 0; j < checks; ++j) {
                    int u = (check >> j) & 1;
                    cost += f.forced(k + j, state, u, k + checks);
                    state = next(state, u);
                }
                if (cost > bound)
                    next_cost = smaller(next_cost, cost);
                else if (cost > previous)
                    list.insert(cost, msg, bytes(k), verified ? 64 : 1);
                if (!depth)
                    break;
                const Fork &fork = path[--depth];
                flip(msg, fork.tick);
                i = fork.tick + 1;
                state = fork.state;
                cost = fork.cost;
                check = fork.check;
                pending = fork.pending;
            }
            if (work > limit && stop())
                return gate.accepted;
            gate.stage = static_cast<bobcat_effort_t>(stage);
            if (list.offer(gate))
                return true;
            if (next_cost == INT_MAX)
                break;
            previous = bound;
            bound = next_cost + 12;
        }
        return false;
    }
};

static __attribute__((noinline)) bool folded(int n, int k, const Channel &y, Byte *mem, Gate &gate,
                                             bool low, bool greedy) {
    FoldedSearch code(k);
    if (code.clean(n, y, mem, gate) || greedy)
        return gate.accepted;
    gate.stage = gate.opts.effort;
    if (k <= 16)
        return code.tiny(n, y, mem, gate);
    return low ? code.compact(n, y, mem, gate) : code.full(n, y, mem, gate);
}

struct Input {
    const Match &m;
    const Layout &p;
    const Channel &y;
    int n, k, length, first;
    const bobcat_decode_opts_t &opts;
    int scale_shift = 0;

    bool mid_lift() const {
        return m.z == 64 && n <= 8192 && 5 * k >= n && !m.base->E &&
               !(opts.flags & BOBCAT_FLAG_LOW_RAM_32K);
    }
    bool pinned(int i) const { return opts.known_mask && i < k && get(opts.known_mask, i); }
    int bias(int i, int limit) const { return get(opts.known_bits, i) ? -limit : limit; }

    int raw_sum(int i) const {
        int v = y[i];
        for (i += length; i < n; i += length)
            v += y[i];
        return v;
    }
    int value(int i) const {
        int v = raw_sum(i) >> scale_shift;
        return smaller(127, bounded_max(-127, v));
    }
    // Only complete transmission periods are accelerated. The five-sixths
    // profile has a shortened data column and a punctured parity sequence.
    bool accelerated() const {
        return n >= 4096 && n <= 65536 && !(n & (n - 1)) && n == length && !opts.known_mask &&
               !(opts.flags & BOBCAT_FLAG_LOW_RAM_32K) && opts.effort == BOBCAT_EFFORT_DEEP &&
               (8 * k == n || 4 * k == n || 2 * k == n || 4 * k == 3 * n || k == (5 * n + 3) / 6 ||
                8 * k == 7 * n);
    }

    // A failed visible parity equation proves the hard slice inconsistent.
    // Substitute a directly computed auxiliary column where necessary.
    // An unavailable symbol disqualifies the equation, never the word.
    __attribute__((noinline)) bool possible(const Byte *code) const {
        const Base &b = *m.base;
        const int z = m.z, root = b.K + b.P, count = length - k;
        auto bitAt = [&](int c, int lane) {
            if (c < b.K) {
                int i = (c - first) * z + lane;
                return i >= 0 && i < k ? get(code, i) : 0;
            }
            if (c >= root)
                return -1;
            int at = (c - b.K) * z + lane;
            if (count == b.P * z)
                return int(y[k + at] < 0);
            int part = at % m.parts, kept = (count + m.parts - 1 - part) / m.parts, span = b.P * z / m.parts;
            int i = int((uint64_t(at / m.parts) * kept + span - 1) / span) * m.parts + part;
            return i < count && m.parity(i, count) == c * z + lane ? int(y[k + i] < 0) : -1;
        };
        int tested = 0;
        for (int r = 0; r < b.rows() && tested < 8; ++r) {
            if (r > b.P - b.E && r < b.P - b.E + b.H)
                continue;
            for (int l = 0; l < 8 && tested < 8; ++l) {
                int v = 0;
                for (int j = b.start[r]; j < b.start[r + 1] && v >= 0; ++j) {
                    int c = b.edge[j].col, u = l + p.rotation[j];
                    if (u >= z)
                        u -= z;
                    if (c <= root)
                        v ^= bitAt(c, u);
                    else {
                        int row = c - b.K - b.E;
                        for (int h = b.start[row]; h < b.start[row + 1] && v >= 0; ++h)
                            if (b.edge[h].col != c) {
                                int a = u + p.rotation[h];
                                v ^= bitAt(b.edge[h].col, a >= z ? a - z : a);
                            }
                    }
                }
                if (v > 0)
                    return false;
                tested += v == 0;
                if (v < 0 && count == b.P * z)
                    break;
            }
        }
        return true;
    }
    __attribute__((noinline)) bool consistent(Byte *code, bool greedy) const {
        // A valid repeated word has equal signs one period apart.
        // Reject a contradictory hard slice before re-encoding all
        // copies. Agreement alone never admits a candidate.
        if (length < n) {
            int probe = smaller(32, n - length);
            for (int i = 0; i < probe; ++i)
                if ((y[i] < 0) != (y[length + i] < 0))
                    return false;
        }
        // The same visible checks also apply to shortened high-rate
        // graphs. The inverse below only tests transmitted positions.
        if (!greedy && (accelerated() || (n >= 12288 && 10 * k >= 7 * n && n == length && !m.base->E)) &&
            !possible(code))
            return false;
        // Encoding reads the entire systematic part before writing.
        if (greedy)
            encode(m, n, k, code, code, p);
        else
            encode_into(m, n, k, code, code, p, reinterpret_cast<Word *>(code + 8192));
        for (int i = 0; i < n; i++)
            if ((greedy && !y[i]) || get(code, i) != (y[i] < 0))
                return false;
        if (k % 8)
            code[k / 8] &= (1 << (k % 8)) - 1;
        return true;
    }
};

template <class T, bool rotating = false> struct Decoder {
    using Kernel = BP<T>;
    using V = typename Kernel::V;
    static constexpr bool small = Kernel::small;
    static constexpr bool doubled = small || rotating;
    static constexpr int lanes = Kernel::L;
    static constexpr int work = max_degree * 64;
    const Input &in;
    const Base &b;
    const Layout &p;
    const Offsets &map;
    int z, pitch, count;
    T *x;
    Llr *msg;
    T *buf;

    // One vector of padding per word column covers any wrapped access.
    // Use the same reservation on each ISA, including scalar.
    static constexpr int pad = 32;
    static int stride(int size) { return doubled ? 2 * size : size + pad; }
    static int space(const Base &b, int size) {
        return int(sizeof(T)) * b.cols() * stride(size) + b.size() * size;
    }
    Decoder(const Input &input, Byte *state, const Offsets &lookup)
        : in(input), b(*in.m.base), p(in.p), map(lookup), z(in.m.z), pitch(stride(z)), count(space(b, z)),
          x(reinterpret_cast<T *>(state)), msg(reinterpret_cast<Llr *>(x + b.cols() * pitch)),
          buf(reinterpret_cast<T *>(state + count)) {}

    int position(int i) const {
        int c = i / z;
        return doubled ? 2 * c * z + (i + z - map.cut[c]) % z : i + c * pad;
    }
    int location(int j, int l) const {
        int pos = p.rotation[j] + l;
        return b.edge[j].col * pitch + (pos >= z ? pos - z : pos);
    }

#ifdef WIDE
    // The edge area is still dead. Stage the parity there in natural
    // order before widening or rotating, so the puncture walk needs
    // neither column division nor a per-bit rotation.
    __attribute__((noinline)) void large_reset(int scale) const {
        const int size = z, parity = in.n - in.k, total = b.P * size;
        const Llr *par = in.y.soft + in.k;
        if (parity != total) {
            memset(msg, 0, total);
            const int parts = in.m.parts, span = total / parts;
            for (int r = 0; r < parts && r < parity; ++r) {
                int kept = (parity + parts - 1 - r) / parts;
                int step = span / kept, rem = span % kept, acc = 0, j = r;
                for (int i = r; i < parity; i += parts) {
                    msg[j] = par[i];
                    acc += rem;
                    int carry = acc >= kept;
                    j += (step + carry) * parts;
                    acc -= carry * kept;
                }
            }
            par = msg;
        }
        for (int c = 0; c < b.K + b.P; ++c) {
            T *dst = x + c * pitch;
            int start = (c - in.first) * size;
            int len = c >= b.K ? size : start < 0 ? 0 : smaller(size, bounded_max(0, in.k - start));
            const Llr *src = c >= b.K ? par + (c - b.K) * size : in.y.soft + (len ? start : 0);
            int l = 0;
            auto convert = [&](__m512i a) {
                a = _mm512_max_epi16(a, _mm512_set1_epi16(-127));
                if constexpr (!small)
                    return scale == 1 ? a : _mm512_add_epi16(a, a);
                auto v = _mm512_mullo_epi16(a, _mm512_set1_epi16(scale));
                auto r = _mm512_add_epi16(_mm512_srai_epi16(a, 15), _mm512_set1_epi16(8));
                return _mm512_srai_epi16(_mm512_add_epi16(v, r), 4);
            };
            for (; l + 32 <= len; l += 32) {
                auto a = convert(_mm512_cvtepi8_epi16(_mm256_loadu_si256((const __m256i *)(src + l))));
                if constexpr (small)
                    _mm512_mask_cvtepi16_storeu_epi8(dst + l, ~0u, a);
                else
                    _mm512_storeu_si512(dst + l, a);
            }
            // A shortened column has a masked last group and zero
            // or more wholly fixed groups. Read only transmitted lanes.
            if (l < size) {
                auto save = [&](int offset, __m512i a) {
                    if constexpr (small)
                        _mm512_mask_cvtepi16_storeu_epi8(dst + offset, ~0u, a);
                    else
                        _mm512_storeu_si512(dst + offset, a);
                };
                auto fixed = _mm512_set1_epi16(small ? -128 : 12000);
                if (l < len) {
                    auto valid = (1u << (len - l)) - 1;
                    auto tail = _mm256_maskz_loadu_epi8(valid, src + l);
                    auto value = convert(_mm512_cvtepi8_epi16(tail));
                    save(l, _mm512_mask_mov_epi16(fixed, valid, value));
                    l += 32;
                }
                for (; l < size; l += 32)
                    save(l, fixed);
            }
            if constexpr (small) {
                int cut = map.cut[c];
                if (cut) {
                    for (int i = 0; i < cut; i += lanes)
                        Kernel::put(dst + i + size, Kernel::load(dst + i));
                    for (int i = 0; i < size; i += lanes)
                        Kernel::put(dst + i, Kernel::load(dst + i + cut));
                }
                for (int i = 0; i < size; i += lanes)
                    Kernel::put(dst + i + size, Kernel::load(dst + i));
            } else
                Kernel::put(dst + size, Kernel::load(dst));
        }
        int visible = (b.K + b.P) * pitch;
        memset(x + visible, 0, count - visible * sizeof(T));
    }
#endif

    __attribute__((noinline)) void reset(int scale, int gain = 0) const {
        if (!gain)
            gain = scale <= 2 ? 16 * scale : 32;
        if ((small || gain == 16 || gain == 32) && !in.opts.known_mask && in.y.soft && !in.y.repeat && full())
            return contiguous(small ? scale : gain / 16);
#ifdef WIDE
        if constexpr (!rotating) {
            if (in.n >= 32768 && 10 * in.k >= 7 * in.n && in.n == in.length && in.y.soft &&
                !in.opts.known_mask && !in.y.repeat && (small || gain == 16 || gain == 32) && b.size() >= b.P)
                return large_reset(small ? scale : gain / 16);
        }
#endif
        if constexpr (!doubled) {
            if (in.n >= 12288 && 10 * in.k >= 7 * in.n && in.n == in.length && in.y.soft &&
                !in.opts.known_mask && !in.y.repeat && (gain == 16 || gain == 32))
                return shortened(gain / 16);
        }
#ifdef WIDE
        if (in.mid_lift() && in.n == in.length && in.y.soft && !in.opts.known_mask && !in.y.repeat) {
            if constexpr (small) {
                if (in.m.parts == 1)
                    return mid_bytes(scale);
            } else if constexpr (!rotating) {
                if (gain == 16 || gain == 32)
                    return shortened(gain / 16);
            }
        }
#endif
        int start_col = 0;
        if constexpr (small) {
            if (in.n >= 32768 && 10 * in.k >= 7 * in.n && !in.first && in.n == in.length &&
                in.y.soft && !in.opts.known_mask && !in.y.repeat)
                start_col = in.k / z;
        }
#ifdef BOBCAT_HAS_RATE_SWEEPS
        if constexpr (small)
            if (long_lift() && in.y.soft && !in.y.repeat && !in.opts.known_mask && !in.accelerated())
                return long_reset(scale);
#endif
        if (start_col)
            contiguous(scale, start_col);
        else
            memset(x, 0, count);
        auto value = [&](int i) {
            if constexpr (!small)
                if (in.pinned(i))
                    return T(in.bias(i, 12000));
            int a = in.value(i);
            return T((a * (small ? scale : gain) + 8 + (a >> 31)) >> 4);
        };
        for (int c = start_col; c < b.K; c++) {
            auto dst = x + c * pitch;
            int start = (c - in.first) * z;
            int len = start < 0 ? 0 : smaller(z, bounded_max(0, in.k - start));
            if (len < z)
                std::fill_n(dst, z, T(small ? -128 : 12000));
            int shift = doubled ? map.cut[c] : 0;
            for (int l = 0; l < len; l++)
                dst[l - shift + (l < shift ? z : 0)] = value(start + l);
        }
        const int parity = in.length - in.k;
        if (start_col) {
            // Visit each residue class in order, keeping the quotient
            // and remainder for floor(i * span / kept) separately.
            int parts = in.m.parts, span = b.P * z / parts;
            for (int r = 0; r < parts && r < parity; ++r) {
                int kept = (parity + parts - 1 - r) / parts;
                int step = span / kept, rem = span % kept, j = 0, acc = 0;
                for (int i = r; i < parity; i += parts) {
                    x[position(b.K * z + j * parts + r)] = value(in.k + i);
                    acc += rem;
                    j += step + (acc >= kept);
                    if (acc >= kept)
                        acc -= kept;
                }
            }
        } else {
            for (int i = 0; i < parity; i++)
                x[position(in.m.parity(i, parity))] = value(in.k + i);
        }
        for (int c = start_col; c < b.cols(); c++)
            memcpy(x + c * pitch + z, x + c * pitch, (doubled ? z : lanes) * sizeof(T));
    }

    // Full systematic vectors need neither modular indexing nor pin
    // checks. A punctured parity stream is a set of equally spaced
    // subsequences. Advance each quotient with its exact remainder.
    __attribute__((noinline)) void shortened(int scale) const {
        memset(x, 0, count);
        const Llr *q = in.y.soft;
        for (int c = 0; c < b.K; ++c) {
            T *dst = x + c * pitch;
            int start = (c - in.first) * z;
            int len = start < 0 ? 0 : smaller(z, bounded_max(0, in.k - start));
            int l = 0;
            for (; l + lanes <= len; l += lanes) {
                V a = Kernel::hi(extend(q + start + l), Kernel::val(-127));
                Kernel::put(dst + l, scale == 1 ? a : a + a);
            }
            for (; l < len; ++l)
                dst[l] = T(in.y[start + l] * scale);
            std::fill_n(dst + len, z - len, T(12000));
        }
        int parity = in.n - in.k, parts = in.m.parts, span = b.P * z / parts;
        for (int r = 0; r < parts && r < parity; ++r) {
            int kept = (parity + parts - 1 - r) / parts;
            int step = span / kept, rem = span % kept;
            int j = 0, acc = 0;
            for (int i = r; i < parity; i += parts) {
                int at = b.K * z + j * parts + r;
                x[position(at)] = T(in.y[in.k + i] * scale);
                acc += rem;
                j += step + (acc >= kept);
                if (acc >= kept)
                    acc -= kept;
            }
        }
        for (int c = 0; c < b.cols(); ++c)
            Kernel::put(x + c * pitch + z, Kernel::load(x + c * pitch));
    }

    static bool negative(V v) {
#ifdef SCALAR
        return v < 0;
#elif defined(WIDE)
        return small ? _mm512_movepi8_mask((__m512i)v) != 0 : _mm512_movepi16_mask((__m512i)v) != 0;
#elif defined(__AVX2__)
        return (_mm256_movemask_epi8((__m256i)v) & (small ? ~0u : 0xaaaaaaaau)) != 0;
#elif defined(__SSSE3__)
        return (_mm_movemask_epi8((__m128i)v) & (small ? 0xffff : 0xaaaa)) != 0;
#elif defined(__aarch64__)
        return small ? vminvq_s8((int8x16_t)v) < 0 : vminvq_s16((int16x8_t)v) < 0;
#else
        return small ? wasm_i8x16_bitmask(v) != 0 : wasm_i16x8_bitmask(v) != 0;
#endif
    }
    __attribute__((noinline)) int residual(int limit = 1) const {
        int total = 0;
        for (int r = 0; r < b.rows(); r++)
            for (int l = 0; l < z; l += lanes) {
                V syndrome = Kernel::val(0);
                for (int j = b.start[r]; j < b.start[r + 1]; j++) {
                    V v = Kernel::load(x + (doubled ? map.link[j].check + l : location(j, l)));
                    if constexpr (small)
                        v = v == Kernel::val(-128) ? Kernel::val(0) : v;
                    syndrome ^= v;
                }
                if (!negative(syndrome))
                    continue;
                if (limit == 1)
                    return 1;
                Kernel::put(buf, syndrome);
                for (int a = 0; a < lanes; a++)
                    if (buf[a] < 0 && ++total >= limit)
                        return total;
            }
        return total;
    }

    // Store the central interval of a check message exactly. Beyond six
    // natural log units the spacing is one unit, keeping the full range
    // of an extrinsic sum while using one byte per edge.
    static V read(const Llr *src) { return extend(src); }
    static V unpack(const Llr *src) {
        V v = extend(src);
        V sign = v < Kernel::val(0) ? Kernel::val(-1) : Kernel::val(0);
        V a = Kernel::mag(v);
        a = a + Kernel::hi(a - Kernel::val(96), Kernel::val(0)) * 15;
        return (a ^ sign) - sign;
    }
    static void store(Llr *dst, V v) {
#ifdef SCALAR
        *dst = Llr(v);
#elif defined(__aarch64__)
        vst1_s8(dst, vmovn_s16((int16x8_t)v));
#else
        typedef Llr Half __attribute__((vector_size(width / 2)));
        Half bytes = __builtin_convertvector(v, Half);
        memcpy(dst, &bytes, sizeof bytes);
#endif
    }
    // In Q4, approximate log(1 + exp(-x)) by two linear segments.
    // Combining the four least reliable inputs accounts for ties and
    // for the term at a+b, which matters at low channel reliability.
    template <bool mean_index = false> static V combine(V a, V b) {
        // The inputs are ordered. The result lies between zero and a.
        auto correct = [](V x) {
#ifdef WIDE
            // Both terms are constant between adjacent even breakpoints.
            // Upward division by two therefore preserves the exact result.
            alignas(64) static constexpr int16_t table[32] = {11, 9, 9, 8, 8, 6, 6, 5, 5, 3, 3,
                                                              3,  3, 2, 2, 2, 2, 1, 1, 1, 1, 0,
                                                              0,  0, 0, 0, 0, 0, 0, 0, 0, 0};
            auto index = mean_index ? (__m512i)x : _mm512_avg_epu16((__m512i)x, _mm512_setzero_si512());
            index = _mm512_min_epu16(index, _mm512_set1_epi16(31));
            return (V)_mm512_permutexvar_epi16(index, _mm512_load_si512(table));
#else
            auto delta = [](V m, V d) {
#if defined(__aarch64__) && !defined(SCALAR)
                return V(vqsubq_u16(uint16x8_t(m), uint16x8_t(d)));
#elif defined(WIDE)
                return V(_mm512_subs_epu16((__m512i)m, (__m512i)d));
#else
                return Kernel::hi(m - d, Kernel::val(0));
#endif
            };
            return Kernel::shr(delta(Kernel::val(20), x), 2) + Kernel::shr(delta(Kernel::val(48), x), 3);
#endif
        };
#ifdef WIDE
        if constexpr (mean_index) {
            V mean = (V)_mm512_avg_epu16((__m512i)a, (__m512i)b);
            V delta = correct(mean - a) - correct(mean);
            return (V)_mm512_subs_epu16((__m512i)a, (__m512i)delta);
        }
#endif
        return Kernel::hi(Kernel::val(0), a - correct(b - a) + correct(a + b));
    }
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    // Keep the box corrections adjacent on the restricted NEON register bank.
    __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((optimize("no-gcse", "no-tree-pre")))
#endif
    __attribute__((noinline)) void
    wide_row(int first, int degree, int damp) const {
        // The packed four-minimum kernel uses the same byte messages,
        // quantizer and damping with precomputed column offsets.
        if constexpr (!doubled)
            if (in.n >= 12288 && 10 * in.k >= 7 * in.n)
                return four_min<0, false, true>(first, degree, damp);
        using K = Kernel;
        // The two narrower x86 kernels have sixteen vector registers.
        // Finish selecting magnitudes before processing signs and damping.
#if defined(BOBCAT_FEC_GCC_X86_RELEASE)
        constexpr bool split = BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2;
#else
        constexpr bool split = false;
#endif
        constexpr bool save_sign = split && BOBCAT_FEC_TU_ISA == 1;
        static_assert(!save_sign || int(sizeof(T)) * lanes * (max_degree + 1) <= work);
        for (int l = 0; l < z; l += lanes) {
            int address[max_degree];
            V a = K::val(1024), b2 = a, c = a, d = a, sign = K::val(0);
            for (int j = 0; j < degree; j++) {
                int e = first + j;
                address[j] = location(e, l);
                V v = K::load(x + address[j]) - unpack(msg + e * z + l);
                K::put(buf + j * lanes, v);
                sign ^= v;
                V w = K::mag(v), t = K::hi(a, w), u = K::hi(b2, t);
                d = K::lo(d, K::hi(c, u));
                c = K::lo(c, u);
                b2 = K::lo(b2, t);
                a = K::lo(a, w);
            }
            if constexpr (save_sign)
                K::put(buf + degree * lanes, sign);
            V ab = combine(a, b2);
            V omit_a = combine(combine(b2, c), d);
            V omit_b = combine(combine(a, c), d);
            V omit_c = combine(ab, d), omit_d = combine(ab, c), cd = combine(c, d);
            V rest = combine(K::lo(ab, cd), K::hi(ab, cd));
            auto magnitude = [&](V v) {
                V w = K::mag(v);
                return w == a ? omit_a : (w == b2 ? omit_b : (w == c ? omit_c : (w == d ? omit_d : rest)));
            };
            if constexpr (split)
                for (int j = 0; j < degree; j++)
                    K::put(x + address[j], magnitude(K::load(buf + j * lanes)));
            if constexpr (save_sign)
                sign = K::load(buf + degree * lanes);
            for (int j = 0; j < degree; j++) {
                int e = first + j;
                Llr *q = msg + e * z + l;
                V v = K::load(buf + j * lanes);
                V h = split ? K::load(x + address[j]) : magnitude(v);
                V neg = (sign ^ v) < K::val(0) ? K::val(-1) : K::val(0);
                h = K::lo(K::val(511), h);
                h -= ((read(q) ^ neg) < neg) ? K::shr(h, damp) : K::val(0);
                V code = h > K::val(96) ? K::val(96) + K::shr(h - K::val(88), 4) : h;
                store(q, (code ^ neg) - neg);
                h = code + K::hi(code - K::val(96), K::val(0)) * 15;
                K::put(x + address[j], v + ((h ^ neg) - neg));
            }
        }
        mirror(first, degree);
    }

#include "fec_rate_sweeps.inl"

#ifdef WIDE
    // The lift has one parity residue class. Stage the punctured bytes
    // unscaled before the same rounding and rotation as contiguous().
    __attribute__((noinline)) void mid_bytes(int scale) const {
        const int parity = in.n - in.k, span = b.P * 64;
        memset(x, 0, count);
        const int step = span / parity, rem = span % parity;
        int at = 0, acc = 0;
        for (int i = 0; i < parity; ++i) {
            x[b.K * 128 + at + (at & ~63)] = in.y.soft[in.k + i];
            acc += rem;
            int carry = acc >= parity;
            at += step + carry;
            acc -= carry * parity;
        }
        auto convert = [=](__m512i a) {
            auto v = _mm512_mullo_epi16(a, _mm512_set1_epi16(scale));
            auto r = _mm512_add_epi16(_mm512_srai_epi16(a, 15), _mm512_set1_epi16(8));
            return _mm512_cvtepi16_epi8(_mm512_srai_epi16(_mm512_add_epi16(v, r), 4));
        };
        for (int c = 0; c < b.K + b.P; ++c) {
            T *dst = x + c * 128;
            int start = (c - in.first) * 64;
            int len = c >= b.K ? 64 : start < 0 ? 0 : smaller(64, bounded_max(0, in.k - start));
            auto src = c >= b.K ? dst : in.y.soft + (len ? start : 0);
            uint64_t valid = len == 64 ? ~uint64_t(0) : (uint64_t(1) << len) - 1;
            auto a = _mm512_max_epi8(_mm512_maskz_loadu_epi8(valid, src), _mm512_set1_epi8(-127));
            auto lo = convert(_mm512_cvtepi8_epi16(_mm512_castsi512_si256(a)));
            auto hi = convert(_mm512_cvtepi8_epi16(_mm512_extracti64x4_epi64(a, 1)));
            auto v = _mm512_mask_mov_epi8(_mm512_set1_epi8(-128), valid,
                                          _mm512_inserti64x4(_mm512_castsi256_si512(lo), hi, 1));
            int cut = map.cut[c];
            if (cut) {
                _mm512_storeu_si512(dst, v);
                _mm512_storeu_si512(dst + 64, v);
                v = _mm512_loadu_si512(dst + cut);
            }
            _mm512_storeu_si512(dst, v);
            _mm512_storeu_si512(dst + 64, v);
        }
    }

    __attribute__((noinline)) bool mid_byte_pass(const Params &t, int steps) const {
        // The full arena has room for a private row plan after byte
        // scratch. Leave the original links intact for the syndrome test.
        static_assert((2 * max_columns + max_edges) * 64 + work + sizeof(Offsets) + 8192 <= 524288);
        auto *links = block::activate<Offsets>(buf + work)->link;
        // A shortened byte contributes +127 to the three minima. A
        // partially shortened column still needs the sentinel check.
        int sizes[max_columns];
        const int end = (in.first + in.k / 64) * 128;
        for (int r = 0; r < b.rows(); ++r) {
            int first = b.start[r], at = first;
            bool partial = false;
            for (int j = first; j < b.start[r + 1]; ++j) {
                auto a = map.link[j];
                if (int(a.dst) < in.first * 128)
                    continue;
                partial |= int(a.dst) == end && (in.k & 63) != 0;
                links[at++] = a;
            }
            // Rolling checks of degree three omit the third correction.
            // Preserve the original degree whenever that branch could change.
            if (at - first <= 3 && b.start[r + 1] - first > 3) {
                at = b.start[r + 1];
                memcpy(links + first, map.link + first, (at - first) * sizeof(Address));
                partial = true;
            }
            sizes[r] = partial ? first - at : at - first;
        }
        for (int step = 0; step < steps; ++step) {
            for (int r = 0; r < b.rows(); ++r) {
                int first = b.start[r], d = sizes[r];
                if (d > 0)
                    Kernel::template row<0, 64, Address, true>(x, msg + first * 64, buf, links + first, d, 64, t);
                else
                    Kernel::template row<0, 64>(x, msg + first * 64, buf, links + first, -d, 64, t);
            }
            if (!residual())
                return true;
        }
        return false;
    }

    // Keep the rounded 16-bit check messages in the spare arena space.
    // Process the two strips in check order. After the second strip,
    // undo the rotation in registers and write two aligned vectors plus
    // the wrap copy, avoiding a partial reload of the just-written sums.
    __attribute__((noinline)) void mid_row(int first, int degree, int damp, int begin = 0) const {
        using K = Kernel;
        T *messages = reinterpret_cast<T *>(msg) + first * 64;
        const auto *link = map.link + first;
        for (int l = begin; l < 64; l += 32) {
            auto at = [&](int j) { return l ? link[j].dst : link[j].src; };
            V a = K::val(1024), b2 = a, c = a, d = a, sign = K::val(0);
            auto load = [&](int j) __attribute__((always_inline)) {
                V v = K::load(x + at(j)) - K::load(messages + j * 64 + l);
                K::put(buf + j * 32, v);
                sign ^= v;
                return K::mag(v);
            };
            // Sort each group of four. Merge in reverse order with
            // the retained four minima, then sort the lower half.
            int j = 0;
            if (degree >= 4) {
                V u = load(0), v = load(1), w = load(2), f = load(3);
                V g = K::lo(u, v), h = K::hi(u, v), i = K::lo(w, f), m = K::hi(w, f);
                V n = K::hi(g, i), o = K::lo(h, m);
                a = K::lo(a, K::lo(g, i));
                b2 = K::lo(b2, K::lo(n, o));
                c = K::lo(c, K::hi(n, o));
                d = K::lo(d, K::hi(h, m));
                j = 4;
            }
            for (; j + 4 <= degree; j += 4) {
                V u = load(j), v = load(j + 1), w = load(j + 2), f = load(j + 3);
                V g = K::lo(u, v), h = K::hi(u, v), i = K::lo(w, f), m = K::hi(w, f);
                V n = K::hi(g, i), o = K::lo(h, m);
                V a1 = K::lo(g, i), b1 = K::lo(n, o), c1 = K::hi(n, o), d1 = K::hi(h, m);
                V t = K::lo(a, d1), r = K::lo(b2, c1), q = K::lo(c, b1), z1 = K::lo(d, a1);
                V p1 = K::lo(t, q), p2 = K::lo(r, z1), p3 = K::hi(t, q), p4 = K::hi(r, z1);
                a = K::lo(p1, p2);
                b2 = K::hi(p1, p2);
                c = K::lo(p3, p4);
                d = K::hi(p3, p4);
            }
            for (; j < degree; ++j) {
                V w = load(j), t = K::hi(a, w), u = K::hi(b2, t);
                d = K::lo(d, K::hi(c, u));
                c = K::lo(c, u);
                b2 = K::lo(b2, t);
                a = K::lo(a, w);
            }
            // For ordered inputs the rounded mean minus the smaller
            // argument is the rounded half-difference used by combine.
            V ab = combine<true>(a, b2);
            V ma = combine<true>(combine<true>(b2, c), d);
            V mb = combine<true>(combine<true>(a, c), d);
            V mc = combine<true>(ab, d), md = combine<true>(ab, c), cd = combine<true>(c, d);
            V rest = combine<true>(K::lo(ab, cd), K::hi(ab, cd));
            auto update = [&]<bool round>() __attribute__((always_inline)) {
#pragma GCC unroll 2
                for (int j = 0; j < degree; ++j) {
                    auto *q = messages + j * 64 + l;
                    V v = K::load(buf + j * 32), w = K::mag(v);
                    V h = w == a ? ma : (w == b2 ? mb : (w == c ? mc : (w == d ? md : rest)));
                    V neg = (sign ^ v) >> 15;
                    if constexpr (round)
                        h = K::lo(h, K::val(511));
                    auto change = _mm512_cmplt_epi16_mask((__m512i)(K::load(q) ^ neg), (__m512i)neg);
                    // h - floor(h/2) is the unsigned rounded mean with zero.
                    if (damp == 1)
                        h = (V)_mm512_mask_avg_epu16((__m512i)h, change, (__m512i)h, _mm512_setzero_si512());
                    else
                        h = (V)_mm512_mask_sub_epi16((__m512i)h, change, (__m512i)h, (__m512i)K::shr(h, damp));
                    if constexpr (round)
                        h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
                    auto negative = _mm512_movepi16_mask((__m512i)(sign ^ v));
                    h = (V)_mm512_mask_sub_epi16((__m512i)h, negative, _mm512_setzero_si512(), (__m512i)h);
                    K::put(q, h);
                    if (!l) {
                        K::put(buf + (max_degree + j) * 32, v + h);
                    } else {
                        alignas(64) static constexpr int16_t index[32] = {
                            0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                            16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
                        auto low = (__m512i)K::load(buf + (max_degree + j) * 32);
                        auto high = (__m512i)(v + h);
                        auto shift = _mm512_set1_epi16(int(link[j].src - link[j].check));
                        auto idx = _mm512_sub_epi16(_mm512_load_si512(index), shift);
                        auto head = _mm512_permutex2var_epi16(low, idx, high);
                        auto tail = _mm512_permutex2var_epi16(high, idx, low);
                        auto *dst = x + link[j].check;
                        _mm512_storeu_si512(dst, head);
                        _mm512_storeu_si512(dst + 32, tail);
                        _mm512_storeu_si512(dst + 64, head);
                    }
                }
            };
            // Omitting any edge leaves at least one of the two minima.
            // Neither the correction nor damping increases its magnitude.
            if (_mm512_cmpgt_epi16_mask((__m512i)b2, _mm512_set1_epi16(96)))
                update.template operator()<true>();
            else
                update.template operator()<false>();
        }
    }
#endif

    enum class Order { forward, reverse, alternating };
    bool advance(const Params &t, int sweeps, Order order = Order::forward) const {
        return advance(t, sweeps, order, t.damp);
    }
    __attribute__((noinline)) bool advance(const Params &t, int sweeps, Order order, int damping) const {
#ifdef WIDE
        if constexpr (small)
            if (in.mid_lift())
                return mid_byte_pass(t, sweeps);
#endif
#ifdef BOBCAT_HAS_RATE_SWEEPS
#if BOBCAT_FEC_TU_ISA == 4
        if constexpr (!doubled)
            if (&b == &eighth && z == 64 && count == space(b, z) + b.size() * z)
                return packed_sweeps<true>(sweeps, BOBCAT_SCRATCH_MAX_DEFAULT_BYTES - stateOffset(in.k),
                                           order == Order::reverse, order == Order::alternating, damping);
#endif
        if constexpr (!rotating)
            if (long_lift() && !in.accelerated() && !(&b == &eighth && z == 64))
                return long_pass(t, sweeps, order == Order::reverse, order == Order::alternating, damping);
#endif
        assert(z % lanes == 0);
        const bool short_rows = in.n <= 5120 && 100 * in.k <= 19 * in.n;
#ifdef WIDE
        const bool mid = !doubled && in.mid_lift() && count == space(b, z) + b.size() * z;
        const bool expanded = !small && !rotating && &b == &eighth && z == 64 &&
                              count == space(b, z) + b.size() * z;
#endif
        for (int step = 0; step < sweeps; step++) {
            bool reverse =
                !small && (order == Order::reverse || (order == Order::alternating && !(step & 1)));
            int r = reverse ? b.rows() - 1 : 0;
            for (int left = b.rows(); left; --left, r += reverse ? -1 : 1) {
                int first = b.start[r], d = b.start[r + 1] - first;
                assert(d <= max_degree);
#ifdef WIDE
                if constexpr (!doubled) {
                    if (mid) {
                        mid_row(first, map.cut[r], damping);
                        continue;
                    }
                }
#endif
                if constexpr (small) {
#ifdef WIDE
                    if (in.n >= 32768 && 10 * in.k >= 7 * in.n)
                        byte_row(first, d, t);
                    else
#endif
                        Kernel::template row<0, 0>(x, msg + first * z, buf, map.link + first, d, z, t);
                }
#ifdef WIDE
                else if (expanded) {
                    if (map.cut[r] == 2)
                        eighth_row<2>(first, damping);
                    else if (map.cut[r] == 3)
                        eighth_row<3>(first, damping);
                    else
                        eighth_row<4>(first, damping);
                }
#endif
                else if (short_rows && d == 3)
                    four_min<3, false, true>(first, d, damping);
                else if (short_rows && d == 4)
                    four_min<4, false, true>(first, d, damping);
                else if (short_rows && d == 5)
                    four_min<5, false, true>(first, d, damping);
                else
                    wide_row(first, d, damping);
            }
            if (!residual())
                return true;
        }
        return false;
    }

    __attribute__((noinline)) void pack(Byte *out) const {
        if constexpr (small) {
            for (int j = 0; j * z < in.k; j++) {
                int c = j + in.first;
                int len = smaller(z, in.k - j * z);
                Channel{x + (2 * c + 1) * z - map.cut[c], nullptr}.pack(0, len, out + j * (z / 8));
            }
        } else {
            memset(out, 0, bytes(in.k));
            for (int j = 0; j * z < in.k; j++) {
                int c = j + in.first;
                auto src = x + c * pitch + (rotating ? z - map.cut[c] : 0);
                int len = smaller(z, in.k - j * z), i = 0;
#ifdef WIDE
                for (; i + 32 <= len; i += 32) {
                    unsigned bits = _mm512_movepi16_mask((__m512i)Kernel::load(src + i));
                    memcpy(out + (j * z + i) / 8, &bits, 4);
                }
#endif
                for (; i < len; i++)
                    if (src[i] < 0)
                        flip(out, j * z + i);
            }
        }
    }

    // Lower posterior magnitude with static graph column degree priority.
    __attribute__((noinline)) void rank(int *pick, int wanted, const T *initial = nullptr) const {
        assert(wanted > 0 && wanted <= 80);
        int degree[max_columns]{};
        for (int j = 0; j < b.size(); ++j)
            ++degree[b.edge[j].col];
        int scores[80]{};
        for (int i = in.first * z; i < b.cols() * z; i++) {
            if (i >= in.first * z + in.k && i < b.K * z)
                continue;
            if (i >= (b.K + b.P - b.E) * z && i < (b.K + b.P) * z)
                continue;
            if (in.pinned(i - in.first * z))
                continue;
            int at = position(i);
            int bonus = initial ? 0 : (b.E || b.K > b.P ? degree[i / z] * (small ? 5 : 18) : 0);
            int value = initial ? 4 * int(x[at]) - int(initial[at]) : int(x[at]);
            int score = 262144 + bonus - std::abs(value);
            int j = wanted - 1;
            if (scores[j] >= score)
                continue;
            while (j && scores[j - 1] < score) {
                scores[j] = scores[j - 1];
                pick[j] = pick[j - 1];
                --j;
            }
            scores[j] = score;
            pick[j] = at;
        }
    }

#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // For up to seven words of free signs, the eighth word can carry
    // the constant term. Propagate it together with the dependencies
    // so each pivot needs just one walk of its set bits.
    static __attribute__((noinline)) void expand_short(const Completion &basis) {
        using K = Kernel;
        constexpr int step = width / sizeof(Word);
        int left = basis.remaining;
        memset(basis.solution, 0, basis.stride * sizeof(Word));
        for (int i = basis.size - 1; i >= 0; --i) {
            Word *pivot = basis.matrix + i * basis.stride;
            if (pivot[i / 64]) {
                Word rhs = (pivot[basis.size / 64] >> (basis.size % 64)) & 1;
                V a{}, b{}, c{}, d{};
                for (int j = i / 64; j < basis.stride; ++j) {
                    Word bits = pivot[j];
                    if (j == i / 64)
                        bits &= bits - 1;
                    for (; bits; bits &= bits - 1) {
                        int col = 64 * j + first_set64(bits);
                        if (col == basis.size)
                            break;
                        auto *src = basis.matrix + col * basis.stride;
                        a ^= K::load(reinterpret_cast<T *>(src));
                        if constexpr (step <= 4)
                            b ^= K::load(reinterpret_cast<T *>(src + step));
                        if constexpr (step == 2) {
                            c ^= K::load(reinterpret_cast<T *>(src + 4));
                            d ^= K::load(reinterpret_cast<T *>(src + 6));
                        }
                    }
                }
                K::put(reinterpret_cast<T *>(pivot), a);
                if constexpr (step <= 4)
                    K::put(reinterpret_cast<T *>(pivot + step), b);
                if constexpr (step == 2) {
                    K::put(reinterpret_cast<T *>(pivot + 4), c);
                    K::put(reinterpret_cast<T *>(pivot + 6), d);
                }
                pivot[7] ^= rhs;
            } else {
                int id = --left;
                memset(pivot, 0, 8 * sizeof(Word));
                pivot[id / 64] = Word(1) << (id % 64);
                pivot[7] = (basis.initial[i / 64] >> (i % 64)) & 1;
            }
            basis.solution[i / 64] |= pivot[7] << (i % 64);
        }
        assert(!left);
    }
#endif

#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // A variable ID is nonnegative. Fixed zeros and ones are -1 and
    // -2. Pack both predicates once in column order, before rotation.
    struct CheckBits {
        Word variable, one;
    };
    static CheckBits check_bits(const T *src) {
#ifdef WIDE
        auto a = _mm512_loadu_si512(src), b = _mm512_loadu_si512(src + 32);
        auto fixed = _mm512_set1_epi16(-2);
        Word held = Word(_mm512_movepi16_mask(a)) | (Word(_mm512_movepi16_mask(b)) << 32);
        Word one = Word(_mm512_cmpeq_epi16_mask(a, fixed)) | (Word(_mm512_cmpeq_epi16_mask(b, fixed)) << 32);
        return {~held, one};
#elif BOBCAT_FEC_TU_ISA == 2
        auto signs = [](__m256i a, __m256i b) {
            auto bytes = _mm256_permute4x64_epi64(_mm256_packs_epi16(a, b), 0xd8);
            return Word(unsigned(_mm256_movemask_epi8(bytes)));
        };
        CheckBits bits{};
        for (int l = 0; l < 64; l += 32) {
            auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + l));
            auto b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + l + 16));
            auto fixed = _mm256_set1_epi16(-2);
            bits.variable |= signs(a, b) << l;
            bits.one |= signs(_mm256_cmpeq_epi16(a, fixed), _mm256_cmpeq_epi16(b, fixed)) << l;
        }
        bits.variable = ~bits.variable;
        return bits;
#else
        auto mask = [](uint16x8_t bits) {
            const uint8x8_t weights = {1, 2, 4, 8, 16, 32, 64, 128};
            return Word(vaddv_u8(vand_u8(vmovn_u16(bits), weights)));
        };
        CheckBits bits{};
        for (int l = 0; l < 64; l += 8) {
            auto v = vld1q_s16(src + l);
            bits.variable |= mask(vcgezq_s16(v)) << l;
            bits.one |= mask(vceqq_s16(v, vdupq_n_s16(-2))) << l;
        }
        return bits;
#endif
    }

    // Form 64 right-hand sides at once. Only the active coefficients
    // need a scatter. Consume the rows in their original pivot order.
    __attribute__((noinline)) Word check_tile(int r, int l, const CheckBits *bits, Word *tile, int stride) const {
        memset(tile, 0, 64 * stride * sizeof(Word));
        Word rhs = 0;
        for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
            int col = b.edge[j].col, start = p.rotation[j] + l;
            if (start >= z)
                start -= z;
            auto *column = bits + col * (z / 64);
            auto mask = column[start / 64];
            if (int shift = start % 64) {
                auto next = column[start / 64 + 1 == z / 64 ? 0 : start / 64 + 1];
                mask.variable = (mask.variable >> shift) | (next.variable << (64 - shift));
                mask.one = (mask.one >> shift) | (next.one << (64 - shift));
            }
            rhs ^= mask.one;
            auto *ids = x + col * pitch;
            for (Word active = mask.variable; active; active &= active - 1) {
                int lane = first_set64(active), at = start + lane;
                int id = ids[at >= z ? at - z : at];
                tile[lane * stride + id / 64] |= Word(1) << (id % 64);
            }
        }
        return rhs;
    }
#endif

    // Solve the checks on a set of low-confidence coordinates while fixing
    // every other bit to its present sign. Extension rows have a unique
    // output and impose no restriction on the core.
    __attribute__((noinline)) bool complete(int available, Byte *out, Gate &gate, bool closed) const {
        constexpr int buckets = 2048;
        auto data = reinterpret_cast<Byte *>(msg);
        const int capacity = available - int(data - reinterpret_cast<Byte *>(x));
        const int rows = b.P + b.H - b.E;
        const int root = b.K + b.P;
        const int start = in.first * z;
        int size = smaller(!b.E && short_retry() ? 384 : 1536, rows * z);
        while (size > 0 && 8 * ((size + 64) / 64) * (size + 4) + 4 * (size + buckets) > capacity)
            size -= 32;
        if (size <= 0)
            return false;

        // Each candidate size is a multiple of 32, so the row store
        // following the two integer arrays is word aligned.
        assert(size % 32 == 0);
        auto hist = reinterpret_cast<int *>(data);
        memset(hist, 0, buckets * sizeof(int));
        auto info = hist + buckets;
        auto initial = reinterpret_cast<Word *>(info + size);
        const int stride = (size + 64) / 64;
        auto solution = initial + stride;
        auto row = solution + stride;
        auto matrix = row + stride;
        memset(initial, 0, 8 * stride);
        auto each = [&](auto f) {
            for (int c = 0; c < b.cols(); ++c) {
                if (c >= root - b.E && c < root)
                    continue;
                for (int l = 0; l < z; ++l) {
                    int i = c * z + l - start;
                    auto &v = x[c * pitch + l];
                    bool held = c < b.K && (i < 0 || i >= in.k || in.pinned(i));
                    int mag = held ? -1 : smaller(buckets - 1, std::abs(int(v)));
                    f(v, mag, i);
                }
            }
        };
        each([&](T &, int mag, int) {
            if (mag >= 0)
                ++hist[mag];
        });
        int cnt = 0;
        for (int j = 0; j < buckets; ++j) {
            int begin = cnt;
            cnt += hist[j];
            hist[j] = begin;
        }
        size = smaller(cnt, size);
        if (!size)
            return false;
        each([&](T &v, int mag, int i) {
            int j = mag < 0 ? size : hist[mag]++;
            if (j < size) {
                info[j] = i < in.k ? i : -1;
                if (v < 0)
                    initial[j / 64] |= Word(1) << (j % 64);
                v = T(j);
            } else
                v = T(v < 0 ? -2 : -1);
        });

        // Store each independent row at its least reliable pivot.
        // Reuse the dead histogram as pivot occupancy. Most inconsistent
        // systems return before touching all rows of the matrix.
        memset(hist, 0, sizeof(int) * size);
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
        // Use only unreserved space above the actual matrix. Never
        // reduce the selected set or overwrite a saved checkpoint.
        const int blocks = b.cols() * (z / 64);
        const int used = int(reinterpret_cast<Byte *>(matrix) - data) + 8 * (size + 64) * stride;
        Word *tile = used + int(sizeof(CheckBits)) * blocks <= capacity ? matrix + size * stride : nullptr;
        CheckBits *bits = nullptr;
        Word syndromes = 0;
        if (tile) {
            bits = reinterpret_cast<CheckBits *>(tile + 64 * stride);
            for (int c = 0; c < b.cols(); ++c)
                for (int l = 0; l < z; l += 64)
                    bits[(c * z + l) / 64] = check_bits(x + c * pitch + l);
        }
#endif
        int rank_count = 0;
        for (int r = 0; r < rows; ++r)
            for (int l = 0; l < z; ++l) {
                int rhs = 0, first = size;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
                if (tile) {
                    if (!(l % 64))
                        syndromes = check_tile(r, l, bits, tile, stride);
                    row = tile + (l % 64) * stride;
                    rhs = int(syndromes & 1);
                    syndromes >>= 1;
                    first = 0;
                } else
#endif
                {
                    for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
                        int col = x[location(j, l)];
                        if (col < 0) {
                            rhs ^= col == -2;
                            continue;
                        }
                        if (first == size)
                            memset(row, 0, 8 * stride);
                        row[col / 64] |= Word(1) << (col % 64);
                        first = smaller(first, col);
                    }
                }
                if (first == size) {
                    if (rhs)
                        return false;
                    continue;
                }
                if (rhs)
                    row[size / 64] |= Word(1) << (size % 64);
                for (int j = first / 64; j < stride;) {
                    if (!row[j]) {
                        ++j;
                        continue;
                    }
                    int i = 64 * j + first_set64(row[j]);
                    if (i == size)
                        return false;
                    auto pivot = matrix + i * stride;
                    if (!hist[i]) {
                        hist[i] = 1;
                        memcpy(pivot + j, row + j, 8 * (stride - j));
                        ++rank_count;
                        break;
                    }
                    const auto next = row[j] ^ pivot[j];
                    int h = j + 1;
#ifdef WIDE
                    for (; h + 8 <= stride; h += 8) {
                        auto u = _mm512_loadu_si512(row + h);
                        auto v = _mm512_loadu_si512(pivot + h);
                        _mm512_storeu_si512(row + h, _mm512_xor_si512(u, v));
                    }
#elif BOBCAT_FEC_TU_ISA == 2
                    for (; h + 4 <= stride; h += 4) {
                        auto u = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(row + h));
                        auto v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pivot + h));
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(row + h), _mm256_xor_si256(u, v));
                    }
#elif BOBCAT_FEC_TU_ISA == 4
                    for (; h + 2 <= stride; h += 2)
                        vst1q_u64(row + h, veorq_u64(vld1q_u64(row + h), vld1q_u64(pivot + h)));
#endif
                    for (; h < stride; ++h)
                        row[h] ^= pivot[h];
                    row[j] = next;
                }
            }

        if (closed && rank_count == size)
            return false;
        // Substitution tests only the pivot word of a missing row.
        for (int i = 0; i < size; ++i)
            if (!hist[i])
                matrix[i * stride + i / 64] = 0;
        int remaining = size - rank_count;
        Completion basis{size, stride, remaining, matrix, initial, solution, solution + stride};
        // On dense graphs the early free signs can all belong to one
        // ambiguous group. Rank the full set of neighboring solutions
        // instead of making every trial in that group.
        bool ranked = !b.E && b.K > b.P && remaining > 3;
        if (ranked) {
            int parity = in.length - in.k;
            // Walk the same puncture map as Match::parity. One
            // quotient and remainder per residue class suffice.
            int parts = in.m.parts, span = b.P * z / parts;
            for (int r = 0; r < parts && r < parity; ++r) {
                int kept = (parity + parts - 1 - r) / parts;
                int step = span / kept, rem = span % kept, acc = 0;
                int at = b.K * z + r;
                for (int j = r; j < parity; j += parts) {
                    int id = x[position(at)];
                    if (id >= 0 && id < size)
                        info[id] = in.k + j;
                    acc += rem;
                    int carry = acc >= kept;
                    at += (step + carry) * parts;
                    acc -= carry * kept;
                }
            }
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            if (remaining <= 7 * 64 && stride >= 8)
                expand_short(basis);
            else
#endif
                basis.substitute(0, true);
            assert(remaining + 1 <= buckets);
            basis.score(hist, [&](int i) {
                int sum = 0;
                for (int j = info[i]; j >= 0 && j < in.n; j += in.length)
                    sum += in.y[j];
                return sum;
            });
            if (closed)
                hist[0] = INT_MAX;
        }
        int choices = ranked ? 4 : 1 << smaller(remaining, 3);
        if (!ranked)
            basis.enumerate(hist);
        for (int trial = 0; trial < choices; ++trial) {
            int choice = 0;
            if (ranked) {
                choice = int(std::min_element(hist, hist + remaining + 1) - hist);
                hist[choice] = INT_MAX;
            }
            for (int i = 0; i < size; ++i)
                if (info[i] >= 0 && info[i] < in.k &&
                    get(out, info[i]) != (ranked ? basis.value(i, choice) : ((hist[i] >> trial) & 1)))
                    flip(out, info[i]);
            if (gate.offer(out))
                return true;
        }
        return false;
    }

    bool short_retry() const {
        return in.n > 2048 && in.n <= 5120 && 10 * in.k >= in.n && 100 * in.k <= 19 * in.n && b.K < b.P &&
               (!b.E || &b == &eighth || &b == &eighth_80) && !in.opts.known_mask &&
               !(in.opts.flags & BOBCAT_FLAG_LOW_RAM_32K);
    }

    bool run(const Params &t, int available, Byte *out, Gate &gate, int begin = 0) const {
        const bool rescue = t.mode == 3 && short_eighth(*this);
        if (!begin && !(short_eighth(*this) && fold_eighth(*this, 32)))
            reset(t.scale);
#ifdef BOBCAT_HAS_RATE_SWEEPS
        if constexpr (!doubled) {
            // No continuation or verification can read these messages.
            // Both exhaustion and closure offer the current hard decision.
            if (in.n >= 32768 && 10 * in.k >= 7 * in.n && t.damp == 1 && !begin && !t.branches &&
                !gate.opts.verify_cb && !gate.opts.known_mask &&
                count + work + 4 * b.size() * (z / lanes) + 64 <= available) {
                packed_sweeps(t.cap, available);
                pack(out);
                return gate.offer(out);
            }
        }
#endif
        // An almost complete word can move away from the checks as
        // more messages arrive. Remember that state at the tier boundary.
        bool repair = !small && t.mode == 3 && gate.opts.verify_cb;
        bool near = repair && begin && residual(65) <= 64;
        // With no pins or extension, BALANCED starts a fresh word pass.
        // Its 112 forward sweeps are the gain-32 checkpoint used below.
        // A small residual or a closure may instead need matrix repair,
        // which reuses this storage and must rebuild the checkpoint.
#ifdef WIDE
        // mid_row stages one more strip between the live buffer and the checkpoint.
        const int margin = !doubled && in.mid_lift() ? work * 2 : work;
#else
        constexpr int margin = work;
#endif
        const bool keep_mid = !doubled && repair && !near && begin == 112 && in.mid_lift() &&
                              b.K > b.P && !gate.opts.known_mask && t.branches == 48 &&
                              t.scale > 2 && t.damp == 1 && 2 * count + margin <= available;
        if (keep_mid)
            memcpy(reinterpret_cast<Byte *>(buf) + margin, x, count);
        bool restored = false;
        // In the extension graph the first part of the unverified sweep
        // is also the checkpoint for every later sign probe.
        const bool reuse = !small && &b == &eighth && z == 64 && 10 * in.k < in.n &&
                           !begin && !gate.opts.verify_cb && !gate.opts.known_mask && t.branches &&
                           t.cap > 56 && t.scale > 2 && 2 * count + work <= available;
#ifdef WIDE
        // The first verified pass has the same gain, damping and direction
        // as the later checkpoint. Keep it beyond the completion matrix.
        const bool save = !small && &b == &eighth && z == 64 && 10 * in.k < in.n &&
                          gate.opts.verify_cb && !gate.opts.known_mask &&
                          gate.opts.effort == BOBCAT_EFFORT_DEEP && available >= 2 * count + 131072;
        if (save)
            available -= count;
        Byte *saved56 = save ? reinterpret_cast<Byte *>(x) + available : nullptr;
        const bool split = save && !begin;
#else
        constexpr bool split = false;
#endif
        // The first U1 pass and the sign checkpoint both start at
        // gain 32 with the same damping and direction. Save at 112
        // only on an open frame, leaving the final hard slice intact.
        const bool save_mid = !doubled && !gate.opts.verify_cb && !gate.opts.known_mask && !begin &&
                              in.mid_lift() && b.K > b.P && t.branches == 48 && t.damp == 1 &&
                              t.cap > 112 && t.scale > 2 && 2 * count + margin <= available;
        bool closed = advance(t, save_mid ? 112 : (reuse || split) ? 56 : t.cap - begin);
        [[maybe_unused]] const bool early_closed = closed;
        if (save_mid && !closed) {
            memcpy(reinterpret_cast<Byte *>(buf) + margin, x, count);
            closed = advance(t, t.cap - 112);
        }
        if ((reuse || split) && !closed) {
            auto target = reinterpret_cast<Byte *>(buf) + work;
#ifdef WIDE
            if (split)
                target = saved56;
#endif
            memcpy(target, x, count);
            closed = advance(t, t.cap - 56);
        }
        pack(out);
        if (rescue && closed && !gate.opts.verify_cb && retry_eighth(*this, t, out, gate, true, available))
            return true;
        if ((closed || gate.opts.verify_cb) && gate.offer(out))
            return true;
#ifdef WIDE
        // A rejected early closure is also the end of the checkpoint replay.
        if (split && early_closed)
            memcpy(saved56, x, count);
#endif
        repair = repair && (near || closed || residual(65) <= 64);
        if constexpr (!small) {
            // A rejected solution or small residual can indicate a few
            // mutually supporting errors. Revisit the early beliefs before
            // those errors become confident. Only a verifier can select
            // among multiple exact completions.
            if (repair) {
                if (!closed && complete(available, out, gate, false))
                    return true;
                // Cover the interval in which the messages
                // first become reliable, before a few wrong signs harden.
                for (int steps : {6, 10, 16, 24, 48}) {
                    if (steps == 48 && t.branches)
                        break;
                    if (!b.E && short_retry() && steps != 10)
                        continue;
                    reset(t.scale);
                    bool exact = advance(t, steps);
                    pack(out);
                    if (complete(available, out, gate, exact))
                        return true;
                    // Longer replays stop at the same first closure.
                    if (exact)
                        break;
                }
                // A small trapping set can reinforce its own signs in the
                // forward schedule. Sweep both directions, bracketing the
                // channel scale with weak and strong sign damping.
                for (int gain : {28, 48}) {
                    if (!b.E && short_retry())
                        break;
                    reset(t.scale, gain);
                    advance(t, 64, Order::alternating, gain == 28 ? 6 : 2);
                    pack(out);
                    if (gate.offer(out))
                        return true;
                }
            }
        }
        if constexpr (!small) {
            if (t.branches && short_retry()) {
                using Turned = Decoder<int16_t, true>;
                if (!b.E && 2 * count + work <= available)
                    return retry(out, gate);
                if (b.E && 2 * Turned::space(b, z) + work <= available) {
                    Offsets lookup;
                    offsets(in.m, p, lookup);
                    Turned forward(in, reinterpret_cast<Byte *>(x), lookup);
                    return forward.retry(out, gate);
                }
            }
        }
        int size = count;
        if (t.branches && size + margin + b.cols() * z <= available) {
            auto extra = reinterpret_cast<Byte *>(buf) + margin;
            int bits = t.branches >= 16 ? 4 : 2;
            int signs = 1 << bits;
            // On large high-rate graphs a second pass in the same order
            // can reinforce the same wrong signs. Build a new checkpoint
            // from the channel at lower gain, then resume forward sweeps.
            bool reverse = !small && b.K > b.P && bits == 2;
            auto checkpoint = [&]() {
                if (keep_mid && !repair) {
                    memcpy(x, extra, size);
                    restored = true;
                    return false;
                }
                reset(t.scale, reverse ? 29 : 32);
                int sweeps = b.E ? 56 : b.K < b.P ? 80 : reverse ? 144 : 112;
                return advance(t, sweeps, reverse ? Order::reverse : Order::forward);
            };
#ifdef WIDE
            if (save)
                memcpy(x, saved56, size);
            else
#endif
            if (reuse || save_mid)
                memcpy(x, extra, size);
            else if (checkpoint() && reverse) {
                pack(out);
                if (gate.offer(out))
                    return true;
            }
            int pick[80]{};
            rank(pick, bits * (t.branches / signs));
            T *saved = size * 2 + margin <= available ? reinterpret_cast<T *>(extra) : nullptr;
            if (saved && !reuse && !save_mid && !restored)
                memcpy(saved, x, size);
            int first_trial = 0;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 4
            if constexpr (!doubled) {
                if (saved && (in.mid_lift() || (z >= 128 && long_lift())) && b.K > b.P &&
#if BOBCAT_FEC_TU_ISA == 4
                    // At the highest rate a single open word often
                    // closes early. Retain the saved U1 checkpoint
                    // but avoid speculative work on the next probe.
                    (gate.opts.verify_cb || z != 64 || &b != &ten_elevenths) &&
#endif
                    t.damp == 1 && !gate.opts.known_mask && count == space(b, z) + b.size() * z &&
                    3 * count + 2 * margin + 4 * b.size() * (z / lanes) + 64 <= available) {
                    if (paired_chase(t, pick, saved, available, out, gate))
                        return true;
                    first_trial = t.branches;
                }
            }
#endif
            for (int trial = first_trial; trial < t.branches; trial++) {
                if (saved)
                    memcpy(x, saved, size);
                else if (trial)
                    checkpoint();
                for (int i = 0; i < bits; i++) {
                    int at = pick[bits * (trial / signs) + i];
                    int delta = (trial >> i & 1) ? -t.amplitude : t.amplitude;
                    int value = x[at] + delta;
                    if constexpr (small)
                        value = smaller(127, bounded_max(-127, value));
                    x[at] = T(value);
                    if (small || at % pitch < lanes)
                        x[at + z] = T(value);
                }
                // Preserve the last few calls for closed words.
                Order order = b.K < b.P && !b.E ? Order::alternating : Order::forward;
                if (advance(t, t.length, order) || (gate.opts.verify_cb && gate.diag.verify_calls < 56)) {
                    pack(out);
                    if (gate.offer(out))
                        return true;
                }
            }
        }
        if constexpr (!small) {
            // After the last probe, impose the core checks on the least
            // reliable decisions. Keep all earlier proposals in order.
            if (t.branches && gate.opts.verify_cb && !gate.opts.known_mask && &b == &eighth &&
                z == 64 && 10 * in.k < in.n && !(gate.opts.flags & BOBCAT_FLAG_LOW_RAM_32K)) {
                pack(out);
                if (complete(available, out, gate, false))
                    return true;
                if (rescue && gate.diag.verify_calls < 48 && gate.diag.verify_calls + 2 < gate.cap) {
                    for (int gain : {36, 44}) {
                        if (!fold_eighth(*this, gain))
                            reset(t.scale, gain);
                        advance(t, 24, Order::alternating, 1);
                        pack(out);
                        if (gate.offer(out))
                            return true;
                    }
                }
            }
            // Before uncertain signs reinforce each other, a reverse
            // pass can bring a different group into the weak set.
            if (repair && b.K > b.P) {
                for (int steps : {5, 8}) {
                    reset(t.scale, 40);
                    bool exact = advance(t, steps, Order::reverse, 2);
                    pack(out);
                    if ((exact && gate.offer(out)) || complete(available, out, gate, exact))
                        return true;
                    if (exact)
                        break;
                }
            }
        }
        // Spend only the saved sweeps after every original proposal.
        // This cannot take a verifier call away from a late success.
        if (restored) {
            reset(2);
            if (advance(t, 112, Order::alternating, 1)) {
                pack(out);
                return gate.offer(out);
            }
        }
        if (rescue && !gate.opts.verify_cb && retry_eighth(*this, t, out, gate, false, available))
            return true;
        return !gate.opts.verify_cb && gate.offer(out);
    }
};

// Store one signed nibble per edge of a residue class. A variable
// sum uses only the incident edges of that class and one sum from
// the neighboring class. No decisions are exposed between classes.
struct Compact {
    const Input &in;
    const Base &b;
    Byte *data;
    int z, groups, span, boundary;
    Byte *tail;
    uint16_t *link, *head;
    static constexpr int mask = 511;
    static_assert(max_edges <= mask && max_lift <= 4096);

    // The compact path no longer needs the encoder layout. Reuse its
    // two arrays for column chains. Low six rotation bits come from the
    // base because every lift and root adjustment is a multiple of 64
    // when expressed in the local lanes of a residue class.
    Compact(const Input &input, Byte *mem, Layout &layout)
        : in(input), b(*in.m.base), data(mem), z(in.m.z), groups(in.m.parts), span(z / groups),
          boundary(b.size() * span), link(layout.rotation), head(layout.term) {
        int size = boundary / 2 + (groups > 1 ? z * in.m.shared_count() / 2 : 0);
        int extra = in.m.tail_bytes();
        assert(size + extra <= 32768 && b.K * z / 8 <= local_bytes);
        tail = data + size;
        memset(data, 0, size + extra);
        memset(head, 0, b.cols() * sizeof(*head));
        for (int j = 0; j < b.size(); j++) {
            int c = b.edge[j].col, rot = link[j];
            int part = rot % groups;
            assert(part < 2);
            link[j] = uint16_t((head[c] & mask) | (part << 9) | ((rot / groups >> 6) << 10));
            head[c] = uint16_t((head[c] & ~mask) | (1 << (9 + part)) | (j + 1));
        }
    }
    int present(int c) const { return head[c] >> 9; }
    int side(int j) const { return (link[j] >> 9) & 1; }
    int shift(int j) const { return (link[j] >> 10) * 64 + (b.edge[j].shift & 63); }
    // A single quantized boundary message has magnitude at most 144.
    // Keep a saturated observation below this bound so checks in a
    // neighboring class can still reverse an isolated channel error.
    int channel(int i) const {
        if (i < b.K * z) {
            int pos = i - in.first * z;
            if (pos < 0 || pos >= in.k)
                return 4096;
            if (in.pinned(pos))
                return in.bias(pos, 4096);
            int v = 2 * in.value(pos);
            return present(i / z) == 3 ? smaller(112, bounded_max(-112, v)) : v;
        }
        int at = i - b.K * z, size = b.P * z, count = in.length - in.k;
        if (at >= size)
            return 0;
        if (size == count)
            return 2 * in.value(in.k + at);
        int part = at % groups;
        int kept = (count + groups - 1 - part) / groups;
        int width = size / groups;
        int j = int((uint64_t(at / groups) * kept + width - 1) / width) * groups + part;
        return j < count && in.m.parity(j, count) == i ? 2 * in.value(in.k + j) : 0;
    }
    int read(int i) const {
        constexpr int levels[] = {0, 5, 10, 17, 28, 44, 72, 144};
        int v = (data[i / 2] >> (4 * (i & 1))) & 15;
        return v & 8 ? -levels[v & 7] : levels[v & 7];
    }
    void write(int i, int m, bool neg) const {
        int v = (m >= 3) + (m >= 8) + (m >= 14) + (m >= 23) + (m >= 36) + (m >= 58) + (m >= 108);
        int shift = 4 * (i & 1);
        data[i / 2] = Byte((data[i / 2] & ~(15 << shift)) | ((v + 8 * neg) << shift));
    }
    int lane(int group, int s, int l) const {
        int a = l * groups + group + s;
        return a < z ? a : a - z;
    }
    int local(int c, int s, int l, int skip) const {
        int value = 0;
        for (int j = (head[c] & mask) - 1; j >= 0; j = (link[j] & mask) - 1) {
            if (j != skip && s == side(j)) {
                int a = l - shift(j);
                value += read(j * span + (a < 0 ? a + span : a));
            }
        }
        return value;
    }
    int sum(int group, int c, int s, int l, int skip) const {
        int a = lane(group, s, l);
        int x = channel(c * z + a) + local(c, s, l, skip);
        if (present(c) == 3)
            x += read(boundary + in.m.shared(c) * z + a);
        return x;
    }
    static int combine(int a, int b) {
        auto f = [](int x) { return bounded_max(0, 20 - x) / 4 + bounded_max(0, 48 - x) / 8; };
        return bounded_max(0, smaller(a, b) - f(std::abs(a - b)) + f(a + b));
    }
    void sweep(int group) const {
        for (int r = 0; r < b.rows(); r++) {
            int start = b.start[r], end = b.start[r + 1];
            for (int l = 0; l < span; l++) {
                int a = 1024, u = a, v = a, w = a, sign = 0, values[max_degree];
                for (int j = start; j < end; j++) {
                    int at = shift(j) + l;
                    int x = sum(group, b.edge[j].col, side(j), at >= span ? at - span : at, j);
                    values[j - start] = x;
                    sign ^= x;
                    int h = std::abs(x), i = bounded_max(h, a), t = bounded_max(i, u);
                    w = smaller(w, bounded_max(v, t));
                    v = smaller(v, t);
                    u = smaller(u, i);
                    a = smaller(a, h);
                }
                int au = combine(a, u), other = combine(au, combine(v, w));
                int ma = combine(combine(u, v), w), mu = combine(combine(a, v), w), mv = combine(au, w),
                    mw = combine(au, v);
                for (int j = start; j < end; j++) {
                    int x = values[j - start], m = std::abs(x);
                    int h = m == a ? ma : m == u ? mu : m == v ? mv : m == w ? mw : other;
                    bool neg = (sign ^ x) < 0;
                    int index = j * span + l;
                    int previous = read(index);
                    if (previous && neg != (previous < 0))
                        h -= h >> (b.K <= b.P ? 2 : 1);
                    write(index, h, neg);
                }
            }
        }
    }
    void pack(int group, Byte *hard, bool send) const {
        for (int c = 0; c < b.cols(); c++) {
            // A candidate for sharing may have edges on only one side.
            // Only the incident side can write its posterior, and no
            // extrinsic sum needs to be exchanged in that case.
            if (send && present(c) != 3)
                continue;
            for (int s = 0; s < 2; ++s) {
                if (!(present(c) & (1 << s)))
                    continue;
                for (int l = 0; l < span; ++l) {
                    int a = lane(group, s, l);
                    if (!send) {
                        int i = c * z + a;
                        Byte *dst = hard;
                        if (i >= local_bytes * 8) {
                            i -= local_bytes * 8;
                            dst = tail;
                        }
                        if (get(dst, i) != (sum(group, c, s, l, -1) < 0))
                            flip(dst, i);
                    } else {
                        int h = local(c, s, l, -1);
                        write(boundary + in.m.shared(c) * z + a, std::abs(h), h < 0);
                    }
                }
            }
        }
    }
    bool closed(const Byte *hard, int first, int step) const {
        for (int r = 0; r < b.rows(); r++)
            for (int l = first; l < z; l += step) {
                int check = 0;
                for (int j = b.start[r]; j < b.start[r + 1]; j++) {
                    int a = l + shift(j) * groups + side(j);
                    int bit = b.edge[j].col * z + (a >= z ? a - z : a);
                    check ^= bit < local_bytes * 8 ? get(hard, bit) : get(tail, bit - local_bytes * 8);
                }
                if (check)
                    return false;
            }
        return true;
    }
    __attribute__((noinline)) bool run(Gate &gate) const {
        // Keep the entire message contiguous for admission. Only the
        // final check columns can extend into unused message storage.
        Byte hard[local_bytes]{};
        int rounds = groups > 1 ? gate.low_limit(4) : 1;
        for (int q = 1; q <= rounds; ++q) {
            for (int group = 0; group < groups; ++group) {
                memset(data, 0, boundary / 2);
                int cap = gate.low_limit(q == rounds ? 96 : 32);
                for (int it = 1; it <= cap; ++it) {
                    sweep(group);
                    if (it % 4)
                        continue;
                    pack(group, hard, false);
                    if (closed(hard, group, groups))
                        break;
                }
                // Each endpoint consumes the incoming sum before
                // replacing it with the outgoing sum for its neighbor.
                if (groups > 1)
                    pack(group, hard, true);
            }
            bool done = closed(hard, 0, 1);
            auto out = hard + in.first * (z / 8);
            if (in.k % 8)
                out[in.k / 8] &= (1 << (in.k % 8)) - 1;
            if ((gate.opts.verify_cb || done || q == rounds) && gate.offer(out))
                return true;
            if (done)
                break;
        }
        return false;
    }
};

static __attribute__((noinline)) bool search(const Input &input, Byte *mem, Gate &gate, bool low, bool pins,
                                             int wide_bytes, int available, int offset, const Byte *cache) {
    const auto &m = input.m;
    const auto &b = *m.base;
    Offsets a;
    if (input.accelerated() && wide_bytes + b.cols() * m.z <= available) {
        if (cache)
            memcpy(&a, cache + sizeof(Layout), sizeof a);
        else
            offsets(m, input.p, a);
        bool single = !gate.opts.verify_cb || gate.cap == 1;
        if (!gate.opts.verify_cb || (!b.E && (gate.cap > 1 || input.n <= 32768 || b.K <= b.P))) {
            Decoder<Llr> byte(input, mem + offset, a);
            if (byte.early(mem, gate, single))
                return true;
        }
        using Turned = Decoder<int16_t, true>;
        const int turned_bytes = Turned::space(b, m.z) + 4224;
        bool near = false;
        if (gate.opts.verify_cb || b.K != b.P) {
            if (turned_bytes + b.size() * m.z <= available) {
                Turned fast(input, mem + offset, a);
                if (fast.primary(mem, available, gate, single, &near))
                    return true;
            } else {
                Decoder<int16_t> word(input, mem + offset, a);
                if (word.primary(mem, available, gate, single, &near))
                    return true;
            }
        }
        // With a second, complete posterior copy, the retry reads
        // contiguous vectors from the preceding row's rotation.
        if (turned_bytes + b.cols() * m.z <= available && 2 * Turned::space(b, m.z) + 4224 <= available) {
            Turned retry(input, mem + offset, a);
            return retry.search(mem, available, gate, single, near);
        }
        Decoder<int16_t> word(input, mem + offset, a);
        return word.search(mem, available, gate, single, near);
    }
    if (!low && !pins && gate.opts.effort == BOBCAT_EFFORT_DEEP && input.n > 2048 && input.n <= 5120 &&
        10 * input.k >= input.n && 100 * input.k <= 19 * input.n && b.K < b.P &&
        (!b.E || &b == &eighth || &b == &eighth_80)) {
        using Turned = Decoder<int16_t, true>;
        const int need = b.E ? 2 * Turned::space(b, m.z) + Turned::work : 2 * wide_bytes - Turned::work;
        if (wide_bytes <= available && need <= available) {
            if (cache)
                memcpy(&a, cache + sizeof(Layout), sizeof a);
            else
                offsets(m, input.p, a);
            if (!b.E) {
                Decoder<Llr> byte(input, mem + offset, a);
                if (byte.early(mem, gate, false))
                    return true;
            }
            gate.stage = BOBCAT_EFFORT_DEEP;
            if (!b.E) {
                Decoder<int16_t> word(input, mem + offset, a);
                if (gate.opts.verify_cb) {
                    Params t{3, 10, 40, 1, 6, 0, 0, 64, 0, 0, 0, 160};
                    word.reset(t.scale);
                    bool exact = word.advance(t, 10);
                    word.pack(mem);
                    if ((exact && gate.offer(mem)) || word.complete(available, mem, gate, exact))
                        return true;
                }
                return word.retry(mem, gate);
            }
            Turned forward(input, mem + offset, a);
            return forward.retry(mem, gate);
        }
    }
    int begin = 0;
    bool wide = false;
    for (int e = low ? 4 : gate.first_effort(); e <= (low ? 4 : int(gate.opts.effort)); e++) {
        gate.stage = low ? gate.opts.effort : static_cast<bobcat_effort_t>(e);
        constexpr int caps[] = {60, 80, 112, 148, 120};
        const bool sparse = b.K < b.P;
        bool word = (e >= 2 || b.E || pins) && wide_bytes <= available;
        int cap = low ? gate.low_limit(caps[e]) : e == 3 && sparse ? 160 : caps[e];
        // Bound the number of sign groups by the work in a lifted sweep.
        int edges = b.size() * m.z;
        int trials = edges <= 15360 ? (sparse ? 32 : 48) : edges <= 30720 ? 12 : edges <= 61440 ? 4 : 0;
        int length = trials == 4 && b.K > b.P ? 108 : 64;
        if (10 * input.k < input.n) {
            trials = smaller(trials, 8);
            length = 40;
        }
        Params t{e,
                 cap,
                 word ? (sparse ? 40 : 42) : (sparse ? 9 : 11),
                 word && (b.K == b.P ||
                          ((low || (input.n >= 8192 && input.n <= 65536 && !(input.n & (input.n - 1)) &&
                                    input.n == input.length && !pins)) &&
                           sparse))
                     ? 2
                     : 1,
                 b.E      ? 8
                 : sparse ? 6
                          : 7,
                 0,
                 e == 3 ? trials : 0,
                 length,
                 0,
                 0,
                 0,
                 word ? (sparse ? 160 : 152) : 44};
        if (wide != word)
            begin = 0;
        wide = word;
        if (word) {
            Decoder<int16_t> decoder(input, mem + offset, a);
#ifdef WIDE
            // One short lift fits decoded edge values and a complete
            // checkpoint. Retain that layout across all effort boundaries.
            if (((&b == &eighth && m.z == 64 && 10 * input.k < input.n) || input.mid_lift()) &&
                2 * (decoder.count + edges + decoder.work) <= available) {
                // Byte sweeps are finished. Reuse their private address
                // table for both 32-lane strips and the column origin.
                if (!begin && input.mid_lift()) {
                    // A fixed leading column starts at 12000. At most six
                    // incident messages of magnitude <= 512 cannot change
                    // its sign or put it below the 1024 minimum sentinel.
                    // Keep each row in its own original message interval.
                    for (int r = 0; r < b.rows(); ++r) {
                        int at = b.start[r];
                        for (int j = at; j < b.start[r + 1]; ++j) {
                            if (b.edge[j].col < input.first)
                                continue;
                            unsigned col = b.edge[j].col * 96;
                            unsigned shift = input.p.rotation[j];
                            a.link[at++] = {col + shift, col + (shift ^ 32), col};
                        }
                        a.cut[r] = uint16_t(at - b.start[r]);
                    }
                }
                if (!begin && &b == &eighth) {
                    // Ignore fully shortened systematic columns. Their
                    // fixed positive values exceed the minimum sentinel,
                    // and damping caps every outgoing magnitude at 512.
                    // Keep at least two inputs, even for a forced check.
                    const int used = (input.k + 63) / 64;
                    for (int r = 0; r < b.rows(); ++r) {
                        int first = b.start[r], at = first;
                        int omit = b.start[r + 1] - first - 2;
                        for (int j = first; j < b.start[r + 1]; ++j) {
                            int col = b.edge[j].col;
                            if (omit && col >= used && col < b.K) {
                                --omit;
                                continue;
                            }
                            a.link[at++] = {input.p.rotation[j], 0, unsigned(col * 96)};
                        }
                        // Every eighth check starts with an unshifted parity
                        // in one of its first two slots. It survives shortening.
                        // Keep that slot first across all word checkpoints.
                        if (a.link[first].src)
                            std::swap(a.link[first], a.link[first + 1]);
                        assert(!a.link[first].src);
                        a.cut[r] = uint16_t(at - first);
                    }
                }
                decoder.count += edges;
                decoder.buf += edges / sizeof(int16_t);
            }
#endif
#ifdef BOBCAT_HAS_RATE_SWEEPS
            // Retain rounded words across tiers when the full checkpoint,
            // both temporaries and the strip index fit in the large arena.
            if (!low && !input.accelerated() && decoder.long_lift() && edges <= 61440 &&
                (b.K < b.P || (b.K > b.P && (m.z >= 128 || input.mid_lift()))) &&
                !(&b == &eighth && m.z == 64) && decoder.count == decoder.space(b, m.z) &&
                2 * (decoder.count + edges + decoder.work) + 4 * (edges / decoder.lanes) + 64 <= available) {
                decoder.count += edges;
                decoder.buf += edges / sizeof(int16_t);
            }
#endif
#ifdef BOBCAT_HAS_RATE_SWEEPS
            // No checkpoint survives above this edge budget. Reserve
            // as many whole word strips as fit below the packed index.
            if (gate.opts.verify_cb && edges > 61440 && !low && !input.accelerated() &&
                decoder.long_lift() && b.K > b.P) {
                int room = ((available - 4 * (edges / decoder.lanes)) & -64) - decoder.work;
                int extra = smaller(edges, room - decoder.count);
                if (extra > 0) {
                    decoder.count += extra;
                    decoder.buf += extra / sizeof(int16_t);
                }
            }
#ifdef WIDE
            else if (input.n > 8192 && gate.opts.verify_cb && edges > 61440 && !low &&
                     decoder.count + edges + decoder.work <= available) {
                decoder.count += edges;
                decoder.buf += edges / sizeof(int16_t);
            }
#elif BOBCAT_FEC_TU_ISA == 4
            if (short_eighth(decoder) && 2 * (decoder.count + edges + decoder.work) +
                                            4 * (edges / decoder.lanes) + 64 <= available) {
                decoder.count += edges;
                decoder.buf += edges / sizeof(int16_t);
            }
#endif
#endif
            if (decoder.run(t, available, mem, gate, begin))
                return true;
        } else {
            if (!begin) {
                if (cache)
                    memcpy(&a, cache + sizeof(Layout), sizeof a);
                else
                    offsets(m, input.p, a);
            }
            Decoder<Llr> decoder(input, mem + offset, a);
            if (decoder.run(t, available, mem, gate, begin))
                return true;
        }
        begin = t.cap;
    }
    return false;
}
static __attribute__((noinline)) bool decode(const Match &m, int n, int k, const Channel &y, Byte *mem,
                                             Gate &gate, bool low, bool greedy, const Byte *cache) {
    Layout p;
    if (cache)
        memcpy(&p, cache, sizeof p);
    else
        prepare(m, p);
    Input input{m, p, y, n, k, m.period(n, k), m.first(k), gate.opts};
    if (input.length < n) {
        // At high rate at most one partial copy is present. Saturate
        // just the repeated positions in value(). Scaling the entire
        // word by the loudest pair also attenuates every single sample.
        if (10 * k < 7 * n) {
            int peak = 0, probe = smaller(input.length, 128);
            for (int i = 0; i < probe; ++i)
                peak = bounded_max(peak, std::abs(input.raw_sum(i)));
            while ((peak >> input.scale_shift) > 127)
                ++input.scale_shift;
        }
        memset(mem, 0, bytes(k));
        for (int i = 0; i < k; ++i)
            if (input.raw_sum(i) < 0)
                flip(mem, i);
    } else {
        y.pack(0, k, mem);
    }
    if (greedy || !gate.opts.verify_cb || gate.cap == 1) {
        if (input.consistent(mem, greedy) && gate.offer(mem))
            return true;
        if (greedy)
            return false;
    } else if (gate.offer(mem))
        return true;

    // A pin must dominate the entire incident check sum. The byte
    // kernel cannot represent that bias, so use one of the wider sums.
    int pin = 0;
    if (gate.opts.known_mask)
        while (pin < k && !input.pinned(pin))
            ++pin;
    bool pins = gate.opts.known_mask && pin < k;
    const Base &b = *m.base;
    int required = Decoder<Llr>::space(b, m.z) + Decoder<Llr>::work;
    int wide_bytes = Decoder<int16_t>::space(b, m.z) + Decoder<int16_t>::work;
    int offset = stateOffset(k), available = (low ? 32768 : 524288) - offset;
    if (required > available || (pins && wide_bytes > available)) {
        assert(low);
        gate.stage = gate.opts.effort;
        return Compact(input, mem, p).run(gate);
    }

    return search(input, mem, gate, low, pins, wide_bytes, available, offset, cache);
}
} // namespace rates
