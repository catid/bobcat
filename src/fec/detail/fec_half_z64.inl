// SPDX-License-Identifier: BSD-3-Clause
#include "fec_half_z64_phi.inl"

static __attribute__((noinline)) void deinterleave_half_z64(const Channel &channel, Llr *q, bool natural) {
    for (int i = 0; i < 256; ++i) {
        int dst = natural ? 8 * i : 8 * (i * half_z64_stride % 256);
        if (channel.soft)
            memcpy(q + dst, channel.soft + 8 * i, 8);
        else
            for (int j = 0; j < 8; ++j)
                q[dst + j] = Llr(channel[8 * i + j]);
    }
}

static __attribute__((noinline)) void rescale_half_z64(const Llr *q, Llr *scaled, int gain) {
    for (int l = 0; l < 2048; ++l) {
        int v = std::max(-127, int(q[l])) * gain;
        v = (v + 8 + (v >> 31)) >> 4;
        scaled[l] = Llr(std::max(-127, std::min(127, v)));
    }
}

static __attribute__((noinline)) void pack_hard_half_z64(const Llr *q, Byte *dst) {
    memset(dst, 0, 128);
    for (int i = 0; i < 1024; ++i)
        if (q[i] < 0)
            flip(dst, i);
}

namespace half_z64 {
constexpr Params chase_params{2, 8, 10, 2, 6, 0, 48, 72, 16, -115, 1600, 96};
#if BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 2
struct Chase : BP<int8_t> {
    // At the end of a sweep all columns have their final orientation.
    // No shortened sentinel occurs in the full 1024-bit information set.
    struct Checks {
        uint16_t pos[108]{};
        constexpr Checks() {
            for (int i = 0; i < 108; ++i) {
                auto [c, s] = half_z64_graph.edge[i];
                pos[i] = uint16_t(128 * c + ((s - half_z64_layout.shift[c]) & 63));
            }
        }
    };
    static __attribute__((noinline)) int syndrome(const Llr *x, bool count) {
        static constexpr Checks checks{};
        int total = 0;
        for (int r = 0; r < 18; ++r) {
            for (int l = 0; l < 64; l += L) {
                auto at = [&](int j) { return load(x + checks.pos[r * 6 + j] + l); };
                auto v = (at(0) ^ at(1)) ^ (at(2) ^ at(3)) ^ (at(4) ^ at(5));
#if BOBCAT_FEC_TU_ISA == 4
                int bad = vaddvq_u8(vshrq_n_u8((uint8x16_t)v, 7));
#else
#if BOBCAT_FEC_TU_ISA == 3
                Word bits = _mm512_movepi8_mask((__m512i)v);
#else
                Word bits = unsigned(_mm256_movemask_epi8((__m256i)v));
#endif
                if (bits && !count)
                    return 1;
                bits -= (bits >> 1) & 0x5555555555555555ULL;
                bits = (bits & 0x3333333333333333ULL) + ((bits >> 2) & 0x3333333333333333ULL);
                int bad = int((((bits + (bits >> 4)) & 0x0f0f0f0f0f0f0f0fULL) * 0x0101010101010101ULL) >> 56);
#endif
                total += bad;
                if (bad && !count)
                    return 1;
            }
        }
        return total;
    }
#if BOBCAT_FEC_TU_ISA != 3
    // The rolling source is at or ahead of its destination. Delay the
    // mirror stores until the last strip has consumed the old suffix.
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && BOBCAT_FEC_TU_ISA == 2
    __attribute__((optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#endif
    static __attribute__((noinline)) void update(Llr *x, Llr *msg, Llr *buf, const Link *links) {
        for (int l = 0; l < 64; l += L) {
            V parity = val(0), a = val(127), b = a, c = a;
#pragma GCC unroll 6
            for (int j = 0; j < 6; ++j) {
                auto post = load(x + links[j].src + l), old = load(msg + j * 64 + l);
#if BOBCAT_FEC_TU_ISA == 4
                V v = hi(val(-127), V(vqsubq_s8((int8x16_t)post, (int8x16_t)old)));
#else
                V v = hi(val(-127), V(_mm256_subs_epi8((__m256i)post, (__m256i)old)));
#endif
                put(buf + j * L, v);
                parity ^= v;
                V u = mag(v), e = hi(a, u);
                c = lo(c, hi(b, e));
                b = lo(b, e);
                a = lo(a, u);
            }
            auto sub = [](V u, V v) {
#if BOBCAT_FEC_TU_ISA == 4
                return V(vqsubq_u8((uint8x16_t)u, (uint8x16_t)v));
#else
                return V(_mm256_subs_epu8((__m256i)u, (__m256i)v));
#endif
            };
            auto pair = [&](V u, V v) { return sub(u, shr(sub(val(chase_params.gap), v - u), 2)); };
            V first = sub(pair(a, b), shr(sub(val(13), c - a), 3));
            V second = pair(b, c), third = pair(a, c);
#pragma GCC unroll 1
            for (int j = 0; j < 6; ++j) {
                V v = load(buf + j * L), w = mag(v);
                V h = w == a ? second : (w == b ? third : first);
                auto *edge = msg + 64 * j + l;
                V neg = (parity ^ v) < val(0) ? val(-1) : val(0);
                h -= ((load(edge) ^ neg) < neg) ? shr(h, 2) : val(0);
                V y = plus(v, (h ^ neg) - neg);
                put(edge, y - v);
                put(x + links[j].dst + l, y);
            }
        }
        for (int j = 0; j < 6; ++j) {
            Llr *dst = x + links[j].dst;
            memcpy(dst + 64, dst, 64);
        }
    }
#endif
    static __attribute__((noinline)) int advance(Llr *x, const Plan &p, int &left, int count, bool measure) {
        Llr *msg = x + 34 * 128;
        for (int i = 0; i < count; ++i) {
            for (int r = 0; r < 18; ++r) {
#if BOBCAT_FEC_TU_ISA == 3
                fullByte<64>(x, msg + r * 384, nullptr, p.link + 6 * r, chase_params);
#else
                update(x, msg + r * 384, msg + 108 * 64, p.link + 6 * r);
#endif
            }
            --left;
            int bad = syndrome(x, measure && i + 1 == count);
            if (!bad || i + 1 == count)
                return bad;
        }
        return 1;
    }
    static __attribute__((noinline)) bool run_chase(const Plan &p, const Frame &f, const Llr *q, Byte *mem) {
        constexpr auto t = chase_params;
        static_assert(t.cap == 8 && t.early == 16 && t.branches == 48 && t.order == 0);
        const auto &g = half_z64_graph;
        auto *space = mem + stateOffset(1024);
        Stats s;
        auto primary = t;
        primary.branches = 0;
        if (run(g, p, f, primary, q, space, s, mem))
            return true;
        // A rejected early closure must replay the exact sixteen sweeps.
        // Otherwise the first eight are already present in the arena.
        if (s.steps != t.cap) {
            s = {};
            return run(g, p, f, t, q, space, s, mem);
        }
        auto *x = reinterpret_cast<Llr *>(space);
        constexpr int size = 34 * 128 + 108 * 64;
        Llr *buf = x + size, *saved = buf + Degree * 128;
        auto *pick = reinterpret_cast<int *>(saved + size + 34 * 64);
        int initial = sweep<64>(x, x + 34 * 128, buf, p, g, 16 - t.cap, t, s, true, true);
        auto offer = [&]() {
            memset(mem, 0, 128);
            for (int c = 0; c < 16; ++c) {
                const auto *src = x + 128 * c + 64 - p.shift[c];
                for (int j = 0; j < 64; ++j)
                    if (src[j] < 0)
                        flip(mem, 64 * c + j);
            }
            return f.gate.offer(mem);
        };
        if (!initial && offer())
            return true;
        memcpy(saved, x, size);
        rank(g, p, saved, f, pick, 24);
        int left = t.budget;
        for (int b = 0; b < t.branches && left >= t.early; ++b) {
            memcpy(x, saved, size);
            for (int j = 0; j < 2; ++j) {
                int at = pick[2 * (b / 4) + j];
                int v = x[at] + ((b >> j) & 1 ? -t.amplitude : t.amplitude);
                x[at] = x[at + 64] = Llr(std::max(-127, std::min(127, v)));
            }
            int bad = advance(x, p, left, t.early, true);
            if (bad && bad <= -t.cut * initial / 100 && left)
                bad = advance(x, p, left, std::min(left, t.length - t.early), false);
            if (!bad && offer())
                return true;
        }
        return false;
    }
};
#endif
} // namespace half_z64

// Unified 2048/1024 QC-LDPC profile. Fits identically inside LOW_RAM_32K
// (32,768 B) and 512 KiB with zero sensitivity degradation across all 6 ISAs.
static __attribute__((noinline)) bool decode_half_z64(const Channel &channel, Byte *mem, Gate &gate,
                                                      bool greedy, const Byte *cache, bool natural = false) {
    constexpr int k = 1024, n = 2048, space = 32768 - n;
    auto *q = reinterpret_cast<Llr *>(mem + (greedy ? 1024 : space));
    deinterleave_half_z64(channel, q, natural);
    const Graph &g = matched_graph(n, k);
    if (greedy) {
        pack_hard_half_z64(q, mem);
        Byte cw[n / 8];
        encode(g, n, k, mem, cw);
        for (int i = 0; i < n; ++i)
            if (!q[i] || get(cw, i) != (q[i] < 0))
                return false;
        return gate.offer(mem);
    }

    // Memory map inside [0 .. 30,720) for Phase A (PhiState + saved checkpoint + GF(2) completion):
    //   [0 .. 128):       mem (best output payload)
    //   [128 .. 16,832):  PhiState
    //   [16,832 .. 28,224): PhiCheckpoint (saved sweep-12 state, zero recomputation!)
    //   [28,224 .. 30,400): CompleteScratch
    constexpr int ck_off = 128 + int((sizeof(half_z64::PhiState) + 63) & ~size_t(63));
    constexpr int cs_off = ck_off + int((sizeof(half_z64::PhiCheckpoint) + 63) & ~size_t(63));
    static_assert(cs_off + sizeof(half_z64::CompleteScratch) <= space);

    auto *bp = reinterpret_cast<half_z64::PhiState *>(mem + 128);
    auto *ck = reinterpret_cast<half_z64::PhiCheckpoint *>(mem + ck_off);
    auto *cs = reinterpret_cast<half_z64::CompleteScratch *>(mem + cs_off);

    Frame f{n, k, gate};
    int residual = bp->solve_base(q, f, mem);
    half_z64::copy_bytes(bp->saved_bits, bp->bits, sizeof bp->saved_bits);
    bool valid = !residual;

    // 1. Small-residual exact GF(2) completion (<= 36 unsatisfied checks) before any unclosed offer!
    if (!valid && residual <= 36) {
        bool closed_c = false;
        if (half_z64::complete_small(*bp, f, bp->saved_bits, cs, closed_c))
            return true;
        if (closed_c)
            half_z64::copy_bytes(mem, cs->cand, 128);
        if (gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)
            return false;
    }

    bool high_mag = true;
    for (int i = 0; i < 64; ++i) {
        int a = q[i] < 0 ? -int(q[i]) : int(q[i]);
        if (a < 64) {
            high_mag = false;
            break;
        }
    }

    if (valid) {
        if (gate.offer(mem))
            return true;
    } else if (!gate.opts.verify_cb && gate.opts.effort == BOBCAT_EFFORT_ULTRA_FAST) {
        return gate.offer(mem);
    } else if (gate.opts.verify_cb && high_mag) {
        if (gate.offer(mem))
            return true;
        pack_hard_half_z64(q, cs->cand);
        if (gate.offer(cs->cand))
            return true;
    }

    if (gate.opts.effort == BOBCAT_EFFORT_ULTRA_FAST)
        return false;

    // Run FAST wide-BP first to preserve nested effort prefixes before conditioned branching.
    Plan plan;
    Frame f_closed{n, k, gate};
    f_closed.require_closure = (gate.opts.verify_cb != nullptr);

    // Stage 1: FAST wide-BP (52 sweeps)
    Stats s_wide;
    {
        gate.stage = BOBCAT_EFFORT_FAST;
        const Params &t1 = half_z64_schedule[1];
        if (cache)
            half_z64::copy_bytes(&plan, cache + sizeof(Plan), sizeof(Plan));
        else
            prepare(g, plan, t1, k);
        if (scratch(g, k, t1, plan) > space)
            __builtin_trap();
        if (BP<int16_t>::run(g, plan, f_closed, t1, q, mem + stateOffset(k), s_wide, mem))
            return true;
        if (gate.opts.verify_cb && gate.opts.known_mask && gate.diag.verify_calls == 0) {
            if (gate.offer(mem))
                return true;
        }
    }
    if (gate.opts.effort == BOBCAT_EFFORT_FAST)
        return !gate.opts.verify_cb && gate.offer(mem);

    // Stage 2: BALANCED wide-BP (resume 52 -> 132 forward + 72 reverse wide sweeps, ~98 us <= 120 us!)
    {
        gate.stage = BOBCAT_EFFORT_BALANCED;
        const Params &t2 = half_z64_schedule[2];
        if (BP<int16_t>::run(g, plan, f_closed, t2, q, mem + stateOffset(k), s_wide, mem))
            return true;
        if (!(gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)) {
            Params tr = half_z64_schedule[3];
            tr.cap = 72;
            if (cache)
                half_z64::copy_bytes(&plan, cache + sizeof(Plan) * 3, sizeof(Plan));
            else
                prepare(g, plan, tr, k);
            if (scratch(g, k, tr, plan) > space)
                __builtin_trap();
            Stats sr;
            if (BP<int16_t>::run(g, plan, f_closed, tr, q, mem + stateOffset(k), sr, mem))
                return true;
        }
    }
    if (gate.opts.effort == BOBCAT_EFFORT_BALANCED)
        return !gate.opts.verify_cb && gate.offer(mem);

    // Stage 3: DEEP — gap-43 + 2x rescaled wide retries + 48-branch `fullByte<64>` (`budget=1600`) + 3-bit hub completion!
    gate.stage = BOBCAT_EFFORT_DEEP;
    if (!(gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)) {
        const Params &ts = half_z64_schedule[4];
        if (cache)
            half_z64::copy_bytes(&plan, cache + sizeof(Plan) * 4, sizeof(Plan));
        else
            prepare(g, plan, ts, k);
        if (scratch(g, k, ts, plan) > space)
            __builtin_trap();
        Stats sr;
        if (BP<int16_t>::run(g, plan, f_closed, ts, q, mem + stateOffset(k), sr, mem))
            return true;
    }

    Llr scaled[2048];
    Byte cand[128];
    for (int j = 0; j < 2; ++j) {
        if (gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)
            return false;
        const int slot = j ? 4 : 3;
        Params retry = half_z64_schedule[slot];
        retry.cap = 48;
        retry.damp = j ? 2 : 1;
        rescale_half_z64(q, scaled, j ? 21 : 11);
        if (cache)
            half_z64::copy_bytes(&plan, cache + sizeof(Plan) * slot, sizeof(Plan));
        else
            prepare(g, plan, retry, k);
        if (scratch(g, k, retry, plan) > space)
            __builtin_trap();
        Stats attempt;
        if (BP<int16_t>::run(g, plan, f_closed, retry, scaled, mem + stateOffset(k), attempt, cand))
            return true;
    }

    // Bounded 48-branch 1-register 64-lane `fullByte<64>` conditioned-BP pass (`26,432 B <= 30,720 B`)
    if (!(gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)) {
        constexpr auto tb = half_z64::chase_params;
        if (cache)
            half_z64::copy_bytes(&plan, cache, sizeof(Plan));
        else
            prepare(g, plan, tb, k);
        if (scratch(g, k, tb, plan) > space)
            __builtin_trap();
        Stats sb;
#if BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 2
        if (!gate.opts.known_mask) {
            if (half_z64::Chase::run_chase(plan, f_closed, q, mem))
                return true;
        } else
#endif
        {
            if (BP<int8_t>::run(g, plan, f_closed, tb, q, mem + stateOffset(k), sb, mem))
                return true;
        }
    }

    // 8-branch 3-bit exact-phi punctured-hub group + 92-var GF(2) completion
    if (!(gate.opts.verify_cb && gate.diag.verify_calls >= gate.cap)) {
        bp->start(q, f);
        for (int i = 0; i < 12; ++i)
            bp->sweep();
        bp->extract_words(f);
        ck->base_res = half_z64::PhiState::syndrome_weight(bp->bits, false);
        if (!ck->base_res) {
            half_z64::copy_bytes(mem, bp->bits, 128);
            if (gate.offer(mem))
                return true;
        } else {
            bp->save_to(*ck);
            bp->rank_hubs_at_ckpt(f, *ck);
            const int g0[3] = {ck->top[0], ck->top[1], ck->top[2]};
            if (half_z64::run_hub_group(*bp, *ck, f, cs, g0, 3, 104, 18, mem))
                return true;
        }
    }

    if (!gate.opts.verify_cb)
        return gate.offer(mem);
    if (!gate.diag.verify_calls && gate.offer(mem))
        return true;

    // Keep the original verifier prefix, including the open fallback.
    // Only revisit a small initial syndrome on the full, unpinned graph.
    if (!natural && !gate.opts.known_mask && residual <= 96 && gate.diag.verify_calls < gate.cap) {
        Params retry = half_z64_schedule[4];
        retry.gap = 30;
        retry.damp = 1;
        retry.cap = 64;
        rescale_half_z64(q, scaled, 13);
        if (cache)
            half_z64::copy_bytes(&plan, cache + sizeof(Plan) * 4, sizeof(Plan));
        else
            prepare(g, plan, retry, k);
        Stats attempt;
        return BP<int16_t>::run(g, plan, f_closed, retry, scaled, mem + stateOffset(k), attempt, cand);
    }
    return false;
}
