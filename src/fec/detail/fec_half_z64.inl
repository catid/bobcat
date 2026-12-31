// SPDX-License-Identifier: BSD-3-Clause
#include "fec_half_z64_phi.inl"

static __attribute__((noinline)) void deinterleave_half_z64(const Channel &channel, Llr *q, bool natural) {
    for (int i = 0; i < 256; ++i) {
        int dst = natural ? 8 * i : 8 * (i * half_z64_stride % 256);
        if (channel.soft)
            half_z64::copy_bytes(q + dst, channel.soft + 8 * i, 8);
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

    // Stage 3: DEEP — gap-43 + 2x rescaled wide retries + 48-branch `fullByte<64>` (`budget=640`) + 3-bit hub completion!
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
        constexpr Params tb{2, 8, 10, 2, 6, 0, 48, 72, 16, -115, 1600, 96};
        if (cache)
            half_z64::copy_bytes(&plan, cache, sizeof(Plan));
        else
            prepare(g, plan, tb, k);
        if (scratch(g, k, tb, plan) > space)
            __builtin_trap();
        Stats sb;
        if (BP<int8_t>::run(g, plan, f_closed, tb, q, mem + stateOffset(k), sb, mem))
            return true;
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

    if (gate.opts.verify_cb && gate.diag.verify_calls == 0)
        return gate.offer(mem);

    return !gate.opts.verify_cb && gate.offer(mem);
}
