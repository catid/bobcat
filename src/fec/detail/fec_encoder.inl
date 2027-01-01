// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
namespace bobcat::fec_detail {
namespace {
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc_wire.hpp"
#endif

using v2::Engine;
static_assert(unsigned(Engine::Identity) == BOBCAT_WIRE_IDENTITY &&
              unsigned(Engine::Repetition) == BOBCAT_WIRE_REPETITION &&
              unsigned(Engine::Spc) == BOBCAT_WIRE_SPC && unsigned(Engine::Fwht) == BOBCAT_WIRE_FWHT &&
              unsigned(Engine::Algebraic) == BOBCAT_WIRE_ALGEBRAIC &&
              unsigned(Engine::Trellis) == BOBCAT_WIRE_TRELLIS &&
              unsigned(Engine::Rates) == BOBCAT_WIRE_RATES && unsigned(Engine::High) == BOBCAT_WIRE_HIGH);

static constexpr size_t header_size = BOBCAT_WORKSPACE_ALIGN;
struct PlanHeader {
    uint64_t magic;
    uint32_t n, k;
    uint64_t size, fingerprint;
};
static_assert(sizeof(PlanHeader) <= header_size);

// A plan is local to this version and profile. Only the public wire
// fingerprint is portable. In particular never read a v1 cache as a v2 plan.
static constexpr uint64_t plan_tag(uint32_t n, uint32_t k, uint64_t id) {
    return 0x626f626361742102ULL ^ (uint64_t(n) << 32) ^ k ^ id ^
           (uint64_t(BOBCAT_MAX_BLOCK) << 16);
}

static size_t plan_size(uint32_t n, uint32_t k) {
    const Engine e = v2::classify(n, k);
    size_t extra = 0;
    if (v2::use_short(e, n))
        extra = v2short::cache_bytes(n, k);
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (e == Engine::Rates)
        extra = ldpc::rates::cache_bytes;
#endif
    return header_size + ((extra + header_size - 1) & ~(header_size - 1));
}

static bobcat_status_t read_plan(const void *storage, PlanHeader &h) {
    if (!storage)
        return BOBCAT_ERR_INVALID_ARG;
    if (reinterpret_cast<uintptr_t>(storage) % header_size)
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    memcpy(&h, storage, sizeof h);
    if (h.magic != plan_tag(h.n, h.k, h.fingerprint) || !h.fingerprint ||
        !bobcat_params_valid(h.n, h.k) || h.size != plan_size(h.n, h.k))
        return BOBCAT_ERR_INVALID_ARG;
    return BOBCAT_OK;
}

static const uint8_t *payload(const void *storage, const PlanHeader &h) {
    return h.size == header_size ? nullptr : static_cast<const uint8_t *>(storage) + header_size;
}

static void build_plan(int n, int k, uint8_t *p) {
    const Engine e = v2::classify(n, k);
    if (v2::use_short(e, n))
        v2short::cache(n, k, p);
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (e == Engine::Rates)
        ldpc::rates::cache(ldpc::rates::select(n, k), p);
#endif
}

// FNV-1a on little-endian integer fields. Exclude pointers, padding,
// lift schedules used only by the decoder, ISA selection and effort.
static __attribute__((noinline)) uint64_t fingerprint(int n, int k) {
    const Engine e = v2::classify(n, k);
    uint64_t hash = 14695981039346656037ull;
    auto add = [&](uint64_t value)
#if defined(BOBCAT_WASM_ONLY)
        __attribute__((noinline))
#endif
    {
        for (int i = 0; i < 8; ++i, value >>= 8)
            hash = (hash ^ uint8_t(value)) * 1099511628211ull;
    };
    add(BOBCAT_WIRE_VERSION);
    add(n);
    add(k);
    add(unsigned(e));
    if (v2::use_short(e, n))
        v2short::fingerprint(n, k, add);
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (e == Engine::High || e == Engine::Algebraic)
        ldpc::high::fingerprint(n, k, add);
    else if (e == Engine::Rates) {
        const auto match = ldpc::rates::select(n, k);
        if (!match.base)
            return 0;
        ldpc::rates::fingerprint(match, n, k, add);
    }
#endif
    return hash ? hash : 1;
}

static bobcat_status_t encode_frame(int n, int k, const uint8_t *m, uint8_t *cw,
                                    const uint8_t *cache = nullptr) noexcept {
    const Engine e = v2::classify(n, k);
    if (e == Engine::Identity || e == Engine::Repetition) {
        if (e == Engine::Identity)
            memcpy(cw, m, (n + 7) / 8);
        else
            memset(cw, -int(m[0] & 1), (n + 7) / 8);
        if (n % 8)
            cw[n / 8] &= (1 << (n % 8)) - 1;
    } else if (v2::use_short(e, n)) {
        v2short::encode(n, k, m, cw, cache);
#if BOBCAT_ENABLE_REGIME_LDPC
    } else if (e == Engine::Rates) {
        const auto match = ldpc::rates::select(n, k);
        if (!match.base)
            return BOBCAT_ERR_INTERNAL;
        ldpc::rates::encode_cached(match, n, k, m, cw, cache);
    } else if (e == Engine::High || e == Engine::Algebraic) {
        ldpc::encode_high(n, k, m, cw);
#endif
    } else {
        return BOBCAT_ERR_INTERNAL;
    }
    return BOBCAT_OK;
}
} // namespace
} // namespace bobcat::fec_detail
