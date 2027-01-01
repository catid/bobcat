#if BOBCAT_ENABLE_REGIME_TBCC
#include "fec_tbcc_wire.hpp"
#if BOBCAT_MAX_BLOCK > 640
#include "fec_tbcc_long_wire.hpp"
#endif
#include "fec_tbcc.inl"
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc_wire.hpp"
#include "fec_block_wire.hpp"
#endif

struct Channel {
    const int8_t *soft;
    const uint8_t *hard;
    int repeat = 0, period = 0;
    int raw(int i) const {
        return soft ? bounded_max(-127, int(soft[i])) : wire::formula::bit_bytes(hard, i) ? -32 : 32;
    }
    int operator[](int i) const {
        return i < repeat ? smaller(127, bounded_max(-127, raw(i) + raw(i + period))) : raw(i);
    }
    void pack(int offset, int count, uint8_t *out) const {
        int i = 0;
        if (offset >= repeat) {
            if (hard && offset % 8 == 0) {
                memcpy(out, hard + offset / 8, (count + 7) / 8);
                if (count % 8)
                    out[count / 8] &= (1 << (count % 8)) - 1;
                return;
            }
            if (soft) {
                const auto *q = soft + offset;
#if defined(__AVX512BW__)
                for (; i + 64 <= count; i += 64) {
                    uint64_t bits = _mm512_movepi8_mask(_mm512_loadu_si512(q + i));
                    memcpy(out + i / 8, &bits, 8);
                }
#elif defined(__AVX2__)
                for (; i + 32 <= count; i += 32) {
                    uint32_t bits =
                        _mm256_movemask_epi8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(q + i)));
                    memcpy(out + i / 8, &bits, 4);
                }
#elif defined(__ARM_NEON)
                const uint8x16_t weights = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
                auto signs = [&](const int8_t *p) {
                    return vandq_u8(vcltq_s8(vld1q_s8(p), vdupq_n_s8(0)), weights);
                };
                for (; i + 64 <= count; i += 64) {
                    auto lo = vpaddq_u8(signs(q + i), signs(q + i + 16));
                    auto hi = vpaddq_u8(signs(q + i + 32), signs(q + i + 48));
                    auto pairs = vpaddq_u8(lo, hi);
                    vst1_u8(out + i / 8, vget_low_u8(vpaddq_u8(pairs, pairs)));
                }
#elif defined(__SSSE3__) || defined(__wasm_simd128__)
                for (; i + 16 <= count; i += 16) {
#ifdef __wasm_simd128__
                    uint16_t bits = wasm_i8x16_bitmask(wasm_v128_load(q + i));
#else
                    uint16_t bits =
                        _mm_movemask_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(q + i)));
#endif
                    memcpy(out + i / 8, &bits, 2);
                }
#endif
                for (; i + 8 <= count; i += 8) {
                    uint64_t word;
                    memcpy(&word, q + i, 8);
                    out[i / 8] = uint8_t(((word & 0x8080808080808080ull) * 0x0002040810204081ull) >> 56);
                }
            }
        }
        for (; i < count; ++i) {
            if (i % 8 == 0)
                out[i / 8] = 0;
            if ((*this)[offset + i] < 0)
                out[i / 8] |= 1 << (i % 8);
        }
    }
};

