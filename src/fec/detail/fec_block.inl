// SPDX-License-Identifier: BSD-3-Clause
namespace block {
#include "half/decoder.hpp"
#include "half/erasures.hpp"
#include "rate/verified.hpp"
#include "thin/decoder.hpp"
namespace dense {
template <int> struct Profile;
#include "thin/profiles.inc"
constexpr Config schedules[] = {Profile<0>::cfg, Profile<1>::cfg, Profile<2>::cfg,
                                Profile<3>::cfg, Profile<4>::cfg, Profile<5>::cfg,
                                Profile<6>::cfg, Profile<1>::cfg, Profile<1>::cfg};
} // namespace dense

// A successful callback also stops a local search on exhaustion. Its local
// result always goes to a private buffer. Only Gate::offer publishes bytes.
inline bool submit(const uint8_t *msg, void *context) {
    return static_cast<Gate *>(context)->offer(msg);
}
inline int budget(const Gate &g) {
    return g.opts.verify_cb ? int(g.cap) : 1;
}
#if defined(__GNUC__) && !defined(__clang__)
template <int W>
static __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-sra"))) void
short_parity(int index, const int8_t *q, uint8_t *arena, Gate &g, bool low, uint8_t *out) {
#else
template <int W>
static __attribute__((noinline)) void short_parity(int index, const int8_t *q, uint8_t *arena, Gate &g,
                                                   bool low, uint8_t *out) {
#endif
    static_assert(sizeof(dense::Decoder<W>) <= 524288);
    static_assert(sizeof(dense::Compact<W>) <= 32768 - 4096);
    const auto &s = dense::shapes[index];
    for (int i = 0; i < 512; ++i) {
        uint8_t z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z0));
#endif
        out[i] = z0;
    }
    int tier = int(g.opts.effort);
    g.stage = g.opts.verify_cb ? BOBCAT_EFFORT_ULTRA_FAST : g.opts.effort;
    // A single unsatisfied column is unambiguous when the minimum
    // distance is at least three. Keep soft ranking on weak channels.
    int weakest = 127;
    for (int i = 0; i < s.n; ++i)
        weakest = std::min(weakest, dense::mag(q[i]));
    if (weakest >= 32) {
        dense::Code<W> parity{s, s.z != 0, nullptr};
        Channel{q, nullptr}.pack(0, s.n, out);
        auto syn = parity.syndrome(out);
        int match = -1;
        parity.columns([&](int i, auto v) {
            if ((syn ^ v).zero())
                match = match == -1 ? i : -2;
        });
        if (match >= 0) {
            dense::flip(out, match);
            if (g.offer(out))
                return;
        }
    }
    dense::Gate check{budget(g) > 1 ? 64 : 1, s.k(), out,
                      [](const uint8_t *m, int, void *ctx) { return submit(m, ctx); }, &g};
    check.single = g.opts.verify_cb && g.cap == 1 && !g.opts.known_mask;
    if (low && s.z) {
        bool closed = false;
        const int bp_tier = g.opts.verify_cb ? 3 : tier;
        switch (index) {
        case 0:
            closed = dense::compact_bp<0>(q, out, arena, bp_tier);
            break;
        case 2:
            closed = dense::compact_bp<2>(q, out, arena, bp_tier);
            break;
        case 3:
            closed = dense::compact_bp<3>(q, out, arena, bp_tier);
            break;
        case 4:
            closed = dense::compact_bp<4>(q, out, arena, bp_tier);
            break;
        case 5:
            closed = dense::compact_bp<5>(q, out, arena, bp_tier);
            break;
        case 6:
            closed = dense::compact_bp<6>(q, out, arena, bp_tier);
            break;
        default:
            __builtin_trap();
        }
        if (closed) {
            if (g.offer(out))
                return;
        } else {
            auto *work = activate<dense::Compact<W>>(arena);
            auto probe = check;
            probe.cap = std::min(8, check.cap);
            work->decode(s, q, probe, tier, reinterpret_cast<const int8_t *>(arena + 32768 - 4096));
            if (g.accepted || g.diag.verify_calls >= g.cap)
                return;
        }
    }
    if (low || (!s.z && g.opts.verify_cb)) {
        for (int e = g.first_effort(); e <= tier; ++e) {
            g.stage = static_cast<bobcat_effort_t>(e);
            if (low) {
                if (s.z)
                    check.cap = std::min(budget(g), 1 << (2 * e));
                auto *work = activate<dense::Compact<W>>(arena);
                work->decode(s, q, check, e);
            } else {
                auto *work = activate<dense::Decoder<W>>(arena);
                auto code = work->prepare(s);
                auto config = dense::schedules[index];
                const int depth = check.single ? 1 : e;
                config.pairs = config.pairs * (depth + 1) / 4;
                config.triples = config.triples * depth / 3;
                config.four = config.four * depth / 3;
                // Reserve calls for larger projections after a rejection.
                check.cap = std::min(budget(g) > 1 ? 64 : 1, 1 << (2 * e));
                work->decode(code, q, check, config);
            }
            if (g.accepted || g.diag.verify_calls >= g.cap)
                break;
        }
    } else {
        auto *work = activate<dense::Decoder<W>>(arena);
        auto code = work->prepare(s);
        auto config = dense::schedules[index];
        if (!g.opts.verify_cb && tier < 3) {
            config.it = (config.it * (tier + 1) + 3) / 4;
            config.groups = config.groups * tier / 3;
            config.pairs = config.pairs * (tier + 1) / 4;
            config.triples = config.triples * tier / 3;
            config.four = config.four * tier / 3;
        }
        if (g.opts.verify_cb) {
            check.progress = &g.stage;
            check.limit = tier;
        }
        work->decode(code, q, check, config);
    }
}

