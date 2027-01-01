// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_rate_basis.inl"

namespace rates {

struct Input {
    const Match &m;
    const Layout &p;
    const Channel &y;
    int n, k, length, first;
    const bobcat_decode_opts_t &opts;
    int scale_shift = 0;
    bool weak_erasures = false;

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
    int scaled(int i, int gain, int limit) const {
        if (y.llr_frac_bits != 4)
            return scale_observation(raw_sum(i), gain, y.llr_frac_bits, limit);
        int a = value(i);
        return (a * gain + 8 + (a >> 31)) >> 4;
    }
    // Only complete transmission periods are accelerated. The five-sixths
    // profile has a shortened data column and a punctured parity sequence.
    bool accelerated() const {
        return long_frames && !(m.base->K == 64 && m.base->P == 64 && n >= 32768) &&
               n >= 4096 && n <= 65536 && !(n & (n - 1)) && n == length && !opts.known_mask &&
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

    // Warm-start word posteriors and strip-major packed messages directly from a finished
    // Decoder<Llr> byte sweep (2x soft transfer prevents locking byte saturation while preserving momentum).
    __attribute__((noinline)) void transfer_from_bytes(const Llr *byte_msg, bool byte_shortened) const {
        if constexpr (!small) {
            const int edges = b.size() * z;
            memmove(msg, byte_msg, edges);
            memset(x, 0, size_t(b.cols()) * pitch * sizeof(T));
            for (int c = 0; c < b.K; ++c) {
                T *dst = x + c * pitch;
                int start = (c - in.first) * z;
                int len = start < 0 ? 0 : smaller(z, bounded_max(0, in.k - start));
                for (int l = 0; l < len; ++l)
                    dst[l] = T(in.scaled(start + l, 32, 4095));
                if (len < z)
                    std::fill_n(dst + len, z - len, T(12000));
            }
            const int parity = in.length - in.k;
            int parts = in.m.parts, span = b.P * z / parts;
            for (int r = 0; r < parts && r < parity; ++r) {
                int kept = (parity + parts - 1 - r) / parts;
                int step = span / kept, rem = span % kept, j = 0, acc = 0;
                for (int i = r; i < parity; i += parts) {
                    x[position(b.K * z + j * parts + r)] = T(in.scaled(in.k + i, 32, 4095));
                    acc += rem;
                    j += step + (acc >= kept);
                    if (acc >= kept)
                        acc -= kept;
                }
            }
#ifdef BOBCAT_HAS_RATE_SWEEPS
            const int avail_pk = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES - stateOffset(in.k);
            const int state_pk = edges > 61440 ? space(b, z) : 2 * count + work;
            const bool strip_major = (b.K != b.P) && !b.E &&
                !(in.opts.flags & BOBCAT_FLAG_LOW_RAM_32K) &&
                (state_pk + work + 4 * (edges / lanes) + 64 <= avail_pk);
#else
            constexpr bool strip_major = false;
#endif
            const int byte_skip = (byte_shortened && b.K > b.P) ? in.first : 0;
            const int word_skip = (strip_major && b.K > b.P) ? in.first : 0;
            // Both transfer graphs have at most seven sockets per check.
            Llr row_tmp[7 * 1024];
            for (int r = 0; r < b.rows(); ++r) {
                int first = b.start[r], deg = b.start[r + 1] - first;
                int used_byte = 0, used_word = 0;
                bool partial = false;
                for (int k = 0; k < deg; ++k) {
                    int col = b.edge[first + k].col;
                    if (col >= byte_skip)
                        ++used_byte;
                    if (col >= word_skip)
                        ++used_word;
                    if (col >= in.first && col < b.K && (col + 1 - in.first) * z > in.k)
                        partial = true;
                }
                const bool compacted = byte_shortened && !partial && used_byte > 3;
                int jb = 0, jw = 0;
                for (int k = 0; k < deg; ++k) {
                    int j = first + k;
                    int c = b.edge[j].col;
                    const bool in_byte = (c >= byte_skip);
                    const bool in_word = (c >= word_skip);
                    int src_e = compacted ? (first + jb) : j;
                    if (in_byte)
                        ++jb;
                    if (!in_word)
                        continue;
                    if (!in_byte) {
                        if (strip_major) {
                            for (int l = 0; l < z; ++l) {
                                int st = l / lanes, lane = l % lanes;
                                row_tmp[(st * used_word + jw) * lanes + lane] = 0;
                            }
                        } else {
                            memset(row_tmp + jw * z, 0, size_t(z));
                        }
                        ++jw;
                        continue;
                    }
                    int rot = p.rotation[j];
                    const Llr *q = msg + src_e * z;
                    T *col = x + c * pitch;
                    for (int l = 0; l < z; ++l) {
                        int v = 2 * int(q[l]);
                        int sgn = v < 0 ? -1 : 1;
                        int a = v < 0 ? -v : v;
                        int code = a > 96 ? 96 + ((a - 88) >> 4) : a;
                        int h = a > 96 ? ((a + 8) & -16) : a;
                        if (strip_major) {
                            int st = l / lanes, lane = l % lanes;
                            row_tmp[(st * used_word + jw) * lanes + lane] = Llr(sgn * code);
                        } else {
                            row_tmp[jw * z + l] = Llr(sgn * code);
                        }
                        int pos = rot + l;
                        if (pos >= z) pos -= z;
                        col[pos] = T(col[pos] + sgn * h);
                    }
                    ++jw;
                }
                memcpy(msg + first * z, row_tmp, size_t(used_word) * z);
            }
            for (int c = 0; c < b.cols(); ++c)
                memcpy(x + c * pitch + z, x + c * pitch, lanes * sizeof(T));
        }
    }

    __attribute__((noinline)) void reset(int scale, int gain = 0) const {
        if (!gain)
            gain = scale <= 2 ? 16 * scale : 32;
        if (in.weak_erasures) {
            if constexpr (small)
                scale *= 4;
            else
                gain *= 4;
        }
        const bool stream_half = small && long_frames && in.n >= 32768 && 2 * in.k == in.n && !in.y.hard;
        if ((small || gain == 16 || gain == 32) && !in.opts.known_mask && in.y.llr_frac_bits == 4 &&
            (in.y.soft || stream_half) && !in.y.repeat && z >= 64 && full())
            return contiguous(small ? scale : gain / 16);
#ifdef WIDE
        if constexpr (!rotating) {
            if (long_frames && in.n >= 32768 && 10 * in.k >= 7 * in.n && in.n == in.length && in.y.llr_frac_bits == 4 && in.y.soft &&
                !in.opts.known_mask && !in.y.repeat && (small || gain == 16 || gain == 32) && b.size() >= b.P)
                return large_reset(small ? scale : gain / 16);
        }
#endif
        if constexpr (!doubled) {
            if (long_frames && in.n >= 12288 && 10 * in.k >= 7 * in.n && in.n == in.length && in.y.llr_frac_bits == 4 && in.y.soft &&
                !in.opts.known_mask && !in.y.repeat && (gain == 16 || gain == 32))
                return shortened(gain / 16);
        }
#ifdef WIDE
        if (in.mid_lift() && in.n == in.length && in.y.llr_frac_bits == 4 && in.y.soft && !in.opts.known_mask && !in.y.repeat) {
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
            if (long_frames && in.n >= 32768 && 10 * in.k >= 7 * in.n && !in.first && in.n == in.length &&
                in.y.llr_frac_bits == 4 && in.y.soft && !in.opts.known_mask && !in.y.repeat)
                start_col = in.k / z;
        }
#ifdef BOBCAT_HAS_RATE_SWEEPS
        if constexpr (small)
            if (long_lift() && in.y.llr_frac_bits == 4 && in.y.soft && !in.y.repeat && !in.opts.known_mask && !in.accelerated())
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
            return T(in.scaled(i, small ? scale : gain, small ? 127 : 4095));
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
            memcpy(x + c * pitch + z, x + c * pitch, (doubled ? z : smaller(z, lanes)) * sizeof(T));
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
#ifdef __AVX2__
        if (z % lanes) {
            // Each short lift is a whole number of 128-bit strips.
            using Strip = BP<T, 16>;
            for (int r = 0; r < b.rows(); ++r)
                for (int l = 0; l < z; l += Strip::L) {
                    auto sign = Strip::val(0);
                    for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
                        auto v = Strip::load(x + (doubled ? map.link[j].check + l : location(j, l)));
                        if constexpr (small)
                            v = v == Strip::val(-128) ? Strip::val(0) : v;
                        sign ^= v;
                    }
                    unsigned mask = _mm_movemask_epi8((__m128i)sign) & (small ? 0xffffu : 0xaaaau);
                    if (mask && (limit == 1 || (total += __builtin_popcount(mask)) >= limit))
                        return limit;
                }
            return total;
        }
#endif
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
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    // Keep the four live minima in registers across the box corrections.
#define BC_RATE_BOX_INLINE __attribute__((always_inline))
#else
#define BC_RATE_BOX_INLINE
#endif
    // In Q4, approximate log(1 + exp(-x)) by two linear segments.
    // Combining the four least reliable inputs accounts for ties and
    // for the term at a+b, which matters at low channel reliability.
    template <bool mean_index = false> static BC_RATE_BOX_INLINE V combine(V a, V b) {
        // The inputs are ordered. The result lies between zero and a.
        auto correct = [](V x) BC_RATE_BOX_INLINE {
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
    template <class K = Kernel>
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
            if (long_frames && in.n >= 12288 && 10 * in.k >= 7 * in.n)
                return four_min<0, false, true>(first, degree, damp);
        using V = typename K::V;
        constexpr int lanes = K::L;
        auto read = [](const Llr *q) {
            if constexpr (lanes == Decoder::lanes)
                return Decoder::read(q);
            else {
                typedef Llr Packed __attribute__((vector_size(lanes)));
                Packed v;
                memcpy(&v, q, lanes);
                return __builtin_convertvector(v, V);
            }
        };
        auto unpack = [&](const Llr *q) {
            auto v = read(q);
            auto sign = v < K::val(0) ? K::val(-1) : K::val(0);
            auto a = K::mag(v);
            a += K::hi(a - K::val(96), K::val(0)) * 15;
            return (a ^ sign) - sign;
        };
        auto store = [](Llr *q, V value) {
            if constexpr (lanes == Decoder::lanes)
                Decoder::store(q, value);
            else {
                typedef Llr Packed __attribute__((vector_size(lanes)));
                Packed v = __builtin_convertvector(value, Packed);
                memcpy(q, &v, lanes);
            }
        };
        auto combine = [](V a, V b) BC_RATE_BOX_INLINE {
            if constexpr (lanes == Decoder::lanes)
                return Decoder::combine(a, b);
            else {
                auto f = [](V v) {
                    return K::shr(K::hi(K::val(20) - v, K::val(0)), 2) +
                           K::shr(K::hi(K::val(48) - v, K::val(0)), 3);
                };
                return K::hi(K::val(0), a - f(b - a) + f(a + b));
            }
        };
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
        if constexpr (lanes == Decoder::lanes)
            mirror(first, degree);
        else
            for (int j = first; j < first + degree; ++j) {
                T *dst = x + b.edge[j].col * pitch;
#ifdef WIDE
                auto mask = (1u << (p.rotation[j] % lanes)) - 1;
                if constexpr (lanes == 16)
                    _mm256_mask_storeu_epi16(dst, mask, (__m256i)K::load(dst + z));
                else
                    _mm_mask_storeu_epi16(dst, mask, (__m128i)K::load(dst + z));
#else
                memcpy(dst, dst + z, (p.rotation[j] % lanes) * sizeof(T));
#endif
                K::put(dst + z, K::load(dst));
            }
    }

#undef BC_RATE_BOX_INLINE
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

#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX512BW__)
    // Limit the lifetime of vector constants to the active row loop.
    __attribute__((optimize("no-move-loop-invariants")))
#endif
    __attribute__((noinline)) bool mid_byte_pass(const Params &t, int steps) const {
        // The full arena has room for a private row plan after byte
        // scratch. Leave the original links intact for the syndrome test.
        static_assert((2 * max_columns + max_edges) * 64 + work + sizeof(Offsets) + 8192 <= 524288);
        void *storage = buf + work;
        auto *links = static_cast<Offsets *>(memmove(storage, storage, sizeof(Offsets)))->link;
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
#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX512BW__)
    // Limit the lifetime of vector constants to the active row loop.
    __attribute__((optimize("no-move-loop-invariants")))
#endif
    __attribute__((noinline)) bool advance(const Params &t, int sweeps, Order order, int damping) const {
#ifdef WIDE
        if constexpr (small)
            if (in.mid_lift())
                return mid_byte_pass(t, sweeps);
#endif
#ifdef BOBCAT_HAS_RATE_SWEEPS
#if BOBCAT_FEC_TU_ISA == 4
        if constexpr (!doubled)
            if ((long_frames && &b == &eighth) && z == 64 && count == space(b, z) + b.size() * z)
                return packed_sweeps<true>(sweeps, BOBCAT_SCRATCH_MAX_DEFAULT_BYTES - stateOffset(in.k),
                                           order == Order::reverse, order == Order::alternating, damping);
#endif
        if constexpr (!rotating)
            if (long_lift() && !in.accelerated() && !((long_frames && &b == &eighth) && z == 64))
                return long_pass(t, sweeps, order == Order::reverse, order == Order::alternating, damping);
#endif
        assert(z < 64 || z % lanes == 0);
        const bool short_rows = in.n <= 5120 && 100 * in.k <= 19 * in.n;
#ifdef WIDE
        const bool mid = !doubled && in.mid_lift() && count == space(b, z) + b.size() * z;
        const bool expanded = !small && !rotating && (long_frames && &b == &eighth) && z == 64 &&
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
#if defined(__AVX2__)
                    if (z < 64) {
                        auto *links = map.link + first;
                        if (z == 32)
                            BP<Llr, 32>::template row<0, 0>(x, msg + first * z, buf, links, d, z, t);
                        else
                            BP<Llr, 16>::template row<0, 0>(x, msg + first * z, buf, links, d, z, t);
                        continue;
                    }
#endif
#ifdef WIDE
                    if (long_frames && in.n >= 32768 && 10 * in.k >= 7 * in.n)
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
#ifdef __AVX2__
                else if (z == 24)
                    wide_row<BP<int16_t, 16>>(first, d, damping);
#ifdef WIDE
                else if (z % lanes)
                    wide_row<BP<int16_t, 32>>(first, d, damping);
#endif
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
        int size = smaller(!b.E && short_retry() ? 384 : 1536, rows * z) & ~31;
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
        Word *tile = (z % 64 == 0) && used + int(sizeof(CheckBits)) * blocks <= capacity ? matrix + size * stride : nullptr;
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
        return long_frames && in.n > 2048 && in.n <= 5120 && 10 * in.k >= in.n && 100 * in.k <= 19 * in.n && b.K < b.P &&
               (!b.E || (long_frames && &b == &eighth) || (long_frames && &b == &eighth_80)) && !in.opts.known_mask &&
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
            if (long_frames && in.n >= 32768 && 10 * in.k >= 7 * in.n && t.damp == 1 && !begin && !t.branches &&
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
        const bool reuse = !small && (long_frames && &b == &eighth) && z == 64 && 10 * in.k < in.n &&
                           !begin && !gate.opts.verify_cb && !gate.opts.known_mask && t.branches &&
                           t.cap > 56 && t.scale > 2 && 2 * count + work <= available;
#ifdef WIDE
        // The first verified pass has the same gain, damping and direction
        // as the later checkpoint. Keep it beyond the completion matrix.
        const bool save = !small && (long_frames && &b == &eighth) && z == 64 && 10 * in.k < in.n &&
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
                    if ((in.n <= 2048 || (!b.E && short_retry())) && steps != 10)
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
            rank(pick, bits * ((t.branches + signs - 1) / signs));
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
                    (gate.opts.verify_cb || z != 64 || (!long_frames || &b != &ten_elevenths)) &&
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
            if (t.branches && gate.opts.verify_cb && !gate.opts.known_mask && (long_frames && &b == &eighth) &&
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
            if (repair && in.n > 2048 && b.K > b.P) {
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

#if BOBCAT_MAX_BLOCK > 2048
#include "fec_rate_packed.inl"
#endif

static __attribute__((noinline)) bool search(const Input &input, Byte *mem, Gate &gate, bool low, bool pins,
                                             int wide_bytes, int available, int offset, const Byte *cache) {
    const auto &m = input.m;
    const auto &b = *m.base;
    Offsets a;
#if BOBCAT_MAX_BLOCK > 2048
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
        (!b.E || (long_frames && &b == &eighth) || (long_frames && &b == &eighth_80))) {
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
                    static constexpr Params t{3, 10, 40, 1, 6, 0, 0, 64, 0, 0, 0, 160};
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
    if (!low && !pins && !b.E && ((b.K == 64 && b.P == 64 && input.n >= 32768) ||
        ((b.K == 66 || b.K == 36) && b.size() * m.z > 180000)) &&
        wide_bytes <= available) {
        if (cache)
            memcpy(&a, cache + sizeof(Layout), sizeof a);
        else
            offsets(m, input.p, a);
        // All verified efforts share the same first two byte checkpoints.
        Decoder<Llr> bdec(input, mem + offset, a);
        static constexpr Params bt{0, 60, 11, 1, 7, 0, 0, 64, 0, 0, 0, 44};
        bdec.reset(bt.scale);
        bool b_closed = false;
        if (gate.opts.verify_cb) {
            gate.stage = BOBCAT_EFFORT_ULTRA_FAST;
            b_closed = bdec.advance(bt, 44);
            bdec.pack(mem);
            if (gate.offer(mem))
                return true;
            if (gate.opts.effort == BOBCAT_EFFORT_ULTRA_FAST)
                return false;
            if (!b_closed) {
                gate.stage = BOBCAT_EFFORT_FAST;
                b_closed = bdec.advance(bt, 16);
                bdec.pack(mem);
                if (gate.offer(mem))
                    return true;
            }
        } else {
            gate.stage = gate.opts.effort;
            b_closed = bdec.advance(bt, gate.opts.effort == BOBCAT_EFFORT_ULTRA_FAST ? 44 : 60);
            if (b_closed || gate.opts.effort <= BOBCAT_EFFORT_FAST) {
                bdec.pack(mem);
                return gate.offer(mem);
            }
        }
#ifdef BOBCAT_HAS_RATE_SWEEPS
        const bool byte_shortened = input.first && b.K > b.P && m.z >= 256 && !b.E &&
            bdec.count + bdec.work + int(sizeof(Offsets)) <= int(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES) - stateOffset(input.k);
#else
        constexpr bool byte_shortened = false;
#endif
        // Double extrinsics as the posterior changes from byte to word precision.
        if (gate.opts.effort == BOBCAT_EFFORT_FAST)
            return false;
        gate.stage = BOBCAT_EFFORT_BALANCED;
        Decoder<int16_t> wdec(input, mem + offset, a);
        wdec.transfer_from_bytes(bdec.msg, byte_shortened);
        static constexpr Params wt{3, 80, 42, 1, 7, 0, 0, 64, 0, 0, 0, 152};
        bool w_closed = wdec.advance(wt, 80);
        wdec.pack(mem);
        if ((w_closed || gate.opts.verify_cb) && gate.offer(mem))
            return true;
        if (!gate.opts.verify_cb)
            return gate.offer(mem);
        if (gate.opts.effort == BOBCAT_EFFORT_BALANCED)
            return false;
        gate.stage = BOBCAT_EFFORT_DEEP;
        return !w_closed && wdec.residual(65) <= 64 && wdec.complete(available, mem, gate, false);
    }
#endif
    int begin = 0;
    bool wide = false;
    for (int e = low ? 4 : gate.first_effort(); e <= (low ? 4 : int(gate.opts.effort)); e++) {
        gate.stage = low ? gate.opts.effort : static_cast<bobcat_effort_t>(e);
        constexpr int caps[] = {60, 80, 112, 148, 120};
        const bool sparse = b.K < b.P;
        bool word = (m.z == 24 || e >= 2 || b.E || pins) && wide_bytes <= available;
        int cap = low ? gate.low_limit(caps[e]) : e == 3 && sparse ? 160 : caps[e];
        // Bound the number of sign groups by the work in a lifted sweep.
        int edges = b.size() * m.z;
        int trials = edges <= 15360 ? (sparse ? 32 : 48) : edges <= 30720 ? 12 : edges <= 61440 ? 4 : 0;
        int length = trials == 4 && b.K > b.P ? 108 : 64;
        if (input.n <= 2048) {
            trials = smaller(trials, m.z <= 32 ? (b.K > b.P ? 8 : 12) : 8);
            length = b.K > b.P ? 24 : 28;
        }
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
            if ((((long_frames && &b == &eighth) && m.z == 64 && 10 * input.k < input.n) || input.mid_lift()) &&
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
                if (!begin && (long_frames && &b == &eighth)) {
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
                !((long_frames && &b == &eighth) && m.z == 64) && decoder.count == decoder.space(b, m.z) &&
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
    if (long_frames && input.length < n) {
        // At high rate at most one partial copy is present. Saturate
        // just the repeated positions in value(). Scaling the entire
        // word by the loudest pair also attenuates every single sample.
        if (y.llr_frac_bits == 4 && 2 * input.length <= n) {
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
    // With many erasures the weak nonzero samples can round to zero
    // during the first check update. Use the two free bits of headroom
    // and verify the initial slice only if it satisfies the checks.
    if (!greedy && n <= 2048 && y.soft && y.llr_frac_bits == 4) {
        int erased = 0, i = 0;
        for (; i < n && std::abs(int(y.soft[i])) < 16; ++i)
            erased += !y.soft[i];
        input.weak_erasures = i == n && erased > n / 8;
    }
    if (greedy || !gate.opts.verify_cb || gate.cap == 1 || input.weak_erasures ||
        (n <= 2048 && m.base->K < m.base->P)) {
        if (input.consistent(mem, greedy) && gate.offer(mem))
            return true;
        if (greedy)
            return false;
    } else {
        if (gate.opts.known_mask)
            for (int i = 0; i < k; ++i)
                if (input.pinned(i) && get(mem, i) != get(gate.opts.known_bits, i))
                    flip(mem, i);
        if (gate.offer(mem))
            return true;
    }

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
    if (required > available || ((pins || m.z == 24) && wide_bytes > available)) {
        assert(low);
        gate.stage = gate.opts.effort;
#if BOBCAT_MAX_BLOCK > 2048
        return packed::decode(input, mem, gate);
#else
        __builtin_trap();
#endif
    }

    if (search(input, mem, gate, low, pins, wide_bytes, available, offset, cache))
        return true;
    if (n > 2048 || !gate.opts.verify_cb || gate.opts.effort != BOBCAT_EFFORT_DEEP)
        return false;
    // Finish the short-frame list around the systematic slice. Enumerate
    // the six weakest free signs in Gray order without any extra sweeps.
    int pick[6], score[6], used = 0;
    memset(mem, 0, bytes(k));
    for (int i = 0; i < k; ++i) {
        int v = input.raw_sum(i);
        if (input.pinned(i) ? get(gate.opts.known_bits, i) : v < 0)
            flip(mem, i);
        if (input.pinned(i))
            continue;
        int j = used;
        while (j && score[j - 1] > std::abs(v)) {
            if (j < 6) {
                score[j] = score[j - 1];
                pick[j] = pick[j - 1];
            }
            --j;
        }
        if (j < 6) {
            score[j] = std::abs(v);
            pick[j] = i;
            used = smaller(used + 1, 6);
        }
    }
    for (int pattern = 0; pattern < (1 << used); ++pattern) {
        if (pattern)
            flip(mem, pick[first_set32(pattern)]);
        if (gate.offer(mem))
            return true;
    }
    return false;
}
} // namespace rates