// One admission point across all effort levels. A positive return stops
// search on either acceptance or exhaustion. Only acceptance commits bytes.
struct Gate {
    const bobcat_decode_opts_t &opts;
    bobcat_diag_t &diag;
    uint8_t *dest;
    int k;
    uint32_t cap;
    bobcat_effort_t stage = BOBCAT_EFFORT_ULTRA_FAST;
    bool accepted = false;
    unsigned ceiling = 64;
    struct Digest {
        uint64_t a, b;
    };
    // Only rejected proposals have a digest. A fresh frame has no
    // entries, so a first-try success never touches this array.
    Digest *prior;
    unsigned slots;
    uint8_t *exact = nullptr;
    template <size_t N>
    Gate(const bobcat_decode_opts_t &options, bobcat_diag_t &result, uint8_t *out, int bits,
         Digest (&history)[N])
        : opts(options), diag(result), dest(out), k(bits),
          cap(options.max_verify_calls ? smaller(options.max_verify_calls, 64u) : 64u),
          prior(history), slots(N) {
        assert(!diag.verify_calls);
    }
    // With no verifier, admission of the first proposal ends the search.
    // Begin at the requested tier after testing the clean hard slice.
    int first_effort() const { return opts.verify_cb ? 0 : int(opts.effort); }
    int low_limit(int maximum) const {
        return opts.verify_cb ? maximum : (maximum * (int(opts.effort) + 1) + 3) / 4;
    }
    Digest fingerprint(const uint8_t *msg) const {
        Digest h{14695981039346656037ULL, 0x9e3779b97f4a7c15ULL};
        for (int i = 0; i < (k + 7) / 8; ++i) {
            h.a = (h.a ^ msg[i]) * 1099511628211ULL;
            h.b = (h.b + msg[i]) * 0xbf58476d1ce4e5b9ULL;
        }
        return h;
    }
    bool rejected(Digest h) const {
        for (unsigned i = 0; i < diag.verify_calls; ++i)
            if (prior[i].a == h.a && prior[i].b == h.b)
                return true;
        return false;
    }
    bool offer(const uint8_t *msg) {
        int bytes = (k + 7) / 8;
        if (opts.known_mask) {
            for (int i = 0; i < bytes; ++i) {
                int mask = opts.known_mask[i];
                if (i == bytes - 1 && k % 8)
                    mask &= (1 << (k % 8)) - 1;
                if ((msg[i] ^ opts.known_bits[i]) & mask)
                    return false;
            }
        }
        if (opts.verify_cb) {
            if (diag.verify_calls >= smaller(cap, ceiling))
                return true;
            // The first proposal cannot be a duplicate. Build its fingerprint
            // only if verification rejects it and the search must continue.
            const unsigned seen = diag.verify_calls;
            if (!exact && seen >= slots)
                __builtin_trap();
            Digest h{};
            if (exact) {
                for (unsigned i = 0; i < seen; ++i)
                    if (!memcmp(exact + i * bytes, msg, bytes))
                        return false;
            } else if (seen) {
                h = fingerprint(msg);
                if (rejected(h))
                    return false;
            }
            ++diag.verify_calls;
            if (!opts.verify_cb(msg, k, opts.verify_ctx)) {
                if (exact)
                    memcpy(exact + seen * bytes, msg, bytes);
                else
                    prior[seen] = seen ? h : fingerprint(msg);
                return diag.verify_calls >= smaller(cap, ceiling);
            }
            diag.subblocks_verified = 1;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
        } else
            diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        memcpy(dest, msg, bytes);
        diag.effort_used = (opts.verify_cb || (opts.flags & BOBCAT_FLAG_LOW_RAM_32K)) ? stage : opts.effort;
        accepted = true;
        return true;
    }
    static bool check(const uint8_t *m, uint32_t, void *ctx) { return static_cast<Gate *>(ctx)->offer(m); }
};

#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc.inl"
#include "fec_ldpc_native.inl"
#endif

