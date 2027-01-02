    // Bobcat 2.0
    // SPDX-License-Identifier: BSD-3-Clause

    // Member functions of rates::Decoder. State and limits are ISA independent.

#ifdef WIDE
    // Codes outside [-96, 96] have disjoint low six bits on the two
    // tails. Expand only those lanes, keeping the signed central value.
    static inline V expand_edge(V code) {
        alignas(64) static constexpr int16_t low[32] = {
            -608,-592,-576,-560,-544,-528,-512,-496,-480,-464,-448,-432,-416,-400,-384,-368,
            -352,-336,-320,-304,-288,-272,-256,-240,-224,-208,-192,-176,-160,-144,-128,-112};
        alignas(64) static constexpr int16_t high[32] = {
            96,112,128,144,160,176,192,208,224,240,256,272,288,304,320,336,
            352,368,384,400,416,432,448,464,480,496,512,528,544,560,576,592};
        auto tail = _mm512_cmpgt_epi16_mask(_mm512_abs_epi16((__m512i)code), _mm512_set1_epi16(96));
        return (V)_mm512_mask2_permutex2var_epi16(_mm512_load_si512(low), (__m512i)code, tail,
                                                    _mm512_load_si512(high));
    }

    static inline V merge_pair(V a, V b) {
        auto correct = [](V x) {
            alignas(64) static constexpr int16_t table[64] = {
                11,9,9,9,9,8,8,8,8,6,6,6,6,5,5,5,5,3,3,3,3,3,3,3,3,
                2,2,2,2,2,2,2,2,1,1,1,1,1,1,1,1};
            auto i = _mm512_min_epu16((__m512i)x, _mm512_set1_epi16(63));
            return (V)_mm512_permutex2var_epi16(_mm512_load_si512(table), i, _mm512_load_si512(table+32));
        };
        return (V)_mm512_subs_epu16((__m512i)a, (__m512i)(correct(b-a) - correct(a+b)));
    }

#elif defined(BOBCAT_HAS_RATE_SWEEPS)
    static inline V expand_edge(V code) {
        using K = Kernel;
        V bias = (code >> 15) ^ K::val(90);
        bias -= code >> 15;
        return magnitude(code) > K::val(96) ? (code - bias) * 16 : code;
    }

    static inline V merge_pair(V a, V b) {
#if BOBCAT_FEC_TU_ISA == 4
        // Both correction curves change only after even arguments.
        // Index ceil(x/2) for the gap and sum in one table lookup.
        alignas(16) static constexpr Byte table[32] = {
            11,9,9,8,8,6,6,5,5,3,3,3,3,2,2,2,2,1,1,1,1,0,0,0,0,0,0,0,0,0,0,0};
        auto lo = vqrshrn_n_u16((uint16x8_t)(b - a), 1);
        auto ix = vqrshrn_high_n_u16(lo, (uint16x8_t)(a + b), 1);
        auto vals = vqtbl2q_u8(vld1q_u8_x2(table), ix);
        auto delta = vsubl_u8(vget_low_u8(vals), vget_high_u8(vals));
        return (V)vqsubq_u16((uint16x8_t)a, delta);
#else
        auto correct = [](V x) {
            auto diff = [&](int n) { return (V)wasm_u16x8_sub_sat(wasm_i16x8_splat(n), (v128_t)x); };
            return (diff(20) >> 2) + (diff(48) >> 3);
        };
        return (V)wasm_u16x8_sub_sat((v128_t)a, (v128_t)(correct(b - a) - correct(a + b)));
#endif
    }
#endif

#ifdef BOBCAT_HAS_RATE_SWEEPS
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 4
    typedef Byte Pair __attribute__((vector_size(width)));
    using SignedPair = typename BP<Llr>::V;

    // The two word strips share one byte sorting network. Preserve the
    // full extrinsics in scratch. A strip outside the central interval
    // resumes at the very same lane in the ordinary word kernel.
    static Pair pair_box(Pair a, Pair b) {
#ifdef WIDE
        auto correct = [](__m512i x) {
            // floor(max(44-x,0)/4) indexes the curve in reverse.
            alignas(16) static constexpr Byte curve[16] = {0,1,1,2,2,3,3,5,6,8,9,11};
            auto t = _mm512_subs_epu8(_mm512_set1_epi8(44), x);
            auto i = _mm512_srli_epi16(t & _mm512_set1_epi8(60), 2);
            return _mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)curve)), i);
        };
        auto sum = _mm512_adds_epu8((__m512i)a, (__m512i)b);
        auto delta = _mm512_sub_epi8(correct((__m512i)(b - a)), correct(sum));
        return (Pair)_mm512_subs_epu8((__m512i)a, delta);
#else
        auto correct = [](uint8x16_t x) {
            alignas(16) static constexpr Byte curve[16] = {11,9,8,6,5,3,3,2,2,1,1};
            return vqtbl1q_u8(vld1q_u8(curve), vshrq_n_u8(vqaddq_u8(x, vdupq_n_u8(3)), 2));
        };
        return vqsubq_u8(a, correct(b - a) - correct(vqaddq_u8(a, b)));
