// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace bobcat::fec_detail {
namespace {
#if BOBCAT_ENABLE_REGIME_TBCC
#include "fec_tbcc_wire.hpp"
#if BOBCAT_MAX_BLOCK > 640
#include "fec_tbcc_long_wire.hpp"
#endif
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "fec_ldpc_wire.hpp"
#include "fec_block_wire.hpp"
} // namespace
#include "fec_ldpc_native_wire.inl"
namespace {
#endif

// Each ISA has private wire types. Store the common, pointer-free object
// representation and copy into the corresponding local type on load.
static constexpr size_t header_size = BOBCAT_WORKSPACE_ALIGN;
struct PlanHeader {
    uint64_t magic;
    uint32_t n, k;
    uint64_t size;
};
static constexpr uint64_t plan_tag(uint32_t n, uint32_t k) {
    return 0x626f626361742101ULL ^ (uint64_t(n) << 32) ^ k;
}
static constexpr bool use_ldpc(int n, [[maybe_unused]] int k) {
    if (n == 2048 && k == 1024)
        return true;
    return n > 2048;
}
static size_t plan_size(int n, int k) {
    if (k == 1 || n == k || k + 1 == n)
        return header_size;
#if BOBCAT_ENABLE_REGIME_LDPC
    if (ldpc::rates::Folded::use(n, k))
        return header_size;
#endif
    size_t extra = 0;
#if BOBCAT_ENABLE_REGIME_SHORT
    if (n <= 96)
        extra = sizeof(fec::short_wire::EbchShortCode);
#endif
#if BOBCAT_ENABLE_REGIME_TBCC
    if (n > 96 && n <= 640)
        extra = sizeof(tbcc::Compact);
#if BOBCAT_MAX_BLOCK > 640
    else if (extended_trellis(n,k))
        extra = sizeof(tbcc::extended::Plan);
#endif
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    if (use_ldpc(n, k) && !ldpc::tight(n, k) && !native_ldpc::find(n, k))
        extra = ldpc::rates::select(n, k).base ? ldpc::rates::cache_bytes : 5 * sizeof(ldpc::Plan);
#endif
    return header_size + ((extra + 63) & ~size_t(63));
}

static bobcat_status_t read_plan(const void *storage, PlanHeader &h) {
    if (!storage)
        return BOBCAT_ERR_INVALID_ARG;
    if (reinterpret_cast<uintptr_t>(storage) % header_size)
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    memcpy(&h, storage, sizeof h);
    if (h.magic != plan_tag(h.n, h.k) || !bobcat_params_valid(h.n, h.k) || h.size != plan_size(h.n, h.k))
        return BOBCAT_ERR_INVALID_ARG;
    return BOBCAT_OK;
}
static const uint8_t *payload(const void *storage, const PlanHeader &h) {
    return h.size == header_size ? nullptr : static_cast<const uint8_t *>(storage) + header_size;
}

static __attribute__((noinline)) void build_fixed_plan(int n, int k, [[maybe_unused]] uint8_t *p) {
    if (k == 1 || n == k || k + 1 == n)
        return;
#if BOBCAT_ENABLE_REGIME_SHORT
    if (n <= 96) {
        fec::short_wire::EbchShortCode code{};
        fec::short_wire::build_short_ebch_nk(n, k, code);
        memcpy(p, &code, sizeof code);
    }
#endif
#if BOBCAT_ENABLE_REGIME_TBCC
    if (n > 96 && n <= 640) {
        tbcc::Compact code{};
        code.init(n, k);
        code.init_order();
        memcpy(p, &code, sizeof code);
    }
#if BOBCAT_MAX_BLOCK > 640
    else if (extended_trellis(n,k)) {
        tbcc::extended::Plan code{};
        assert(code.configure(n,k));
        memcpy(p, &code, sizeof code);
    }
#endif
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    if (ldpc::rates::Folded::use(n, k))
        return;
    if (use_ldpc(n, k)) {
        int i = ldpc::profile_index(n, k);
        // Native descriptors already contain both immutable schedules.
        if (ldpc::tight(n, k) || native_ldpc::find(n, k))
            return;
        const auto &graph = i < 0 ? ldpc::bank[4] : ldpc::matched_graph(n, k);
        for (int e = 0; e < 5; e++) {
            ldpc::Plan plan{};
            const auto &t = n == 2048 ? ldpc::half_z64_schedule[e] : ldpc::schedule(i, e);
            prepare(graph, plan, t, k);
            memcpy(p + e * sizeof plan, &plan, sizeof plan);
        }
    }
#endif
}
static void build_plan(int n, int k, uint8_t *p) {
#if BOBCAT_ENABLE_REGIME_LDPC
    if (use_ldpc(n, k) && k > 1 && k < n - 1 && !native_ldpc::find(n, k)) {
        if (auto m = ldpc::rates::select(n, k); m.base) {
            ldpc::rates::cache(m, p);
            return;
        }
    }
    if (ldpc::rates::Folded::use(n, k))
        return;
#endif
    build_fixed_plan(n, k, p);
}

#if BOBCAT_ENABLE_REGIME_SHORT
static __attribute__((noinline)) void encode_short(int n, int k, const uint8_t *m, uint8_t *cw,
                                                   const uint8_t *cache) {
    using namespace fec::short_wire;
    EbchShortCode code;
    if (cache)
        memcpy(&code, cache, sizeof code);
    else
        build_short_ebch_nk(n, k, code);
    uint64_t data[16];
    uint8_t tx[96];
    load_subblock_u64(m, 0, k, data);
    encode_short_ebch(code, data, tx);
    memset(cw, 0, (n + 7) / 8);
    for (int i = 0; i < n; i++)
        formula::set_bit_bytes(cw, i, tx[i]);
}
#endif
#if BOBCAT_ENABLE_REGIME_TBCC
static __attribute__((noinline)) void encode_tbcc(int n, int k, const uint8_t *m, uint8_t *cw,
                                                  const uint8_t *cache) {
    tbcc::Compact code;
    if (cache)
        memcpy(&code, cache, sizeof code);
    else
        code.init(n, k);
    code.encode(m, cw);
}
#endif
// Hash the wire description in a fixed byte order. Exclude padding, addresses,
// CPU features, schedules and every other decoder-only choice.
static __attribute__((noinline)) uint64_t fingerprint(int n, int k) {
    uint64_t hash = 14695981039346656037ull;
    auto add = [&](uint64_t value) {
        for (int i = 0; i < 8; i++, value >>= 8)
            hash = (hash ^ uint8_t(value)) * 1099511628211ull;
    };
    add(n);
    add(k);
    if (k == 1 || k == n)
        add(1);
    else if (k + 1 == n)
        add(fec::short_wire::formula::stride(n));
#if BOBCAT_ENABLE_REGIME_SHORT
    else if (n <= 96) {
        fec::short_wire::EbchShortCode code{};
        fec::short_wire::build_short_ebch_nk(n, k, code);
        for (int i = 0; i < n; i++)
            add(code.sys_perm[i]);
        for (int i = 0; i < k; i++)
            for (int j = 0; j < code.pw; j++)
                add(code.r_words[i][j]);
    }
#endif
#if BOBCAT_ENABLE_REGIME_TBCC
#if BOBCAT_MAX_BLOCK > 640
    else if (extended_trellis(n,k)) {
        tbcc::extended::Plan c;
        assert(c.configure(n,k));
        add(c.v); add(c.t); add(c.stride); add(c.period);
        for (int i=0;i<c.m;++i) add(c.g[i]);
        for (int i=0;i<c.t;++i) {add(c.base[i]);add(c.col[i]);}
    }
#endif
    else if (n <= 640) {
        tbcc::Compact c;
        c.init(n, k);
        add(c.v);
        add(c.t);
        add(c.stride);
        add(c.period);
        for (int i = 0; i < c.m; i++)
            add(c.g[i]);
        for (int i = 0; i < c.t; i++) {
            add(c.location[i]);
            add(c.col[i]);
        }
    }
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (auto family=block::select(n,k); family!=block::Family::general)
        block::fingerprint(family,n,k,add);
    else if (const auto *profile = native_ldpc::find(n, k)) {
        const auto &g = profile->graph;
        add(g.K);
        add(g.P);
        add(g.H);
        add(g.Z);
        add(g.extra);
        for (int r = 0; r < g.rows(); ++r)
            add(g.start[r]);
        for (int e = 0; e < g.edges(); ++e) {
            add(g.edge[e].col);
            add(g.edge[e].shift);
        }
        for (int j = 0; j < g.Z / 64; ++j)
            add(g.inverse[j]);
    } else if (ldpc::tight(n, k)) {
        ldpc::high::fingerprint(n, k, add);
    } else if (ldpc::rates::Folded::use(n, k)) {
        ldpc::rates::Folded(k).fingerprint(n, add);
    } else if (auto m = ldpc::rates::select(n, k); m.base) {
        ldpc::rates::fingerprint(m, n, k, add);
    } else {
        int index = ldpc::profile_index(n, k);
        auto &g = index < 0 ? ldpc::bank[4] : ldpc::matched_graph(n, k);
        if (index < 0) {
            ldpc::Partition parts(n, k);
            add(parts.period);
            add(parts.count);
            for (int a = 0; a < parts.count; a++) {
                auto b = parts.span(k, a);
                add(b.first);
                add(b.length);
                add(b.parity);
                add(b.checks);
            }
        }
        add(g.K);
        add(g.P);
        add(g.H);
        add(g.Z);
        add(g.map);
        if (n == 2048 && k == 1024)
            add(ldpc::half_z64_stride);
        for (int j = 0; j < g.rows(); j++)
            add(g.start[j]);
        for (int j = 0; j < g.size(); j++) {
            add(g.edge[j].col);
            add(g.edge[j].shift);
        }
        for (auto v : g.inverse)
            add(v);
    }
#endif
    return hash ? hash : 1;
}

static bobcat_status_t encode_frame(int n, int k, const uint8_t *m, uint8_t *cw,
                                    [[maybe_unused]] const uint8_t *cache = nullptr) noexcept {
    using namespace fec::short_wire;
    if (k == 1 || k == n) {
        if (k == 1)
            memset(cw, -int(m[0] & 1), (n + 7) / 8);
        else
            memcpy(cw, m, (n + 7) / 8);
        if (n % 8)
            cw[n / 8] &= (1 << (n % 8)) - 1;
    }
#if BOBCAT_ENABLE_REGIME_SHORT
    else if (n <= 96)
        encode_short(n, k, m, cw, cache);
#endif
    else if (k == n - 1) {
        int stride = formula::stride(n), pos = 0;
        unsigned sum = 0;
        memset(cw, 0, (n + 7) / 8);
        for (int i = 0; i < k; ++i) {
            unsigned bit = formula::bit_bytes(m, i);
            formula::set_bit_bytes(cw, pos, bit);
            sum ^= bit;
            if ((pos += stride) >= n)
                pos -= n;
        }
        formula::set_bit_bytes(cw, pos, sum);
    }
#if BOBCAT_ENABLE_REGIME_TBCC
    else if (n <= 640)
        encode_tbcc(n, k, m, cw, cache);
#if BOBCAT_MAX_BLOCK > 640
    else if (extended_trellis(n,k)) {
        tbcc::extended::Plan c;
        if(cache) memcpy(&c,cache,sizeof c);
        else assert(c.configure(n,k));
        c.send(m,cw);
    }
#endif
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
    else if (auto family=block::select(n,k); family!=block::Family::general)
        block::encode(family,n,k,m,cw);
    else if (const auto *profile = native_ldpc::find(n, k))
        native_ldpc::encode(profile->graph, m, cw);
    else if (ldpc::rates::Folded::use(n, k))
        ldpc::rates::Folded(k).encode(n, m, cw);
    else if (auto match = ldpc::rates::select(n, k); match.base)
        encode_cached(match, n, k, m, cw, cache);
    else if (n == 2048 && k == 1024) {
        uint8_t raw[256];
        ldpc::encode(ldpc::half_z64_graph, n, k, m, raw);
        for (int i = 0; i < 256; ++i)
            cw[i] = raw[i * ldpc::half_z64_stride % 256];
    }
    else if (ldpc::profile_index(n, k) >= 0)
        ldpc::encode(ldpc::matched_graph(n, k), n, k, m, cw);
    else
        ldpc::encode_partition(n, k, m, cw);
#endif
    return BOBCAT_OK;
}
} // namespace
} // namespace bobcat::fec_detail