#if BOBCAT_MAX_BLOCK > 256 && (defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__))
// For power-of-two lengths write i = a + plane*t. The wire plane
// is the carry from step*a plus step*t modulo 8. Pack in step order,
// then undo the carry with a byte rotation (step is its own inverse
// modulo 8). One indexed load then delivers eight logical signs.
static __attribute__((noinline, aligned(64))) bool spc_planes(unsigned n, unsigned step, const int8_t *q,
                                                             uint8_t *m, Gate &gate) {
    const unsigned plane = n / 8;
    const int shift = first_set32(plane);
#if defined(__AVX512BW__)
    constexpr int width = 64;
#elif defined(__AVX2__)
    constexpr int width = 32;
#else
    constexpr int width = 16;
#endif
    using V = int8_t __attribute__((vector_size(width)));
    using U = uint8_t __attribute__((vector_size(width)));
#if defined(__ARM_NEON)
    alignas(64) uint8_t signs[8192];
    int8_t lane[width];
#else
    alignas(64) uint8_t signs[8192 + width];
    auto *lane = reinterpret_cast<int8_t *>(signs + plane);
#endif
    uint64_t sum = 0;
    for (unsigned i = 0; i < plane; i += width) {
        U packed{};
        for (int t = 0; t < 8; ++t) {
            V v;
            memcpy(&v, q + i + ((step * t) & 7) * plane, width);
            uint8_t bit = uint8_t(1u << t);
            packed |= U(v < 0) & bit;
        }
        __builtin_memcpy(signs + i, &packed, width);
    }
    for (unsigned a = 0; a < plane; a += width) {
#if defined(__ARM_NEON)
        for (unsigned l = 0; l < width; ++l)
            lane[l] = int8_t(signs[(step * (a + l)) & (plane - 1)]);
        // Rotate all sixteen lanes, then transpose two 8x8 bit matrices.
        const uint16x8_t index = {0, 1, 2, 3, 4, 5, 6, 7};
        auto carry = [&](unsigned base) {
            auto pos = vmulq_n_u16(vaddq_u16(index, vdupq_n_u16(uint16_t(base))), uint16_t(step));
            return vmovn_u16(vshlq_u16(pos, vdupq_n_s16(int16_t(-shift))));
        };
        auto count = vmulq_u8(vcombine_u8(carry(a), carry(a + 8)), vdupq_n_u8(uint8_t(-step)));
        auto left = vreinterpretq_s8_u8(vandq_u8(count, vdupq_n_u8(7)));
        auto bytes = vreinterpretq_u8_s8(vld1q_s8(lane));
        auto x = vreinterpretq_u64_u8(vorrq_u8(vshlq_u8(bytes, left),
                                               vshlq_u8(bytes, vsubq_s8(left, vdupq_n_s8(8)))));
        auto swap = [&]<int shift>(uint64_t mask) {
            auto t = vandq_u64(veorq_u64(x, vshrq_n_u64(x, shift)), vdupq_n_u64(mask));
            x = veorq_u64(x, veorq_u64(t, vshlq_n_u64(t, shift)));
        };
        swap.template operator()<7>(0x00aa00aa00aa00aaULL);
        swap.template operator()<14>(0x0000cccc0000ccccULL);
        swap.template operator()<28>(0x00000000f0f0f0f0ULL);
        auto rows = vreinterpretq_u8_u64(x);
        auto pairs = vzip1q_u8(rows, vextq_u8(rows, rows, 8));
        sum ^= vgetq_lane_u64(x, 0) ^ vgetq_lane_u64(x, 1);
        for (int t = 0; t < 8; ++t)
            memcpy(m + (a + t * plane) / 8, reinterpret_cast<const uint8_t *>(&pairs) + 2 * t, 2);
#else
        for (unsigned l = 0; l < width; ++l) {
            unsigned j = step * (a + l), turn = (step * (j >> shift)) & 7;
            unsigned v = signs[j & (plane - 1)];
            lane[l] = int8_t((v >> turn) | (v << (8 - turn)));
        }
        U u;
        memcpy(&u, lane, width);
        for (int t = 7; t >= 0; --t) {
            auto *dst = m + (a + t * plane) / 8;
#if defined(__AVX512BW__)
            uint64_t mask = _mm512_movepi8_mask((__m512i)u);
#elif defined(__AVX2__)
            uint32_t mask = _mm256_movemask_epi8((__m256i)u);
#elif defined(__wasm_simd128__)
            uint16_t mask = wasm_i8x16_bitmask((v128_t)u);
#else
            uint16_t mask = _mm_movemask_epi8((__m128i)u);
#endif
            memcpy(dst, &mask, sizeof(mask));
            sum ^= mask;
            u += u;
        }
#endif
    }
    if (__builtin_parityll(sum)) {
        // The minimum key breaks ties by logical position, including
        // ties between clipped -128 and magnitude 127.
        // Each step doubles the number of correct low bits, starting
        // with three. Only the low log2(n) bits are needed.
        unsigned inverse = step;
        for (int i = 0; i < 3; ++i)
            inverse *= 2 - step * inverse;
        unsigned best = 127u << 16;
        for (unsigned j = 0; j < n; j += width) {
#if defined(__AVX512BW__)
            auto mag = _mm512_abs_epi8(_mm512_loadu_si512(q + j));
            uint64_t bits = _mm512_cmple_epu8_mask(mag, _mm512_set1_epi8(int8_t(best >> 16)));
            for (; bits; bits &= bits - 1) {
                unsigned i = j + first_set64(bits);
#else
#if defined(__ARM_NEON)
            if (vminvq_u8(vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(q + j)))) > (best >> 16))
                continue;
#endif
            for (unsigned i = j; i < j + width; ++i) {
#endif
                unsigned cost = unsigned(std::abs(int(q[i])));
                unsigned key = (cost << 16) | ((inverse * i) & (n - 1));
                if (key < best)
                    best = key;
            }
        }
        int pos = best & 65535;
        m[pos / 8] ^= 1 << (pos & 7);
    }
    m[plane - 1] &= 127;
    return gate.offer(m);
}
#endif