#endif
    }

    // Indexed edges are strip-major. The short AVX-512 path uses
    // two edge-major halves and reassembles columns in registers.
    template <bool indexed>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#endif
    __attribute__((noinline)) void mid_row_pair(const Decoder &odd, int first, int degree,
                                                 const uint32_t *index, int original) const {
        using K = Kernel;
        auto mags = [](V x0, V x1) {
#ifdef WIDE
            return (Pair)_mm512_packus_epi16((__m512i)K::mag(x0), (__m512i)K::mag(x1));
#else
            return vqmovn_high_u16(vqmovn_u16((uint16x8_t)K::mag(x0)), (uint16x8_t)K::mag(x1));
#endif
        };
        auto narrow = [](V x0, V x1) {
#ifdef WIDE
            return (SignedPair)_mm512_packs_epi16((__m512i)x0, (__m512i)x1);
#else
            return (SignedPair)vqmovn_high_s16(vqmovn_s16((int16x8_t)x0), (int16x8_t)x1);
#endif
        };
        auto lo = [](Pair p, Pair q) { return p < q ? p : q; };
        auto hi = [](Pair p, Pair q) { return p > q ? p : q; };
        const int size = indexed ? z : 64;
        auto *m0 = reinterpret_cast<T *>(msg) + first * size;
        auto *m1 = reinterpret_cast<T *>(odd.msg) + first * size;
        T *base0 = x, *base1 = odd.x, *tmp0 = buf, *tmp1 = odd.buf;
        for (int l = 0; l < size; l += lanes) {
            auto at = [&](int j) {
                if constexpr (indexed)
                    return index[(l / lanes) * degree + j];
                else
                    return unsigned(l ? map.link[first + j].dst : map.link[first + j].src);
            };
            auto edge = [&](int j) { return indexed ? l * degree + j * lanes : j * 64 + l; };
            // The wider register file can accumulate signs before
            // packing. NEON needs the single packed accumulator.
#ifdef WIDE
            V s0{}, s1{};
#else
            SignedPair sign{};
#endif
            auto read = [&](int j) BOBCAT_FEC_ALWAYS_INLINE {
                V v0 = K::load(base0 + at(j)) - K::load(m0 + edge(j));
                V v1 = K::load(base1 + at(j)) - K::load(m1 + edge(j));
                K::put(tmp0 + j * lanes, v0);
                K::put(tmp1 + j * lanes, v1);
#ifdef WIDE
                s0 ^= v0;
                s1 ^= v1;
#else
                sign ^= narrow(v0, v1);
#endif
                return mags(v0, v1);
            };
            auto order = [&](Pair &p, Pair &q) {
                Pair t = lo(p, q);
                q = hi(p, q);
                p = t;
            };
            Pair a = ~Pair{}, b2 = a, c = a, d = a;
            auto group = [&](int i, bool initial) BOBCAT_FEC_ALWAYS_INLINE {
                Pair u = read(i), v = read(i + 1), w = read(i + 2), y = read(i + 3);
                order(u, v);
                order(w, y);
                order(u, w);
                order(v, y);
                order(v, w);
                if (initial) {
                    a = u;
                    b2 = v;
                    c = w;
                    d = y;
                    return;
                }
                a = lo(a, y);
                b2 = lo(b2, w);
                c = lo(c, v);
                d = lo(d, u);
                order(a, c);
                order(b2, d);
                order(a, b2);
                order(c, d);
            };
            int j = 0;
            if (degree >= 4) {
                group(0, true);
                for (j = 4; j + 4 <= degree; j += 4)
                    group(j, false);
            }
            for (; j < degree; ++j) {
                Pair w = read(j), t = hi(a, w), u = hi(b2, t);
                d = lo(d, hi(c, u));
                c = lo(c, u);
                b2 = lo(b2, t);
                a = lo(a, w);
            }
            // With b2 <= 160 a clipped input cannot affect a correction.
            // In particular, for d >= 255, combine(c,d) is either c
            // (c < 215) or >= 204. The latter has gap > 40 from ab,
            // so omitting d and omitting any larger input give the same h.
#ifdef WIDE
            if (_mm512_cmpgt_epu8_mask((__m512i)b2, _mm512_set1_epi8(char(160)))) {
                if constexpr (!indexed) {
                    mid_row(first, degree, 1, l);
                    odd.mid_row(first, degree, 1, l);
                    return;
                }
#else
            if (vmaxvq_u8(b2) > 160) {
#endif
                packed_row<true>(first, degree, index, reinterpret_cast<Llr *>(m0), tmp0, 1, original, l);
                odd.template packed_row<true>(first, degree, index, reinterpret_cast<Llr *>(m1), tmp1,
                                              1, original, l);
                return;
            }
            Pair ab = pair_box(a, b2), cd = pair_box(c, d);
            Pair ma = pair_box(pair_box(b2, c), d), mb = pair_box(pair_box(a, c), d);
            Pair mc = pair_box(ab, d), md = pair_box(ab, c);
            Pair rest = pair_box(lo(ab, cd), hi(ab, cd));
#ifdef WIDE
            SignedPair sign = narrow(s0, s1);
#pragma GCC unroll 2
#endif
            for (int i = 0; i < degree; ++i) {
                V v0 = K::load(tmp0 + i * lanes), v1 = K::load(tmp1 + i * lanes);
                Pair w = mags(v0, v1);
                Pair h = w == a ? ma : w == b2 ? mb : w == c ? mc : w == d ? md : rest;
                SignedPair neg = (SignedPair)((sign ^ narrow(v0, v1)) < SignedPair{});
                SignedPair prev = narrow(K::load(m0 + edge(i)), K::load(m1 + edge(i)));
#ifdef WIDE
                auto change = _mm512_cmplt_epi8_mask((__m512i)(prev ^ neg), (__m512i)neg);
                auto value = _mm512_mask_avg_epu8((__m512i)h, change, (__m512i)h, _mm512_setzero_si512());
                auto round = _mm512_cmpgt_epu8_mask(value, _mm512_set1_epi8(96));
                auto bumped = _mm512_add_epi8(value, _mm512_set1_epi8(8));
                value = _mm512_mask_mov_epi8(value, round, bumped & _mm512_set1_epi8(-16));
                auto negative = _mm512_movepi8_mask((__m512i)neg);
                auto upper = _mm512_movm_epi8(negative & _mm512_cmpneq_epi8_mask(value, _mm512_setzero_si512()));
                value = _mm512_mask_sub_epi8(value, negative, _mm512_setzero_si512(), value);
                V low = (V)_mm512_unpacklo_epi8(value, upper);
                V high = (V)_mm512_unpackhi_epi8(value, upper);
#else
                h = vbslq_u8((uint8x16_t)((prev ^ neg) < neg), vrhaddq_u8(h, vdupq_n_u8(0)), h);
                h = h > 96 ? (h + 8) & 240 : h;
                auto wrap = [&](uint8x8_t m, int8x8_t n) {
                    V mask = (V)vmovl_s8(n);
                    return ((V)vmovl_u8(m) ^ mask) - mask;
                };
                V low = wrap(vget_low_u8(h), vget_low_s8(neg));
                V high = wrap(vget_high_u8(h), vget_high_s8(neg));
#endif
                K::put(m0 + edge(i), low);
                K::put(m1 + edge(i), high);
#ifdef WIDE
                if constexpr (!indexed) {
                    const auto *link = map.link + first;
                    if (!l) {
                        K::put(tmp0 + (max_degree + i) * lanes, v0 + low);
                        K::put(tmp1 + (max_degree + i) * lanes, v1 + high);
                    } else {
                        alignas(64) static constexpr int16_t seq[32] = {
                            0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
                        auto shift = _mm512_set1_epi16(int(link[i].src - link[i].check));
                        auto idx = _mm512_sub_epi16(_mm512_load_si512(seq), shift);
                        auto put = [&](T *base, T *temp, V second) {
                            auto half = (__m512i)K::load(temp + (max_degree + i) * lanes);
                            auto head = _mm512_permutex2var_epi16(half, idx, (__m512i)second);
                            auto tail = _mm512_permutex2var_epi16((__m512i)second, idx, half);
                            auto *dst = base + link[i].check;
                            _mm512_storeu_si512(dst, head);
                            _mm512_storeu_si512(dst + 32, tail);
                            _mm512_storeu_si512(dst + 64, head);
                        };
                        put(base0, tmp0, v0 + low);
                        put(base1, tmp1, v1 + high);
                    }
                } else
#endif
                {
                    K::put(base0 + at(i), v0 + low);
                    K::put(base1 + at(i), v1 + high);
                }
            }
        }
        if constexpr (indexed) {
            mirror(first, original);
            odd.mirror(first, original);
        }
    }

    __attribute__((noinline)) bool paired_chase(const Params &t, const int *pick, T *saved, int available,
                                                Byte *out, Gate &gate) const {
        // A full checkpoint separates the two independent, equally
        // sized states. Each one has its own work area after messages.
        auto *second = reinterpret_cast<Byte *>(saved) + count;
        Decoder odd(in, second, map);
        odd.count = count;
        odd.buf = reinterpret_cast<T *>(second + count);
        // Use the same top-of-arena index as a resumed single probe.
        auto *index = reinterpret_cast<uint32_t *>(reinterpret_cast<Byte *>(x) +
                                                  ((available - 4 * (z / lanes) * b.size()) & -64));
        Byte live[max_columns];
#ifdef WIDE
        const bool indexed = z != 64;
#else
        constexpr bool indexed = true;
#endif
        if (indexed)
            strip_index(index, live, true);
        const int bits = t.branches >= 16 ? 4 : 2;
        for (int trial = 0; trial < t.branches; trial += 2) {
            auto seed = [&](T *state, int pattern) {
                memcpy(state, saved, count);
                for (int i = 0; i < bits; ++i) {
                    int at = pick[bits * (pattern >> bits) + i];
                    state[at] += (pattern >> i & 1) ? -t.amplitude : t.amplitude;
                    if (at % pitch < lanes)
                        state[at + z] = state[at];
                }
            };
            seed(x, trial);
            seed(odd.x, trial + 1);
            bool even_closed = false, odd_closed = false;
            int left = t.length;
            while (left) {
                --left;
                for (int r = 0; r < b.rows(); ++r) {
                    int first = b.start[r];
#ifdef WIDE
                    if (!indexed)
                        mid_row_pair<false>(odd, first, map.cut[r], nullptr, 0);
                    else
#endif
                        mid_row_pair<true>(odd, first, live[r], index + first * (z / lanes),
                                           b.start[r + 1] - first);
                }
                even_closed = !residual();
                odd_closed = !odd.residual();
                if (even_closed || odd_closed)
                    break;
            }
            // Freeze each probe at its own first closure. The gate may
            // stop on a rejection at the cap as well as on acceptance.
            if (!even_closed && left)
                even_closed = advance(t, left);
            if (even_closed || (gate.opts.verify_cb && gate.diag.verify_calls < 56)) {
                pack(out);
                if (gate.offer(out))
                    return true;
            }
            // Resume only in the original arena. The indexed sweeper
            // locates its scratch relative to the first state.
            const Decoder *last = &odd;
            if (!odd_closed && left) {
                memcpy(x, odd.x, count);
                odd_closed = advance(t, left);
                last = this;
            }
            // On U1 exhaustion keep the pre-Chase hard slice in out.
            if (odd_closed || (gate.opts.verify_cb && gate.diag.verify_calls < 56)) {
                last->pack(out);
                if (gate.offer(out))
                    return true;
            }
        }
        return false;
    }
#endif

    // Preserve the four order statistics and the order of all box
    // corrections. The wrap offsets serve both halves of the update.
    template <bool words, bool variable = false, int D = 0>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#endif
    __attribute__((noinline)) void packed_row(int first, int count_edges, const uint32_t *index,
                                              Llr *memory, T *temp, int damping = 1, int original = 0, int begin = 0) const {
        const int degree = D ? D : count_edges;
        using K = Kernel;
        const int size = z;
        auto *base = x;
        using EdgeValue = typename std::conditional<words, int16_t, Llr>::type;
        auto *edges = reinterpret_cast<EdgeValue *>(memory);
        auto old = [](const EdgeValue *q) {
            if constexpr (words)
                return K::load(q);
            else
#ifdef WIDE
                return (V)_mm512_cvtepi8_epi16(_mm256_loadu_si256((const __m256i *)q));
#else
                return extend(q);
#endif
        };
        for (int l = begin; l < size; l += lanes) {
            auto *off = index + l / lanes * degree;
            V a = K::val(1024), b2 = a, c = a, d = a, sign = K::val(0);
            auto *m = edges + l * degree;
            // An out-of-line reader forces the shared sign vector onto the stack.
            auto read = [&](int j)
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
                BOBCAT_FEC_ALWAYS_INLINE
#endif
            {
                auto *src = base + off[j];
                V previous = old(m + j * lanes);
                V v = K::load(src) - (words ? previous : expand_edge(previous));
                K::put(temp + j * lanes, v);
                sign ^= v;
                return magnitude(v);
            };
            if constexpr (D == 3) {

                V i = read(0), j = read(1), k = read(2);
                auto pair = [](V u, V v) {
#ifdef WIDE
                    return combine<true>(K::lo(u, v), K::hi(u, v));
#else
                    return merge_pair(K::lo(u, v), K::hi(u, v));
#endif
                };
                auto emit = [&](int h, V val) {
                    auto *q = m + h * lanes;
                    V v = K::load(temp + h * lanes), neg = (sign ^ v) >> 15;
                    val = K::lo(val, K::val(511));
                    val -= ((old(q) ^ neg) < neg) ? K::shr(val, variable ? damping : 1) : K::val(0);
                    if constexpr (!words) {
                        V code = K::lo(val, (val + K::val(1448)) >> 4);
                        store(q, (code ^ neg) - neg);
                    }
                    val = val > K::val(96) ? (val + K::val(8)) & K::val(-16) : val;
                    V value = (val ^ neg) - neg;
                    if constexpr (words)
                        K::put(q, value);
                    K::put(base + off[h], v + value);
                };
                emit(0, pair(j, k));
                emit(1, pair(i, k));
                emit(2, pair(i, j));
                continue;
            }
            // Sort four new magnitudes. Pair them in reverse order
            // with the four running minima. The low half of the
            // bitonic merge contains exactly the four smallest values.
            auto group = [&](int j, bool first) BOBCAT_FEC_ALWAYS_INLINE {
                V u = read(j), v = read(j + 1), w = read(j + 2), y = read(j + 3);
                auto order = [](V &p, V &q) {
                    V t = K::lo(p, q);
                    q = K::hi(p, q);
                    p = t;
                };
                order(u, v);
                order(w, y);
                order(u, w);
                order(v, y);
                order(v, w);
                if (first) {
                    a = K::lo(a, u);
                    b2 = K::lo(b2, v);
                    c = K::lo(c, w);
                    d = K::lo(d, y);
                    return;
                }
                a = K::lo(a, y);
                b2 = K::lo(b2, w);
                c = K::lo(c, v);
                d = K::lo(d, u);
                order(a, c);
                order(b2, d);
                order(a, b2);
                order(c, d);
            };
            int j = 0;
            if (degree >= 4) {
                group(0, true);
                for (j = 4; j + 4 <= degree; j += 4)
                    group(j, false);
            }
            for (; j < degree; ++j) {
                V w = read(j), t = K::hi(a, w), u = K::hi(b2, t);
                d = K::lo(d, K::hi(c, u));
                c = K::lo(c, u);
                b2 = K::lo(b2, t);
                a = K::lo(a, w);
            }
            auto pair = [](V left, V right) {
#ifdef WIDE
                if constexpr (D)
                    return combine<true>(left, right);
#endif
                return merge_pair(left, right);
            };
            V ab = pair(a, b2), cd = pair(c, d);
            V ma = pair(pair(b2, c), d), mb = pair(pair(a, c), d);
            V mc = pair(ab, d), md = pair(ab, c);
            V rest = D == 4 ? md : pair(K::lo(ab, cd), K::hi(ab, cd));
#if defined(__clang__) && defined(__aarch64__)
            // Keep the scalar live until the broadcast is needed.
            asm volatile("" : "+r"(damping));
#endif
            // Removing one edge leaves a minimum at most b2.
            // All corrections and damping can only decrease it, so a
            // whole strip in the exact interval needs no quantization.
            auto write = [&]<bool central>() {
#pragma GCC unroll 2
                for (int j = 0; j < degree; ++j) {
                    auto *q = m + j * lanes;
                    V v = K::load(temp + j * lanes), w = magnitude(v);
                    V h = w == a ? ma : (w == b2 ? mb : (w == c ? mc : (w == d ? md : rest)));
#ifdef WIDE
                    auto zero = _mm512_setzero_si512();
                    auto dir = (__m512i)(sign ^ v);
                    auto prev = (__m512i)old(q);
                    auto flip = _mm512_srai_epi16(dir, 15);
                    auto change = _mm512_cmplt_epi16_mask(prev ^ flip, flip);
                    auto neg = _mm512_movepi16_mask(dir);
                    if constexpr (!central)
                        h = K::lo(h, K::val(511));
                    if constexpr (variable)
                        h = (V)_mm512_mask_sub_epi16((__m512i)h, change, (__m512i)h, (__m512i)K::shr(h, damping));
                    else
                        h = (V)_mm512_mask_avg_epu16((__m512i)h, change, (__m512i)h, zero);
                    // 1448 = 96*16 - 88. The signed byte code and the
                    // decoded word include the same 511 to 512 rounding.
                    V code = central ? h : K::lo(h, K::shr(h + K::val(1448), 4));
                    if constexpr (!central)
                        h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
                    V value = (V)_mm512_mask_sub_epi16((__m512i)h, neg, zero, (__m512i)h);
                    if constexpr (words)
                        K::put(q, value);
                    else
                        _mm512_mask_cvtepi16_storeu_epi8(
                            q, ~0u, _mm512_mask_sub_epi16((__m512i)code, neg, zero, (__m512i)code));
#else
                    V neg = (sign ^ v) >> 15;
                    V prev = old(q);
                    if constexpr (!central)
                        h = K::lo(h, K::val(511));
                    h -= ((prev ^ neg) < neg) ? K::shr(h, variable ? damping : 1) : K::val(0);
                    if constexpr (!words) {
                        V code = central ? h : K::lo(h, (h + K::val(1448)) >> 4);
                        store(q, (code ^ neg) - neg);
                    }
                    if constexpr (!central)
                        h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
                    V value = (h ^ neg) - neg;
                    if constexpr (words)
                        K::put(q, value);
#endif
                    K::put(base + off[j], v + value);
                }
            };
#ifdef WIDE
            if (!_mm512_cmpgt_epi16_mask((__m512i)b2, _mm512_set1_epi16(96)))
#else
            if (!negative(K::val(96) - b2))
#endif
                write.template operator()<true>();
            else
                write.template operator()<false>();
        }
        mirror(first, original ? original : count_edges);
    }

    void strip_index(uint32_t *index, Byte *live, bool retain) const {
        int strips = z / lanes;
        // A leading shortened column remains positive and above the
        // 1024 sentinel. Its outgoing edge cannot affect any other edge.
        const int skip = retain && b.K > b.P ? in.first : 0;
        for (int r = 0; r < b.rows(); ++r) {
            int first = b.start[r], d = b.start[r + 1] - first;
            int used = 0;
            for (int j = 0; j < d; ++j)
                used += b.edge[first + j].col >= skip;
            live[r] = Byte(used);
            auto *next = index + first * strips;
            for (int j = 0; j < d; ++j) {
                if (b.edge[first + j].col < skip)
                    continue;
                int start = b.edge[first + j].col * pitch, rot = p.rotation[first + j];
                auto *dst = next++;
                for (int i = 0; i < strips; ++i) {
                    int l = rot + i * lanes;
                    dst[i * used] = start + (l >= z ? l - z : l);
                }
            }
        }
    }

    // Recompute strip offsets once per pass. When a checkpoint is live,
    // both posterior and edge messages must stay within the saved count.
    template <bool retain = false>
    __attribute__((noinline)) bool packed_sweeps(int sweeps, int available, bool backward = false,
                                                bool alternate = false, int damping = 1) const {
        auto *data = reinterpret_cast<Byte *>(x) + ((available - 4 * (z / lanes) * b.size()) & -64);
        auto *index = reinterpret_cast<uint32_t *>(data);
        auto *temp = reinterpret_cast<T *>(data - work);
        int strips = z / lanes;
        Byte live[max_columns];
        strip_index(index, live, retain);
        // Replays can only use the bytes cleared by reset. If the table
        // would overlap the expanded edges, store fewer rows as words.
        const int room = int(data - reinterpret_cast<Byte *>(x)) - work;
        const int spare = retain ? smaller(count, room) - space(b, z) : room - count;
        int split = 0;
        while (split < b.rows() && b.start[split + 1] * z <= spare)
            ++split;
        // The packed suffix starts at msg. A prefix of whole rows
        // fits as decoded words above it, still rounded after damping.
        // Only the additional bytes beyond the reset area need clearing.
        int limit = b.start[split] * z;
        auto *wide = msg + (b.size() - b.start[split]) * z;
        if constexpr (!retain)
            memset(buf, 0, limit);
        for (int step = 0; step < sweeps; ++step) {
            bool reverse = retain && (backward || (alternate && !(step & 1)));
            for (int j = 0; j < b.rows(); ++j) {
                int r = reverse ? b.rows() - 1 - j : j;
                int first = b.start[r];
                int degree = b.start[r + 1] - first;
                auto *at = index + first * strips;
                auto visit = [&]<bool words, bool variable>(Llr *q) {
                    if constexpr (retain) {
                        if (b.K < b.P && degree == 3)
                            return packed_row<words, variable, 3>(first, degree, at, q, temp, damping);
                        if (b.K < b.P && degree == 4)
                            return packed_row<words, variable, 4>(first, degree, at, q, temp, damping);
                        if constexpr (!variable)
                            if (b.K < b.P && degree == 5)
                                return packed_row<words, false, 5>(first, degree, at, q, temp);
                    }
                    if (live[r] == 6)
                        return packed_row<words, variable, 6>(first, 6, at, q, temp, damping, degree);
                    if (live[r] == 7)
                        return packed_row<words, variable, 7>(first, 7, at, q, temp, damping, degree);
                    packed_row<words, variable>(first, live[r], at, q, temp, damping, degree);
                };
                auto dispatch = [&]<bool words>(Llr *q) {
                    if (retain && damping != 1)
                        visit.template operator()<words, true>(q);
                    else
                        visit.template operator()<words, false>(q);
                };
                if (r < split)
                    dispatch.template operator()<true>(wide + 2 * first * z);
                else
                    dispatch.template operator()<false>(msg + (first * z - limit));
            }
            if (!residual())
                return true;
        }
        return false;
    }
#endif

    bool full() const { return in.k == b.K * z && in.n == (b.K + b.P) * z; }
    __attribute__((noinline)) void contiguous(int scale, int columns = 0) const {
        using K = Kernel;
        const int visible = columns ? columns : b.K + b.P;
        memset(x + visible * pitch, 0, count - visible * pitch * sizeof(T));
        for (int c = 0; c < visible; ++c) {
            auto *dst = x + c * pitch;
            const Llr *src = in.y.soft;
            if constexpr (small) {
                if (!src) {
                    // Before the first row the temporary strip is unused.
                    // Narrow one complete column, keeping all edge storage.
                    static_assert(work >= max_lift);
                    in.y.copy(c * z, z, buf);
                    src = buf;
                } else {
                    src += c * z;
                }
            } else {
                src += c * z;
            }
            if constexpr (small) {
                int i = 0;
#ifdef WIDE
#ifdef __clang__
                // Keep the broadcast below the column copy.
                asm volatile("" : "+r"(scale));
#endif
                auto fix = [&](__m512i a) {
                    auto v = _mm512_mullo_epi16(a, _mm512_set1_epi16(scale));
                    auto round = _mm512_add_epi16(_mm512_srai_epi16(a, 15), _mm512_set1_epi16(8));
                    return _mm512_cvtepi16_epi8(_mm512_srai_epi16(_mm512_add_epi16(v, round), 4));
                };
                for (; i < z; i += 64) {
                    auto v = _mm512_max_epi8(_mm512_loadu_si512(src + i), _mm512_set1_epi8(-127));
                    auto a = fix(_mm512_cvtepi8_epi16(_mm512_castsi512_si256(v)));
                    auto d = fix(_mm512_cvtepi8_epi16(_mm512_extracti64x4_epi64(v, 1)));
                    _mm512_storeu_si512(dst + i, _mm512_inserti64x4(_mm512_castsi256_si512(a), d, 1));
                }
#elif defined(__aarch64__) && !defined(SCALAR)
#ifdef __clang__
                // Keep the scalar live until the broadcast is needed.
                asm volatile("" : "+r"(scale));
#endif
                auto fix = [&](int8x8_t a) {
                    auto v = vmull_s8(a, vdup_n_s8(scale));
                    return vshrn_n_s16(vaddq_s16(vaddq_s16(v, vdupq_n_s16(8)), vshrq_n_s16(v, 15)), 4);
                };
                for (; i < z; i += 16) {
                    auto a = vmaxq_s8(vld1q_s8(src + i), vdupq_n_s8(-127));
                    vst1q_s8(dst + i, vcombine_s8(fix(vget_low_s8(a)), fix(vget_high_s8(a))));
                }
#endif
                for (; i < z; ++i) {
                    int a = bounded_max(-127, int(src[i]));
                    dst[i] = T((a * scale + 8 + (a >> 31)) >> 4);
                }
                int cut = map.cut[c];
                if (cut) {
                    for (int l = 0; l < cut; l += lanes)
                        K::put(dst + l + z, K::load(dst + l));
                    for (int l = 0; l < z; l += lanes)
                        K::put(dst + l, K::load(dst + l + cut));
                }
                for (int l = 0; l < z; l += lanes)
                    K::put(dst + l + z, K::load(dst + l));
            } else {
                for (int l = 0; l < z; l += lanes) {
                    V a = extend(src + l);
                    V q = K::hi(K::val(-127), a);
                    K::put(dst + l, scale == 1 ? q : q + q);
                }
                if constexpr (rotating) {
                    int cut = map.cut[c];
                    if (cut) {
                        for (int l = 0; l < cut; l += lanes)
                            K::put(dst + l + z, K::load(dst + l));
                        for (int l = 0; l < z; l += lanes)
                            K::put(dst + l, K::load(dst + l + cut));
                    }
                    for (int l = 0; l < z; l += lanes)
                        K::put(dst + l + z, K::load(dst + l));
                } else {
                    K::put(dst + z, K::load(dst));
                }
            }
        }
    }

    // Both the channel and the byte edge messages are signed.
    static inline V extend(const Llr *src) {
#ifdef SCALAR
        return *src;
#elif defined(__aarch64__)
        return (V)vmovl_s8(vld1_s8(src));
#else
        typedef Llr Half __attribute__((vector_size(width / 2)));
        Half bytes;
        memcpy(&bytes, src, sizeof bytes);
        return __builtin_convertvector(bytes, V);
#endif
    }

    __attribute__((noinline)) void mirror(int first, int degree) const {
        if constexpr (lanes > 1)
            for (int j = first; j < first + degree; ++j) {
                T *dst = x + b.edge[j].col * pitch;
                int n = p.rotation[j] % lanes;
#ifdef WIDE
                auto a = _mm512_loadu_si512(dst);
                if (n) {
                    a = _mm512_mask_loadu_epi16(a, (1u << n) - 1, dst + z);
                    _mm512_storeu_si512(dst, a);
                }
                _mm512_storeu_si512(dst + z, a);
#else
                if (n)
                    memcpy(dst, dst + z, n * sizeof(T));
                Kernel::put(dst + z, Kernel::load(dst));
#endif
            }
    }

    // The two short tables are rounded log(1+exp(-x)) in the working
    // precision. The last entry is the saturation tail.
    static constexpr Byte halfMap[32] = {6, 5, 5, 4, 4, 3, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1,
                                         1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static constexpr Byte fullMap[32] = {11, 10, 9, 8, 8, 7, 6, 6, 5, 4, 4, 4, 3, 3, 3, 2,
                                         2,  2,  2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0};

    template <bool precise> static inline V lookup(V v) {
        auto *map = precise ? fullMap : halfMap;
        using K = Kernel;
        auto i = K::lo(K::val(31), precise ? K::shr(v + K::val(1), 1) : v);
#ifdef SCALAR
        return map[i];
#elif defined(WIDE)
        if constexpr (precise)
            i = (V)_mm512_min_epu16(_mm512_set1_epi16(31),
                                    _mm512_avg_epu16((__m512i)v, _mm512_setzero_si512()));
        auto table = _mm512_cvtepu8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(map)));
        return (V)_mm512_permutexvar_epi16((__m512i)i, table);
#elif defined(__aarch64__)
        auto pair = vld1q_u8_x2(map);
        auto j = vorrq_u16((uint16x8_t)i, vdupq_n_u16(0xff00));
        return (V)vqtbl2q_u8(pair, vreinterpretq_u8_u16(j));
#elif defined(__AVX2__)
        auto a = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(map)));
        auto b = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(map + 16)));
        auto j = _mm256_or_si256((__m256i)i, _mm256_set1_epi16(-256));
        return (V)_mm256_blendv_epi8(_mm256_shuffle_epi8(a, j), _mm256_shuffle_epi8(b, j),
                                     _mm256_slli_epi16(j, 3));
#elif defined(__SSSE3__)
        auto a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(map));
        auto b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(map + 16));
        auto ja = _mm_add_epi8((__m128i)i, _mm_set1_epi16(static_cast<short>(0x8070u)));
        auto jb = _mm_sub_epi8((__m128i)i, _mm_set1_epi16(static_cast<short>(0x8010u)));
        return (V)_mm_or_si128(_mm_shuffle_epi8(a, ja), _mm_shuffle_epi8(b, jb));
#else
        V j = i | K::val(-256);
        V lo, hi;
        memcpy(&lo, map, sizeof lo);
        memcpy(&hi, map + 16, sizeof hi);
        auto a = wasm_i8x16_swizzle(lo, j);
        auto b = wasm_i8x16_swizzle(hi, wasm_i8x16_sub(j, wasm_i8x16_splat(16)));
        return (V)(a | b);
