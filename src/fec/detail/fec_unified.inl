#if BOBCAT_ENABLE_REGIME_TBCC
#include "fec_tbcc_wire.hpp"
#include "fec_tbcc.inl"
#endif
#if BOBCAT_ENABLE_REGIME_PLOTKIN
#include "fec_plotkin32_wire.hpp"
#include "fec_plotkin32.inl"
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc_wire.hpp"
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
    Digest prior[64];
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
            auto fingerprint = [&]() {
                Digest h{14695981039346656037ULL, 0x9e3779b97f4a7c15ULL};
                for (int i = 0; i < bytes; i++) {
                    h.a = (h.a ^ msg[i]) * 1099511628211ULL;
                    h.b = (h.b + msg[i]) * 0xbf58476d1ce4e5b9ULL;
                }
                return h;
            };
            const unsigned seen = diag.verify_calls;
            Digest h{};
            if (seen) {
                h = fingerprint();
                for (unsigned i = 0; i < seen; i++)
                    if (prior[i].a == h.a && prior[i].b == h.b)
                        return false;
            }
            ++diag.verify_calls;
            if (!opts.verify_cb(msg, k, opts.verify_ctx)) {
                prior[seen] = seen ? h : fingerprint();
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
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc.inl"
#endif

// Wagner decoding. Order valid subsets of the seven least reliable
// unconstrained symbols by disagreement cost, then by subset index.
static bool spc(int n, Channel y, uint8_t *m, Gate &gate, bool greedy) {

    int k = n - 1, stride = wire::formula::stride(n);

    int pos[7], cost[7], used = 0, sum = 0;
    assert(n > 32 && n <= 65536);
    memset(m, 0, (k + 7) / 8);
    for (int i = 0; i < n; ++i) {
        int j = int(uint64_t(i) * stride % n);
        int q = y[j], v = q < 0;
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
    for (int i = 0; i < count; i++) {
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
template <int N, int K> static void setup_ring(tbcc::Compact &w) {
    static constexpr auto geometry = [] {
        tbcc::Compact c{};
        c.init(N, K, false);
        return c;
    }();
    __builtin_memcpy(&w, &geometry, sizeof w);
}

static __attribute__((noinline)) bool search_tbcc(int n, int k, const int8_t *q, uint8_t *arena, Gate &gate,
                                                  bool low, bool greedy, const uint8_t *cache) {
    uint8_t candidate[80];
    tbcc::Compact w;
    if (cache)
        __builtin_memcpy(&w, cache, sizeof w);
    else if (n == 224 && k == 104)
        setup_ring<224, 104>(w);
    else if (n == 224 && k == 142)
        setup_ring<224, 142>(w);
    else if (n == 224 && k == 168)
        setup_ring<224, 168>(w);
    else if (n == 512 && k == 256)
        setup_ring<512, 256>(w);
    else if (n == 640 && k == 320)
        setup_ring<640, 320>(w);
    else
        w.init(n, k, false);
    tbcc::Stats st{};
    tbcc::Check ck{w.k, Gate::check, &gate, st, candidate, {}, 0, -1};
    if (low)
        gate.diag.effort_used = gate.stage;
    if (tbcc::greedy(w, ck, q))
        return true;
    if (greedy)
        return false;
    if (low && gate.cap > 1 && gate.opts.verify_cb && w.k > 12 && w.n - w.k > tbcc::tight &&
        tbcc::mild(w, ck, q, arena))
        return true;
    if (!cache)
        w.init_labels();
    using Solver = tbcc::compact::Solver;
    static_assert(Solver::Bytes + 64 * 64 <= BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES);
    const bool reuse = low && n > 512 && k > 12 && k <= 512 && n - k > tbcc::tight && w.v == 12 &&
                       gate.opts.effort == BOBCAT_EFFORT_DEEP;
    Solver::Deferred deferred{reuse ? arena + Solver::Bytes : nullptr};
    for (int e = 0; e <= int(gate.opts.effort); ++e) {
        gate.stage = static_cast<bobcat_effort_t>(e);
        if (low)
            gate.diag.effort_used = gate.stage;
        if (reuse && e == 0) {
            tbcc::Stats first{};
            tbcc::Check check{w.k, Gate::check, &gate, first, candidate, {}, 0, -1};
            if (tbcc::compact::begin_deferred(w, check, q, arena, deferred))
                return true;
            continue;
        }
        if (reuse && e == 3) {
            for (int j = 0; j < deferred.count; ++j)
                if (gate.offer(deferred.data + j * ((k + 7) / 8)))
                    return true;
            break;
        }
        if (tbcc::decode(w, q, e, arena, Gate::check, &gate, candidate, low))
            return true;
    }
    return false;
}
#endif

#if BOBCAT_ENABLE_REGIME_PLOTKIN
// A folded leaf must lie in its dimension-d component code. Apply the
// projection residual to the observed signs and to each missing column.
// Reduce equations as they arrive, retaining at most one row per pivot.
static __attribute__((noinline)) PLT_SCALAR_AVX2 bool complete_burst(const plotkin_wire::Plan &w,
                                                                     const int8_t *q, uint8_t *arena,
                                                                     Gate &gate, bool low, int cutoff) {
    using namespace plotkin_wire;
    int holes = 0;
    for (int i = 0; i < w.n; ++i)
        holes += std::abs(int(q[i])) <= cutoff;
    if (holes < 7 || holes > w.n - w.k)
        return false;
    const int stride = (holes + 64) / 64;
    const int size = low ? 32768 : 524288;
    if ((holes + 2) * stride * 8 + 2 * holes > size)
        return false;
    auto matrix = reinterpret_cast<uint64_t *>(arena);
    auto row = matrix + holes * stride, solution = row + stride;
    auto pos = reinterpret_cast<uint16_t *>(solution + stride);
    __builtin_memset(matrix, 0, holes * stride * 8);
    W signs[64]{};
    int start[65]{}, full = w.n / 32;
    uint8_t hard[256], msg[256];
    Channel{q, nullptr}.pack(0, w.n, hard);
    int end = 0;
    for (int i = 0; i < w.n; ++i) {
        if (!(i % 32))
            start[i / 32] = end;
        int j = i / 32 == full ? w.pos[i % 32] : i % 32;
        if (std::abs(int(q[i])) <= cutoff) {
            pos[end++] = i;
            continue;
        }
        if (q[i] < 0)
            signs[i / 32] |= 1u << j;
    }
    int rank = 0;
    int leaves = (w.n + 31) / 32;
    start[leaves] = end;
    fold(signs, w.blocks);
    for (int l = 0; l < leaves && rank < holes; l++) {
        int d = w.dim[l];
        if (d == 32)
            continue;
        W used = ~0u;
        if (l == full) {
            used = 0;
            for (int i = 0; i < w.n % 32; i++)
                used |= 1u << w.pos[i];
        }
        auto residual = [&](W x) {
            if (!d)
                return x & used;
            W v = l == full ? w.partial.solve(x) : extract(d, x);
            return (x ^ form(rows(d), v & mask(d))) & used;
        };
        W target = residual(signs[l]), check[32]{}, active = target;
        for (W a = used; a; a &= a - 1) {
            int b = first_set32(a);
            W y = residual(1u << b);
            active |= y;
            for (; y; y &= y - 1)
                check[first_set32(y)] |= 1u << b;
        }
        for (; active && rank < holes; active &= active - 1) {
            int b = first_set32(active);
            __builtin_memset(row, 0, 8 * stride);
            row[holes / 64] = uint64_t((target >> b) & 1) << (holes % 64);
            for (int a = l;; a = (a - 1) & l) {
                int first = start[a], end = start[a + 1];
                if (first < end) {
                    W packed = 0;
                    for (int i = first; i < end; i++) {
                        int j = a == full ? w.pos[pos[i] % 32] : pos[i] % 32;
                        packed |= ((check[b] >> j) & 1u) << (i - first);
                    }
                    row[first / 64] |= uint64_t(packed) << (first % 64);
                    if (first / 64 != (end - 1) / 64)
                        row[first / 64 + 1] |= packed >> (64 - first % 64);
                }
                if (!a)
                    break;
            }
            for (int j = 0; j < stride;) {
                if (!row[j]) {
                    ++j;
                    continue;
                }
                int p = j * 64 + first_set64(row[j]);
                if (p == holes)
                    return false;
                auto pivot = matrix + p * stride;
                if (!pivot[j]) {
                    __builtin_memcpy(pivot + j, row + j, 8 * (stride - j));
                    ++rank;
                    break;
                }
                // The leading word determines the next pivot. Keep the
                // trailing XORs independent of its load-to-use dependency.
                const auto next = row[j] ^ pivot[j];
                for (int i = j + 1; i < stride; i++)
                    row[i] ^= pivot[i];
                row[j] = next;
            }
        }
    }
    int free_count = 0;
    for (int i = 0; i < holes; i++)
        free_count += !matrix[i * stride + i / 64];
    if (free_count > 4)
        return false;
    for (int f = 0; f < (1 << free_count); ++f) {
        __builtin_memset(solution, 0, 8 * stride);
        solution[holes / 64] = uint64_t(1) << (holes % 64);
        int a = f;
        for (int i = holes - 1; i >= 0; i--) {
            auto pivot = matrix + i * stride;
            int bit;
            if (!pivot[i / 64]) {
                bit = a & 1;
                a >>= 1;
            } else {
                uint64_t v = 0;
                for (int j = i / 64; j < stride; j++)
                    v ^= solution[j] & pivot[j];
                bit = __builtin_parityll(v);
            }
            solution[i / 64] |= uint64_t(bit) << (i % 64);
            wire::formula::set_bit_bytes(hard, pos[i], bit);
        }
        if (recover(w, hard, msg) && gate.offer(msg))
            return true;
    }
    return false;
}

// A short cluster of low-confidence symbols can be treated as erasures.
// Project the hard slice and each erased coordinate into the syndrome
// space. Row reduction yields a particular solution and its free basis.
static __attribute__((noinline)) PLT_SCALAR_AVX2 bool erasures(const plotkin_wire::Plan &w, const int8_t *q,
                                                               Gate &gate) {
    int pos[6], count = 0, maxq = 0;
    for (int i = 0; i < w.n; i++)
        maxq = bounded_max(maxq, std::abs(int(q[i])));
    for (int i = 0; i < w.n; i++)
        if (2 * std::abs(int(q[i])) <= maxq) {
            if (count == 6)
                return false;
            pos[count++] = i;
        }
    if (!count)
        return false;
    uint8_t hard[256], u[256], residual[7][256];
    Channel{q, nullptr}.pack(0, w.n, hard);
    int nb = (w.n + 7) / 8;
    for (int j = 0; j <= count; j++) {
        uint8_t unit[256]{};
        if (j == count)
            __builtin_memcpy(unit, hard, nb);
        else
            unit[pos[j] / 8] = 1 << (pos[j] % 8);
        recover(w, unit, u);
        encode(w, u, residual[j]);
        for (int a = 0; a < nb; a++)
            residual[j][a] ^= unit[a];
    }
    int rows[6]{};
    for (int i = 0; i < w.n; i++) {
        int r = 0;
        for (int j = 0; j <= count; j++)
            r |= wire::formula::bit_bytes(residual[j], i) << j;
        for (int j = 0; j < count; j++)
            if (r & (1 << j)) {
                if (!rows[j]) {
                    rows[j] = r;
                    r = 0;
                    break;
                }
                r ^= rows[j];
            }
        if (r)
            return false;
    }
    int free_count = 0;
    for (int i = 0; i < count; i++)
        free_count += !rows[i];
    for (int f = 0; f < (1 << free_count); f++) {
        int solution = 1 << count, at = 0;
        for (int i = count - 1; i >= 0; i--) {
            int bit = rows[i] ? __builtin_parity(rows[i] & solution) : ((f >> at++) & 1);
            solution |= bit << i;
        }
        uint8_t word[256];
        __builtin_memcpy(word, hard, nb);
        for (int i = 0; i < count; i++)
            if (solution >> i & 1)
                word[pos[i] / 8] ^= 1 << (pos[i] % 8);
        if (recover(w, word, u) && gate.offer(u))
            return true;
    }
    return false;
}

static __attribute__((noinline)) PLT_SCALAR_AVX2 bool search_plotkin(int n, int k, const int8_t *q,
                                                                     uint8_t *arena, Gate &gate, bool low,
                                                                     bool greedy, const uint8_t *cache) {
    uint8_t candidate[256];
    plotkin_wire::Plan w;
    if (cache)
        __builtin_memcpy(&w, cache, sizeof w);
    else if (!make(w, n, k))
        return false;
    if (plotkin_wire::greedy(w, q, candidate) && gate.offer(candidate))
        return true;
    if (greedy)
        return false;
    // When the full codebook fits within the maximum callback budget,
    // rank every message by its weighted distance to the hard slice.
    if (k <= 6) {
        int scores[64];
        for (int u = 0; u < (1 << k); ++u) {
            uint8_t msg = uint8_t(u), word[256];
            encode(w, &msg, word);
            int score = u;
            for (int j = 0; j < n; ++j)
                if ((q[j] < 0) != bool(wire::formula::bit_bytes(word, j)))
                    score += 64 * std::abs(int(q[j]));
            int at = u;
            while (at > 0 && scores[at - 1] > score) {
                scores[at] = scores[at - 1];
                --at;
            }
            scores[at] = score;
        }
        for (int i = 0; i < (1 << k); ++i) {
            uint8_t msg = scores[i] & 63;
            if (gate.offer(&msg))
                return true;
        }
        return false;
    }
    int zeros = 0, weak = 0, magnitude = 0, cluster = 0, run = 0;
    for (int i = 0; i < n; i++) {
        int m = std::abs(bounded_max(-127, int(q[i])));
        zeros += m == 0;
        weak += m <= 3;
        magnitude += m;
        run = m ? 0 : run + 1;
        cluster = bounded_max(cluster, run);
    }
    // Sparse quantization zeros in a noisy word rarely define a consistent
    // linear system. Check dense gaps and cleanly separated erasures first.
    if (zeros >= 7 && (zeros * 16 >= n || cluster >= 4 || weak == zeros)) {
        if (weak > zeros && weak <= n - k && complete_burst(w, q, arena, gate, low, 3))
            return true;
        if (complete_burst(w, q, arena, gate, low, 0))
            return true;
    }
    if (erasures(w, q, gate))
        return true;
    plt::SubcodeCatalog catalog;
    catalog.init();
    plt::PltCompiledPlan plan;
    plan.init(w, catalog);
    for (int e = 0; e <= int(gate.opts.effort); ++e) {
        gate.stage = static_cast<bobcat_effort_t>(e);

        constexpr unsigned ceilings[] = {8, 20, 40, 64};
        gate.ceiling = low ? 64 : ceilings[e];
        if (gate.diag.verify_calls >= gate.ceiling)
            continue;
        plt::PltLayoutInfo layout;
        auto cfg = plt::profile(plan, low ? 4 : e, plt::kernels::kApi, layout);
        cfg.stage0_sc = cfg.stage0_sc && magnitude * 16 >= n * cfg.stage0_min_mean;
        plt::PltVerifyState state;
        state.k_bits = k;
        state.fn = Gate::check;
        state.opaque = &gate;
        if (plt::kernels::kApi.decode(plan, cfg, q, arena, state)) {
            if (gate.accepted || gate.diag.verify_calls >= gate.cap)
                return true;
        }
        if (low)
            break;
    }
    return false;
}

#endif
#if BOBCAT_ENABLE_REGIME_TBCC || BOBCAT_ENABLE_REGIME_PLOTKIN
static __attribute__((noinline)) bool medium(int n, int k, Channel y, uint8_t *arena, Gate &gate, bool low,
                                             bool greedy, const uint8_t *cache) {
    alignas(64) int8_t q[2048];
    if (greedy)
        gate.diag.effort_used = gate.stage;
    for (int i = 0; i < n; ++i) {
        q[i] = y[i];
        if (greedy && !q[i])
            return false;
    }
#if BOBCAT_ENABLE_REGIME_TBCC
    if (n <= 640)
        return search_tbcc(n, k, q, arena, gate, low, greedy, cache);
#endif
#if BOBCAT_ENABLE_REGIME_PLOTKIN
    return search_plotkin(n, k, q, arena, gate, low, greedy, cache);
#else
    return false;
#endif
}
#endif

static bobcat_status_t decode_frame(int n, int k, const int8_t *llr, const uint8_t *hard,
                                    const bobcat_decode_opts_t &opts, uint8_t *arena, uint8_t *out,
                                    bobcat_diag_t &diag, [[maybe_unused]] const uint8_t *cache) noexcept {
    Gate gate{opts,
              diag,
              out,
              k,
              opts.max_verify_calls ? smaller(opts.max_verify_calls, 64u) : 64u,
              BOBCAT_EFFORT_ULTRA_FAST,
              false,
              64,
              {}};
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
#if BOBCAT_ENABLE_REGIME_TBCC || BOBCAT_ENABLE_REGIME_PLOTKIN
    else if (n <= 2048)
        medium(n, k, y, arena, gate, low, greedy, cache);
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (int i = ldpc::profile_index(n, k); i >= 0)
        ldpc::decode(n, k, y, arena, gate, low, greedy, i, cache);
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