// Wagner decoding. Order valid subsets of the seven least reliable
// unconstrained symbols by disagreement cost, then by subset index.
static __attribute__((noinline)) bool spc(int n, Channel y, uint8_t *m, Gate &gate, bool greedy) {

    int begin = 0, stride = wire::formula::stride(n);
#if BOBCAT_MAX_BLOCK > 256 && (defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__))
    if (n >= 4096 && !(n & (n - 1)) && y.soft && !greedy && !gate.opts.known_mask) {
        if (spc_planes(n, stride, y.soft, m, gate))
            return true;
        begin = 1; // The first proposal was already rejected.
    }
#endif
    int k = n - 1;

    int pos[7], cost[7], used = 0, sum = 0;
    assert(n > 32 && n <= 65536);
    memset(m, 0, (k + 7) / 8);
    for (int i = 0, j = 0; i < n; ++i) {
        int q = y[j], v = q < 0;
        j += stride;
        if (j >= n)
            j -= n;
        if (!q && greedy)
            return false;
        if (i < k && gate.opts.known_mask && wire::formula::bit_bytes(gate.opts.known_mask, i)) {
            int fixed = wire::formula::bit_bytes(gate.opts.known_bits, i);
            if (greedy && fixed != v)
                return false;
            v = fixed;
        } else {
            int d = std::abs(q), at = used;
            while (at && cost[at - 1] > d) {
                if (at < 7) {
                    cost[at] = cost[at - 1];
                    pos[at] = pos[at - 1];
                }
                --at;
            }
            if (at < 7) {
                pos[at] = i;
                cost[at] = d;
                used = smaller(7, used + 1);
            }
        }
        sum ^= v;
        if (i < k)
            wire::formula::set_bit_bytes(m, i, v);
    }
    if (greedy)
        return !sum && gate.offer(m);
    int scores[64], count = 0;
    for (int mask = 0; mask < (1 << used); ++mask) {
        if (__builtin_parity(mask) != sum)
            continue;
        int score = mask;
        for (int j = 0; j < used; ++j)
            if (mask >> j & 1)
                score += 128 * cost[j];
        int a = count++;
        while (a && scores[a - 1] > score) {
            scores[a] = scores[a - 1];
            --a;
        }
        scores[a] = score;
    }
    for (int i = begin; i < count; i++) {
        auto change = [&]() {
            for (int j = 0; j < used; ++j)
                if ((scores[i] >> j & 1) && pos[j] < k)
                    m[pos[j] / 8] ^= 1 << (pos[j] % 8);
        };
        change();
        if (gate.offer(m))
            return true;
        change();
    }
    return false;
}

#if BOBCAT_ENABLE_REGIME_TBCC
// Common fixed frames share only the geometry and inverse needed by
// hard decisions. Build branch labels after this path fails.
template <int N, int K> struct RingPreset {
    int v, s, mask, n, k, t, r, m, g[4], stride, period, anchor, poly, rotation;
    uint16_t location[K + 4], seam[N];
    uint8_t col[K + 4];
};
template <int N, int K> static __attribute__((noinline)) void setup_ring(tbcc::Compact &w) {
    static constexpr auto preset = [] {
        tbcc::Compact c{};
        c.init(N, K, false);
        RingPreset<N, K> p{c.v, c.s, c.mask, c.n, c.k, c.t, c.r, c.m,
                           {c.g[0], c.g[1], c.g[2], c.g[3]},
                           c.stride, c.period, c.anchor, c.poly, c.rotation, {}, {}, {}};
        for (int i = 0; i < c.t; ++i) {
            p.location[i] = c.location[i];
            p.col[i] = c.col[i];
        }
        for (int i = 0; i < N; ++i)
            p.seam[i] = c.seam[i];
        return p;
    }();
    __builtin_memset(static_cast<void *>(&w), 0, sizeof w);
    __builtin_memcpy(&w.v, &preset.v, 18 * sizeof(int));
    __builtin_memcpy(w.location, preset.location, sizeof preset.location);
    __builtin_memcpy(w.seam, preset.seam, sizeof preset.seam);
    __builtin_memcpy(w.col, preset.col, sizeof preset.col);
}