#endif
    }

    // Process both corrections with one table instruction. Unsigned
    // saturating narrowing maps large inputs past the end of the table,
    // where the correction is zero.
    template <bool precise> static inline V pair_value(V a, V b) {
        using K = Kernel;
        V lo = K::lo(a, b), gap = magnitude(b - a), sum = a + b;
#if defined(__aarch64__) && !defined(SCALAR)
        auto map = vld1q_u8_x2(precise ? fullMap : halfMap);
        uint8x16_t indices;
        if constexpr (precise) {
            auto low = vqrshrn_n_u16((uint16x8_t)gap, 1);
            indices = vqrshrn_high_n_u16(low, (uint16x8_t)sum, 1);
        } else {
            auto low = vqmovn_u16((uint16x8_t)gap);
            indices = vqmovn_high_u16(low, (uint16x8_t)sum);
        }
        auto u = vqtbl2q_u8(map, indices);
        auto change = vsubl_u8(vget_low_u8(u), vget_high_u8(u));
        return (V)vqsubq_u16((uint16x8_t)lo, change);
#else
        return K::hi(K::val(0), lo - lookup<precise>(gap) + lookup<precise>(sum));
#endif
    }

    static inline V magnitude(V v) {
#if defined(__aarch64__) && !defined(SCALAR)
        if constexpr (!small)
            return (V)vabsq_s16((int16x8_t)v);
#endif
        return Kernel::mag(v);
    }

    // With room for word messages, keep the decoded values and avoid
    // expanding them on both passes. The byte case clips at 127 and is
    // used only for a separate DEEP trajectory.
    template <bool wide> V incoming(const Llr *source) const {
        if constexpr (wide)
            return Kernel::load(reinterpret_cast<T *>(msg) + (source - msg));
        return extend(source);
    }

    template <bool wide, bool packed = false>
    inline void send(Llr *q, T *dst, V v, V sign, V h, int damp) const {
        using K = Kernel;
        V neg = (sign ^ v) < K::val(0) ? K::val(-1) : K::val(0);
        h = K::lo(h, K::val(wide || packed ? 511 : 127));
        h -= ((incoming<wide>(q) ^ neg) < neg) ? K::shr(h, damp) : K::val(0);
        if constexpr (packed) {
            V code = h > K::val(96) ? K::shr(h + K::val(1448), 4) : h;
            store(q, (code ^ neg) - neg);
            h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
            h = (h ^ neg) - neg;
        } else if constexpr (wide) {
            // Same quantizer as the general kernel, including 511 -> 512.
            h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
            h = (h ^ neg) - neg;
            K::put(reinterpret_cast<T *>(msg) + (q - msg), h);
        } else {
            h = (h ^ neg) - neg;
            store(q, h);
        }
        K::put(dst, v + h);
    }

#ifdef WIDE
    // The expanded eighth decoder stores two vectors and one wrap vector
    // per column. Read both rotated halves before writing either of them.
    template <int D> __attribute__((noinline)) void eighth_row(int first, int damp) const {
        using K = Kernel;
        auto *m = reinterpret_cast<T *>(msg) + first * 64;
        T *col[D];
        int shift[D];
        for (int j = 0; j < D; ++j) {
            col[j] = x + map.link[first + j].check;
            shift[j] = j ? map.link[first + j].src : 0;
        }
#ifdef __clang__
        // Stage the first half in the decoder's existing row workspace.
        // Keeping both halves live together exceeds Clang's register budget.
        auto *low = reinterpret_cast<V *>(buf);
#else
        V low[D];
#endif
        auto half = [&](int l) __attribute__((always_inline)) {
            auto read = [&](int j) __attribute__((always_inline)) {
                return K::load(col[j] + (shift[j] ^ l)) - K::load(m + j * 64 + l);
            };
            auto q = read(0), r = read(1);
            V sign = q ^ r;
            auto put = [&](int j, V v, V h) __attribute__((always_inline)) {
                T *slot = m + j * 64 + l;
                V neg = (sign ^ v) >> 15;
                h = K::lo(h, K::val(511));
                auto flip = _mm512_cmplt_epi16_mask((__m512i)(K::load(slot) ^ neg), (__m512i)neg);
                h = (V)_mm512_mask_sub_epi16((__m512i)h, flip, (__m512i)h, (__m512i)K::shr(h, damp));
                h = h > K::val(96) ? (h + K::val(8)) & K::val(-16) : h;
                h = (V)_mm512_mask_sub_epi16((__m512i)h, _mm512_movepi16_mask((__m512i)neg),
                                              _mm512_setzero_si512(), (__m512i)h);
                K::put(slot, h);
                V y = v + h;
                if (!l) {
                    low[j] = y;
                } else {
                    if (!j) {
                        K::put(col[j], low[j]);
                        K::put(col[j] + 32, y);
                        K::put(col[j] + 64, low[j]);
                        return;
                    }
                    // Reassemble in column order, including the wrap copy.
                    const V ids = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                                   16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
                    V idx = ids - K::val(shift[j]);
                    auto roll = [&](V a, V b) __attribute__((always_inline)) {
                        return V(_mm512_permutex2var_epi16((__m512i)a, (__m512i)idx, (__m512i)b));
                    };
                    V a = roll(low[j], y);
                    K::put(col[j], a);
                    K::put(col[j] + 32, roll(y, low[j]));
                    K::put(col[j] + 64, a);
                }
            };
            V u = magnitude(q), v = magnitude(r);
            if constexpr (D == 2) {
                put(0, q, v);
                put(1, r, u);
                return;
            }
            auto s = read(2);
            sign ^= s;
            V w = magnitude(s);
            if constexpr (D == 3) {
                auto pair = [](V a, V b) { return combine<true>(K::lo(a, b), K::hi(a, b)); };
                put(0, q, pair(v, w));
                put(1, r, pair(u, w));
                put(2, s, pair(u, v));
            } else {
                auto t = read(3);
                sign ^= t;
                V z0 = magnitude(t);
                auto cap = [](V h) { return K::lo(h, K::val(1024)); };
                V ab0 = K::lo(u, v), ab1 = K::hi(u, v), cd0 = K::lo(w, z0), cd1 = K::hi(w, z0);
                V a = cap(K::lo(ab0, cd0)), e = cap(K::hi(ab1, cd1));
                V p0 = K::hi(ab0, cd0), p1 = K::lo(ab1, cd1);
                V b0 = cap(K::lo(p0, p1)), c = cap(K::hi(p0, p1));
                V ab = combine<true>(a, b0);
                V ma = combine<true>(combine<true>(b0, c), e), mb = combine<true>(combine<true>(a, c), e);
                V mc = combine<true>(ab, e), md = combine<true>(ab, c);
                auto omit = [&](V h) { return h == a ? ma : h == b0 ? mb : h == c ? mc : md; };
                put(0, q, omit(u));
                put(1, r, omit(v));
                put(2, s, omit(w));
                put(3, t, omit(z0));
            }
        };
        half(0);
        half(32);
    }
#endif

    // This order of combining the four smallest magnitudes also fixes
    // the rounding order for ties. Three inputs need only one pair per edge.
    template <int D, bool wide, bool packed = false>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((noclone, optimize("no-gcse", "no-tree-pre", "no-tree-loop-im", "no-move-loop-invariants", "no-unroll-loops")))
#endif
    __attribute__((noinline)) void
    four_min(int first, int degree, int damp) const {
        using K = Kernel;
        int offset[D ? D : max_degree];
        int d = D ? D : degree;
        if constexpr (!rotating)
            for (int j = 0; j < d; ++j)
                offset[j] = b.edge[first + j].col * pitch + p.rotation[first + j];
        const auto *link = map.link + first;
        for (int l = 0; l < z; l += lanes) {
            auto src_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].src + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto dst_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].dst + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto *m = msg + first * z + l;
            auto read = [&](int i) {
                auto *q = m + i * z;
                return K::load(src_ptr(i)) - (packed ? unpack(q) : incoming<wide>(q));
            };
            if constexpr (D == 3) {
                auto pair = [](V a, V b) { return combine(K::lo(a, b), K::hi(a, b)); };
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
                {
                    V q = read(0), r = read(1), s = read(2);
                    K::put(buf + 0 * lanes, q);
                    K::put(buf + 1 * lanes, r);
                    K::put(buf + 2 * lanes, s);
                    K::put(buf + 3 * lanes, q ^ r ^ s);
                    K::put(buf + 4 * lanes, magnitude(q));
                    K::put(buf + 5 * lanes, magnitude(r));
                    K::put(buf + 6 * lanes, magnitude(s));
                }
                K::put(buf + 7 * lanes, pair(K::load(buf + 5 * lanes), K::load(buf + 6 * lanes)));
                K::put(buf + 8 * lanes, pair(K::load(buf + 4 * lanes), K::load(buf + 6 * lanes)));
                K::put(buf + 9 * lanes, pair(K::load(buf + 4 * lanes), K::load(buf + 5 * lanes)));
                for (int j = 0; j < 3; ++j)
                    send<wide, packed>(m + j * z, dst_ptr(j), K::load(buf + j * lanes),
                                       K::load(buf + 3 * lanes), K::load(buf + (7 + j) * lanes), damp);
#else
                V q = read(0), r = read(1), s = read(2), sign = q ^ r ^ s;
                V a = magnitude(q), b = magnitude(r), c = magnitude(s);
                send<wide, packed>(m, dst_ptr(0), q, sign, pair(b, c), damp);
                send<wide, packed>(m + z, dst_ptr(1), r, sign, pair(a, c), damp);
                send<wide, packed>(m + 2 * z, dst_ptr(2), s, sign, pair(a, b), damp);
#endif
            } else {
                V a = K::val(1024), b2 = a, c = a, e = a, sign = K::val(0);
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
                for (int j = 0; j < d; ++j)
                    K::put(buf + j * lanes, read(j));
                for (int j = 0; j < d; ++j) {
                    V v = K::load(buf + j * lanes);
                    sign ^= v;
                    V w = magnitude(v), t = K::hi(a, w), u = K::hi(b2, t);
                    e = K::lo(e, K::hi(c, u));
                    c = K::lo(c, u);
                    b2 = K::lo(b2, t);
                    a = K::lo(a, w);
                }
#else
#if defined(__clang__) && defined(__aarch64__)
                // Retain the four minima on the restricted register bank.
#pragma clang loop unroll(disable)
#endif
                for (int j = 0; j < d; ++j) {
                    V v = read(j);
                    K::put(buf + j * lanes, v);
                    sign ^= v;
                    V w = magnitude(v), t = K::hi(a, w), u = K::hi(b2, t);
                    e = K::lo(e, K::hi(c, u));
                    c = K::lo(c, u);
                    b2 = K::lo(b2, t);
                    a = K::lo(a, w);
                }
#endif
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
                static_assert(sizeof(T) * lanes * (max_degree + 12) <= work);
                K::put(buf + (max_degree + 0) * lanes, sign);
                K::put(buf + (max_degree + 1) * lanes, a);
                K::put(buf + (max_degree + 2) * lanes, b2);
                K::put(buf + (max_degree + 3) * lanes, c);
                K::put(buf + (max_degree + 4) * lanes, e);
                K::put(buf + (max_degree + 5) * lanes, combine(a, b2));
                K::put(buf + (max_degree + 6) * lanes,
                       combine(combine(K::load(buf + (max_degree + 2) * lanes),
                                       K::load(buf + (max_degree + 3) * lanes)),
                               K::load(buf + (max_degree + 4) * lanes)));
                K::put(buf + (max_degree + 7) * lanes,
                       combine(combine(K::load(buf + (max_degree + 1) * lanes),
                                       K::load(buf + (max_degree + 3) * lanes)),
                               K::load(buf + (max_degree + 4) * lanes)));
                K::put(buf + (max_degree + 8) * lanes,
                       combine(K::load(buf + (max_degree + 5) * lanes),
                               K::load(buf + (max_degree + 4) * lanes)));
                K::put(buf + (max_degree + 9) * lanes,
                       combine(K::load(buf + (max_degree + 5) * lanes),
                               K::load(buf + (max_degree + 3) * lanes)));
                {
                    V ce = combine(K::load(buf + (max_degree + 3) * lanes),
                                   K::load(buf + (max_degree + 4) * lanes));
                    V ab = K::load(buf + (max_degree + 5) * lanes);
                    V rest = D == 4 ? K::load(buf + (max_degree + 9) * lanes)
                                    : combine(K::lo(ab, ce), K::hi(ab, ce));
                    K::put(buf + (max_degree + 10) * lanes, rest);
                }
                for (int j = 0; j < d; ++j) {
                    V w = magnitude(K::load(buf + j * lanes));
                    V h = w == K::load(buf + (max_degree + 1) * lanes)   ? K::load(buf + (max_degree + 6) * lanes)
                          : w == K::load(buf + (max_degree + 2) * lanes) ? K::load(buf + (max_degree + 7) * lanes)
                          : w == K::load(buf + (max_degree + 3) * lanes) ? K::load(buf + (max_degree + 8) * lanes)
                          : w == K::load(buf + (max_degree + 4) * lanes) ? K::load(buf + (max_degree + 9) * lanes)
                                                                         : K::load(buf + (max_degree + 10) * lanes);
                    K::put(dst_ptr(j), h);
                }
                for (int j = 0; j < d; ++j) {
                    T *dst = dst_ptr(j);
                    send<wide, packed>(m + j * z, dst, K::load(buf + j * lanes),
                                       K::load(buf + (max_degree + 0) * lanes), K::load(dst), damp);
                }
#else
                V ab = combine(a, b2);
                V ma = combine(combine(b2, c), e), mb = combine(combine(a, c), e);
                V mc = combine(ab, e), md = combine(ab, c), ce = combine(c, e);
                V rest = D == 4 ? md : combine(K::lo(ab, ce), K::hi(ab, ce));
                for (int j = 0; j < d; ++j) {
                    V v = K::load(buf + j * lanes), w = magnitude(v);
                    V h = w == a ? ma : (w == b2 ? mb : (w == c ? mc : (w == e ? md : rest)));
                    send<wide, packed>(m + j * z, dst_ptr(j), v, sign, h, damp);
                }
#endif
            }
        }
        if constexpr (rotating)
            for (int j = 0; j < d; ++j) {
                auto *col = x + link[j].dst;
                for (int l = 0; l < z; l += lanes)
                    K::put(col + l + z, K::load(col + l));
            }
        else
            mirror(first, d);
    }
    template <bool wide, bool packed = false>
    __attribute__((noinline)) void layered(int damp) const {
        for (int r = 0; r < b.rows(); ++r) {
            int first = b.start[r], d = b.start[r + 1] - first;
            switch (d) {
            case 3:
                four_min<3, wide, packed>(first, d, damp);
                break;
            case 4:
                four_min<4, wide, packed>(first, d, damp);
                break;
            case 5:
                four_min<5, wide, packed>(first, d, damp);
                break;
            case 6:
                four_min<6, wide, packed>(first, d, damp);
                break;
            default:
                four_min<0, wide, packed>(first, d, damp);
            }
        }
    }

    // At low rates all but a few of the rows have degree three or four.
    // Compute pair contributions directly. A degree-five row needs the
    // first three order statistics, computed as a merge of sorted pairs.
    template <int D, bool precise>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((noclone, optimize("no-gcse", "no-tree-pre", "no-tree-loop-im", "no-move-loop-invariants", "no-unroll-loops")))
#endif
    __attribute__((noinline)) void
    short_row(int first) const {
        using K = Kernel;
        int offset[D];
        if constexpr (!rotating)
            for (int j = 0; j < D; ++j)
                offset[j] = b.edge[first + j].col * pitch + p.rotation[first + j];
        const auto *link = map.link + first;
        auto box = [](V a, V b) { return pair_value<precise>(a, b); };
        auto clamp_mag = [](V a) { return K::lo(K::val(127), magnitude(a)); };
        for (int l = 0; l < z; l += lanes) {
            auto src_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].src + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto dst_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].dst + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto *m = msg + first * z + l;
            auto read = [&](int i) { return K::load(src_ptr(i)) - extend(m + i * z); };
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
            {
                V sign = K::val(0);
                for (int j = 0; j < D; ++j) {
                    V t = read(j);
                    K::put(buf + j * lanes, t);
                    sign ^= t;
                    K::put(buf + (5 + j) * lanes, clamp_mag(t));
                }
                K::put(buf + 15 * lanes, sign);
            }
            if constexpr (D == 3) {
                K::put(buf + 10 * lanes, box(K::load(buf + 6 * lanes), K::load(buf + 7 * lanes)));
                K::put(buf + 11 * lanes, box(K::load(buf + 5 * lanes), K::load(buf + 7 * lanes)));
                K::put(buf + 12 * lanes, box(K::load(buf + 5 * lanes), K::load(buf + 6 * lanes)));
            } else if constexpr (D == 4) {
                V left = box(K::load(buf + 5 * lanes), K::load(buf + 6 * lanes));
                K::put(buf + 16 * lanes, left);
                V right = box(K::load(buf + 7 * lanes), K::load(buf + 8 * lanes));
                K::put(buf + 10 * lanes, box(K::load(buf + 6 * lanes), right));
                K::put(buf + 11 * lanes, box(K::load(buf + 5 * lanes), right));
                V l2 = K::load(buf + 16 * lanes);
                K::put(buf + 12 * lanes, box(K::load(buf + 8 * lanes), l2));
                K::put(buf + 13 * lanes, box(K::load(buf + 7 * lanes), l2));
            } else {
                {
                    V a = K::load(buf + 5 * lanes), b = K::load(buf + 6 * lanes), c = K::load(buf + 7 * lanes);
                    V d = K::load(buf + 8 * lanes), e = K::load(buf + 9 * lanes);
                    V ab = K::lo(a, b), left = K::lo(ab, c), right = K::lo(d, e);
                    V am = K::lo(K::hi(a, b), K::hi(ab, c)), bm = K::hi(d, e);
                    V low = K::lo(left, right), high = K::hi(left, right), mid = K::lo(am, bm);
                    V second = K::lo(high, mid);
                    V third = K::lo(K::lo(K::hi(high, mid), K::hi(am, bm)), K::hi(K::hi(a, b), c));
                    K::put(buf + 16 * lanes, low);
                    K::put(buf + 17 * lanes, second);
                    K::put(buf + 18 * lanes, third);
                }
                V both = box(K::load(buf + 16 * lanes), K::load(buf + 17 * lanes));
                K::put(buf + 19 * lanes, both);
                K::put(buf + 20 * lanes, box(both, K::load(buf + 18 * lanes)));
                K::put(buf + 21 * lanes, box(K::load(buf + 17 * lanes), K::load(buf + 18 * lanes)));
                K::put(buf + 22 * lanes, box(K::load(buf + 16 * lanes), K::load(buf + 18 * lanes)));
                V low = K::load(buf + 16 * lanes), second = K::load(buf + 17 * lanes),
                  third = K::load(buf + 18 * lanes);
                for (int j = 0; j < 5; ++j) {
                    V t = K::load(buf + (5 + j) * lanes);
                    V h = t == low      ? K::load(buf + 21 * lanes)
                          : t == second ? K::load(buf + 22 * lanes)
                          : t == third  ? K::load(buf + 19 * lanes)
                                        : K::load(buf + 20 * lanes);
                    K::put(buf + (10 + j) * lanes, h);
                }
            }
            for (int j = 0; j < D; ++j)
                send<false>(m + j * z, dst_ptr(j), K::load(buf + j * lanes), K::load(buf + 15 * lanes),
                            K::load(buf + (10 + j) * lanes), 2);
