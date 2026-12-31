// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_rate_basis.inl"

namespace rates {

struct Input {
    const Match &m;
    const Layout &p;
    const Channel &y;
    int n, k, length, first;
    const bobcat_decode_opts_t &opts;

    bool pinned(int i) const { return opts.known_mask && i < k && get(opts.known_mask, i); }
    int bias(int i, int limit) const { return get(opts.known_bits, i) ? -limit : limit; }

    int value(int i) const {
        int v = y[i];
        for (i += length; i < n; i += length)
            v += y[i];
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
        if (!greedy && accelerated() && !possible(code))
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

    __attribute__((noinline)) void reset(int scale, int gain = 0) const {
        if (!gain)
            gain = scale <= 2 ? 16 * scale : 32;
        if ((small || gain == 16 || gain == 32) && !in.opts.known_mask && in.y.soft && !in.y.repeat && full())
            return contiguous(small ? scale : gain / 16);
        memset(x, 0, count);
        auto value = [&](int i) {
            if constexpr (!small)
                if (in.pinned(i))
                    return T(in.bias(i, 12000));
            int a = in.value(i);
            return T((a * (small ? scale : gain) + 8 + (a >> 31)) >> 4);
        };
        for (int c = 0; c < b.K; c++) {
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
        for (int i = 0; i < parity; i++)
            x[position(in.m.parity(i, parity))] = value(in.k + i);
        for (int c = 0; c < b.cols(); c++)
            memcpy(x + c * pitch + z, x + c * pitch, (doubled ? z : lanes) * sizeof(T));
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
    __attribute__((noinline)) int residual(Byte *votes = nullptr, int limit = 1) const {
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
                if (!votes && limit == 1)
                    return 1;
                Kernel::put(buf, syndrome);
                for (int a = 0; a < lanes; a++)
                    if (buf[a] < 0) {
                        ++total;
                        if (!votes) {
                            if (total >= limit)
                                return total;
                            continue;
                        }
                        for (int j = b.start[r]; j < b.start[r + 1]; j++)
                            ++votes[b.edge[j].col * z + (p.rotation[j] + l + a) % z];
                    }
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
    static V combine(V a, V b) {
        // The inputs are ordered. The result lies between zero and a.
        auto correct = [](V x) {
#ifdef WIDE
            // Both terms are constant between adjacent even breakpoints.
            // Upward division by two therefore preserves the exact result.
            alignas(64) static constexpr int16_t table[32] = {11, 9, 9, 8, 8, 6, 6, 5, 5, 3, 3,
                                                              3,  3, 2, 2, 2, 2, 1, 1, 1, 1, 0,
                                                              0,  0, 0, 0, 0, 0, 0, 0, 0, 0};
            auto index = _mm512_avg_epu16((__m512i)x, _mm512_setzero_si512());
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
        return Kernel::hi(Kernel::val(0), a - correct(b - a) + correct(a + b));
    }
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    // Keep the box corrections adjacent on the restricted NEON register bank.
    __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((optimize("no-gcse", "no-tree-pre")))
#endif
    __attribute__((noinline)) void wide_row(int first, int degree, int damp) const {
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

    enum class Order { forward, reverse, alternating };
    bool advance(const Params &t, int sweeps, Order order = Order::forward) const {
        return advance(t, sweeps, order, t.damp);
    }
    __attribute__((noinline)) bool advance(const Params &t, int sweeps, Order order, int damping) const {
        assert(z % lanes == 0);
        for (int step = 0; step < sweeps; step++) {
            bool reverse = !small && (order == Order::reverse || (order == Order::alternating && !(step & 1)));
            int r = reverse ? b.rows() - 1 : 0;
            for (int left = b.rows(); left; --left, r += reverse ? -1 : 1) {
                int first = b.start[r], d = b.start[r + 1] - first;
                assert(d <= max_degree);
                if constexpr (small)
                    Kernel::template row<0, 0>(x, msg + first * z, buf, map.link + first, d, z, t);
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

    // Rank by unsatisfied incident checks, breaking ties by reliability.
    __attribute__((noinline)) void rank(const Byte *votes, int *pick, int wanted) const {
        assert(wanted > 0 && wanted <= 80);
        int scores[80]{};
        for (int i = in.first * z; i < b.cols() * z; i++) {
            if (i >= in.first * z + in.k && i < b.K * z)
                continue;
            if (i >= (b.K + b.P - b.E) * z && i < (b.K + b.P) * z)
                continue;
            if (in.pinned(i - in.first * z))
                continue;
            int at = position(i);
            int weight = votes[i] * (small ? 20 : 74);
            int score = 32768 + weight - std::abs(int(x[at]));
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
        int size = smaller(1536, rows * z);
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
        memset(matrix, 0, 8 * stride * size);
        int rank_count = 0;
        for (int r = 0; r < rows; ++r)
            for (int l = 0; l < z; ++l) {
                int rhs = 0, first = size;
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
                    if (!pivot[j]) {
                        memcpy(pivot + j, row + j, 8 * (stride - j));
                        ++rank_count;
                        break;
                    }
                    const auto next = row[j] ^ pivot[j];
                    for (int h = j + 1; h < stride; ++h)
                        row[h] ^= pivot[h];
                    row[j] = next;
                }
            }

        if (closed && rank_count == size)
            return false;
        int remaining = size - rank_count;
        Completion basis{size, stride, remaining, matrix, initial, solution, row};
        // On dense graphs the early free signs can all belong to one
        // ambiguous group. Rank the full set of neighboring solutions
        // instead of making every trial in that group.
        bool ranked = !b.E && b.K > b.P && remaining > 3;
        if (ranked) {
            int parity = in.length - in.k;
            for (int j = 0; j < parity; ++j) {
                int id = x[position(in.m.parity(j, parity))];
                if (id >= 0 && id < size)
                    info[id] = in.k + j;
            }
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
        for (int trial = 0; trial < choices; ++trial) {
            int choice = 0;
            if (ranked) {
                choice = int(std::min_element(hist, hist + remaining + 1) - hist);
                hist[choice] = INT_MAX;
            } else
                basis.substitute(trial, false);
            for (int i = 0; i < size; ++i)
                if (info[i] >= 0 && info[i] < in.k && get(out, info[i]) != basis.value(i, choice))
                    flip(out, info[i]);
            if (gate.offer(out))
                return true;
        }
        return false;
    }

    bool run(const Params &t, int available, Byte *out, Gate &gate, int begin = 0) const {
        if (!begin)
            reset(t.scale);
        // An almost complete word can move away from the checks as
        // more messages arrive. Remember that state at the tier boundary.
        bool repair = !small && t.mode == 3 && gate.opts.verify_cb;
        bool near = repair && begin && residual(nullptr, 65) <= 64;
        bool closed = advance(t, t.cap - begin);
        pack(out);
        if ((closed || gate.opts.verify_cb) && gate.offer(out))
            return true;
        repair = repair && (near || closed || residual(nullptr, 65) <= 64);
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
                    reset(t.scale, gain);
                    advance(t, 64, Order::alternating, gain == 28 ? 6 : 2);
                    pack(out);
                    if (gate.offer(out))
                        return true;
                }
            }
        }
        int size = count;
        if (t.branches && size + work + b.cols() * z <= available) {
            auto votes = reinterpret_cast<Byte *>(buf) + work;
            int bits = t.branches >= 16 ? 4 : 2;
            int signs = 1 << bits;
            // On large high-rate graphs a second pass in the same order
            // can reinforce the same wrong signs. Build a new checkpoint
            // from the channel at lower gain, then resume forward sweeps.
            bool reverse = !small && b.K > b.P && bits == 2;
            auto checkpoint = [&]() {
                reset(t.scale, reverse ? 29 : 32);
                int sweeps = b.E ? 56 : b.K < b.P ? 80 : reverse ? 144 : 112;
                return advance(t, sweeps, reverse ? Order::reverse : Order::forward);
            };
            if (checkpoint() && reverse) {
                pack(out);
                if (gate.offer(out))
                    return true;
            }
            memset(votes, 0, b.cols() * z);
            residual(votes);
            int pick[80]{};
            rank(votes, pick, bits * (t.branches / signs));
            T *saved = size * 2 + work <= available ? reinterpret_cast<T *>(votes) : nullptr;
            if (saved)
                memcpy(saved, x, size);
            for (int trial = 0; trial < t.branches; trial++) {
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
                int ma = combine(combine(u, v), w), mu = combine(combine(a, v), w), mv = combine(au, w), mw = combine(au, v);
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
        Params t{e, cap, word ? (sparse ? 40 : 42) : (sparse ? 9 : 11),
                 word && (b.K == b.P || ((low || (input.n >= 8192 && input.n <= 65536 && !(input.n & (input.n - 1)) && input.n == input.length && !pins)) && sparse)) ? 2 : 1, b.E ? 8 : sparse ? 6 : 7, 0,
                 e == 3 ? trials : 0, length, 0, 0, 0, word ? (sparse ? 160 : 152) : 44};
        if (wide != word)
            begin = 0;
        wide = word;
        if (word) {
            Decoder<int16_t> decoder(input, mem + offset, a);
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
    const Input input{m, p, y, n, k, m.period(n, k), m.first(k), gate.opts};
    y.pack(0, k, mem);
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