// Decode shortened and punctured Z64 frames in mother order. Padded
// information bits are fixed to zero and never reach the caller.
static __attribute__((noinline)) void shortened(const half_core::Plan &p, const int8_t *q, uint8_t *arena,
                                                Gate &gate) {
    int8_t mother[2048]{};
    uint8_t mask[128]{}, pins[128]{}, out[128];
    for (int i = 0; i < p.n; ++i)
        mother[half_core::pos(p, permute(i, p.n, p.stride))] = q[i];
    if (gate.opts.known_mask) {
        memcpy(mask, gate.opts.known_mask, ldpc::bytes(p.k));
        memcpy(pins, gate.opts.known_bits, ldpc::bytes(p.k));
    }
    for (int i = p.k; i < 1024; ++i) {
        mask[i / 8] |= 1u << (i % 8);
        pins[i / 8] &= ~(1u << (i % 8));
        mother[i] = 127;
    }
    auto o = gate.opts;
    o.known_mask = mask;
    o.known_bits = pins;
    o.verify_ctx = &gate;
    if (o.verify_cb)
        o.verify_cb = Gate::check;
    bobcat_diag_t diag{};
    Gate::Digest history[64];
    Gate inner(o, diag, out, 1024, history);
    ldpc::decode_half_z64({mother, nullptr}, arena, inner, false, nullptr, true);
    if (gate.accepted)
        gate.diag.effort_used = inner.stage;
    if (!o.verify_cb && inner.accepted) {
        gate.stage = inner.stage;
        gate.offer(out);
    }
}
// Carry the layered state across effort boundaries. Check the first
// converged message at its original tier, even when DEEP was requested.
#if defined(__GNUC__) && !defined(__clang__)
static __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging"))) void
punctured(const half_core::Plan &p, half_core::Work &w, const int8_t *q, uint8_t *arena, Gate &gate,
          half_core::Gate &check, const uint8_t *hard) {
#else
static __attribute__((noinline)) void punctured(const half_core::Plan &p, half_core::Work &w,
                                                const int8_t *q, uint8_t *arena, Gate &gate,
                                                half_core::Gate &check, const uint8_t *hard) {
#endif
    auto &cache = *activate<half::Checkpoint>(arena + sizeof w);
    constexpr int attempts[] = {0, 2, 6, 16};
    static_assert((2 + attempts[3]) * ((16 * half::Checkpoint::lift + 7) / 8) <= sizeof w.seen);
    half_core::channel(p, w, q);
    half_core::reset(p, w, p.layout[0], 35);
    half::Suspicion rank{};
    int done = 0;
    for (int e = 0; e <= int(gate.opts.effort); ++e) {
        gate.stage = static_cast<bobcat_effort_t>(e);
        if (!e && half::close(p, w, check, 28, nullptr))
            return;
        if (e == 1) {
            if (half::close(p, w, check, 36, nullptr))
                return;
            half_core::reset(p, w, p.layout[0], 32);
            for (int i = 0; i < 20; ++i)
                half_core::step(p, w, 0);
            rank.rank(p, w, 3);
            cache.transfer<true>(w);
        }
        for (; done < attempts[e]; ++done) {
            if (done)
                cache.transfer<false>(w);
            rank.setPins(p, w, done, 3, 88, 0);
            if (half::close(p, w, check, 32, nullptr))
                return;
        }
        if (!e && gate.opts.verify_cb && gate.cap > 1 && gate.offer(hard))
            return;
    }
}
#if defined(__GNUC__) && !defined(__clang__)
static __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging"))) void
half_rate(int n, int k, const int8_t *q, uint8_t *arena, Gate &gate, bool low, const uint8_t *hard,
          int erased) {
#else
static __attribute__((noinline)) void half_rate(int n, int k, const int8_t *q, uint8_t *arena, Gate &gate,
                                                bool low, const uint8_t *hard, int erased) {
#endif
    using Work = half_core::Work;
    static_assert(sizeof(Work) <= 32768);
    static_assert(sizeof(Work) + sizeof(half::Extra) <= 524288);
    half_core::Plan p;
    make_half(p, n, k);
    uint8_t out[128];
    if (erased >= n / 10 && erased <= n - k) {
        auto &eq = *activate<half::Erasures>(arena);
        if (eq.solve(p, q, out, 3) && gate.offer(out))
            return;
    }
    if (n > 1920)
        return shortened(p, q, arena, gate);
    half_core::Gate check{gate.opts.verify_cb ? 64 : 1, Gate::check, &gate, out};
    auto &w = *activate<Work>(arena);
    if (p.g.z == half::Checkpoint::lift) {
        punctured(p, w, q, arena, gate, check, hard);
        if (gate.accepted || gate.diag.verify_calls >= gate.cap || gate.opts.effort != BOBCAT_EFFORT_DEEP)
            return;
        if (low) {
            int energy = 0;
            for (int j = 0; j < n; ++j)
                energy += int(q[j]) * q[j];
            if (energy < 1000 * n)
                return;
            using System = half::Projection::System;
            auto &projection = *activate<half::Projection>(arena + sizeof(System));
            uint8_t candidate[2][128], wire[256];
            constexpr int missing = 1 << 30;
            int cost[2] = {missing, missing};
            for (int pass = 0; pass < 2; ++pass) {
                auto &state = *activate<Work>(arena);
                half_core::channel(p, state, q);
                half_core::reset(p, state, p.layout[0], pass ? 36 : 32);
                for (int i = 0; i < (pass ? 14 : 8); ++i)
                    half_core::step(p, state, 0);
                projection.capture(p, state);
                if (!projection.solve(p, *activate<System>(arena), candidate[pass]))
                    continue;
                half_core::encode(p, candidate[pass], wire);
                int score = 0;
                for (int i = 0; i < n; ++i)
                    if (half_core::bit(wire, i) != (q[i] < 0))
                        score += half::mag(q[i]);
                cost[pass] = score;
            }
            int first = cost[1] < cost[0];
            if (cost[first] < missing && !gate.offer(candidate[first]) && cost[1 - first] < missing)
                gate.offer(candidate[1 - first]);
            return;
        }
        auto config = half::schedule(p, 3);
        config.attempts = 0;
        auto &extra = *activate<half::Extra>(arena + sizeof(Work));
        half::receive(p, w, q, check, extra, config);
        return;
    }
    for (int e = gate.first_effort(); e <= int(gate.opts.effort); ++e) {
        if (e > 0 && e < int(gate.opts.effort))
            continue;
        check.tier = e;
        check.stage = gate.opts.verify_cb ? &gate.stage : nullptr;
        gate.stage = static_cast<bobcat_effort_t>(check.stage && e > 0 ? 1 : e);
        bool compact = low;
        auto config = half::schedule(p, e, compact);
        if (compact) {
            config.attempts = std::min(config.attempts, int(sizeof w.seen) / ldpc::bytes(k) - 1);
            half::compact(p, w, q, check, config);
        } else {
            auto &extra = *activate<half::Extra>(arena + sizeof(Work));
            half::receive(p, w, q, check, extra, config);
        }
        if (gate.accepted || gate.diag.verify_calls >= gate.cap)
            return;
        // Reserve a single verifier call for a converged retry.
        if (gate.cap > 1 && gate.offer(hard))
            return;
        if (compact && e == 3 && gate.opts.verify_cb) {
            int energy = 0;
            for (int j = 0; j < n; ++j)
                energy += int(q[j]) * q[j];
            if (energy < 3600 * k - 800 * n)
                return;
            auto &extra = *activate<half::Completion>(arena + sizeof(Work));
            gate.stage = BOBCAT_EFFORT_DEEP;
            for (int gain : {28, 20, 40, 32})
                if (extra.recover(p, w, check, gain))
                    return;
        }
    }
}
#if defined(__GNUC__) && !defined(__clang__)
static __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging"))) void
high_rate(int n, int k, int8_t *q, uint8_t *arena, Gate &gate, bool low, int first, int count,
          const uint8_t *hard) {
#else
static __attribute__((noinline)) void high_rate(int n, int k, int8_t *q, uint8_t *arena, Gate &gate, bool low,
                                                int first, int count, const uint8_t *hard) {
#endif
    static_assert(sizeof(rate_core::Work) <= 32768 && sizeof(rate_core::Burst) <= 32768);
    static_assert(sizeof(rate::ExtraWork) <= 524288);
    rate_core::Plan p;
    make_rate(p, n, k);
    uint8_t out[224];
    int stride = rate::byte_stride(p);
    if (count && first + count <= n && rate::primary(n, k)) {
        auto *burst = activate<rate_core::Burst>(arena);
        if (burst->recover(p, q, first, count, out, stride, true) == rate_core::Status::unique &&
            gate.offer(out))
            return;
    }
    if (stride != 1) {
        int8_t *tmp = reinterpret_cast<int8_t *>(arena);
        for (int j = 0; j < k; ++j)
            tmp[permute(j, k, stride)] = q[j];
        memcpy(q, tmp, k);
    }
    int cap = budget(gate);
    auto cb = gate.opts.verify_cb ? submit : nullptr;
    constexpr unsigned stage_ceilings[4] = {2u, 14u, 32u, 64u};
    unsigned saved_cap = gate.cap;
#if defined(__GNUC__) && !defined(__clang__)
    asm("" : "+r"(saved_cap));
#endif
    auto clamp_cap = [&](int e) {
        unsigned lim = stage_ceilings[e];
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(lim));
#endif
        return saved_cap < lim ? saved_cap : lim;
    };
    if (low) {
        auto &w = *activate<rate_core::Work>(arena);
        for (int e = gate.first_effort(); e <= int(gate.opts.effort); ++e) {
            gate.stage = static_cast<bobcat_effort_t>(e);
            if (cb && saved_cap > 1)
                gate.cap = clamp_cap(e);
            int inner_cap = !e ? 1 : (cb && saved_cap > 1 ? 64 : cap);
            auto r = e == 3 ? rate::compact(p, w, q, out, inner_cap, cb, &gate)
                            : rate_core::decode(p, w, q, out, rate_core::settings(p, e), inner_cap, cb, &gate);
            gate.cap = saved_cap;
            if (!cb && r.ok)
                gate.offer(out);
            if (gate.accepted || gate.diag.verify_calls >= gate.cap)
                return;
            if (cb && !e && cap > 2 && gate.offer(hard))
                return;
        }
        return;
    }
    auto &work = *activate<rate::ExtraWork>(arena);
    for (int e = gate.first_effort(); e <= int(gate.opts.effort); e++) {
        if (e == 0) {
            gate.stage = BOBCAT_EFFORT_ULTRA_FAST;
            auto options = rate_core::settings(p, 0);
            // Preserve the verified restart budget on difficult frames.
            options.convergence_only = cb && cap == 1 && rate::primary_decode(p);
            options.steps = 16;
            options.trials = options.pairs = options.triples = options.quads = 0;
            auto &w = *activate<rate_core::Work>(&work.w);
            const bool compare = cb && cap == 1 && !gate.opts.known_mask;
            auto r = rate_core::decode(p, w, q, out, options, 1, compare ? nullptr : cb, &gate);
            int strength = 0;
            if (compare && r.iterations >= 5)
                for (int j = 0; j < n; ++j)
                    strength += std::abs(int(q[j]));
            if (strength >= n * rate_core::threshold(p)) {
                const bool stalled = !r.ok || r.residual != 0;
                int best = r.ok ? rate::channel_cost(p, q, out) : INT_MAX;
                uint8_t candidate[224];
                options.convergence_only = true;
                const int retry = stalled ? std::clamp((48 * 32 * n + strength / 2) / strength, 16, 27) : 39;
                for (int trial = 0; trial < (retry == 27 ? 1 : 2); ++trial) {
                    options.gain = trial ? retry : 27;
                    if (!rate_core::decode(p, w, q, candidate, options).ok)
                        continue;
                    int cost = rate::channel_cost(p, q, candidate);
                    if (cost < best) {
                        best = cost;
                        r.ok = true;
                        memcpy(out, candidate, ldpc::bytes(k));
                    }
                }
            }
            if ((!cb || compare) && r.ok)
                gate.offer(out);
            if (gate.accepted || gate.diag.verify_calls >= gate.cap)
                return;
            if (cb && cap > 2 && gate.offer(hard))
                return;
            continue;
        }
        gate.stage = static_cast<bobcat_effort_t>(e);
        int tier = std::max(0, e - 1);
        // Preserve identical stage prefixes across effort and budget caps while
        // guaranteeing at least 32 callback slots remain reserved for DEEP.
        if (cb && saved_cap > 1)
            gate.cap = clamp_cap(e);
        int inner_cap = cb && saved_cap > 1 ? 64 : cap;
        rate_core::Result r;
        if ((cb && cap == 1 && e < 3) || (e < 3 && !rate::primary(n, k))) {
            auto &w = *activate<rate_core::Work>(&work.w);
            auto options = rate_core::settings(p, e);
            options.convergence_only = cb && cap == 1;
            options.steps = 16 + 4 * e;
            options.trials = options.triples = options.quads = 0;
            options.pairs = 12 * e;
            options.extra = 24 * e;
            options.singles = 24 * e;
            if (cb && e && 3 * k < 2 * n + n / 8)
                options.convergence_only = true;
            options.averaged = e == 2;
            r = rate_core::decode(p, w, q, out, options, inner_cap, cb, &gate);
        } else {
            r = inner_cap == 64 && rate::primary(n, k)
                    ? rate::cascade(p, work, q, out, tier, cb, &gate)
                    : rate::receive(p, work, q, out, tier, inner_cap, cb, &gate);
        }
        gate.cap = saved_cap;
        if (!cb && r.ok)
            gate.offer(out);
        if (gate.accepted || gate.diag.verify_calls >= gate.cap)
            return;
    }
}

static __attribute__((noinline)) void low_rate(int n, int k, const int8_t *q, uint8_t *arena, Gate &gate,
                                               int substituted, const uint8_t *hard) {
    static_assert(sizeof(sparse::Arena) <= 32768);
    sparse::Plan p;
    assert(sparse::graph(p, n, k));
    auto &work = *activate<sparse::Arena>(arena);
    sparse::receive(p, work, q, int(gate.opts.effort), gate.stage, submit, &gate, budget(gate) == 1,
                    substituted, gate.opts.verify_cb && gate.cap > 2 ? hard : nullptr);
}

static __attribute__((noinline)) void decode(Family family, int n, int k, Channel y, uint8_t *arena,
                                             Gate &gate, bool low, bool greedy) {
    alignas(64) int8_t q[4096];
    uint8_t msg[512]{}, word[512];
    int index = parity_index(n, k), stride = 1;
    int first = -1, count = 0, substituted = 0;
    if (index >= 0) {
        dense::Wire map{strides[index]};
        for (int i = 0; i < n; ++i) {
            int j = map.index(i, n), v = y[i];
            if (!v)
                ++count;
            if (!greedy && j < k && gate.opts.known_mask && ldpc::get(gate.opts.known_mask, j))
                v = ldpc::get(gate.opts.known_bits, j) ? -127 : 127;
            q[j] = int8_t(v);
        }
        if (count && greedy)
            return;
        Channel{q, nullptr}.pack(0, k, msg);
    } else {
        if (family == Family::half_rate) {
            half_core::Plan p;
            make_half(p, n, k);
            stride = p.stride;
        } else if (family == Family::sparse_graph)
            stride = sparse_stride(n);
        else if (family == Family::high_rate && rate::primary(n, k)) {
            rate_core::Plan p{};
            p.n = n;
            p.k = k;
            stride = rate::byte_stride(p);
        }
        for (int i = 0; i < n; ++i) {
            int x = y[i];
            if (!x) {
                if (greedy)
                    return;
                if (first < 0)
                    first = i;
                ++count;
            }
            q[i] = int8_t(x);
        }
        if (!gate.opts.known_mask) {
            uint8_t packed[256];
            int length = family == Family::high_rate ? k : n;
            Channel{q, nullptr}.pack(0, length, packed);
            int dst = 0;
            for (int i = 0; i < length / 8; ++i) {
                if (dst < ldpc::bytes(k))
                    msg[dst] = packed[i];
                dst += stride;
                if (dst >= length / 8)
                    dst -= length / 8;
            }
            if (k / 8 == length / 8 && k % 8)
                msg[k / 8] = packed[k / 8];
            if (k % 8)
                msg[k / 8] &= (1u << (k % 8)) - 1;
        } else
            for (int i = 0; i < n; ++i) {
                int j =
                    family == Family::high_rate ? (i < k ? permute(i, k, stride) : i) : permute(i, n, stride);
                if (!greedy && j < k && gate.opts.known_mask && ldpc::get(gate.opts.known_mask, j)) {
                    // Keep measured channel activity independent of caller priors.
                    if (family == Family::sparse_graph)
                        substituted += 127 - (q[i] < 0 ? -q[i] : q[i]);
                    q[i] = ldpc::get(gate.opts.known_bits, j) ? -127 : 127;
                }
                if (j < k && q[i] < 0)
                    ldpc::flip(msg, j);
            }
    }
    if (!count) {
        encode(family, n, k, msg, word);
        int i = 0;
        while (i < n &&
               ldpc::get(word, i) == (q[index >= 0 ? dense::Wire{strides[index]}.index(i, n) : i] < 0))
            ++i;
        if (i == n && gate.offer(msg))
            return;
    }
    if (greedy)
        return;
    if (count == n && gate.opts.known_mask) {
        int free_index = -1;
        for (int i = 0; i < k; ++i)
            if (!ldpc::get(gate.opts.known_mask, i)) {
                if (free_index >= 0) {
                    free_index = -2;
                    break;
                }
                free_index = i;
            }
        if (free_index != -2) {
            if (!gate.offer(msg) && free_index >= 0) {
                ldpc::flip(msg, free_index);
                gate.offer(msg);
            }
            return;
        }
    }
    if (index >= 0) {
        int p = n - k;
        if (p <= 64)
            short_parity<1>(index, q, arena, gate, low, word);
        else if (p == 128)
            short_parity<2>(index, q, arena, gate, low, word);
        else
            short_parity<4>(index, q, arena, gate, low, word);
    } else if (family == Family::half_rate)
        half_rate(n, k, q, arena, gate, low, msg, count);
    else if (family == Family::high_rate)
        high_rate(n, k, q, arena, gate, low, first, count, msg);
    else
        low_rate(n, k, q, arena, gate, substituted, msg);
    if (!gate.accepted && gate.diag.verify_calls < gate.cap &&
        (!gate.opts.verify_cb || gate.opts.effort == BOBCAT_EFFORT_DEEP))
        gate.offer(msg);
}
} // namespace block