#else
            V q = read(0), r = read(1), s = read(2), u = K::val(0), v = u;
            if constexpr (D > 3)
                u = read(3);
            if constexpr (D > 4)
                v = read(4);
            V sign = q ^ r ^ s ^ u ^ v;
            auto put = [&](int i, V a, V h) { send<false>(m + i * z, dst_ptr(i), a, sign, h, 2); };
            V a = clamp_mag(q), b = clamp_mag(r), c = clamp_mag(s);
            if constexpr (D == 3) {
                put(0, q, box(b, c));
                put(1, r, box(a, c));
                put(2, s, box(a, b));
            } else if constexpr (D == 4) {
                V d = clamp_mag(u), left = box(a, b), right = box(c, d);
                put(0, q, box(b, right));
                put(1, r, box(a, right));
                put(2, s, box(d, left));
                put(3, u, box(c, left));
            } else {
                V d = clamp_mag(u), e = clamp_mag(v);
                V ab = K::lo(a, b), left = K::lo(ab, c), right = K::lo(d, e);
                V am = K::lo(K::hi(a, b), K::hi(ab, c)), bm = K::hi(d, e);
                V low = K::lo(left, right), high = K::hi(left, right), mid = K::lo(am, bm);
                V second = K::lo(high, mid);
                V third = K::lo(K::lo(K::hi(high, mid), K::hi(am, bm)), K::hi(K::hi(a, b), c));
                V both = box(low, second), rest = box(both, third), one = box(second, third),
                  two = box(low, third);
                auto value = [&](V t) {
                    return t == low ? one : (t == second ? two : (t == third ? both : rest));
                };
                put(0, q, value(a));
                put(1, r, value(b));
                put(2, s, value(c));
                put(3, u, value(d));
                put(4, v, value(e));
            }
#endif
        }
        if constexpr (rotating)
            for (int j = 0; j < D; ++j) {
                auto *col = x + link[j].dst;
                for (int l = 0; l < z; l += lanes)
                    K::put(col + l + z, K::load(col + l));
            }
        else
            mirror(first, D);
    }

#ifdef WIDE
    // For complete lifts, keep the three to six extrinsics in registers.
    // Read and write in the rolling offsets supplied by the layout.
    template <int D> __attribute__((noinline)) void quick(int first, const Params &t) const {
        using K = Kernel;
        const auto *index = map.link + first;
        auto minus = [](V a, V b) { return (V)_mm512_subs_epu8((__m512i)a, (__m512i)b); };
        auto adjust = [&](V a, V b) {
            V delta = K::mag(a - b);
            return minus(K::lo(a, b), K::shr(minus(K::val(t.gap), delta), 2));
        };
        for (int l = 0; l < z; l += lanes) {
            auto *m = msg + first * z + l;
            auto read = [&](int j) {
                V x0 = K::load(x + index[j].src + l);
                V prev = K::load(m + j * z);
                return K::hi(K::val(-127), (V)_mm512_subs_epi8((__m512i)x0, (__m512i)prev));
            };
            V q = read(0), r = read(1), s = read(2), u = K::val(0), v = u, w = u;
            if constexpr (D > 3)
                u = read(3);
            if constexpr (D > 4)
                v = read(4);
            if constexpr (D > 5)
                w = read(5);
            V sign = q ^ r ^ s ^ u ^ v ^ w;
            auto set = [&](int j, V h, V a) {
                auto *edge = m + j * z;
                V prev = K::load(edge);
                V neg = (sign ^ a) < K::val(0) ? K::val(-1) : K::val(0);
                h -= ((prev ^ neg) < neg) ? K::shr(h, t.damp) : K::val(0);
                h = (h ^ neg) - neg;
                V y = K::plus(a, h);
                K::put(edge, y - a);
                K::put(x + index[j].dst + l, y);
                if (z == lanes)
                    K::put(x + index[j].dst + lanes, y);
            };
            V a = K::mag(q), b = K::mag(r), c = K::mag(s);
            if constexpr (D == 3) {
                set(0, adjust(b, c), q);
                set(1, adjust(a, c), r);
                set(2, adjust(a, b), s);
            } else {
                V d = K::mag(u), e = D < 5 ? K::val(127) : K::mag(v), f = D < 6 ? K::val(127) : K::mag(w);
                V ab = K::lo(a, b), de = K::lo(d, e), left = K::lo(ab, c), right = K::lo(de, f);
                V am = K::lo(K::hi(a, b), K::hi(ab, c)), bm = K::lo(K::hi(d, e), K::hi(de, f));
                V low = K::lo(left, right), high = K::hi(left, right), mid = K::lo(am, bm);
                V second = K::lo(high, mid);
                V third = K::lo(K::lo(K::hi(high, mid), K::hi(am, bm)),
                                K::lo(K::hi(K::hi(a, b), c), K::hi(K::hi(d, e), f)));
                V rest = minus(adjust(low, second), K::shr(minus(K::val(13), third - low), 3));
                V one = adjust(second, third), two = adjust(low, third);
                auto update = [&](int j, V a, V x) {
                    set(j, a == low ? one : (a == second ? two : rest), x);
                };
                update(0, a, q);
                update(1, b, r);
                update(2, c, s);
                update(3, d, u);
                if constexpr (D > 4)
                    update(4, e, v);
                if constexpr (D > 5)
                    update(5, f, w);
            }
        }
        if (z > lanes)
            for (int j = 0; j < D; ++j) {
                auto *dst = x + index[j].dst;
                for (int l = 0; l < z; l += lanes)
                    K::put(dst + l + z, K::load(dst + l));
            }
    }
#endif

#ifdef WIDE
    // A byte row without shortened lanes has no -128 sentinel. Damping
    // on a nonzero sign reversal gives the unsigned ceiling of h/2.
    __attribute__((noinline)) void rolling_row(int pos, int degree, int gap, const Address *links) const {
        using K = Kernel;
        int size = z;
        auto *base = x, *temp = buf, *edges = msg + pos * size;
        auto minus = [](V a, V b) { return (V)_mm512_subs_epu8((__m512i)a, (__m512i)b); };
        auto adjust = [&](V a, V b) {
            return minus(a, K::shr(minus(K::val(gap), b - a), 2));
        };
        for (int l = 0; l < size; l += lanes) {
            V a = K::val(127), b2 = a, c = a, sign = K::val(0);
            auto *m = edges + l;
            for (int j = 0; j < degree; ++j) {
                V prev = K::load(base + links[j].src + l);
                V v = K::hi(K::val(-127), (V)_mm512_subs_epi8((__m512i)prev, (__m512i)K::load(m + j * size)));
                K::put(temp + j * lanes, v);
                sign ^= v;
                V w = K::mag(v), t = K::hi(a, w);
                c = K::lo(c, K::hi(b2, t));
                b2 = K::lo(b2, t);
                a = K::lo(a, w);
            }
            V rest = minus(adjust(a, b2), K::shr(minus(K::val(13), c - a), 3));
            V one = adjust(b2, c), two = adjust(a, c);
            for (int j = 0; j < degree; ++j) {
                auto *q = m + j * size;
                V v = K::load(temp + j * lanes), w = K::mag(v);
                V h = w == a ? one : (w == b2 ? two : rest);
                auto zero = _mm512_setzero_si512();
                auto prev = (__m512i)K::load(q), dir = (__m512i)(sign ^ v);
                auto change = _mm512_movepi8_mask(prev ^ dir) & _mm512_cmpneq_epi8_mask(prev, zero);
                auto mag = _mm512_mask_avg_epu8((__m512i)h, change, (__m512i)h, zero);
                V y = K::plus(v, (V)_mm512_mask_sub_epi8(mag, _mm512_movepi8_mask(dir), zero, mag));
                K::put(q, y - v);
                K::put(base + links[j].dst + l, y);
            }
        }
        for (int j = 0; j < degree; ++j) {
            auto *dst = base + links[j].dst;
            for (int l = 0; l < size; l += lanes)
                K::put(dst + l + size, K::load(dst + l));
        }
    }