static __attribute__((noinline)) bool search_tbcc(int n, int k, const int8_t *q, uint8_t *arena, Gate &gate,
                                                  bool low, bool greedy, const uint8_t *cache) {
    tbcc::Compact w;
    if (cache)
        __builtin_memcpy(&w, cache, sizeof w);
    else if (n == 224 && k == 104)
        setup_ring<224, 104>(w);
    else if (n == 224 && k == 142)
        setup_ring<224, 142>(w);
    else if (n == 224 && k == 168)
        setup_ring<224, 168>(w);
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK >= 512
    else if (n == 512 && k == 256)
        setup_ring<512, 256>(w);
#endif
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK >= 640
    else if (n == 640 && k == 320)
        setup_ring<640, 320>(w);
#endif
    else
        w.init(n, k, false);
    tbcc::Check ck{w.k, Gate::check, &gate};
    const bool verified = gate.opts.verify_cb != nullptr;
    if (!verified && !greedy)
        gate.stage = gate.opts.effort;
    if (low)
        gate.diag.effort_used = gate.stage;
    if (tbcc::greedy(w, ck, q))
        return true;
    if (greedy)
        return false;
    if (w.scale_repeats() && w.k <= 32 && gate.opts.known_mask) {
        for (int i = 0; i < k; ++i)
            if (tbcc::bit(gate.opts.known_mask, i)) {
                ck.pinned |= 1u << i;
                ck.values |= unsigned(tbcc::bit(gate.opts.known_bits, i)) << i;
            }
    }
    if (w.scale_repeats() && w.k > 12 && w.k <= 16) {
        if (!cache)
            w.init_labels();
        ck.policy = verified ? tbcc::Policy::Verify : tbcc::Policy::Best;
        gate.stage = gate.opts.effort;
        ck.reset();
        return tbcc::tiny(w, ck, q, arena, gate.opts.effort);
    }
    if ((low || w.parity_list()) && gate.cap > 1 && verified && w.k > 12 && w.n - w.k > tbcc::tight &&
        tbcc::mild(w, ck, q, arena, cache != nullptr))
        return true;
    if (w.parity_list())
        reinterpret_cast<tbcc::Osd *>(arena)->prepare(w, q, gate.opts.effort);
    else if (!cache)
        w.init_labels();
    ck.policy = verified ? tbcc::Policy::Verify : tbcc::Policy::Best;
    if (!verified && gate.opts.known_mask)
        for (int j = 0; j < k; ++j)
            if (wire::formula::bit_bytes(gate.opts.known_mask, j)) {
                ck.policy = tbcc::Policy::Masked;
                break;
            }
    if (w.scale_repeats() && w.k > 16) {
        int peak = 0;
        for (int i = 0; i < w.t; ++i)
            peak = bounded_max(peak, w.at(i, q).mag);
        w.peak = peak;
    }
    using Solver = tbcc::compact::Solver;
    static_assert(Solver::Bytes + 64 * 64 <= BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES);
    const bool reuse = verified && low && n > 512 && k > 32 && k <= 512 && !w.parity_list() && w.v == 12 &&
                       gate.opts.effort == BOBCAT_EFFORT_DEEP;
    Solver::Deferred deferred{reuse ? arena + Solver::Bytes : nullptr};
    // A callback can reject an early proposal and escalate. Without one,
    // search at the requested effort first. Only if no proposal qualifies,
    // try the remaining lower tiers in their usual order.
    for (int pass = 0; pass <= int(gate.opts.effort); ++pass) {
        const int e = verified ? pass : pass == 0 ? int(gate.opts.effort) : pass - 1;
        if (verified)
            gate.stage = static_cast<bobcat_effort_t>(e);
        if (low)
            gate.diag.effort_used = gate.stage;
        ck.reset();
        if (reuse && e == 0) {
            if (tbcc::compact::begin_deferred(w, ck, q, arena, deferred))
                return true;
            continue;
        }
        if (reuse && e == 3) {
            for (int j = 0; j < deferred.count; ++j)
                if (gate.offer(deferred.data + j * ((k + 7) / 8)))
                    return true;
            break;
        }
        if (tbcc::decode(w, q, e, arena, ck, low))
            return true;
    }
    return false;
}
#endif

