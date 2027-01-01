// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_channel.inl"
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc_wire.hpp"
#endif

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
    static constexpr unsigned ceiling = BOBCAT_DEFAULT_VERIFY_CALLS;
    struct Digest {
        uint64_t a, b;
    };
    // Only rejected proposals have a digest. A fresh frame has no
    // entries, so a first-try success never touches this array.
    Digest *prior;

    template <size_t N>
    Gate(const bobcat_decode_opts_t &options, bobcat_diag_t &result, uint8_t *out, int bits, Digest (&history)[N])
        : opts(options), diag(result), dest(out), k(bits),
          cap(options.max_verify_calls ? smaller(options.max_verify_calls, uint32_t(N)) : uint32_t(N)),
          prior(history) {
        static_assert(N <= ceiling);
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
            const unsigned seen = diag.verify_calls;
            if (seen >= cap || accepted)
                return true;
            // Do not compute the first fingerprint until a rejection.
            Digest h{};
            if (seen) {
                h = fingerprint(msg);
                if (rejected(h))
                    return false;
            }
            ++diag.verify_calls;
            if (!opts.verify_cb(msg, k, opts.verify_ctx)) {
                prior[seen] = seen ? h : fingerprint(msg);
                return diag.verify_calls >= cap;
            }
            diag.subblocks_verified = 1;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
        } else
            diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        memcpy(dest, msg, bytes);
        diag.effort_used = (opts.flags & BOBCAT_FLAG_GREEDY_ONLY) ? BOBCAT_EFFORT_ULTRA_FAST :
                           (opts.verify_cb || (opts.flags & BOBCAT_FLAG_LOW_RAM_32K)) ? stage : opts.effort;
        accepted = true;
        return true;
    }
};

#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc.inl"
#endif
#include "fec_v2_short.inl"

static __attribute__((noinline)) bobcat_status_t search_frame(
    int n, int k, v2::Engine engine, const Channel &y, uint8_t *arena, Gate &gate,
    const uint8_t *cache) noexcept {
    const auto &opts = gate.opts;
    auto &diag = gate.diag;
    const bool greedy = opts.flags & BOBCAT_FLAG_GREEDY_ONLY;
    const bool low = opts.flags & BOBCAT_FLAG_LOW_RAM_32K;
    bool pinned = opts.known_mask && !greedy;
    for (int j = 0; pinned && j < k; ++j)
        pinned = wire::formula::bit_bytes(opts.known_mask, j);
    if (pinned) {
        memcpy(arena, opts.known_bits, (k + 7) / 8);
        if (k % 8)
            arena[k / 8] &= (1 << (k % 8)) - 1;
        gate.offer(arena);
    } else if (v2::use_short(engine, n)) {
        short_decode(n, k, y, arena, gate, low, greedy, cache);
#if BOBCAT_ENABLE_REGIME_LDPC
    } else if (engine == v2::Engine::Rates) {
        const auto match = ldpc::rates::select(n, k);
        if (!match.base)
            return BOBCAT_ERR_INTERNAL;
        ldpc::rates::decode(match, n, k, y, arena, gate, low, greedy, cache);
    } else if (engine == v2::Engine::Algebraic || engine == v2::Engine::High) {
        ldpc::high::decode(n, k, y, arena, gate, low, greedy);
#endif
    } else {
        return BOBCAT_ERR_INTERNAL;
    }
    if (gate.accepted)
        return BOBCAT_OK;
    // Running out of distinct proposals before the caller's limit is a
    // rejection. A large requested budget does not grow the search list.
    if (diag.verify_calls >= gate.cap && opts.max_verify_calls <= gate.cap) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    return opts.verify_cb ? BOBCAT_ERR_REJECTED_UNVERIFIED : BOBCAT_ERR_UNCORRECTABLE;
}

// Bounded conversion for short frames. On longer frames a full transform
// needs only the first 32 KiB of the default arena. All other engines can
// request spans or individual samples without a second frame buffer.
static __attribute__((noinline)) bobcat_status_t decode_q8(
    int n, int k, v2::Engine engine, const int16_t *src, uint8_t *arena, Gate &gate,
    const uint8_t *cache) noexcept {
    // Greedy verification tests the original sign of every observation.
    // A loud neighbor must not turn a weak nonzero sign into an erasure.
    const bool greedy = (gate.opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0;
    Channel y{nullptr, nullptr, greedy ? int8_t(8) : bf::select_scale(src, n), src};
    constexpr int small = BOBCAT_MAX_BLOCK < 2048 ? BOBCAT_MAX_BLOCK : 2048;
    alignas(64) int8_t bytes[small];
    int8_t *dst = n <= small ? bytes : nullptr;
#if BOBCAT_MAX_BLOCK > 2048
    if (n > small && engine == v2::Engine::Fwht &&
        !(gate.opts.flags & (BOBCAT_FLAG_LOW_RAM_32K | BOBCAT_FLAG_GREEDY_ONLY)))
        dst = reinterpret_cast<int8_t *>(arena + BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES);
#endif
    if (dst) {
        y.copy(0, n, dst);
        y.soft = dst;
        y.q8 = nullptr;
    }
    return search_frame(n, k, engine, y, arena, gate, cache);
}

static bobcat_status_t decode_frame(
    int n, int k, v2::Engine engine, const FrameInput &input,
    const bobcat_decode_opts_t &opts, uint8_t *arena, uint8_t *out,
    bobcat_diag_t &diag, const uint8_t *cache) noexcept {
    Gate::Digest history[Gate::ceiling];
    Gate gate(opts, diag, out, k, history);
    if (input.q8)
        return decode_q8(n, k, engine, input.q8, arena, gate, cache);
    Channel y{input.soft, input.hard, input.llr_frac_bits};
    return search_frame(n, k, engine, y, arena, gate, cache);
}