#endif

    __attribute__((noinline)) void byte_row(int pos, int degree, const Params &t) const {
#ifdef WIDE
        if (!b.E && t.gap && t.damp == 1 && degree > 3) {
            int j = 0;
            for (; j < degree; ++j) {
                int c = b.edge[pos + j].col;
                if (c < b.K && (c < in.first || (c + 1 - in.first) * z > in.k))
                    break;
            }
            if (j == degree)
                return rolling_row(pos, degree, t.gap, map.link + pos);
        }
        // A puncture starts at zero. Only shortened lanes need the
        // negative sentinel, and here those can only occur in column K-1.
        if (in.n >= 32768 && 10 * in.k >= 7 * in.n && !in.first && !b.E && t.gap) {
            int j = 0;
            while (j < degree && b.edge[pos + j].col != b.K - 1)
                ++j;
            if (j == degree) {
                Kernel::template row<0, 0, Address, true>(x, msg + pos * z, buf, map.link + pos, degree, z, t);
                return;
            }
        }
#endif
        Kernel::template row<0, 0>(x, msg + pos * z, buf, map.link + pos, degree, z, t);
    }

    // Short valid words from the root-zero equations. Propagate each
    // information column through the chain with a zero root, then match
    // up to six columns whose closing checks cancel. The listed positions
    // include the late parity checks and omit auxiliary symbols. Rotating
    // every column by the same amount preserves the check equations.
    __attribute__((noinline)) bool nearby(Byte *out, Gate &gate) const {
        using K = BP<int16_t>;
        using Lane = typename K::V;
        static constexpr uint16_t support[] = {
            0,     132,   312,   503,   511,   839,   1130,  1221,  1349,  1473,  1600,  1711,  1868,  1903,
            1945,  2205,  2306,  2512,  2622,  2632,  2739,  2747,  2843,  2900,  2906,  2950,  3078,  3106,
            3217,  3475,  3483,  3502,  3658,  3661,  3714,  3808,  3903,  3911,  3989,  4057,  4065,  4144,
            4157,  4367,  4404,  4465,  4517,  4660,  4694,  4758,  4787,  4898,  4964,  5075,  5245,  5285,
            5448,  5495,  5506,  5593,  5662,  5756,  5780,  5788,  5890,  5921,  5925,  6051,  6064,  6068,
            6226,  6268,  6308,  6351,  6386,  6456,  6521,  6567,  6572,  6584,  6678,  6764,  6797,  6821,
            6932,  7039,  7063,  7169,  7237,  7328,  7352,  7504,  7509,  7600,  7607,  7697,  7801,  7858,
            7917,  7993,  8020,  8078,  8191,  0,     47,    422,   482,   1814,  1874,  1951,  2019,  2110,
            2170,  2252,  2273,  2405,  2426,  2483,  2504,  2696,  2718,  2756,  2786,  2825,  2835,  2906,
            2942,  2997,  3018,  3351,  3419,  3522,  3582,  3601,  3629,  3650,  3708,  3882,  3950,  3976,
            4036,  4128,  4144,  4149,  4191,  4359,  4404,  4451,  4466,  4758,  4805,  4935,  4956,  5011,
            5032,  5046,  5114,  5533,  5580,  5633,  5634,  5654,  5702,  5788,  5827,  5835,  5848,  5896,
            5964,  6022,  6035,  6043,  6056,  6197,  6218,  6297,  6308,  6355,  6357,  6440,  6521,  6572,
            6619,  6683,  6764,  6792,  6813,  6932,  6979,  7175,  7208,  7229,  7243,  7328,  7375,  7571,
            7592,  7697,  7744,  7772,  7793,  7829,  7850,  7939,  8020,  8110,  8191,  0,     81,    819,
            1015,  3687,  3747,  4020,  4080,  4111,  4171,  4381,  4402,  4790,  4811,  4996,  5017,  5427,
            5465,  5487,  5525,  5711,  5722,  5732,  5803,  5894,  5915,  6828,  6888,  7059,  7119,  7294,
            7315,  7373,  7394,  7743,  7803,  8025,  8085,  8240,  8305,  8321,  8326,  8756,  8771,  8792,
            8837,  9494,  9575,  9752,  9773,  9991,  10084, 10105, 10187, 11037, 11118, 11287, 11347, 11474,
            11495, 11548, 11629, 11668, 11689, 11805, 11865, 12119, 12140, 12260, 12281, 12294, 12315, 12650,
            12708, 12710, 12789, 12874, 13049, 13228, 13309, 13420, 13501, 13785, 13806, 13972, 14053, 14364,
            14424, 14457, 14478, 14624, 14705, 15332, 15353, 15377, 15458, 15533, 15554, 15718, 15739, 15909,
            16084, 16255, 16336, 0,     388,   568,   1015,  1023,  1735,  2154,  2373,  2629,  2881,  3264,
            3375,  3660,  3695,  3993,  4381,  4738,  4944,  5182,  5320,  5427,  5435,  5659,  5722,  5844,
            5894,  6150,  6178,  6417,  7059,  7067,  7086,  7242,  7373,  7426,  7520,  7743,  7751,  8025,
            8033,  8085,  8240,  8253,  8719,  8756,  8945,  9125,  9396,  9430,  9494,  9523,  9762,  9956,
            10032, 10160, 10195, 10365, 10533, 10824, 10871, 11010, 11097, 11422, 11516, 11548, 11668, 11778,
            11809, 11813, 12067, 12208, 12212, 12412, 12498, 12623, 12658, 12708, 12856, 13049, 13095, 13112,
            13228, 13420, 13462, 13581, 13733, 13972, 14079, 14103, 14337, 14405, 14624, 14648, 14928, 14933,
            15280, 15287, 15377, 15481, 15666, 15853, 15929, 16084, 16142, 16255, 0,     162,   1637,  2030,
            7374,  7493,  8040,  8159,  8222,  8341,  8761,  8804,  9579,  9622,  9991,  10034, 10854, 10930,
            10973, 11049, 11421, 11443, 11464, 11605, 11787, 11830, 13656, 13775, 14118, 14237, 14587, 14630,
            14745, 14788, 15485, 15604, 16050, 16169, 16479, 16609, 16641, 16652, 17511, 17541, 17584, 17673,
            18988, 19150, 19503, 19546, 19981, 20167, 20210, 20374, 22074, 22236, 22574, 22693, 22947, 22990,
            23096, 23258, 23335, 23378, 23610, 23729, 24237, 24280, 24519, 24562, 24587, 24630, 25300, 25416,
            25419, 25578, 25747, 26097, 26456, 26618, 26839, 27001, 27569, 27612, 27943, 28105, 28728, 28847,
            28913, 28956, 29248, 29410, 30663, 30706, 30753, 30915, 31065, 31108, 31435, 31478, 31817, 32167,
            32510, 32672, 0,     324,   3275,  4060,  14748, 14987, 16080, 16319, 16444, 16683, 17523, 17608,
            19159, 19244, 19983, 20068, 21708, 21860, 21947, 22099, 22843, 22887, 22928, 23211, 23575, 23660,
            27312, 27551, 28236, 28475, 29175, 29260, 29491, 29576, 30971, 31210, 32100, 32339, 32959, 33219,
            33283, 33304, 35023, 35083, 35168, 35347, 37976, 38300, 39007, 39092, 39963, 40335, 40420, 40748,
            44148, 44472, 45148, 45387, 45895, 45980, 46192, 46516, 46671, 46756, 47220, 47459, 48475, 48560,
            49039, 49124, 49175, 49260, 50600, 50832, 50839, 51156, 51495, 52195, 52912, 53236, 53679, 54003,
            55139, 55224, 55887, 56211, 57456, 57695, 57827, 57912, 58496, 58820, 61327, 61412, 61507, 61831,
            62131, 62216, 62871, 62956, 63635, 64335, 65020, 65344, 64,    91,    478,   1200,  2572,  2599,
            2648,  2685,  2691,  2718,  2786,  2813,  2818,  2855,  2892,  2929,  2969,  3006,  3033,  3070,
            3075,  3102,  3143,  3180,  3226,  3263,  3290,  3317,  3344,  3381,  3402,  3439,  3477,  3504,
            3556,  3583,  3616,  3643,  4747,  4816,  4875,  4954,  5023,  5064,  5173,  5243,  5249,  5373,
            5433,  5449,  5514,  5577,  5656,  5758,  5784,  5867,  5939,  5992,  6019,  7487,  7497,  7666,
            7727,  7752,  0,     80,    1186,  1531,  2588,  2637,  2707,  2802,  2871,  2881,  2905,  2958,
            2982,  3022,  3046,  3091,  3115,  3156,  3196,  3215,  3239,  3266,  3306,  3333,  3357,  3415,
            3455,  3493,  3517,  3532,  3572,  3632,  6085,  6174,  6232,  6275,  6365,  6413,  6472,  6532,
            6651,  6659,  6744,  6788,  6894,  6925,  6937,  6988,  7000,  7074,  7086,  7138,  7150,  7203,
            7215,  7238,  7250,  7326,  7338,  7390,  7402,  7427,  7439,  7501,  7513,  7563,  128,   155,
            926,   2352,  5132,  5159,  5309,  5336,  5379,  5406,  5602,  5629,  5634,  5735,  5809,  5836,
            5913,  6014,  6041,  6142,  6211,  6238,  6316,  6343,  6426,  6527,  6554,  6581,  6709,  6736,
            6794,  6895,  6933,  6960,  7140,  7167,  7264,  7291,  9547,  9680,  9739,  9946,  10079, 10120,
            10357, 10491, 10497, 10749, 10873, 10889, 11082, 11145, 11288, 11454, 11544, 11755, 11827, 11944,
            12035, 14975, 14985, 15346, 15471, 15496, 256,   310,   1852,  4704,  10264, 10318, 10618, 10672,
            10758, 10812, 11204, 11258, 11268, 11470, 11618, 11672, 11826, 12028, 12082, 12284, 12422, 12476,
            12632, 12686, 12852, 13054, 13108, 13162, 13418, 13472, 13588, 13790, 13866, 13920, 14280, 14334,
            14528, 14582, 19094, 19360, 19478, 19892, 20158, 20240, 20714, 20982, 20994, 21498, 21746, 21778,
            22164, 22290, 22576, 22908, 23088, 23510, 23654, 23888, 24070, 29950, 29970, 30692, 30942, 30992,
            512,   620,   3704,  9408,  20528, 20636, 21236, 21344, 21516, 21624, 22408, 22516, 22536, 22940,
            23236, 23344, 23652, 24056, 24164, 24568, 24844, 24952, 25264, 25372, 25704, 26108, 26216, 26324,
            26836, 26944, 27176, 27580, 27732, 27840, 28560, 28668, 29056, 29164, 38188, 38720, 38956, 39784,
            40316, 40480, 41428, 41964, 41988, 42996, 43492, 43556, 44328, 44580, 45152, 45816, 46176, 47020,
            47308, 47776, 48140, 59900, 59940, 61384, 61884, 61984, 128,   133,   192,   228,   333,   450,
            631,   636,   695,   714,   755,   777,   810,   818,   865,   888,   1026,  1125,  1155,  1233,
            1269,  1328,  1333,  1338,  1356,  1376,  1404,  1436,  1486,  1490,  1550,  1555,  1603,  1695,
            1728,  1756,  1760,  1783,  1803,  1813,  1839,  1867,  1874,  1879,  1908,  1928,  1964,  1990,
            1991,  2014,  2018,  2047,  2110,  2112,  2192,  2312,  2335,  2368,  2427,  2452,  2469,  2475,
            2517,  2545,  2566,  2607,  2665,  2785,  2819,  2847,  2908,  3016,  3044,  3057,  3091,  3118,
            3123,  3127,  3402,  3414,  3430,  3447,  3455,  3529,  3534,  3590,  3690,  3695,  3719,  3724,
            3825,  3870,  3898,  3955,  4020,  0,     77,    129,   229,   247,   334,   563,   858,   914,
            935,   991,   1012,  1027,  1039,  1082,  1126,  1138,  1270,  1348,  1357,  1369,  1377,  1395,
            1434,  1437,  1487,  1499,  1551,  1579,  1687,  1696,  1708,  1729,  1747,  1753,  1814,  1826,
            1840,  1965,  1983,  1991,  2009,  2096,  2113,  2228,  2234,  2365,  2390,  2428,  2507,  2518,
            2550,  2600,  2670,  2705,  2760,  2781,  2786,  2798,  2818,  2820,  2839,  2908,  2909,  2921,
            2952,  2973,  2986,  3017,  3069,  3128,  3157,  3172,  3178,  3201,  3257,  3265,  3308,  3312,
            3359,  3372,  3403,  3464,  3476,  3591,  3612,  3680,  3737,  3776,  3857,  3871,  3958,  3970,
            3988,  4055,  4095,  64,    128,   206,   301,   441,   453,   703,   717,   763,   780,   813,
            826,   860,   873,   929,   958,   971,   1018,  1045,  1144,  1169,  1247,  1282,  1354,  1375,
            1424,  1450,  1493,  1505,  1550,  1611,  1714,  1755,  1768,  1770,  1817,  1832,  1870,  1916,
            1923,  1942,  1986,  1999,  2017,  2032,  2060,  2206,  2221,  2263,  2320,  2338,  2427,  2460,
            2478,  2483,  2501,  2530,  2559,  2602,  2615,  2668,  2692,  2729,  2787,  2845,  2861,  2862,
            2927,  2967,  2973,  2996,  3056,  3058,  3071,  3105,  3137,  3172,  3299,  3346,  3399,  3417,
            3444,  3450,  3515,  3543,  3604,  3618,  3635,  3724,  3827,  3839,  3848,  3905,  3945,  4021,
            4023,  4042,  0,     68,    184,   247,   255,   391,   554,   581,   645,   705,   768,   879,
            908,   943,   985,   1117,  1154,  1232,  1288,  1342,  1395,  1403,  1428,  1434,  1435,  1478,
            1542,  1570,  1617,  1747,  1755,  1774,  1802,  1805,  1858,  1888,  1927,  1983,  2005,  2009,
            2017,  2096,  2109,  2191,  2225,  2228,  2277,  2326,  2356,  2390,  2419,  2466,  2468,  2515,
            2621,  2661,  2696,  2743,  2754,  2777,  2846,  2876,  2900,  2908,  2946,  2977,  2981,  3043,
            3056,  3060,  3090,  3132,  3151,  3172,  3186,  3256,  3257,  3303,  3308,  3320,  3350,  3372,
            3405,  3429,  3476,  3519,  3543,  3585,  3589,  3680,  3704,  3728,  3733,  3824,  3831,  3857,
            3897,  3949,  3954,  3988,  4025,  4046,  4095,  0,     17,    243,   247,   931,   935,   1008,
            1012,  1035,  1039,  1117,  1138,  1163,  1206,  1220,  1241,  1365,  1369,  1391,  1395,  1423,
            1434,  1444,  1451,  1478,  1499,  1704,  1708,  1743,  1747,  1805,  1811,  1826,  1854,  1979,
            1983,  2005,  2009,  2049,  2054,  2096,  2097,  2179,  2181,  2200,  2228,  2390,  2407,  2456,
            2477,  2503,  2507,  2532,  2553,  2781,  2798,  2834,  2835,  2839,  2855,  2900,  2908,  2921,
            2925,  2969,  2973,  3031,  3044,  3052,  3065,  3078,  3099,  3172,  3174,  3178,  3189,  3210,
            3257,  3308,  3325,  3372,  3389,  3417,  3438,  3476,  3493,  3598,  3608,  3612,  3641,  3680,
            3697,  3812,  3833,  3842,  3857,  3874,  3885,  3942,  3963,  3988,  4005,  4048,  4095,  320,
            405,   968,   978,   1856,  1866,  1931,  1941,  1984,  1994,  2080,  2090,  2156,  2166,  2180,
            2190,  2293,  2303,  2352,  2362,  2420,  2430,  2448,  2458,  2519,  2529,  2605,  2805,  2855,
            2860,  2937,  2942,  2959,  2964,  3019,  3034,  3100,  3115,  3176,  3207,  3287,  3354,  3446,
            3482,  320,   747,   983,   1004,  1807,  1871,  1892,  1904,  1946,  1967,  1979,  1999,  2020,
            2032,  2052,  2064,  2095,  2128,  2140,  2171,  2195,  2216,  2228,  2244,  2265,  2277,  2306,
            2324,  2336,  2367,  2371,  2374,  2392,  2404,  2432,  2463,  2466,  2484,  2503,  2534,  2537,
            2555,  2571,  2674,  2704,  2899,  2985,  3034,  3115,  320,   978,   983,   1012,  1866,  1871,
            1900,  1941,  1946,  1975,  1994,  1999,  2028,  2060,  2090,  2095,  2136,  2166,  2171,  2190,
            2195,  2224,  2244,  2273,  2303,  2332,  2362,  2367,  2371,  2400,  2430,  2458,  2463,  2492,
            2499,  2529,  2534,  2605,  2644,  2738,  2775,  2805,  2825,  2855,  2907,  2937,  2959,  2993,
            3034,  3115,  384,   962,   991,   1011,  1879,  1899,  1914,  1925,  1954,  1974,  2007,  2027,
            2042,  2059,  2074,  2103,  2115,  2135,  2150,  2203,  2223,  2238,  2252,  2272,  2287,  2311,
            2331,  2346,  2379,  2399,  2414,  2442,  2471,  2491,  2498,  2513,  2542,  2687,  2717,  2754,
            2839,  2868,  2886,  2921,  2972,  3007,  3062,  3079,  3155,  3250,  3266,  3333,  3425,  3461};
        // Each table entry gives the first position, transmitted weight,
        // and number of data symbols in one representative.
        struct Run {
            uint16_t first;
            Byte size, info;
        };
        static constexpr Run list[] = {
            {0, 103, 6},    {103, 104, 4},  {207, 104, 4},  {311, 105, 6},  {416, 104, 4},
            {520, 104, 4},  {624, 64, 4},   {688, 66, 4},   {754, 64, 4},   {818, 64, 4},
            {882, 64, 4},   {946, 95, 6},   {1041, 96, 6},  {1137, 97, 6},  {1234, 103, 6},
            {1337, 104, 4}, {1441, 44, 4},  {1485, 49, 4},  {1534, 50, 4},  {1584, 54, 4}};
        const bool quarter4k = in.n == 4096 && &b == &quarter;
        if ((in.n < 8192 && !quarter4k && (in.n != 4096 || (!long_frames || &b != &eighth))) || !full() || z > 1024 ||
            (z & (z - 1)) || ((!long_frames || &b != &eighth) && (!long_frames || &b != &long_quarter) && !quarter4k))
            return gate.offer(out);
        const bool multi = gate.opts.verify_cb && gate.cap > 1;
        if (multi && gate.offer(out))
            return true;
        const int index = in.n == 4096 ? ((long_frames && &b == &eighth) ? 8 : 9)
                                       : (in.n == 8192    ? 0
                                          : in.n == 16384 ? 1
                                          : in.n == 32768 ? 2
                                                          : 3) +
                                             ((long_frames && &b == &eighth) ? 0 : 4);
        static constexpr Byte begin[] = {0, 2, 4, 5, 6, 8, 9, 10, 11, 16, 20};
        // A sum is bounded by 105*127, including an input of -128
        // after channel clipping. Keep the initial word on metric ties.
        auto *sum = reinterpret_cast<int16_t *>(buf);
        auto *cost = sum + 1024;
        int best = multi ? 129 : 0, which = -1, offset = 0;
        for (int t = begin[index]; t < begin[index + 1]; ++t) {
            Run r = list[t];
            int last = -1;
            memset(sum, 0, z * sizeof(int16_t));
            for (int j = 0; j < r.size; ++j) {
                int pos = support[r.first + j];
                int c = pos / z, shift = pos % z;
                if (c != last) {
                    last = c;
                    const auto *src = x + c * pitch + (doubled ? z - map.cut[c] : 0);
                    const auto *y = in.y.soft + c * z;
                    for (int l = 0; l < z; l += K::L) {
                        Lane sign;
                        if constexpr (small)
                            sign = Decoder<int16_t>::extend(src + l);
                        else
                            sign = K::load(src + l);
                        Lane v = K::hi(K::val(-127), Decoder<int16_t>::extend(y + l));
                        Lane neg = sign < K::val(0) ? K::val(-1) : K::val(0);
                        K::put(cost + l, (v ^ neg) - neg);
                    }
                    K::put(cost + z, K::load(cost));
                }
                for (int l = 0; l < z; l += K::L)
                    K::put(sum + l, K::load(sum + l) + K::load(cost + ((l + shift) & (z - 1))));
            }
            for (int i = 0; i < z; ++i) {
                if (sum[i] >= best)
                    continue;
                best = sum[i];
                which = t;
                offset = i;
            }
        }
        if (which < 0)
            return !multi && gate.offer(out);
        auto apply = [&]() {
            Run r = list[which];
            for (int j = 0; j < r.info; ++j) {
                int pos = support[r.first + j];
                flip(out, (pos & -z) | ((pos + offset) & (z - 1)));
            }
        };
        apply();
        bool done = gate.offer(out);
        apply();
        return done;
    }
    bool nominate(Byte *out, Gate &gate, bool closed) const {
        if (closed && b.K < b.P && in.y.llr_frac_bits == 4 && in.y.soft &&
            (!gate.opts.verify_cb || gate.cap == 1 || gate.stage == BOBCAT_EFFORT_DEEP))
            return nearby(out, gate);
        return gate.offer(out);
    }

    __attribute__((noinline)) bool early(Byte *out, Gate &gate, bool single) const {
        bool sparse = b.K < b.P;
        Params t{0, 80, b.E ? 12 : sparse ? 9 : 11, 1, b.E ? 8 : sparse ? 6 : 7, 0};
        reset(t.scale);
        const bool verified = gate.opts.verify_cb != nullptr;
        for (int j = 1; j <= (verified ? 80 : 56); ++j) {
            for (int r = 0; r < b.rows(); ++r) {
                int pos = b.start[r], d = b.start[r + 1] - pos;
#ifdef WIDE
                if (full())
                    switch (d) {
                    case 3:
                        quick<3>(pos, t);
                        continue;
                    case 4:
                        quick<4>(pos, t);
                        continue;
                    case 5:
                        quick<5>(pos, t);
                        continue;
                    case 6:
                        quick<6>(pos, t);
                        continue;
                    }
#endif
                byte_row(pos, d, t);
            }
            bool closed = (verified || j % 2 == 0) && !residual();
            if (closed || (!single && !b.E && (j == 60 || j == 80))) {
                gate.stage = verified ? static_cast<bobcat_effort_t>(j > 60) : BOBCAT_EFFORT_DEEP;
                pack(out);
                if (nominate(out, gate, closed))
                    return true;
                // A rejected closure still ends this effort. The next
                // stage resumes from the actual messages at the nominal cap.
                j = j <= 60 ? 60 : 80;
            }
        }
        return false;
    }

    // Keep the earlier offers in their exact order. At the final level,
    // continue with the same edge representation. The default scratch can
    // store decoded word messages on smaller lifts. Larger lifts use their
    // exact one-byte nonuniform representation.
    __attribute__((noinline)) bool primary(Byte *out, int available, Gate &gate, bool single,
                                           bool *near = nullptr) {
        constexpr int scratch = 4224;
        int edge = b.size() * z;
        bool wide = count + edge + scratch <= available;
        T *saved = buf;
        if (wide) {
            count += edge;
            buf += edge / sizeof(T);
        }
        reset(2);
        int damp = b.K == b.P || (b.K < b.P && in.n >= 8192) ? 2 : 1;
        int end = in.n == 4096 ? (b.K < b.P ? 160 : 148)
                  : b.K < b.P  ? (in.n <= 16384 ? 116 : 148)
                               : (in.n > 32768 ? 116 : in.n == 32768 ? 120 : 116);
        for (int j = 1; j <= end; ++j) {
            if (wide)
                layered<true>(damp);
            else
                layered<false, true>(damp);
            if (near && !gate.opts.verify_cb && j == 112 && in.n == 4096 && b.K != b.P)
                *near = failures(65) <= 64;
            int cap = !gate.opts.verify_cb ? end
                      : b.E && j <= 60     ? 60
                      : b.E && j <= 80     ? 80
                      : j <= 112           ? 112
                                           : end;
            bool check = cap <= 112 || j % 4 == 0;
            if (j == cap || (check && !residual())) {
                bool closed = j < cap || !residual();
                gate.stage = cap == 60    ? BOBCAT_EFFORT_ULTRA_FAST
                             : cap == 80  ? BOBCAT_EFFORT_FAST
                             : cap == 112 ? BOBCAT_EFFORT_BALANCED
                                          : BOBCAT_EFFORT_DEEP;
                pack(out);
                if ((closed || !single) && nominate(out, gate, closed))
                    return true;
                if (near && cap == 112 && in.n == 4096 && b.K != b.P)
                    *near = closed || failures(65) <= 64;
                // A rejected closure still ends this effort. Resume with the
                // actual message contents at the next nominal sweep number.
                j = cap;
            }
        }
        if (wide) {
            count -= edge;
            buf = saved;
        }
        return false;
    }

    // Sum the unresolved probability mass near zero in the current fixed
    // precision. No lane can accumulate more than 1536*32/8 on a SIMD path.
    __attribute__((noinline)) int uncertainty(int scale) const {
        int total = 0;
        for (int c = 0; c < b.cols(); ++c) {
            V sum = Kernel::val(0);
            for (int l = 0; l < z; l += lanes) {
                V a = Kernel::mag(Kernel::load(x + c * pitch + l));
                sum += Kernel::hi(Kernel::val(0), Kernel::val(16 * scale) - a);
            }
#ifdef SCALAR
            total += sum;
#elif defined(WIDE)
            total += _mm512_reduce_add_epi32(_mm512_madd_epi16((__m512i)sum, _mm512_set1_epi16(1)));
#elif defined(__aarch64__)
            total += vaddlvq_s16((int16x8_t)sum);
#else
            Kernel::put(buf, sum);
            for (int i = 0; i < lanes; ++i)
                total += buf[i];
#endif
        }
        return total;
    }