#if BOBCAT_ENABLE_REGIME_TBCC
#if BOBCAT_MAX_BLOCK > 640
#include "fec_tbcc_long.inl"
static __attribute__((noinline)) void long_trellis(int n, int k, Channel y, uint8_t *arena, Gate &gate,
                                                   bool low, bool greedy, const uint8_t *cache) {
    tbcc::extended::Plan w;
    if (cache)
        memcpy(&w, cache, sizeof w);
    else
        assert(w.configure(n, k));
    int8_t q[2048];
    for (int i = 0; i < n; ++i) {
        q[i] = y[i];
        if (greedy && !q[i])
            return;
    }
    uint8_t msg[32];
    if (w.t > w.v && w.clean(q, arena, msg) && gate.offer(msg))
        return;
    int pinned = 0, values = 0;
    if (k <= 16 && gate.opts.known_mask) {
        for (int i = 0; i < k; ++i) {
            pinned |= tbcc::bit(gate.opts.known_mask, i) << i;
            values |= tbcc::bit(gate.opts.known_bits, i) << i;
        }
    }
    if (greedy) {
        if (w.t <= w.v) {
            for (int x = 0; x < (1 << k); ++x) {
                msg[0] = uint8_t(x);
                w.send(msg, arena);
                int j = 0;
                while (j < n && tbcc::bit(arena, j) == (q[j] < 0))
                    ++j;
                if (j == n) {
                    gate.offer(msg);
                    return;
                }
            }
        }
        return;
    }
    auto submit = [](const uint8_t *m, void *ctx) { return static_cast<Gate *>(ctx)->offer(m); };
    if (low) {
        gate.stage = static_cast<bobcat_effort_t>(gate.first_effort());
        tbcc::extended::decode(w, q, int(tbcc::LOW_RAM_32K), arena, 32768, msg, submit, &gate, pinned,
                               values, int(gate.opts.effort), gate.opts.verify_cb ? &gate.stage : nullptr);
        return;
    }
    for (int e = gate.first_effort(); e <= int(gate.opts.effort); e++) {
        gate.stage = static_cast<bobcat_effort_t>(e);
        if (tbcc::extended::decode(w, q, e, arena, 524288, msg, submit, &gate, pinned, values, e) ||
            k <= 16)
            return;
    }
}
#endif
template <int capacity>
static __attribute__((noinline)) bool medium(int n, int k, Channel y, uint8_t *arena, Gate &gate, bool low,
                                             bool greedy, const uint8_t *cache) {
    assert(n <= capacity);
    alignas(64) int8_t q[capacity];
    if (greedy)
        gate.diag.effort_used = gate.stage;
    int i = 0;
#if BOBCAT_ENABLE_REGIME_TBCC && (defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__))
    if constexpr (capacity == tbcc::max_bits) {
        // A true comparison gives -1 in the matching byte. Subtract it
        // to map -128 to -127 and leave all other levels unchanged.
        if (y.soft && !y.repeat && !greedy) {
            using Samples = int8_t __attribute__((vector_size(16)));
            for (; i + 16 <= n; i += 16) {
                Samples x;
                __builtin_memcpy(&x, y.soft + i, sizeof x);
                x -= (x == -128);
                __builtin_memcpy(q + i, &x, sizeof x);
            }
        }
    }
#endif
    for(;i<n;++i) {
        q[i]=y[i];
        if(greedy && !q[i]) return false;
    }
    return search_tbcc(n,k,q,arena,gate,low,greedy,cache);
}
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_block.inl"
#endif