// All checks in the long half-rate graph have degree six. Group
// extrinsic inputs into three pairs. Each message combines its
// partner with the other two pairs, using the Q4 correction table.
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((optimize("no-gcse", "no-tree-pre")))
#endif
    __attribute__((noinline)) void
    paired(int first) const {
        using K = Kernel;
        int offset[6];
        if constexpr (!rotating)
            for (int j = 0; j < 6; j++)
                offset[j] = b.edge[first + j].col * pitch + p.rotation[first + j];
        const auto *link = map.link + first;
        auto box = [](V a, V b) { return pair_value<true>(a, b); };
        auto clamp_mag = [](V a) { return K::lo(K::val(127), magnitude(a)); };
        for (int l = 0; l < z; l += lanes) {
            auto src_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].src + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto dst_ptr = [&](int i) {
                if constexpr (rotating)
                    return x + link[i].dst + l;
                return x + (offset[i] + l - (p.rotation[first + i] + l >= z ? z : 0));
            };
            auto *m = msg + first * z + l;
            auto read = [&](int i) { return K::load(src_ptr(i)) - extend(m + i * z); };
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
            {
                V sign = K::val(0);
                for (int j = 0; j < 6; ++j) {
                    V t = read(j);
                    K::put(buf + j * lanes, t);
                    sign ^= t;
                    K::put(buf + (6 + j) * lanes, clamp_mag(t));
                }
                K::put(buf + 18 * lanes, sign);
            }
            K::put(buf + 19 * lanes, box(K::load(buf + 6 * lanes), K::load(buf + 7 * lanes)));
            K::put(buf + 20 * lanes, box(K::load(buf + 8 * lanes), K::load(buf + 9 * lanes)));
            K::put(buf + 21 * lanes, box(K::load(buf + 10 * lanes), K::load(buf + 11 * lanes)));
            {
                V a = box(K::load(buf + 20 * lanes), K::load(buf + 21 * lanes));
                K::put(buf + 22 * lanes, a);
                K::put(buf + 12 * lanes, box(K::load(buf + 7 * lanes), a));
                K::put(buf + 13 * lanes, box(K::load(buf + 6 * lanes), K::load(buf + 22 * lanes)));
            }
            {
                V e = box(K::load(buf + 19 * lanes), K::load(buf + 21 * lanes));
                K::put(buf + 22 * lanes, e);
                K::put(buf + 14 * lanes, box(K::load(buf + 9 * lanes), e));
                K::put(buf + 15 * lanes, box(K::load(buf + 8 * lanes), K::load(buf + 22 * lanes)));
            }
            {
                V h = box(K::load(buf + 19 * lanes), K::load(buf + 20 * lanes));
                K::put(buf + 22 * lanes, h);
                K::put(buf + 16 * lanes, box(K::load(buf + 11 * lanes), h));
                K::put(buf + 17 * lanes, box(K::load(buf + 10 * lanes), K::load(buf + 22 * lanes)));
            }
            for (int j = 0; j < 6; ++j)
                send<false>(m + j * z, dst_ptr(j), K::load(buf + j * lanes), K::load(buf + 18 * lanes),
                            K::load(buf + (12 + j) * lanes), 1);
#else
            V q = read(0), r = read(1), s = read(2), u = read(3), v = read(4), w = read(5);
            V sign = q ^ r ^ s ^ u ^ v ^ w;
            auto put = [&](int i, V a, V other, V group) {
                send<false>(m + i * z, dst_ptr(i), a, sign, box(clamp_mag(other), group), 1);
            };
            V left = box(clamp_mag(q), clamp_mag(r));
            V mid = box(clamp_mag(s), clamp_mag(u));
            V right = box(clamp_mag(v), clamp_mag(w));
            V a = box(mid, right);
            put(0, q, r, a);
            put(1, r, q, a);
            V e = box(left, right);
            put(2, s, u, e);
            put(3, u, s, e);
            V h = box(left, mid);
            put(4, v, w, h);
            put(5, w, v, h);
#endif
        }
        if constexpr (rotating)
            for (int j = 0; j < 6; ++j) {
                auto *col = x + link[j].dst;
                for (int l = 0; l < z; l += lanes)
                    K::put(col + l + z, K::load(col + l));
            }
        else
            mirror(first, 6);
    }

#ifdef WIDE
    // Keep word posteriors. Within each group of 64, both sign and
    // message storage follow the packing order within 128-bit lanes.
    // The low and high unpacks below restore the two contiguous vectors.
    __attribute__((noinline)) void parallel(int first, int d) const {
        const auto *link = map.link + first;
        auto zero = _mm512_setzero_si512();
        auto low = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(fullMap)));
        auto high = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(fullMap + 16)));
        auto correction = [&](__m512i v) __attribute__((always_inline)) {
            auto i = _mm512_min_epu8(_mm512_avg_epu8(v, zero), _mm512_set1_epi8(31));
            auto x = _mm512_shuffle_epi8(low, i);
            return _mm512_mask_shuffle_epi8(x, _mm512_cmpgt_epi8_mask(i, _mm512_set1_epi8(15)), high, i);
        };
        auto box = [&](__m512i a, __m512i b) __attribute__((always_inline)) {
            auto sum = _mm512_add_epi8(a, b);
            auto gap = _mm512_abs_epi8(_mm512_sub_epi8(b, a));
            return _mm512_subs_epu8(_mm512_add_epi8(_mm512_min_epu8(a, b), correction(sum)), correction(gap));
        };
        auto magnitude = [](__m512i x) __attribute__((always_inline)) {
            return _mm512_min_epu8(_mm512_abs_epi8(x), _mm512_set1_epi8(127));
        };
        for (int l = 0; l < z; l += 64) {
            auto *m = msg + first * z + l;
            auto a = _mm512_set1_epi8(127), u = a, v = a, sign = zero;
            for (int j = 0; j < d; ++j) {
                auto src = rotating ? x + link[j].src + l : x + location(first + j, l);
                auto next = rotating ? src + 32 : x + location(first + j, l + 32);
                auto dst = rotating ? x + link[j].dst + l : src;
                auto end = rotating ? dst + 32 : next;
                auto e = _mm512_loadu_si512(m + j * z);
                auto s = _mm512_unpacklo_epi8(zero, e);
                auto t = _mm512_unpackhi_epi8(zero, e);
                auto q0 = _mm512_sub_epi16(_mm512_loadu_si512(src), _mm512_srai_epi16(s, 8));
                auto q1 = _mm512_sub_epi16(_mm512_loadu_si512(next), _mm512_srai_epi16(t, 8));
                auto q = _mm512_packs_epi16(q0, q1);
                _mm512_storeu_si512(dst, q0);
                _mm512_storeu_si512(end, q1);
                _mm512_storeu_si512(reinterpret_cast<Byte *>(buf) + 64 * j, q);
                sign = _mm512_xor_si512(sign, q);
                auto h = magnitude(q), t0 = _mm512_max_epu8(a, h), t1 = _mm512_max_epu8(u, t0);
                v = _mm512_min_epu8(v, t1);
                u = _mm512_min_epu8(u, t0);
                a = _mm512_min_epu8(a, h);
            }
            auto one = box(u, v), two = box(a, v), three = box(a, u), rest = box(three, v);
            for (int j = 0; j < d; ++j) {
                auto *dest = rotating ? x + link[j].dst + l : x + location(first + j, l);
                auto *next = rotating ? dest + 32 : x + location(first + j, l + 32);
                auto q = _mm512_loadu_si512(reinterpret_cast<Byte *>(buf) + 64 * j);
                auto h = magnitude(q);
                auto r = _mm512_mask_mov_epi8(rest, _mm512_cmpeq_epi8_mask(h, v), three);
                r = _mm512_mask_mov_epi8(r, _mm512_cmpeq_epi8_mask(h, u), two);
                r = _mm512_mask_mov_epi8(r, _mm512_cmpeq_epi8_mask(h, a), one);
                auto *prev = m + j * z;
                auto raw = _mm512_loadu_si512(prev);
                auto neg = _mm512_movepi8_mask(_mm512_xor_si512(sign, q));
                auto damp = (_mm512_movepi8_mask(raw) ^ neg) & _mm512_cmpneq_epi8_mask(raw, zero);
                r = _mm512_mask_avg_epu8(r, damp, r, zero);
                r = _mm512_mask_sub_epi8(r, neg, zero, r);
                _mm512_storeu_si512(prev, r);
                auto g0 = _mm512_srai_epi16(_mm512_unpacklo_epi8(zero, r), 8);
                auto g1 = _mm512_srai_epi16(_mm512_unpackhi_epi8(zero, r), 8);
                _mm512_storeu_si512(dest, _mm512_add_epi16(_mm512_loadu_si512(dest), g0));
                _mm512_storeu_si512(next, _mm512_add_epi16(_mm512_loadu_si512(next), g1));
            }
        }
        if constexpr (!rotating) {
            mirror(first, d);
            return;
        }
        for (int j = 0; j < d; ++j) {
            auto *col = x + link[j].dst;
            for (int l = 0; l < z; l += lanes)
                Kernel::put(col + l + z, Kernel::load(col + l));
        }
    }
#endif
    // Order the three smallest inputs and remove each destination's own
    // contribution. A tie in the first two slots leaves identical pairs.
    // The moving layout reads forward into the second copy and only
    // refreshes that copy once all source lanes of the row have been read.
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    __attribute__((noclone, optimize("no-gcse", "no-tree-pre")))
#endif
    __attribute__((noinline)) void dense(int first, int d) const {
        using K = Kernel;
        int offset[max_degree];
        if constexpr (!rotating)
            for (int j = 0; j < d; ++j)
                offset[j] = b.edge[first + j].col * pitch + p.rotation[first + j];
        const auto *link = map.link + first;
        auto box = [](V a, V b) { return pair_value<true>(a, b); };
        for (int l = 0; l < z; l += lanes) {
            auto index = [&](int j) { return offset[j] + l - (p.rotation[first + j] + l >= z ? z : 0); };
            auto *m = msg + first * z + l;
            V a = K::val(1024), u = a, v = a, sign = K::val(0);
            for (int j = 0; j < d; ++j) {
                int at = rotating ? int(link[j].src) + l : index(j);
                V t = K::load(x + at) - extend(m + j * z);
                K::put(buf + j * lanes, t);
                V h = K::lo(K::val(127), magnitude(t)), i = K::hi(a, h);
                v = K::lo(v, K::hi(u, i));
                u = K::lo(u, i);
                a = K::lo(a, h);
                sign ^= t;
            }
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
            K::put(buf + (max_degree + 0) * lanes, sign);
            K::put(buf + (max_degree + 1) * lanes, a);
            K::put(buf + (max_degree + 2) * lanes, u);
            K::put(buf + (max_degree + 3) * lanes, v);
            K::put(buf + (max_degree + 4) * lanes, box(u, v));
            K::put(buf + (max_degree + 5) * lanes,
                   box(K::load(buf + (max_degree + 1) * lanes), K::load(buf + (max_degree + 3) * lanes)));
            {
                V three = box(K::load(buf + (max_degree + 1) * lanes), K::load(buf + (max_degree + 2) * lanes));
                K::put(buf + (max_degree + 6) * lanes, three);
                K::put(buf + (max_degree + 7) * lanes, box(three, K::load(buf + (max_degree + 3) * lanes)));
            }
            for (int j = 0; j < d; ++j) {
                V h = K::lo(K::val(127), magnitude(K::load(buf + j * lanes)));
                V out = h == K::load(buf + (max_degree + 1) * lanes)   ? K::load(buf + (max_degree + 4) * lanes)
                        : h == K::load(buf + (max_degree + 2) * lanes) ? K::load(buf + (max_degree + 5) * lanes)
                        : h == K::load(buf + (max_degree + 3) * lanes) ? K::load(buf + (max_degree + 6) * lanes)
                                                                       : K::load(buf + (max_degree + 7) * lanes);
                int at = rotating ? int(link[j].dst) + l : index(j);
                K::put(x + at, out);
            }
            for (int j = 0; j < d; ++j) {
                int at = rotating ? int(link[j].dst) + l : index(j);
                send<false>(m + j * z, x + at, K::load(buf + j * lanes),
                            K::load(buf + (max_degree + 0) * lanes), K::load(x + at), 1);
            }
#else
            V one = box(u, v), two = box(a, v), three = box(a, u), rest = box(three, v);
            for (int j = 0; j < d; ++j) {
                V t = K::load(buf + j * lanes), h = K::lo(K::val(127), magnitude(t));
                V out = h == a ? one : (h == u ? two : (h == v ? three : rest));
                int at = rotating ? int(link[j].dst) + l : index(j);
                send<false>(m + j * z, x + at, t, sign, out, 1);
            }
#endif
        }
        if constexpr (rotating)
            for (int j = 0; j < d; ++j) {
                auto *col = x + link[j].dst;
                for (int l = 0; l < z; l += lanes)
                    K::put(col + l + z, K::load(col + l));
            }
        else
            mirror(first, d);
    }

#ifdef WIDE
    // Process 64 check lanes per register for degree-3..6 low and half-rate rows,
    // matching the exact byte-clipped extrinsic arithmetic across all SIMD tiers.
    template <int D, bool precise, bool single = false, bool omit_leaf = false>
    __attribute__((noinline)) void twice(int first) const {
        static_assert(!omit_leaf || (single && precise));
        using W = __m512i;
        const auto *link = map.link + first;
        auto zero = _mm512_setzero_si512();
        auto *table = precise ? fullMap : halfMap;
        auto low = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(table)));
        auto high = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(table + 16)));
        auto correction = [&](W v) __attribute__((always_inline)) {
            if constexpr (precise && !single)
                v = _mm512_avg_epu8(v, zero);
            auto y = _mm512_min_epu8(v, _mm512_set1_epi8(31));
            auto u = _mm512_shuffle_epi8(low, y);
            return _mm512_mask_shuffle_epi8(u, _mm512_cmpgt_epi8_mask(y, _mm512_set1_epi8(15)), high, y);
        };
        auto box = [&](W a, W b) __attribute__((always_inline)) {
            if constexpr (single) {
                auto lo = _mm512_min_epu8(a, b);
                auto mean = _mm512_avg_epu8(a, b);
                auto delta = _mm512_sub_epi8(correction(_mm512_sub_epi8(mean, lo)), correction(mean));
                return _mm512_subs_epu8(lo, delta);
            }
            auto plus = correction(_mm512_add_epi8(a, b));
            auto less = correction(_mm512_abs_epi8(_mm512_sub_epi8(a, b)));
            return _mm512_subs_epu8(_mm512_min_epu8(a, b), _mm512_sub_epi8(less, plus));
        };
        auto mag = [](W a) __attribute__((always_inline)) {
            return _mm512_min_epu8(_mm512_abs_epi8(a), _mm512_set1_epi8(127));
        };
        for (int l = 0; l < (single ? 64 : z); l += 64) {
            const int step = single ? 64 : z;
            auto *m = msg + first * step + l;
            // When the lift fits one batch, keep the extrinsic values
            // until their outgoing messages are ready.
            W lower[D], upper[D];
            W sign = zero;
            auto grab = [&](int j) __attribute__((always_inline)) {
                auto *src = rotating ? x + link[j].src + l : x + location(first + j, l);
                auto *next = rotating ? src + 32 : x + location(first + j, l + 32);
                auto *dst = rotating ? x + link[j].dst + l : src;
                auto *end = rotating ? dst + 32 : next;
                auto f = _mm512_loadu_si512(m + j * step);
                auto a = _mm512_srai_epi16(_mm512_unpacklo_epi8(zero, f), 8);
                auto b = _mm512_srai_epi16(_mm512_unpackhi_epi8(zero, f), 8);
                auto s = _mm512_sub_epi16(_mm512_loadu_si512(src), a);
                auto v = _mm512_sub_epi16(_mm512_loadu_si512(next), b);
                auto q = _mm512_packs_epi16(s, v);
                if constexpr (single) {
                    lower[j] = s;
                    upper[j] = v;
                } else {
                    _mm512_storeu_si512(dst, s);
                    _mm512_storeu_si512(end, v);
                }
                sign = _mm512_xor_si512(sign, q);
                return q;
            };
            auto put = [&](int j, W in, W v) __attribute__((always_inline)) {
                auto *dst = rotating ? x + link[j].dst + l : x + location(first + j, l);
                auto *end = rotating ? dst + 32 : x + location(first + j, l + 32);
                auto neg = _mm512_movepi8_mask(_mm512_xor_si512(sign, in));
                auto raw = _mm512_loadu_si512(m + j * step);
                auto change = (_mm512_movepi8_mask(raw) ^ neg) & _mm512_cmpneq_epi8_mask(raw, zero);
                if constexpr (single) {
                    // Two rounded averages give ceil(3*v/4), exactly v - floor(v/4).
                    auto half = _mm512_avg_epu8(v, zero);
                    v = _mm512_mask_avg_epu8(v, change, v, half);
                } else if constexpr (D == 6)
                    v = _mm512_mask_avg_epu8(v, change, v, zero);
                else {
                    auto frac = _mm512_and_si512(_mm512_srli_epi16(v, 2), _mm512_set1_epi8(31));
                    v = _mm512_mask_sub_epi8(v, change, v, frac);
                }
                auto r = _mm512_mask_sub_epi8(v, neg, zero, v);
                _mm512_storeu_si512(m + j * step, r);
                auto a = _mm512_srai_epi16(_mm512_unpacklo_epi8(zero, r), 8);
                auto b = _mm512_srai_epi16(_mm512_unpackhi_epi8(zero, r), 8);
                if constexpr (single) {
                    static_assert(rotating && (D == 3 || D == 4));
                    a = _mm512_add_epi16(lower[j], a);
                    b = _mm512_add_epi16(upper[j], b);
                    _mm512_storeu_si512(dst, a);
                    _mm512_storeu_si512(end, b);
                    _mm512_storeu_si512(dst + 64, a);
                    _mm512_storeu_si512(end + 64, b);
                } else {
                    _mm512_storeu_si512(dst, _mm512_add_epi16(_mm512_loadu_si512(dst), a));
                    _mm512_storeu_si512(end, _mm512_add_epi16(_mm512_loadu_si512(end), b));
                }
            };
            auto q = grab(0), r = grab(1), s = grab(2);
            auto a = mag(q), b = mag(r), c = mag(s);
            if constexpr (D == 3) {
                if constexpr (!omit_leaf)
                    put(0, q, box(b, c));
                put(1, r, box(a, c));
                put(2, s, box(a, b));
            } else if constexpr (D == 4) {
                auto t = grab(3), d = mag(t), left = box(a, b), right = box(c, d);
                if constexpr (!omit_leaf)
                    put(0, q, box(b, right));
                put(1, r, box(a, right));
                put(2, s, box(d, left));
                put(3, t, box(c, left));
            } else if constexpr (D == 5) {
                auto t = grab(3), u = grab(4), d = mag(t), e = mag(u);
                auto lo = [](W w0, W w1) __attribute__((always_inline)) { return _mm512_min_epu8(w0, w1); };
                auto hi = [](W w0, W w1) __attribute__((always_inline)) { return _mm512_max_epu8(w0, w1); };
                auto ab = lo(a, b), left = lo(ab, c), right = lo(d, e);
                auto am = lo(hi(a, b), hi(ab, c)), bm = hi(d, e);
                auto low0 = lo(left, right), high0 = hi(left, right), mid = lo(am, bm);
                auto second = lo(high0, mid), third = lo(lo(hi(high0, mid), hi(am, bm)), hi(hi(a, b), c));
                auto both = box(low0, second), rest = box(both, third), one = box(second, third),
                     two = box(low0, third);
                auto value = [&](W w0) __attribute__((always_inline)) {
                    auto v = _mm512_mask_mov_epi8(rest, _mm512_cmpeq_epi8_mask(w0, third), both);
                    v = _mm512_mask_mov_epi8(v, _mm512_cmpeq_epi8_mask(w0, second), two);
                    return _mm512_mask_mov_epi8(v, _mm512_cmpeq_epi8_mask(w0, low0), one);
                };
                put(0, q, value(a));
                put(1, r, value(b));
                put(2, s, value(c));
                put(3, t, value(d));
                put(4, u, value(e));
            } else {
                auto t = grab(3), u = grab(4), v = grab(5);
                auto d = mag(t), e = mag(u), f = mag(v);
                auto left = box(a, b), mid = box(c, d), right = box(e, f);
                auto h = box(mid, right);
                put(0, q, box(b, h));
                put(1, r, box(a, h));
                h = box(left, right);
                put(2, s, box(d, h));
                put(3, t, box(c, h));
                h = box(left, mid);
                put(4, u, box(f, h));
                put(5, v, box(e, h));
            }
        }
        if constexpr (single)
            return;
        if constexpr (!rotating) {
            mirror(first, D);
            return;
        }
        for (int j = 0; j < D; ++j) {
            auto *col = x + link[j].dst;
            for (int l = 0; l < z; l += lanes)
                Kernel::put(col + l + z, Kernel::load(col + l));
        }
    }
#endif

    __attribute__((noinline)) void update(bool reverse = false) const {
        if (b.K > b.P) {
            for (int r = 0; r < b.rows(); ++r) {
                int i = b.start[r], d = b.start[r + 1] - i;
#ifdef WIDE
                parallel(i, d);
#else
                dense(i, d);
#endif
            }
            return;
        }
        if (b.K == b.P) {
            for (int r = 0; r < b.rows(); ++r) {
                int first = b.start[r];
                assert(b.start[r + 1] - first == 6);
#ifdef WIDE
                twice<6, true>(first);
#else
                paired(first);
#endif
            }
            return;
        }
        for (int row = 0; row < b.rows(); ++row) {
            int r = reverse ? b.rows() - 1 - row : row;
            int i = b.start[r], d = b.start[r + 1] - i;
#ifdef WIDE
            if (b.E) {
                if constexpr (rotating) {
                    if (z == 64) {
                        if (d == 3)
                            twice<3, true, true>(i);
                        else
                            twice<4, true, true>(i);
                        continue;
                    }
                }
                if (d == 3)
                    twice<3, true>(i);
                else
                    twice<4, true>(i);
            } else if (d == 4)
                twice<4, false>(i);
            else
                twice<5, false>(i);
#else
            if (b.E) {
                if (d == 3)
                    short_row<3, true>(i);
                else
                    short_row<4, true>(i);
            } else if (d == 4)
                short_row<4, false>(i);
            else
                short_row<5, false>(i);
#endif
        }
    }

    // Rank uncertain variables at a shared checkpoint by static column degree
    // and posterior magnitude. Shortened and punctured positions have the same
    // eligibility as in the general search.
    __attribute__((noinline)) void choose(int *pick, int wanted, int scale) const {
        int score[20]{};
        int degree[max_columns]{};
        for (int j = 0; j < b.size(); ++j)
            ++degree[b.edge[j].col];
        for (int c = in.first; c < b.cols(); ++c) {
            if (c >= b.K + b.P - b.E && c < b.K + b.P)
                continue;
            int bonus = degree[c] * (b.E || b.K > b.P ? 12 : 9) * scale;
            int length = c < b.K ? smaller(z, in.k - (c - in.first) * z) : z;
            for (int l = 0; l < length; ++l) {
                int at = position(c * z + l);
                int value = 32768 + bonus - std::abs(int(x[at]));
                int j = wanted - 1;
                if (score[j] >= value)
                    continue;
                while (j && score[j - 1] < value) {
                    score[j] = score[j - 1];
                    pick[j] = pick[j - 1];
                    --j;
                }
                score[j] = value;
                pick[j] = at;
            }
        }
    }

    // A small residual can survive a clipped message. Start from a clean
    // channel state with the full message range and let two questionable
    // decisions vary. Only parity closures are useful here.
    __attribute__((noinline)) bool settle(Byte *out, Byte *extra, Gate &gate, bool retain) const {
        auto move = [&]() {
            for (int r = 0; r < b.rows(); ++r)
                wide_row(b.start[r], b.start[r + 1] - b.start[r], 1);
        };
        int pick[2]{};
        const int limit_t = in.n == 16384 || in.n == 32768 ? 2 : 4;
        for (int t = 0; t < limit_t; ++t) {
            if (t && retain)
                memcpy(x, extra, count);
            else {
                reset(2);
                for (int j = 0; j < 64; ++j)
                    move();
            }
            if (!t) {
                if (!residual()) {
                    pack(out);
                    if (nominate(out, gate, true))
                        return true;
                }
                choose(pick, 2, 2);
                if (retain)
                    memcpy(extra, x, count);
            }
            for (int i = 0; i < 2; ++i) {
                int at = pick[i];
                x[at] += T(t >> i & 1 ? -176 : 176);
                if (at % pitch < lanes)
                    x[at + z] = x[at];
            }
            for (int j = 1; j <= 76; ++j) {
                move();
                if (!(j % 4) && !residual()) {
                    pack(out);
                    if (nominate(out, gate, true))
                        return true;
                    break;
                }
            }
        }
        return false;
    }

    // Count the remaining failed checks. For a small cutoff it is
    // sufficient to stop at the first vector crossing the limit.
    __attribute__((noinline)) int failures(int bound) const {
        int total = 0;
        for (int r = 0; r < b.rows(); ++r)
            for (int l = 0; l < z; l += lanes) {
                V q = Kernel::val(0);
                for (int j = b.start[r]; j < b.start[r + 1]; ++j)
                    q ^= Kernel::load(x + (rotating ? int(map.link[j].check) + l : location(j, l)));
                if (!negative(q))
                    continue;
                Kernel::put(buf, q);
                for (int i = 0; i < lanes; ++i)
                    total += buf[i] < 0;
                if (total > bound)
                    return total;
            }
        return total;
    }

    // A byte per check message lets the short-row kernels process a
    // complete 64-bit lift at once on AVX-512. Keep the posterior wide
    // so shortening and the change of sign at a probe remain exact.
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool retry(Byte *out, Gate &gate) const {
        auto saved = reinterpret_cast<Byte *>(buf) + work;
        auto sweep = [&](int length, bool alternate) {
            for (int j = 0; j < length; ++j) {
#ifdef WIDE
                if constexpr (rotating) {
                    if ((long_frames && &b == &eighth) && z == 64 && !(length & 3) && (j & 3) < 2) {
                        // Extension columns appear only at socket zero. Their
                        // extrinsic values stay constant. Two full sweeps
                        // restore first the outgoing sign (including zero),
                        // then the exact damped value before each check.
                        for (int r = 0; r < b.rows(); ++r) {
                            int i = b.start[r];
                            if (r < b.rows() - b.E)
                                twice<4, true, true>(i);
                            else if (b.start[r + 1] - i == 3)
                                twice<3, true, true, true>(i);
                            else
                                twice<4, true, true, true>(i);
                        }
                        continue;
                    }
                }
#endif
                update(alternate && !(j & 1));
                if (((j + 1) % 4 == 0 || j + 1 == length) && !residual())
                    return true;
            }
            return false;
        };
        reset(b.E ? 2 : 1);
        if (sweep(b.E ? 56 : 80, false)) {
            pack(out);
            if (gate.offer(out))
                return true;
        }
        const int edges = b.size() * z;
        const int trials = smaller(b.E ? 20 : 16, (265000 + edges / 2) / edges);
        const int bits = 3;
        const int group = 8;
        int pick[12];
        for (int i = 0; i < 12; ++i) {
            int z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            pick[i] = z0;
        }
        int wanted = 3 * ((trials + 7) / 8);
        if (b.E)
            choose(pick, wanted, 2);
        else
            rank(pick, wanted);
        memcpy(saved, x, count);
        bool closed = sweep(b.E ? 64 : 80, !b.E);
        pack(out);
        if ((closed || gate.opts.verify_cb) && gate.offer(out))
            return true;
        for (int trial = 0; trial < trials; ++trial) {
            memcpy(x, saved, count);
            for (int i = 0; i < bits; ++i) {
                int at = pick[bits * (trial / group) + i];
                x[at] += T((trial >> i & 1) ? -128 : 128);
                if (rotating || at % pitch < lanes)
                    x[at + z] = x[at];
            }
            if (sweep(b.E ? 64 : 56, !b.E) || (gate.opts.verify_cb && gate.diag.verify_calls < 56)) {
                pack(out);
                if (gate.offer(out))
                    return true;
            }
        }
        return !gate.opts.verify_cb && gate.offer(out);
    }

    // A probe changes the reliability of uncertain variables at
    // a shared checkpoint. Only parity closures or completed estimates
    // reach the candidate gate. The uncertainty score schedules work.
    __attribute__((noinline)) bool search(Byte *out, int available, Gate &gate, bool single,
                                          bool near_tier = false) {
        gate.stage = BOBCAT_EFFORT_DEEP;
        const int n = in.n;
        const bool sparse = b.K < b.P, half = b.K == b.P, high78 = b.K > 6 * b.P;
        const bool fast4k = n == 4096;
        constexpr int scratch = 4224;
        const int edge = b.size() * z;
        const bool wide = fast4k && !full() && rotating && count + edge + scratch + b.cols() * z <= available;
        T *saved_buf = buf;
        if (wide) {
            count += edge;
            buf += edge / sizeof(T);
        }
        auto done = [&](bool ok) {
            if (wide) {
                count -= edge;
                buf = saved_buf;
            }
            return ok;
        };
        const int scale = !wide && sparse && !b.E ? 1 : 2;
        const int checkpoint = wide ? 112 : (b.E ? 26 : sparse ? 52 : half ? 88 : 28);
        const int initial = wide     ? 148
                            : fast4k ? (sparse ? (b.E ? 84 : 80) : 76)
                            : sparse ? (n == 8192 ? (b.E ? 116 : 96) : (n == 16384 ? (b.E ? 116 : 90) : 160))
                            : half   ? 168
                            : n == 8192  ? (high78 ? 84 : 88)
                            : n == 16384 ? 80
                            : n == 32768 ? 96
                                         : 92;
        int copies = (available - count - scratch) / count;
        bool discounted = wide && b.K > b.P && gate.opts.verify_cb && copies > 0;
        const int fullTrials = discounted                   ? 8
                               : wide                       ? 4
                               : fast4k                     ? (b.E ? 14 : sparse ? 8 : 11)
                               : n > 32768                  ? 1
                               : n > 16384                  ? (sparse || half ? 2 : 3)
                               : half                       ? 4
                               : (n == 8192 && (b.E || high78)) ? 3
                                                                : 2;
        const int probes = discounted              ? 40
                           : wide                  ? 42
                           : fast4k                ? (b.E ? 48 : sparse ? 40 : high78 ? 60 : 54)
                           : n > 16384 || half     ? fullTrials
                           : sparse                ? (b.E ? (n == 8192 ? 20 : 18) : (n == 8192 ? 14 : 9))
                           : (high78 && n == 8192) ? 16
                           : n == 8192             ? 12
                                                   : 10;
        const int keep = probes > fullTrials
                             ? (wide ? 5 : fast4k ? 6 : b.E ? 4 : ((n == 8192 && (sparse || high78)) ? 4 : 3))
                             : 0;
        const int sprint = wide                            ? 11
                           : fast4k                        ? 11
                           : (n == 8192 && sparse && !b.E) ? 13
                           : (n == 16384 && b.K > b.P)     ? 20
                                                           : 18;
        const int length = wide                    ? 64
                           : fast4k                ? (sparse && !b.E ? 70 : 68)
                           : half                  ? 116
                           : n > 32768             ? (sparse ? 116 : 92)
                           : n == 32768            ? (sparse ? 116 : (high78 ? 84 : 96))
                           : sparse                ? (b.E ? (n == 8192 ? 84 : 94) : (n == 8192 ? 78 : 76))
                           : (high78 && n == 8192) ? 90
                           : n == 16384            ? (high78 ? 78 : (b.K <= 4 * b.P ? 72 : 80))
                                                   : 82;
        if (count + scratch + b.cols() * z > available)
            return done(single && gate.offer(out));
        Byte *extra = reinterpret_cast<Byte *>(buf) + scratch;
        const bool primary_done = gate.opts.verify_cb || b.K != b.P;
        bool near_end = fast4k && !wide && primary_done && b.K != b.P && failures(65) <= 64;
        bool near_primary = !wide && (near_tier || near_end);
        T *post_primary = (!wide && near_end && gate.opts.verify_cb && keep + 2 <= copies)
                              ? reinterpret_cast<T *>(extra + (keep + 1) * count)
                              : nullptr;
        if (post_primary) {
            for (int c = 0; c < b.cols(); ++c) {
                const T *src = x + c * pitch + (rotating ? z - map.cut[c] : 0);
                memcpy(post_primary + c * z, src, z * sizeof(T));
            }
        }
        reset(scale);
        auto step = [&]() {
            if (wide)
                layered<true>(1);
            else
                update();
        };
        auto visit = [&](int first, int end) {
            for (int j = first + 1; j <= end; ++j) {
                step();
                if ((wide || j % 4 == 0) && !residual()) {
                    pack(out);
                    if (nominate(out, gate, true))
                        return true;
                }
            }
            return false;
        };
        if (discounted)
            memcpy(extra, x, count);
        if (visit(0, checkpoint))
            return done(true);
        int unresolved = failures(65);
        const int bits = discounted ? 3 : fast4k ? 4 : 2;
        const int span = 1 << bits;
        int pick[20]{};
        if (wide)
            rank(pick, bits * ((probes + span - 1) / span),
                 discounted ? reinterpret_cast<const T *>(extra) : nullptr);
        else
            choose(pick, bits * ((probes + span - 1) / span), scale);
        // Use the rest of the arena for a checkpoint and as many live probes as will fit.
        T *saved = copies > 0 ? reinterpret_cast<T *>(extra) : nullptr;
        if (saved)
            memcpy(saved, x, count);
        if (visit(checkpoint, initial))
            return done(true);
        if (!single || half) {
            pack(out);
            if (!single && gate.offer(out))
                return done(true);
        }
        bool close = !wide && (b.K > b.P || (fast4k && sparse)) && (unresolved <= 16 || failures(16) <= 16);
        bool near = fast4k && b.K != b.P &&
                    (wide ? (near_tier || unresolved <= 64 || failures(65) <= 64)
                          : (near_primary || close || unresolved <= 40 || failures(40) <= 40));
        if (wide && near && gate.opts.verify_cb && keep + 2 <= copies) {
            post_primary = reinterpret_cast<T *>(extra + (keep + 1) * count);
            for (int c = 0; c < b.cols(); ++c)
                memcpy(post_primary + c * z, x + c * pitch + z - map.cut[c], z * sizeof(T));
        }
        const int delta = wide ? 152 : 88 * scale;
        auto start = [&](int t) {
            if (saved)
                memcpy(x, saved, count);
            else {
                reset(scale);
                for (int j = 0; j < checkpoint; ++j)
                    step();
            }
            int signs = half && t < 4 ? t ^ (t & 1) * 2 : t;
            for (int j = 0; j < bits; ++j) {
                int at = pick[bits * (t / span) + j];
                x[at] += T((signs >> j) & 1 ? -delta : delta);
                if (rotating || at % pitch < lanes)
                    x[at + z] = x[at];
            }
        };
        auto finish = [&](int first) {
            if (visit(first, length))
                return true;
            if (!single && (!fast4k || gate.diag.verify_calls < 52)) {
                pack(out);
                if (gate.offer(out))
                    return true;
            }
            return false;
        };
        int runFull = (b.E && n > 32768 && (unresolved <= 16 || failures(16) <= 16)) ? 4 : fullTrials;
        for (int t = 0; t < runFull; ++t) {
            start(t);
            if (finish(0))
                return done(true);
        }
        if (keep) {
            struct Trial {
                int cost, id;
            };
            Trial group[6];
            int filled = 0;
            auto store = [&](int i) { return extra + (i + 1) * count; };
            for (int t = fullTrials; t < probes; ++t) {
                start(t);
                if (visit(0, sprint))
                    return done(true);
                int value = uncertainty(scale) + 12 * failures(INT_MAX);
                int i = filled;
                if (i == keep) {
                    i = 0;
                    for (int j = 1; j < keep; ++j)
                        if (group[j].cost >= group[i].cost)
                            i = j;
                    if (value >= group[i].cost)
                        continue;
                } else
                    ++filled;
                group[i] = {value, t};
                if (i + 1 < copies)
                    memcpy(store(i), x, count);
            }
            // A replay uses exactly the same assignments and sweep
            // count as a saved trial, irrespective of vector width.
            for (int j = 0; j < filled; ++j) {
                int i = 0;
                for (int h = 1; h < filled; ++h)
                    if (group[h].cost < group[i].cost)
                        i = h;
                if (i + 1 < copies)
                    memcpy(x, store(i), count);
                else {
                    start(group[i].id);
                    for (int h = 0; h < sprint; ++h)
                        step();
                }
                group[i].cost = INT_MAX;
                if (finish(sprint))
                    return done(true);
            }
        }
        if (close) {
            Decoder<int16_t> exact(in, reinterpret_cast<Byte *>(x), map);
            if (exact.settle(out, extra, gate, saved != nullptr))
                return done(true);
        }
        if (near) {
            if (wide) {
                count -= edge;
                buf = saved_buf;
            }
            Decoder<int16_t> exact(in, reinterpret_cast<Byte *>(x), map);
            if (post_primary && gate.opts.verify_cb && gate.diag.verify_calls < gate.cap) {
                for (int c = 0; c < b.cols(); ++c) {
                    T *dst = exact.x + c * exact.pitch;
                    memcpy(dst, post_primary + c * z, z * sizeof(T));
                    memcpy(dst + z, dst, lanes * sizeof(T));
                }
                exact.pack(out);
                if (exact.complete(available, out, gate, false))
                    return true;
            }
            Params t{3, 64, sparse ? 40 : 42, 1, b.E ? 8 : sparse ? 6 : 7, 0};
            if (gate.opts.verify_cb && gate.diag.verify_calls < gate.cap) {
                for (int steps : {6, 10, 16, 24}) {
                    exact.reset(t.scale);
                    bool cl = exact.advance(t, steps);
                    exact.pack(out);
                    if (exact.complete(available, out, gate, cl))
                        return true;
                    if (cl)
                        break;
                }
            }
            if (!single || !gate.opts.verify_cb || gate.diag.verify_calls < gate.cap) {
                for (int gain : {28, 48}) {
                    exact.reset(t.scale, gain);
                    bool cl = exact.advance(t, 64, Decoder<int16_t>::Order::alternating, gain == 28 ? 6 : 2);
                    if (cl || !single) {
                        exact.pack(out);
                        if (exact.nominate(out, gate, cl))
                            return true;
                    }
                }
            }
            if (b.K > b.P && gate.opts.verify_cb && gate.diag.verify_calls < gate.cap) {
                for (int steps : {5, 8}) {
                    exact.reset(t.scale, 40);
                    bool cl = exact.advance(t, steps, Decoder<int16_t>::Order::reverse, 2);
                    exact.pack(out);
                    if ((cl && gate.offer(out)) || exact.complete(available, out, gate, cl))
                        return true;
                    if (cl)
                        break;
                }
            }
            if (wide && !gate.opts.verify_cb && exact.settle(out, extra, gate, false))
                return true;
            return single && gate.offer(out);
        }
        if constexpr (!rotating)
            if (gate.opts.verify_cb && gate.diag.verify_calls < gate.cap && n > 32768 && b.K > b.P &&
                failures(65) <= 64) {
                pack(out);
                if (complete(available, out, gate, false))
                    return done(true);
            }
        if (!fast4k && gate.opts.verify_cb && gate.diag.verify_calls < gate.cap && b.K > b.P && !full()) {
            Decoder<int16_t> exact(in, reinterpret_cast<Byte *>(x), map);
            Params t{3, 48, 42, 1, 7, 0, 0, 64, 0, 0, 0, 152};
            for (int steps : {6, 10, 16, 24}) {
                exact.reset(t.scale);
                bool cl = exact.advance(t, steps);
                exact.pack(out);
                if (exact.complete(available, out, gate, cl))
                    return done(true);
                if (cl)
                    break;
            }
        }
        return done(single && gate.offer(out));
    }