static __attribute__((noinline)) bobcat_status_t search_frame(
    int n, int k, const int8_t *llr, const uint8_t *hard, uint8_t *arena, Gate &gate,
    [[maybe_unused]] const uint8_t *cache) noexcept {
    const auto &opts = gate.opts;
    auto &diag = gate.diag;
    [[maybe_unused]] bool greedy = opts.flags & BOBCAT_FLAG_GREEDY_ONLY,
                          low = opts.flags & BOBCAT_FLAG_LOW_RAM_32K;
    Channel y{llr, hard};
    bool pinned = opts.known_mask && !greedy;
    for (int j = 0; pinned && j < k; ++j)
        pinned = wire::formula::bit_bytes(opts.known_mask, j);
    if (pinned) {
        memcpy(arena, opts.known_bits, (k + 7) / 8);
        if (k % 8)
            arena[k / 8] &= (1 << (k % 8)) - 1;
        gate.offer(arena);
    } else if (k == n - 1)
        spc(n, y, arena, gate, greedy);
#if BOBCAT_ENABLE_REGIME_TBCC
    else if (n <= tbcc::max_bits)
        medium<tbcc::max_bits>(n, k, y, arena, gate, low, greedy, cache);
#if BOBCAT_MAX_BLOCK > 640
    else if (extended_trellis(n,k))
        long_trellis(n,k,y,arena,gate,low,greedy,cache);
#endif
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (n == 2048 && k == 1024)
        ldpc::decode_half_z64(y, arena, gate, greedy, cache);
    else if(auto family=block::select(n,k);family!=block::Family::general)
        block::decode(family,n,k,y,arena,gate,low,greedy);
    else if (const auto *profile = native_ldpc::find(n, k))
        native_search::decode(*profile, y, arena, gate, low, greedy);
    else if (ldpc::tight(n, k))
        ldpc::high::decode(n, k, y, arena, gate, low, greedy);
    else if (low && !greedy && !opts.known_mask && n == 8192 && k == 4096)
        native_search::low8192(y, arena, gate);
    else if (int i = ldpc::profile_index(n, k); i >= 0)
        ldpc::decode(n, k, y, arena, gate, low, greedy, i, cache);
    else if (ldpc::rates::Folded::use(n, k))
        ldpc::rates::folded(n, k, y, arena, gate, low, greedy);
    else if (auto m = ldpc::rates::select(n, k); m.base)
        ldpc::rates::decode(m, n, k, y, arena, gate, low, greedy, cache);
    else
        ldpc::decode_partition(n, k, y, arena, gate, low, greedy, cache);
#endif
    if (gate.accepted)
        return BOBCAT_OK;
    if (diag.verify_calls >= gate.cap && opts.max_verify_calls <= gate.cap) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    return opts.verify_cb ? BOBCAT_ERR_REJECTED_UNVERIFIED : BOBCAT_ERR_UNCORRECTABLE;
}


template <size_t N>
static __attribute__((noinline)) bobcat_status_t with_history(
    int n, int k, const int8_t *llr, const uint8_t *hard, const bobcat_decode_opts_t &opts, uint8_t *arena,
    uint8_t *out, bobcat_diag_t &diag, const uint8_t *cache) noexcept {
    Gate::Digest history[N];
    Gate gate(opts, diag, out, k, history);
    return search_frame(n, k, llr, hard, arena, gate, cache);
}

static bobcat_status_t decode_frame(int n, int k, const int8_t *llr, const uint8_t *hard,
                                    const bobcat_decode_opts_t &opts, uint8_t *arena, uint8_t *out,
                                    bobcat_diag_t &diag, [[maybe_unused]] const uint8_t *cache) noexcept {
    // Greedy admits at most one word. Compact rate graphs offer at
    // most the hard slice followed by one word per boundary exchange.
    bool brief = !opts.verify_cb || (opts.flags & BOBCAT_FLAG_GREEDY_ONLY) ||
                 (opts.max_verify_calls && opts.max_verify_calls <= 5);
#if BOBCAT_ENABLE_REGIME_LDPC
    if (!brief && n > 2048 && (opts.flags & BOBCAT_FLAG_LOW_RAM_32K) && !native_ldpc::find(n, k) &&
        !(n == 8192 && k == 4096) && !ldpc::tight(n, k) && ldpc::profile_index(n, k) < 0)
        brief = ldpc::rates::select(n, k).base != nullptr;
#endif
    if (brief)
        return with_history<10>(n, k, llr, hard, opts, arena, out, diag, cache);
    return with_history<64>(n, k, llr, hard, opts, arena, out, diag, cache);
}