#ifdef BOBCAT_HAS_RATE_SWEEPS
    bool long_lift() const {
#ifndef WIDE
        // SIMD128 uses eight strips at z=64. Build their offsets from
        // the rotations instead of assuming the two AVX-512 strips.
        if (in.mid_lift())
            return true;
#endif
        return long_frames && (in.n > 8192 || (in.n > 4096 && z >= 128));
    }

    // Write a whole column in its natural order. Two copies at the
    // cut give the rolling layout without per-lane rotation arithmetic.
    __attribute__((noinline)) void long_reset(int scale) const {
        using K = Kernel;
        memset(x, 0, count);
        const int parity = in.length - in.k;
        auto fix = [&](const Llr *q) {
#if defined(__clang__) && (defined(WIDE) || defined(__aarch64__))
            // Broadcast at the use site. Otherwise the vector may
            // be saved across the scalar repeat-handling loop.
            asm volatile("" : "+r"(scale));
#endif
#ifdef WIDE
            auto a = _mm512_max_epi8(_mm512_loadu_si512(q), _mm512_set1_epi8(-127));
            auto half = [&](const __m256i v) {
                auto u = _mm512_cvtepi8_epi16(v);
                auto r = _mm512_add_epi16(_mm512_srai_epi16(u, 15), _mm512_set1_epi16(8));
                auto h = _mm512_add_epi16(r, _mm512_mullo_epi16(u, _mm512_set1_epi16(scale)));
                return _mm512_cvtepi16_epi8(_mm512_srai_epi16(h, 4));
            };
            auto lo = half(_mm512_castsi512_si256(a)), hi = half(_mm512_extracti64x4_epi64(a, 1));
            return (V)_mm512_inserti64x4(_mm512_castsi256_si512(lo), hi, 1);
#else
            using W = BP<int16_t>;
            auto half = [&](const Llr *src) {
                auto v = W::hi(Decoder<int16_t>::extend(src), W::val(-127));
                return (v * W::val(scale) + W::val(8) + (v >> 15)) >> 4;
            };
            auto lo = half(q), hi = half(q + W::L);
#if BOBCAT_FEC_TU_ISA == 4
            return (V)vcombine_s8(vmovn_s16(lo), vmovn_s16(hi));
#else
            return (V)wasm_i8x16_narrow_i16x8(lo, hi);
#endif
#endif
        };
        auto value = [&](int i) {
            int a = in.value(i);
            return T((a * scale + 8 + (a >> 31)) >> 4);
        };
        const bool full_parity = parity == b.P * z;
        const int extra = in.n - in.length;
        for (int c = 0; c < b.K + (full_parity ? b.P : 0); ++c) {
            int off = c < b.K ? (c - in.first) * z : in.k + (c - b.K) * z;
            int len = c >= b.K ? z : off < 0 ? 0 : smaller(z, bounded_max(0, in.k - off));
            T *dst = x + c * pitch;
            int i = 0;
            for (; i < len && off + i < extra; ++i)
                dst[i] = value(off + i);
            if (!in.scale_shift)
                for (; i + lanes <= len; i += lanes)
                    K::put(dst + i, fix(in.y.soft + off + i));
            for (; i < len; ++i)
                dst[i] = value(off + i);
            // A partial last store can extend into the second copy.
            // The cut loop below refreshes the prefix before reading it.
            for (int j = len; j < z; j += lanes)
                K::put(dst + j, K::val(-128));
        }
        if (!full_parity) {
            // Advance in parity order within each residue class.
            int parts = in.m.parts, span = b.P * z / parts;
            for (int r = 0; r < parts && r < parity; ++r) {
                int kept = (parity + parts - 1 - r) / parts;
                int step = span / kept, rem = span % kept, at = r, err = 0;
                auto *dst = x + b.K * pitch;
                for (int i = r; i < parity; i += parts) {
                    dst[at] = value(in.k + i);
                    err += rem;
                    at += (step + (err >= kept)) * parts;
                    if (err >= kept)
                        err -= kept;
                    while (at >= z) {
                        at -= z;
                        dst += pitch;
                    }
                }
            }
        }
        for (int c = 0; c < b.K + b.P; ++c) {
            auto *dst = x + c * pitch;
            int cut = map.cut[c];
            if (cut) {
                for (int i = 0; i < cut; i += lanes)
                    K::put(dst + z + i, K::load(dst + i));
                for (int i = 0; i < z; i += lanes)
                    K::put(dst + i, K::load(dst + i + cut));
            }
            for (int i = 0; i < z; i += lanes)
                K::put(dst + z + i, K::load(dst + i));
        }
    }

    // Packed updates have two linear ranges. Beyond 96 the signed
    // value is 16 * (code - sign(code) * 90). Decode with one masked
    // shift and keep the original byte for sign-reversal damping.
    template <int D>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-schedule-insns")))
#endif
    __attribute__((noinline)) void long_word(int first, int degree, int damping) const {
        using K = Kernel;
        const int d = D ? D : degree;
        int start[D ? D : max_degree], at[D ? D : max_degree];
        for (int j = 0; j < d; ++j)
            start[j] = b.edge[first + j].col * pitch + p.rotation[first + j];
        for (int l = 0; l < z; l += lanes) {
            auto *m = msg + first * z + l;
            V a = K::val(1024), u = a, v = a, w = a, sign = K::val(0);
            for (int j = 0; j < d; ++j) {
                at[j] = start[j] + l - (p.rotation[first + j] + l >= z ? z : 0);
                V code = extend(m + j * z);
#ifdef WIDE
                auto large = _mm512_cmpgt_epi16_mask((__m512i)K::mag(code), _mm512_set1_epi16(96));
                V bias = code < K::val(0) ? K::val(-90) : K::val(90);
                V prev = (V)_mm512_mask_slli_epi16((__m512i)code, large, (__m512i)(code - bias), 4);
#else
                V prev = expand_edge(code);
#endif
                V q = K::load(x + at[j]) - prev;
                K::put(buf + j * lanes, q);
                sign ^= q;
                V h = K::mag(q), y = K::hi(a, h), t = K::hi(u, y);
                w = K::lo(w, K::hi(v, t));
                v = K::lo(v, t);
                u = K::lo(u, y);
                a = K::lo(a, h);
            }
            auto pair = [](V left, V right) {
#ifdef WIDE
                return combine<true>(left, right);
#else
                return merge_pair(left, right);
#endif
            };
#if defined(__clang__) && defined(__aarch64__)
            // Keep the scalar live until the broadcast is needed.
            asm volatile("" : "+r"(damping));
#endif
            V au = pair(a, u), ma = pair(pair(u, v), w), mu = pair(pair(a, v), w);
            V mv = pair(au, w), mw = pair(au, v), vw = pair(v, w);
            V other = D == 4 ? mw : pair(K::lo(au, vw), K::hi(au, vw));
            auto update = [&]<bool central>() {
                for (int j = 0; j < d; ++j) {
                    V q = K::load(buf + j * lanes), h = magnitude(q);
                    V r = h == a ? ma : h == u ? mu : h == v ? mv : h == w ? mw : other;
                    if constexpr (!central)
                        r = K::lo(r, K::val(511));
                    V neg = K::shr(sign ^ q, 15);
                    V old = extend(m + j * z);
                    r -= ((old ^ neg) < neg) ? K::shr(r, damping) : K::val(0);
                    V code = central ? r : K::lo(r, K::shr(r + K::val(1448), 4));
                    V rounded = central ? r : (r > K::val(96) ? (r + K::val(8)) & K::val(-16) : r);
                    store(m + j * z, (code ^ neg) - neg);
                    K::put(x + at[j], q + ((rounded ^ neg) - neg));
                }
            };
            if (!negative(K::val(96) - u))
                update.template operator()<true>();
            else
                update.template operator()<false>();
        }
        mirror(first, d);
    }

    // A rolling row that sees no shortened data never carries the -128
    // sentinel. Punctures and auxiliary columns start at zero.
    __attribute__((noinline)) void long_byte(int first, int d, const Params &t) const {
#ifdef WIDE
        if (b.K > b.P)
            return byte_row(first, d, t);
#endif
        for (int j = first; j < first + d; ++j) {
            int col = b.edge[j].col;
            if (col < b.K && (col < in.first || (col - in.first + 1) * z > in.k)) {
                Kernel::template row<0, 0>(x, msg + first * z, buf, map.link + first, d, z, t);
                return;
            }
        }
#ifdef WIDE
        switch (d) {
        case 3: return quick<3>(first, t);
        case 4: return quick<4>(first, t);
        case 5: return quick<5>(first, t);
        case 6: return quick<6>(first, t);
        default: break;
        }
#endif
        Kernel::template row<0, 0, Address, true>(x, msg + first * z, buf, map.link + first, d, z, t);
    }

    // Omit fixed leading columns without changing the original
    // syndrome links. Each row keeps its own message interval across
    // both byte tiers. Partial columns still need the -128 sentinel.
    __attribute__((noinline)) bool shortened_bytes(const Params &t, int steps) const {
        void *storage = buf + work;
        auto *plan = static_cast<Offsets *>(memmove(storage, storage, sizeof(Offsets)));
        for (int r = 0; r < b.rows(); ++r) {
            int first = b.start[r], at = first;
            bool partial = false;
            for (int j = first; j < b.start[r + 1]; ++j) {
                int col = b.edge[j].col;
                if (col < in.first)
                    continue;
                partial |= col < b.K && (col + 1 - in.first) * z > in.k;
                plan->link[at++] = map.link[j];
            }
            // Degree three uses a distinct correction.
            plan->cut[r] = partial || at - first <= 3 ? 0 : uint16_t(at - first);
        }
        for (int i = 0; i < steps; ++i) {
            for (int r = 0; r < b.rows(); ++r) {
                int first = b.start[r], d = plan->cut[r];
                if (!d)
                    long_byte(first, b.start[r + 1] - first, t);
                else
#ifdef WIDE
                    rolling_row(first, d, t.gap, plan->link + first);
#else
                    Kernel::template row<0, 0, Address, true>(x, msg + first * z, buf,
                                                              plan->link + first, d, z, t);
#endif
            }
            if (!residual())
                return true;
        }
        return false;
    }

    __attribute__((noinline)) bool long_pass(const Params &t, int steps, bool backward, bool alternate, int damping) const {
        if constexpr (small) {
            if (in.first && b.K > b.P && z >= 256 && !b.E && t.gap && t.damp == 1 &&
                !(in.opts.flags & BOBCAT_FLAG_LOW_RAM_32K) &&
                count + work + int(sizeof(Offsets)) <= int(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES) - stateOffset(in.k))
                return shortened_bytes(t, steps);
        }
        if constexpr (!small) {
            if (b.K != b.P && !(in.opts.flags & BOBCAT_FLAG_LOW_RAM_32K)) {
                // Above 61440 lifted edges no branch checkpoint exists.
                // Otherwise reserve both copies and the work area between
                // them, even before sign probes start. The layout must
                // be identical across tiers and damping changes.
                const int available = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES - stateOffset(in.k);
                const int edges = b.size() * z;
                const int state = edges > 61440 ? space(b, z) : 2 * count + work;
                if (state + work + 4 * (edges / lanes) + 64 <= available)
                    return packed_sweeps<true>(steps, available, backward, alternate, damping);
            }
        }
        bool words = !small && count > space(b, z);
        for (int i = 0; i < steps; ++i) {
            bool reverse = !small && (backward || (alternate && !(i & 1)));
            for (int j = 0; j < b.rows(); ++j) {
                int r = reverse ? b.rows() - 1 - j : j;
                int first = b.start[r], d = b.start[r + 1] - first;
                if constexpr (small)
                    long_byte(first, d, t);
                else if (words)
                    four_min<0, true>(first, d, damping);
                else {
                    switch (d) {
                    case 3: four_min<3, false, true>(first, d, damping); break;
                    case 4: long_word<4>(first, d, damping); break;
                    case 5: long_word<5>(first, d, damping); break;
                    case 6: long_word<6>(first, d, damping); break;
                    case 8: long_word<8>(first, d, damping); break;
                    default: long_word<0>(first, d, damping);
                    }
                }
            }
            if (!residual())
                return true;
        }
        return false;
    }
#endif
