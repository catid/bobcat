/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree dlopen Benchmark Adapter & Seeded Vector Generator
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include "bobcat/soft_decision.h"
#define BOBCAT_STANDALONE_ADAPTER 1
#include "../../src/soft_decision/verify/cell_registry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <fstream>
#include <functional>
#include <sstream>
#include <vector>
#if defined(__linux__) && defined(__GLIBC__)
#include <malloc.h>
#endif

#define BOBCAT_ADAPTER_FAIL() do { std::fprintf(stderr, "adapter_bobcat failure at line %d\n", __LINE__); return 1; } while (0)

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
using AdMallocFn = void *(*)(size_t);
using AdCallocFn = void *(*)(size_t, size_t);
using AdReallocFn = void *(*)(void *, size_t);
using AdFreeFn = void (*)(void *);
using AdPosixMemalignFn = int (*)(void **, size_t, size_t);

static AdMallocFn g_ad_malloc = nullptr;
static AdCallocFn g_ad_calloc = nullptr;
static AdReallocFn g_ad_realloc = nullptr;
static AdFreeFn g_ad_free = nullptr;
static AdPosixMemalignFn g_ad_posix_memalign = nullptr;
#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
using AdAlignedAllocFn = void *(*)(size_t, size_t);
static AdAlignedAllocFn g_ad_aligned_alloc = nullptr;
#endif
static volatile uint64_t g_ad_trap_armed = 0u;
static volatile uint64_t g_ad_trap_hits = 0u;

template <typename FnPtr>
static FnPtr ad_resolve_next(const char *name) noexcept {
    void *sym = ::dlsym(RTLD_NEXT, name);
    FnPtr fn = nullptr;
    std::memcpy(&fn, &sym, sizeof(sym));
    return fn;
}
static void ad_init_allocs() noexcept {
    if (!g_ad_malloc) g_ad_malloc = ad_resolve_next<AdMallocFn>("malloc");
    if (!g_ad_calloc) g_ad_calloc = ad_resolve_next<AdCallocFn>("calloc");
    if (!g_ad_realloc) g_ad_realloc = ad_resolve_next<AdReallocFn>("realloc");
    if (!g_ad_free) g_ad_free = ad_resolve_next<AdFreeFn>("free");
    if (!g_ad_posix_memalign) g_ad_posix_memalign = ad_resolve_next<AdPosixMemalignFn>("posix_memalign");
#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
    if (!g_ad_aligned_alloc) g_ad_aligned_alloc = ad_resolve_next<AdAlignedAllocFn>("aligned_alloc");
#endif
}
} // namespace

struct alignas(16) AdBootHdr {
    size_t size;
    size_t pad;
};
static_assert(sizeof(AdBootHdr) == 16u, "AdBootHdr must be 16-byte aligned");

alignas(16) static unsigned char g_ad_boot_buf[8192];
static size_t g_ad_boot_off = 0u;

static inline bool ad_is_boot_ptr(const void *ptr) noexcept {
    const uintptr_t p = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t lo = reinterpret_cast<uintptr_t>(g_ad_boot_buf) + sizeof(AdBootHdr);
    const uintptr_t hi = reinterpret_cast<uintptr_t>(g_ad_boot_buf) + sizeof(g_ad_boot_buf);
    return (p >= lo) && (p < hi);
}

extern "C" {
void *malloc(size_t sz) {
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    if (!g_ad_malloc) ad_init_allocs();
    return g_ad_malloc(sz);
}
void *calloc(size_t n, size_t sz) {
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    if (sz != 0u && n > SIZE_MAX / sz) return nullptr;
    const size_t tot = n * sz;
    if (!g_ad_calloc) {
        const size_t alloc_sz = (tot == 0u) ? size_t{16} : tot;
        if (alloc_sz <= sizeof(g_ad_boot_buf) - sizeof(AdBootHdr) - 15u) {
            const size_t aligned_sz = (alloc_sz + 15u) & ~size_t{15u};
            const size_t total_need = sizeof(AdBootHdr) + aligned_sz;
            if (total_need <= sizeof(g_ad_boot_buf) - g_ad_boot_off) {
                unsigned char *base = g_ad_boot_buf + g_ad_boot_off;
                auto *hdr = reinterpret_cast<AdBootHdr *>(base);
                hdr->size = tot;
                hdr->pad = 0u;
                void *p = base + sizeof(AdBootHdr);
                g_ad_boot_off += total_need;
                std::memset(p, 0, aligned_sz);
                return p;
            }
        }
        ad_init_allocs();
    }
    return g_ad_calloc(n, sz);
}
void *realloc(void *ptr, size_t sz) {
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    if (!g_ad_realloc) ad_init_allocs();
    if (ad_is_boot_ptr(ptr)) {
        if (sz == 0u) return nullptr;
        void *np = g_ad_malloc(sz);
        if (!np) return nullptr;
        const auto *hdr = reinterpret_cast<const AdBootHdr *>(
            static_cast<const unsigned char *>(ptr) - sizeof(AdBootHdr));
        const size_t avail = static_cast<size_t>(
            (g_ad_boot_buf + sizeof(g_ad_boot_buf)) - static_cast<const unsigned char *>(ptr));
        const size_t orig_sz = (hdr->size < avail) ? hdr->size : avail;
        std::memcpy(np, ptr, (sz < orig_sz) ? sz : orig_sz);
        return np;
    }
    return g_ad_realloc(ptr, sz);
}
void free(void *ptr) {
    if (!ptr) return;
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    if (ad_is_boot_ptr(ptr)) return;
    if (!g_ad_free) ad_init_allocs();
    g_ad_free(ptr);
}
int posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (!g_ad_posix_memalign) ad_init_allocs();
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    return g_ad_posix_memalign(memptr, alignment, size);
}
#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
void *aligned_alloc(size_t alignment, size_t size) {
    if (!g_ad_aligned_alloc) ad_init_allocs();
    if (g_ad_trap_armed) g_ad_trap_hits = g_ad_trap_hits + 1ULL;
    return g_ad_aligned_alloc(alignment, size);
}
#endif
} // extern "C"
#endif

namespace {
struct AdapterAllocGuard {
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    bool active = true;
    AdapterAllocGuard() noexcept {
        ad_init_allocs();
        g_ad_trap_hits = 0ULL;
        g_ad_trap_armed = 1ULL;
    }
    uint64_t stop_and_read() noexcept {
        if (!active) return 0ULL;
        g_ad_trap_armed = 0ULL;
        active = false;
        return g_ad_trap_hits;
    }
    bool zero_delta() noexcept { return stop_and_read() == 0ULL; }
    ~AdapterAllocGuard() noexcept { if (active) g_ad_trap_armed = 0ULL; }
#else
    AdapterAllocGuard() = default;
    uint64_t stop_and_read() noexcept { return 0ULL; }
    bool zero_delta() noexcept { return true; }
#endif
};
} // namespace

namespace {

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31u);
    }
    uint32_t uniform(uint32_t bound) {
        return static_cast<uint32_t>(next() % bound);
    }
    double uniform01() {
        return (static_cast<double>(next() >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    }
    double normal01() {
        const double u1 = uniform01();
        const double u2 = uniform01();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.28318530717958647692 * u2);
    }
};

struct BobcatApi {
    void *handle = nullptr;
    decltype(&bobcat_sd_isa_name) isa_name = nullptr;
    decltype(&bobcat_context_init_abi) context_init_abi = nullptr;
    decltype(&bobcat_verify_policy_init) policy_init = nullptr;

    decltype(&bobcat_rs1b_workspace_bytes) rs1b_ws = nullptr;
    decltype(&bobcat_rs1b_encode) rs1b_encode = nullptr;
    decltype(&bobcat_rs1b_decode) rs1b_decode = nullptr;
    decltype(&bobcat_rs1b_decode_soft) rs1b_decode_soft = nullptr;



    decltype(&bobcat_golay_short_workspace_bytes) golay_ws = nullptr;
    decltype(&bobcat_golay_short_encode) golay_encode = nullptr;
    decltype(&bobcat_golay_short_decode_soft) golay_decode_soft = nullptr;

    decltype(&bobcat_viterbi_wava_workspace_bytes) vit_ws = nullptr;
    decltype(&bobcat_viterbi_wava_encode) vit_encode = nullptr;
    decltype(&bobcat_viterbi_wava_decode) vit_decode = nullptr;

    decltype(&bobcat_osd_workspace_bytes) osd_ws = nullptr;
    decltype(&bobcat_osd_encode) osd_encode = nullptr;
    decltype(&bobcat_osd_decode) osd_decode = nullptr;

    decltype(&bobcat_ldpc_hf_workspace_bytes) ldpc_ws = nullptr;
    decltype(&bobcat_ldpc_hf_encode) ldpc_encode = nullptr;
    decltype(&bobcat_ldpc_hf_decode) ldpc_decode = nullptr;

    decltype(&bobcat_adsb_workspace_bytes) adsb_ws = nullptr;
    decltype(&bobcat_adsb_decode) adsb_decode = nullptr;

    bool load(const char *so_path) {
        handle = dlopen(so_path, RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            std::fprintf(stderr, "dlopen(%s) failed: %s\n", so_path, dlerror());
            return false;
        }
#define LOAD_SYM(field, sym)                                                     \
    do {                                                                         \
        field = reinterpret_cast<decltype(field)>(dlsym(handle, #sym));          \
        if (!field) {                                                            \
            std::fprintf(stderr, "dlsym(%s) failed: %s\n", #sym, dlerror());     \
            return false;                                                        \
        }                                                                        \
    } while (0)
        LOAD_SYM(isa_name, bobcat_sd_isa_name);
        LOAD_SYM(context_init_abi, bobcat_context_init_abi);
        LOAD_SYM(policy_init, bobcat_verify_policy_init);
        LOAD_SYM(rs1b_ws, bobcat_rs1b_workspace_bytes);
        LOAD_SYM(rs1b_encode, bobcat_rs1b_encode);
        LOAD_SYM(rs1b_decode, bobcat_rs1b_decode);
        LOAD_SYM(rs1b_decode_soft, bobcat_rs1b_decode_soft);

        LOAD_SYM(golay_ws, bobcat_golay_short_workspace_bytes);
        LOAD_SYM(golay_encode, bobcat_golay_short_encode);
        LOAD_SYM(golay_decode_soft, bobcat_golay_short_decode_soft);
        LOAD_SYM(vit_ws, bobcat_viterbi_wava_workspace_bytes);
        LOAD_SYM(vit_encode, bobcat_viterbi_wava_encode);
        LOAD_SYM(vit_decode, bobcat_viterbi_wava_decode);
        LOAD_SYM(osd_ws, bobcat_osd_workspace_bytes);
        LOAD_SYM(osd_encode, bobcat_osd_encode);
        LOAD_SYM(osd_decode, bobcat_osd_decode);
        LOAD_SYM(ldpc_ws, bobcat_ldpc_hf_workspace_bytes);
        LOAD_SYM(ldpc_encode, bobcat_ldpc_hf_encode);
        LOAD_SYM(ldpc_decode, bobcat_ldpc_hf_decode);
        LOAD_SYM(adsb_ws, bobcat_adsb_workspace_bytes);
        LOAD_SYM(adsb_decode, bobcat_adsb_decode);
#undef LOAD_SYM
        return true;
    }
};

struct AlignedBuf {
    uint8_t *ptr = nullptr;
    size_t cap = 0u;
    explicit AlignedBuf(size_t bytes) {
        cap = ((bytes + 63u) / 64u) * 64u;
        if (cap == 0u) cap = 64u;
        ptr = static_cast<uint8_t *>(bench_alloc64(bytes));
        if (!ptr) {
            std::fprintf(stderr, "OOM AlignedBuf(%zu)\n", bytes);
            std::exit(2);
        }
        std::memset(ptr, 0, cap);
    }
    ~AlignedBuf() { std::free(ptr); }
    bobcat_rw_t rw(size_t n) const { return { ptr, n }; }
};

static constexpr uint16_t kQrFormatWords[32] = {
    0x5412u, 0x5125u, 0x5e7cu, 0x5b4bu, 0x45f9u, 0x40ceu, 0x4f97u, 0x4aa0u,
    0x77c4u, 0x72f3u, 0x7daau, 0x789du, 0x662fu, 0x6318u, 0x6c41u, 0x6976u,
    0x1689u, 0x13beu, 0x1ce7u, 0x19d0u, 0x0762u, 0x0255u, 0x0d0cu, 0x083bu,
    0x355fu, 0x3068u, 0x3f31u, 0x3a06u, 0x24b4u, 0x2183u, 0x2edau, 0x2bedu
};

static void append_adsb_crc24(uint8_t frame14[14]) {
    frame14[11] = frame14[12] = frame14[13] = 0u;
    uint32_t rem = 0u;
    for (uint32_t b = 0u; b < 88u; ++b) {
        const uint32_t bit = bench_get_bit_msb(frame14, b);
        const uint32_t top = ((rem >> 23u) & 1u) ^ bit;
        rem = ((rem << 1u) & 0xFFFFFFu) ^ (top ? 0xFFF409u : 0u);
    }
    frame14[11] = static_cast<uint8_t>((rem >> 16u) & 0xFFu);
    frame14[12] = static_cast<uint8_t>((rem >> 8u) & 0xFFu);
    frame14[13] = static_cast<uint8_t>(rem & 0xFFu);
}

static int16_t clamp_q8(double val) {
    long v = std::lround(val);
    if (v > 32767L) v = 32767L;
    if (v < -32767L) v = -32767L;
    if (v == 0L) v = 1L;
    return static_cast<int16_t>(v);
}

/* Pack valid WSJT-X Type-1 77-bit FT8 message ("K1ABC W9XYZ ENxx") */
static void make_valid_ft8_type1_msg77(uint32_t idx, uint8_t out10[10]) {
    static constexpr uint32_t kBase = 2063592u + 4194304u;
    auto pack_std_call = [&](uint32_t i1, uint32_t i2, uint32_t d, uint32_t i4, uint32_t i5, uint32_t i6) -> uint32_t {
        uint32_t n = i1;
        n = n * 36u + i2;
        n = n * 10u + d;
        n = n * 27u + i4;
        n = n * 27u + i5;
        n = n * 27u + i6;
        return kBase + n;
    };
    /* i1=21 (K), i2=10 (A) + offset avoiding Q=26, digit 0..9, suffix A..Z (1..26) */
    const uint32_t c1 = pack_std_call(21u, 10u + (idx % 15u), idx % 10u, 1u + (idx % 25u), 2u + ((idx * 3u) % 24u), 3u + ((idx * 7u) % 23u));
    const uint32_t c2 = pack_std_call(33u, 11u + ((idx * 5u) % 14u), (idx + 3u) % 10u, 4u + ((idx * 2u) % 22u), 5u + ((idx * 5u) % 21u), 1u + (idx % 25u));
    const uint32_t n29a = (c1 << 1u) | 0u;
    const uint32_t n29b = (c2 << 1u) | 0u;
    const uint32_t ir = idx & 1u;
    const uint32_t igrid4 = (1200u + idx * 137u) % 32400u;
    const uint32_t i3 = 1u;

    std::memset(out10, 0, 10u);
    out10[0] = static_cast<uint8_t>((n29a >> 21u) & 0xFFu);
    out10[1] = static_cast<uint8_t>((n29a >> 13u) & 0xFFu);
    out10[2] = static_cast<uint8_t>((n29a >> 5u) & 0xFFu);
    out10[3] = static_cast<uint8_t>(((n29a & 0x1Fu) << 3u) | ((n29b >> 26u) & 0x07u));
    out10[4] = static_cast<uint8_t>((n29b >> 18u) & 0xFFu);
    out10[5] = static_cast<uint8_t>((n29b >> 10u) & 0xFFu);
    out10[6] = static_cast<uint8_t>((n29b >> 2u) & 0xFFu);
    out10[7] = static_cast<uint8_t>(((n29b & 0x03u) << 6u) | ((ir & 1u) << 5u) | ((igrid4 >> 10u) & 0x1Fu));
    out10[8] = static_cast<uint8_t>((igrid4 >> 2u) & 0xFFu);
    out10[9] = static_cast<uint8_t>(((igrid4 & 0x03u) << 6u) | ((i3 & 0x07u) << 3u));
}

static std::string g_cell_bounds_path;

static void init_analytic_policy(const BobcatApi &api, bobcat_verify_policy_t *pol, uint32_t fa_bits = 20u, uint32_t looks = 2u) {
    if (api.policy_init(pol) != BOBCAT_OK) {
        std::fprintf(stderr, "bobcat_verify_policy_init failed\n");
        std::exit(2);
    }
    pol->tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol->calibration_id = 0u;
    pol->fa_bits = fa_bits;
    pol->odds_bits = 0u;
    pol->looks = looks;
    pol->required_checks = BOBCAT_CHECK_REENCODE;
}

struct ParsedCellRecord {
    uint32_t calibration_id;
    bobcat::verify::DecoderCellSpec spec;
    uint32_t model;
    uint32_t fa_bits;
    uint32_t odds_bits;
    uint32_t looks;
    int32_t  es_n0_cdb;
    uint32_t min_es_n0_q20;
};

static std::vector<ParsedCellRecord> load_cell_records(const std::string &inc_path) {
    std::vector<ParsedCellRecord> recs;
    if (inc_path.empty()) return recs;
    std::ifstream ifs(inc_path);
    if (!ifs) return recs;
    std::string line;
    bool in_table = false;
    while (std::getline(ifs, line)) {
        if (line.find("kCalibratedCells") != std::string::npos) {
            in_table = true;
            continue;
        }
        if (!in_table) continue;
        if (line.find("};") != std::string::npos) break;
        if (line.find("DecoderCellSpec") == std::string::npos) continue;
        // Extract all comma-separated integer literals on this record line
        for (char &ch : line) {
            if (ch == '{' || ch == '}') ch = ' ';
        }
        const auto pos_dcs = line.find("DecoderCellSpec");
        if (pos_dcs != std::string::npos) {
            line.replace(pos_dcs, std::strlen("DecoderCellSpec"), " ");
        }
        std::vector<uint64_t> nums;
        std::stringstream ss(line);
        std::string tok;
        while (std::getline(ss, tok, static_cast<char>(44))) {
            size_t s = tok.find_first_not_of(" \t");
            if (s == std::string::npos) continue;
            char *endp = nullptr;
            unsigned long long val = std::strtoull(tok.c_str() + s, &endp, 0);
            if (endp != tok.c_str() + s) {
                nums.push_back(static_cast<uint64_t>(val));
            }
        }
        // Layout: [0]=cal_id, [1]=family, [2]=llr_widths, [3..8]=param[6], [9..12]=digest[4],
        //         [13]=model, [14]=fa, [15]=odds, [16]=looks, [17]=min_cands, [18]=min_np_excess_q16,
        //         [19]=l_lo_q48, [20]=u_hi_q48, [21]=es_n0_cdb, [22]=min_es_n0_q20
        if (nums.size() >= 23u) {
            ParsedCellRecord pr{};
            pr.calibration_id = static_cast<uint32_t>(nums[0]);
            pr.spec.family = static_cast<uint32_t>(nums[1]);
            pr.spec.llr_widths = static_cast<uint32_t>(nums[2]);
            for (size_t i = 0u; i < 6u; ++i) pr.spec.param[i] = nums[3u + i];
            for (size_t i = 0u; i < 4u; ++i) pr.spec.digest[i] = nums[9u + i];
            pr.model = static_cast<uint32_t>(nums[13]);
            pr.fa_bits = static_cast<uint32_t>(nums[14]);
            pr.odds_bits = static_cast<uint32_t>(nums[15]);
            pr.looks = static_cast<uint32_t>(nums[16]);
            pr.es_n0_cdb = static_cast<int32_t>(nums[21]);
            pr.min_es_n0_q20 = static_cast<uint32_t>(nums[22]);
            recs.push_back(pr);
        }
    }
    return recs;
}

static bool bind_preregistered_cell_policy(
    const BobcatApi &api,
    const bobcat::verify::DecoderCellSpec &decoder_spec,
    uint32_t model,
    uint32_t fa_bits,
    uint32_t odds_bits,
    uint32_t looks,
    int32_t operating_es_n0_cdb,
    bobcat_verify_policy_t *out_pol) {
    const double esn0_lin = std::pow(10.0, static_cast<double>(operating_es_n0_cdb) / 1000.0);
    const uint32_t operating_es_n0_q20 = static_cast<uint32_t>(
        std::floor(esn0_lin * 1048576.0));
    const auto recs = load_cell_records(g_cell_bounds_path);
    for (const auto &r : recs) {
        if (r.spec.equals(decoder_spec) &&
            r.model == model &&
            r.fa_bits == fa_bits &&
            r.odds_bits == odds_bits &&
            r.looks == looks) {
            if (operating_es_n0_q20 == 0u || operating_es_n0_q20 < r.min_es_n0_q20) {
                std::fprintf(stderr,
                             "Operating Es/N0=%d cdb (q20=%u) below calibrated floor %d cdb (q20=%u) for cell 0x%08x\n",
                             operating_es_n0_cdb, operating_es_n0_q20, r.es_n0_cdb, r.min_es_n0_q20, r.calibration_id);
                return false;
            }
            bobcat_verify_policy_t p{};
            init_analytic_policy(api, &p, fa_bits, looks);
            p.model = model;
            p.tail_mode = BOBCAT_TAIL_CELL;
            p.calibration_id = r.calibration_id;
            p.odds_bits = odds_bits;
            bobcat::verify::set_policy_es_n0_q20(&p, operating_es_n0_q20);
            *out_pol = p;
            return true;
        }
    }
    std::fprintf(stderr, "Missing preregistered cell for family=%u model=%u fa=%u odds=%u looks=%u in %s\n",
                 decoder_spec.family, model, fa_bits, odds_bits, looks, g_cell_bounds_path.c_str());
    return false;
}

struct RsSpec {
    const char *id;
    uint32_t n, k, poly, fcr, prim, basis, errs;
};

static const RsSpec kRsSpecs[5] = {
    { "rs_qr_26_19_hard",       26u,  19u, 0x11Du,   0u,  1u, BOBCAT_BASIS_POLY,        3u },
    { "rs_qr_44_28_hard",       44u,  28u, 0x11Du,   0u,  1u, BOBCAT_BASIS_POLY,        8u },
    { "rs_dm_60_36_hard",       60u,  36u, 0x12Du,   1u,  1u, BOBCAT_BASIS_POLY,       12u },
    { "rs_cimbar_155_125_hard",155u, 125u, 0x11Du,   1u,  1u, BOBCAT_BASIS_POLY,       15u },
    { "rs_ccsds_255_223_hard", 255u, 223u, 0x187u, 112u, 11u, BOBCAT_BASIS_CCSDS_DUAL, 16u },
};

static int generate_all_vectors(const BobcatApi &api, const std::string &dir) {
    constexpr uint32_t F = 64u;
    bobcat_context_t ctx{};
    if (api.context_init_abi(&ctx, BOBCAT_ISA_AUTO, 0u, BOBCAT_ABI_VERSION) != BOBCAT_OK) {
        std::fprintf(stderr, "bobcat_context_init failed\n");
        BOBCAT_ADAPTER_FAIL();
    }
    AlignedBuf ws(4u * 1024u * 1024u);
    alignas(64) int16_t ref128[128];
    for (int i = 0; i < 128; ++i) ref128[i] = 2400;

    /* 1. Five Hard RS workloads */
    for (size_t s = 0; s < 5u; ++s) {
        const RsSpec &rs = kRsSpecs[s];
        bobcat_rs1b_params_t p{};
        p.n = rs.n; p.k = rs.k;
        p.polynomial = rs.poly; p.fcr = rs.fcr; p.prim = rs.prim; p.basis = rs.basis;
        size_t wbytes = 0u;
        if (api.rs1b_ws(&p, 1u, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

        SplitMix64 rng(0xB0BCA70001ULL + s * 1009ULL);
        std::vector<uint8_t> inputs(F * rs.n);
        std::vector<uint8_t> msgs(F * rs.k);
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * rs.k;
            uint8_t cw[255]{};
            for (uint32_t j = 0; j < rs.k; ++j) m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            if (api.rs1b_encode(&ctx, &p, 1u, { m, rs.k }, ws.rw(wbytes), { cw, rs.n }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            uint8_t *rx = inputs.data() + f * rs.n;
            std::memcpy(rx, cw, rs.n);
            std::vector<uint32_t> perm(rs.n);
            for (uint32_t j = 0; j < rs.n; ++j) perm[j] = j;
            for (uint32_t e = 0; e < rs.errs; ++e) {
                uint32_t pick = e + rng.uniform(rs.n - e);
                std::swap(perm[e], perm[pick]);
                uint8_t delta = static_cast<uint8_t>(1u + rng.uniform(255u));
                rx[perm[e]] ^= delta;
            }
            uint8_t dec[255]{};
            bobcat_hard_result_t rep{};
            if (api.rs1b_decode(&ctx, &p, 1u, { rx, rs.n }, { nullptr, 0u }, ws.rw(wbytes), { dec, rs.n }, &rep, 1u) != BOBCAT_OK ||
                std::memcmp(dec, m, rs.k) != 0) {
                std::fprintf(stderr, "Self-verify failed on %s frame %u\n", rs.id, f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/" + rs.id + ".bin";
        if (bench_write_vec_bank(path.c_str(), F, rs.n, 1u, rs.k, rs.n, rs.k, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 2. Soft RS(44,28) 64-lane GMD-Chase */
    {
        bobcat_rs1b_params_t p{};
        p.n = 44u; p.k = 28u; p.polynomial = 0x11Du; p.fcr = 0u; p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY; p.soft_mode = BOBCAT_RS_GMD_CHASE;
        size_t wbytes = 0u;
        if (api.rs1b_ws(&p, 1u, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_rs1b_cell_tag(p),
                BOBCAT_MODEL_SIGN, 20u, 8u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();

        SplitMix64 rng(0xB0BCA70100ULL);
        std::vector<int16_t> inputs(F * 352u);
        std::vector<uint8_t> msgs(F * 28u);
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * 28u;
            uint8_t cw[44]{};
            for (uint32_t j = 0; j < 28u; ++j) m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            if (api.rs1b_encode(&ctx, &p, 1u, { m, 28u }, ws.rw(wbytes), { cw, 44u }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            int16_t *llr = inputs.data() + f * 352u;
            for (uint32_t b = 0; b < 352u; ++b) {
                const int sgn = (bench_get_bit_msb(cw, b) == 0u) ? 1 : -1;
                llr[b] = clamp_q8(sgn * (2400.0 + 140.0 * rng.normal01()));
            }
            /* Corrupt 8 distinct bytes (within hard t=8 & soft Chase64) */
            uint32_t perm[44];
            for (uint32_t j = 0; j < 44u; ++j) perm[j] = j;
            for (uint32_t e = 0; e < 6u; ++e) {
                uint32_t pick = e + rng.uniform(44u - e);
                std::swap(perm[e], perm[pick]);
                const uint32_t bit_in_byte = rng.uniform(8u);
                const uint32_t bidx = perm[e] * 8u + bit_in_byte;
                llr[bidx] = static_cast<int16_t>((llr[bidx] > 0) ? -140 : 140);
            }
            if (f == 0u) {
                if (!bind_preregistered_cell_policy(
                        api, bobcat::verify::make_rs1b_cell_tag(p),
                        BOBCAT_MODEL_SIGN, 20u, 8u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
            }
            bobcat_rx_t rx{ &pol, { llr, 352u, 16u }, { nullptr, 0u, 0u } };
            uint8_t dec[44]{};
            bobcat_soft_result_t rep{};
            if (api.rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, ws.rw(wbytes), { dec, 44u }, &rep, 1u) != BOBCAT_OK ||
                !rep.verify.accepted || std::memcmp(dec, m, 28u) != 0) {
                std::fprintf(stderr, "Self-verify failed on rs_qr_44_28_soft frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/rs_qr_44_28_soft.bin";
        if (bench_write_vec_bank(path.c_str(), F, 352u, 2u, 28u, 44u, 28u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 3. QR Format (30,5) 2-copy */
    {
        bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
        size_t wbytes = 0u;
        if (api.golay_ws(&qp, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_qr_header_cell_tag(BOBCAT_SHORT_QR_FORMAT, 2u),
                BOBCAT_MODEL_SIGN, 20u, 6u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();

        SplitMix64 rng(0xB0BCA70200ULL);
        std::vector<int16_t> inputs(F * 30u);
        std::vector<uint8_t> msgs(F);
        for (uint32_t f = 0; f < F; ++f) {
            const uint8_t sym = static_cast<uint8_t>(f & 31u);
            msgs[f] = sym;
            const uint16_t w15 = kQrFormatWords[sym];
            int16_t *llr = inputs.data() + f * 30u;
            for (uint32_t i = 0; i < 30u; ++i) {
                const uint32_t bit = (w15 >> (14u - (i % 15u))) & 1u;
                llr[i] = clamp_q8(((bit == 0u) ? 1.0 : -1.0) * (1600.0 + 120.0 * rng.normal01()));
            }
            /* Inject 1 bit error in copy 0 and 1 bit error in copy 1 (satisfying 30-bit fa_bits=20 NP gate!) */
            uint32_t c0_p0 = rng.uniform(15u);
            uint32_t c1_p0 = rng.uniform(15u);
            llr[c0_p0] = static_cast<int16_t>((llr[c0_p0] > 0) ? -180 : 180);
            llr[15u + c1_p0] = static_cast<int16_t>((llr[15u + c1_p0] > 0) ? -180 : 180);
            bobcat_rx_t rx{ &pol, { llr, 30u, 16u }, { nullptr, 0u, 0u } };
            uint8_t out_val = 0xFFu;
            bobcat_soft_result_t rep{};
            if (api.golay_decode_soft(&ctx, &qp, &rx, ws.rw(wbytes), { &out_val, 1u }, &rep) != BOBCAT_OK ||
                !rep.verify.accepted || (out_val >> 3u) != sym) {
                std::fprintf(stderr, "Self-verify failed on qr_format_30_5 frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/qr_format_30_5.bin";
        if (bench_write_vec_bank(path.c_str(), F, 30u, 2u, 1u, 30u, 5u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 4. M17 Golay (24,12) Soft */
    {
        bobcat_golay_short_params_t gp{};
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        size_t wbytes = 0u;
        if (api.golay_ws(&gp, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_golay_short_cell_tag(gp),
                BOBCAT_MODEL_SIGN, 20u, 6u, 2u, 800, &pol)) BOBCAT_ADAPTER_FAIL();

        SplitMix64 rng(0xB0BCA70300ULL);
        std::vector<int16_t> inputs(F * 24u);
        std::vector<uint8_t> msgs(F * 2u);
        for (uint32_t f = 0; f < F; ++f) {
            const uint16_t m12 = static_cast<uint16_t>((f * 73u + 0x2A5u) & 0xFFFu);
            uint8_t *m = msgs.data() + f * 2u;
            m[0] = static_cast<uint8_t>((m12 >> 4u) & 0xFFu);
            m[1] = static_cast<uint8_t>((m12 & 0x0Fu) << 4u);
            uint8_t cw[3]{};
            if (api.golay_encode(&ctx, &gp, { m, 2u }, ws.rw(wbytes), { cw, 3u }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            int16_t *llr = inputs.data() + f * 24u;
            for (uint32_t i = 0; i < 24u; ++i) {
                const int sgn = (bench_get_bit_msb(cw, i) == 0u) ? 1 : -1;
                llr[i] = clamp_q8(sgn * (2200.0 + 100.0 * rng.normal01()));
            }
            /* Flip 3 least-reliable positions (+ a 4th soft error on half the frames) */
            uint32_t perm[24];
            for (uint32_t i = 0; i < 24u; ++i) perm[i] = i;
            const uint32_t nerr = (f & 1u) ? 4u : 3u;
            for (uint32_t e = 0; e < nerr; ++e) {
                uint32_t pick = e + rng.uniform(24u - e);
                std::swap(perm[e], perm[pick]);
                llr[perm[e]] = static_cast<int16_t>((llr[perm[e]] > 0) ? -140 : 140);
            }
            bobcat_rx_t rx{ &pol, { llr, 24u, 16u }, { ref128, 64u, 16u } };
            uint8_t dec[2]{};
            bobcat_soft_result_t rep{};
            if (api.golay_decode_soft(&ctx, &gp, &rx, ws.rw(wbytes), { dec, 2u }, &rep) != BOBCAT_OK ||
                !rep.verify.accepted || std::memcmp(dec, m, 2u) != 0) {
                std::fprintf(stderr, "Self-verify failed on golay_m17_24_12_soft frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/golay_m17_24_12_soft.bin";
        if (bench_write_vec_bank(path.c_str(), F, 24u, 2u, 2u, 24u, 12u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 5. Viterbi K=7 (1024b) Soft */
    {
        bobcat_viterbi_wava_params_t pk7{};
        pk7.constraint = 7u;
        pk7.data_bits = 1024u;
        pk7.g0 = 0x6du;
        pk7.g1 = 0x4fu;
        pk7.termination = BOBCAT_ZERO_TAIL;
        pk7.puncture = 1ULL;
        pk7.period = 1u;
        pk7.list = 1u;
        size_t wbytes = 0u;
        if (api.vit_ws(&pk7, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 20u, 2u);

        SplitMix64 rng(0xB0BCA70400ULL);
        std::vector<int16_t> inputs(F * 2060u);
        std::vector<uint8_t> msgs(F * 128u);
        /* Eb/N0 = 5.5 dB, rate = 1/2 => Es/N0 = 2.5 dB = 1.77828 => sigma = 1/sqrt(2*Es/N0) = 0.5303 */
        const double esn0 = std::pow(10.0, 2.5 / 10.0);
        const double sigma = std::sqrt(1.0 / (2.0 * esn0));
        const double scale_q8 = (2.0 / (sigma * sigma * std::log(2.0))) * 128.0;

        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * 128u;
            for (uint32_t j = 0; j < 128u; ++j) m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            uint8_t cw[258]{};
            if (api.vit_encode(&ctx, &pk7, { m, 128u }, ws.rw(wbytes), { cw, 258u }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            int16_t *llr = inputs.data() + f * 2060u;
            for (uint32_t b = 0; b < 2060u; ++b) {
                const double bpsk = (bench_get_bit_msb(cw, b) == 0u) ? 1.0 : -1.0;
                const double y = bpsk + sigma * rng.normal01();
                llr[b] = clamp_q8(y * scale_q8);
            }
            if (f == 0u) {
                if (!bind_preregistered_cell_policy(
                        api, bobcat::verify::make_viterbi_wava_cell_tag(pk7),
                        BOBCAT_MODEL_SIGN, 20u, 6u, 1u, 250, &pol)) BOBCAT_ADAPTER_FAIL();
            }
            bobcat_rx_t rx{ &pol, { llr, 2060u, 16u }, { ref128, 128u, 16u } };
            uint8_t dec[128]{};
            bobcat_soft_result_t rep{};
            if (api.vit_decode(&ctx, &pk7, &rx, ws.rw(wbytes), { dec, 128u }, &rep) != BOBCAT_OK ||
                !rep.verify.accepted || std::memcmp(dec, m, 128u) != 0) {
                std::fprintf(stderr, "Self-verify failed on viterbi_k7_1024_soft frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/viterbi_k7_1024_soft.bin";
        if (bench_write_vec_bank(path.c_str(), F, 2060u, 2u, 128u, 2060u, 1024u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 6. WAVA K=9 (128,64) Tail-Biting Soft */
    {
        bobcat_viterbi_wava_params_t pk9{};
        pk9.constraint = 9u;
        pk9.data_bits = 64u;
        pk9.g0 = 0x1afu;
        pk9.g1 = 0x11du;
        pk9.termination = BOBCAT_TAIL_BITING;
        pk9.puncture = 1ULL;
        pk9.period = 1u;
        pk9.list = 1u;
        size_t wbytes = 0u;
        if (api.vit_ws(&pk9, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 20u, 2u);

        SplitMix64 rng(0xB0BCA70500ULL);
        std::vector<int16_t> inputs(F * 128u);
        std::vector<uint8_t> msgs(F * 8u);
        /* Unconditioned single-draw Box-Muller AWGN at Es/N0 = 4.6 dB (zero decoder filtering!) */
        const double esn0 = std::pow(10.0, 4.6 / 10.0);
        const double sigma = std::sqrt(1.0 / (2.0 * esn0));
        const double scale_q8 = (2.0 / (sigma * sigma * std::log(2.0))) * 128.0;

        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * 8u;
            uint8_t cw[16]{};
            int16_t *llr = inputs.data() + f * 128u;
            for (uint32_t j = 0; j < 8u; ++j) m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            if (api.vit_encode(&ctx, &pk9, { m, 8u }, ws.rw(wbytes), { cw, 16u }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
            for (uint32_t b = 0; b < 128u; ++b) {
                const double bpsk = (bench_get_bit_msb(cw, b) == 0u) ? 1.0 : -1.0;
                const double y = bpsk + sigma * rng.normal01();
                llr[b] = clamp_q8(y * scale_q8);
            }
        }
        std::string path = dir + "/wava_k9_64_soft.bin";
        if (bench_write_vec_bank(path.c_str(), F, 128u, 2u, 8u, 128u, 64u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 7. eBCH(128,64) Soft (8 bit errors in bits 0..126 -> <= t=10 for BCH(127,64)) */
    {
        bobcat_osd_params_t posd{};
        posd.profile = BOBCAT_OSD_EBCH128;
        posd.order = 2u;
        posd.n = 128u;
        posd.k = 64u;
        size_t wbytes = 0u;
        if (api.osd_ws(&posd, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 20u, 2u);

        SplitMix64 rng(0xB0BCA70600ULL);
        std::vector<int16_t> inputs(F * 128u);
        std::vector<uint8_t> msgs(F * 8u);
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * 8u;
            for (uint32_t j = 0; j < 8u; ++j) m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            uint8_t cw[16]{};
            if (api.osd_encode(&ctx, &posd, { m, 8u }, ws.rw(wbytes), { cw, 16u }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            int16_t *llr = inputs.data() + f * 128u;
            for (uint32_t b = 0; b < 128u; ++b) {
                const int sgn = (bench_get_bit_msb(cw, b) == 0u) ? 1 : -1;
                llr[b] = clamp_q8(sgn * (2200.0 + 140.0 * rng.normal01()));
            }
            uint32_t perm[127];
            for (uint32_t b = 0; b < 127u; ++b) perm[b] = b;
            for (uint32_t e = 0; e < 8u; ++e) {
                uint32_t pick = e + rng.uniform(127u - e);
                std::swap(perm[e], perm[pick]);
                llr[perm[e]] = static_cast<int16_t>((llr[perm[e]] > 0) ? -130 : 130);
            }
            if (f == 0u) {
                if (!bind_preregistered_cell_policy(
                        api, bobcat::verify::make_osd_cell_tag(posd),
                        BOBCAT_MODEL_SIGN, 20u, 6u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
            }
            bobcat_rx_t rx{ &pol, { llr, 128u, 16u }, { nullptr, 0u, 0u } };
            uint8_t dec[8]{};
            bobcat_soft_result_t rep{};
            if (api.osd_decode(&ctx, &posd, &rx, ws.rw(wbytes), { dec, 8u }, &rep) != BOBCAT_OK ||
                !rep.verify.accepted || std::memcmp(dec, m, 8u) != 0) {
                std::fprintf(stderr, "Self-verify failed on ebch_128_64_soft frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/ebch_128_64_soft.bin";
        if (bench_write_vec_bank(path.c_str(), F, 128u, 2u, 8u, 128u, 64u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 8. Iterative LDPC Profiles (BOTH Clean AND Noisy Operating-SNR Cells!) */
    struct LdpcBenchProfile {
        const char *clean_id;
        const char *noisy_id;
        uint32_t graph;
        uint32_t n_bits;
        uint32_t u_bits;
        uint32_t msg_bytes;
        uint32_t cw_bytes;
        double noisy_esn0_db;
        uint32_t min_flips;
        uint32_t max_flips;
    };
    static const LdpcBenchProfile kLdpcProfiles[4] = {
        { "ldpc_ft8_174_91_clean",      "ldpc_ft8_174_91_noisy",      BOBCAT_LDPC_FT8,    174u,  77u, 10u, 22u, 2.7,  0u, 999u },
        { "ldpc_datac0_256_112_clean",  "ldpc_datac0_256_112_noisy",  BOBCAT_LDPC_DATAC0, 256u, 112u, 14u, 32u, 3.0,  0u, 999u },
        { "ldpc_hra112_224_112_clean",  "ldpc_hra112_224_112_noisy",  BOBCAT_LDPC_HRA112, 224u, 112u, 14u, 28u, 3.4,  0u, 999u },
        { "ldpc_tc128_128_64_clean",    "ldpc_tc128_128_64_noisy",    BOBCAT_LDPC_TC128,  128u,  64u,  8u, 16u, 2.9,  0u, 999u },
    };

    for (size_t lp_idx = 0; lp_idx < 4u; ++lp_idx) {
        const LdpcBenchProfile &lp = kLdpcProfiles[lp_idx];
        bobcat_ldpc_hf_params_t p_bp{
            lp.graph, 25u, 0u, 0u };
        bobcat_ldpc_hf_params_t p_osd = p_bp;
        p_osd.order = 2u;
        size_t wbytes = 0u;
        if (api.ldpc_ws(&p_osd, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 20u, 2u);

        SplitMix64 rng(0xB0BCA70800ULL + lp_idx * 4099ULL);
        std::vector<int16_t> clean_in(F * lp.n_bits);
        std::vector<int16_t> noisy_in(F * lp.n_bits);
        std::vector<uint8_t> msgs(F * lp.msg_bytes);

        const double esn0 = std::pow(10.0, lp.noisy_esn0_db / 10.0);
        const double sigma = std::sqrt(1.0 / (2.0 * esn0));
        const double scale_q8 = (2.0 / (sigma * sigma * std::log(2.0))) * 192.0;

        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *m = msgs.data() + f * lp.msg_bytes;
            if (lp.graph == BOBCAT_LDPC_FT8) {
                make_valid_ft8_type1_msg77(f + 1u, m);
            } else {
                for (uint32_t j = 0; j < lp.msg_bytes; ++j) {
                    m[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
                }
                if (m[0] == 0u) m[0] = 0x5Au;
            }
            uint8_t cw[32]{};
            if (api.ldpc_encode(&ctx, &p_bp, { m, lp.msg_bytes }, ws.rw(wbytes), { cw, lp.cw_bytes }) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();

            /* Clean cell: high SNR, 0 hard sign flips */
            int16_t *cllr = clean_in.data() + f * lp.n_bits;
            for (uint32_t b = 0; b < lp.n_bits; ++b) {
                const int sgn = (bench_get_bit_msb(cw, b) == 0u) ? 1 : -1;
                cllr[b] = clamp_q8(sgn * (1400.0 + 80.0 * std::abs(rng.normal01())));
            }
            if (f == 0u) {
                const uint32_t odds_bp = (lp.graph == BOBCAT_LDPC_FT8) ? 6u : 8u;
                if (!bind_preregistered_cell_policy(
                        api, bobcat::verify::make_ldpc_hf_cell_tag(p_bp),
                        BOBCAT_MODEL_SIGN, 20u, odds_bp, 2u, 900, &pol)) BOBCAT_ADAPTER_FAIL();
            }
            {
                bobcat_rx_t rx{ &pol, { cllr, lp.n_bits, 16u }, { ref128, 64u, 16u } };
                uint8_t dec[16]{};
                bobcat_soft_result_t rep{};
                if (api.ldpc_decode(&ctx, &p_bp, &rx, ws.rw(wbytes), { dec, lp.msg_bytes }, &rep) != BOBCAT_OK ||
                    !rep.verify.accepted || std::memcmp(dec, m, lp.msg_bytes) != 0) {
                    std::fprintf(stderr, "Self-verify failed on %s frame %u\n", lp.clean_id, f);
                    BOBCAT_ADAPTER_FAIL();
                }
            }

            /* Decoder-independent single-draw Box-Muller AWGN noisy frame (ZERO decoder conditioning! BC-P1-05) */
            int16_t *nllr = noisy_in.data() + f * lp.n_bits;
            (void)lp.min_flips;
            (void)lp.max_flips;
            for (uint32_t b = 0; b < lp.n_bits; ++b) {
                const double bpsk = (bench_get_bit_msb(cw, b) == 0u) ? 1.0 : -1.0;
                const double y = bpsk + sigma * rng.normal01();
                nllr[b] = clamp_q8(y * scale_q8);
            }
        }
        std::string cpath = dir + "/" + lp.clean_id + ".bin";
        std::string npath = dir + "/" + lp.noisy_id + ".bin";
        if (bench_write_vec_bank(cpath.c_str(), F, lp.n_bits, 2u, lp.msg_bytes, lp.n_bits, lp.u_bits, clean_in.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
        if (bench_write_vec_bank(npath.c_str(), F, lp.n_bits, 2u, lp.msg_bytes, lp.n_bits, lp.u_bits, noisy_in.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    /* 9. ADS-B DF17 (112b) 2-Bit Error Repair */
    {
        bobcat_context_t ctx_adsb{};
        if (api.context_init_abi(&ctx_adsb, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_ABI_VERSION) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_adsb_params_t ap{
            BOBCAT_EXPERIMENTAL_ADSB,
            0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
        size_t wbytes = 0u;
        if (api.adsb_ws(&ap, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 24u, 1u);
        pol.odds_bits = 10u;
        alignas(64) int16_t sums[112], pre16[16];
        for (int i = 0; i < 112; ++i) sums[i] = 4096;
        for (int i = 0; i < 16; ++i) pre16[i] = 3200;

        SplitMix64 rng(0xB0BCA70900ULL);
        std::vector<int16_t> inputs(F * 112u);
        std::vector<uint8_t> msgs(F * 14u);
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *df17 = msgs.data() + f * 14u;
            df17[0] = 0x8Du;
            df17[1] = 0xABu; df17[2] = 0xCDu; df17[3] = 0xEFu;
            df17[4] = 0x58u;
            for (uint32_t j = 5; j < 11u; ++j) df17[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            append_adsb_crc24(df17);

            int16_t *llr = inputs.data() + f * 112u;
            for (uint32_t b = 0; b < 112u; ++b) {
                const int sgn = (bench_get_bit_msb(df17, b) == 0u) ? 1 : -1;
                llr[b] = static_cast<int16_t>(sgn * 3200);
            }
            /* Precompute Mode-S 112-bit CRC-24 columns & weight-1/2 syndrome multiplicity table */
            static std::vector<uint8_t> syn_w2;
            static std::vector<std::pair<uint32_t, uint32_t>> pairs_w2;
            static uint32_t h_col[112];
            if (syn_w2.empty()) {
                uint32_t cur = 1u;
                for (uint32_t e = 0u; e < 112u; ++e) {
                    h_col[111u - e] = cur;
                    cur <<= 1u;
                    if ((cur & (1u << 24u)) != 0u) cur ^= 0x1FFF409u;
                }
                syn_w2.assign(1u << 24u, 0u);
                for (uint32_t a = 0u; a < 112u; ++a) {
                    if (syn_w2[h_col[a]] < 2u) ++syn_w2[h_col[a]];
                    for (uint32_t b = a + 1u; b < 112u; ++b) {
                        const uint32_t s2 = h_col[a] ^ h_col[b];
                        if (syn_w2[s2] < 2u) ++syn_w2[s2];
                        pairs_w2.push_back({ a, b });
                    }
                }
            }
            /* Exact dump1090 prepareErrorTable(112, 2, 4) collision-free 2-bit pair in [32..111] */
            uint32_t e0 = 32u, e1 = 33u;
            for (;;) {
                e0 = 32u + rng.uniform(80u);
                e1 = 32u + rng.uniform(79u);
                if (e1 >= e0) ++e1;
                const uint32_t s2 = h_col[e0] ^ h_col[e1];
                if (syn_w2[s2] != 1u) continue;
                bool hit34 = false;
                for (uint32_t c = 0u; c < 112u && !hit34; ++c) {
                    if (c == e0 || c == e1) continue;
                    if (syn_w2[s2 ^ h_col[c]] != 0u) hit34 = true;
                }
                for (const auto &pr : pairs_w2) {
                    if (pr.first == e0 || pr.first == e1 || pr.second == e0 || pr.second == e1) continue;
                    const uint32_t rem = s2 ^ h_col[pr.first] ^ h_col[pr.second];
                    if (rem != 0u && syn_w2[rem] != 0u) { hit34 = true; break; }
                }
                if (!hit34) break;
            }
            llr[e0] = static_cast<int16_t>((llr[e0] > 0) ? -120 : 120);
            llr[e1] = static_cast<int16_t>((llr[e1] > 0) ? -120 : 120);

            bobcat_rx_t rx{ &pol, { llr, 112u, 16u }, { pre16, 16u, 16u } };
            uint8_t dec[14]{};
            bobcat_soft_result_t rep{};
            if (api.adsb_decode(&ctx_adsb, &ap, &rx, { sums, sizeof(sums) }, ws.rw(wbytes), { dec, 14u }, &rep) != BOBCAT_OK ||
                !rep.verify.accepted || std::memcmp(dec, df17, 14u) != 0) {
                std::fprintf(stderr, "Self-verify failed on adsb_df17_112_2err frame %u\n", f);
                BOBCAT_ADAPTER_FAIL();
            }
        }
        std::string path = dir + "/adsb_df17_112_2err.bin";
        if (bench_write_vec_bank(path.c_str(), F, 112u, 2u, 14u, 112u, 88u, inputs.data(), msgs.data()) != 0) BOBCAT_ADAPTER_FAIL();
    }

    std::printf("[ok] Generated and verified 20 seeded vector banks (64 frames each) in %s\n", dir.c_str());
    return 0;
}

static bool validate_workload_bank_dims(const std::string &workload, const BobcatVecBank &bank) {
    // R5-P1-07: Validate reused vector-bank dimensions against the selected workload before any
    // indexed read/write into bank.inputs, bank.expected_msgs, or fixed-size decode buffers.
    uint32_t exp_in_elems = 0u;
    uint32_t exp_elem_bytes = 0u;
    uint32_t exp_msg_bytes = 0u;
    bool matched = false;
    for (const auto &rs : kRsSpecs) {
        if (workload == rs.id) {
            exp_in_elems = rs.n;
            exp_elem_bytes = 1u;
            exp_msg_bytes = rs.k;
            matched = true;
            break;
        }
    }
    if (!matched) {
        if (workload == "rs_qr_44_28_soft") {
            exp_in_elems = 352u; exp_elem_bytes = 2u; exp_msg_bytes = 28u; matched = true;
        } else if (workload == "qr_format_30_5") {
            exp_in_elems = 30u; exp_elem_bytes = 2u; exp_msg_bytes = 1u; matched = true;
        } else if (workload == "golay_m17_24_12_soft") {
            exp_in_elems = 24u; exp_elem_bytes = 2u; exp_msg_bytes = 2u; matched = true;
        } else if (workload == "viterbi_k7_1024_soft") {
            exp_in_elems = 2060u; exp_elem_bytes = 2u; exp_msg_bytes = 128u; matched = true;
        } else if (workload == "wava_k9_64_soft") {
            exp_in_elems = 128u; exp_elem_bytes = 2u; exp_msg_bytes = 8u; matched = true;
        } else if (workload == "ebch_128_64_soft") {
            exp_in_elems = 128u; exp_elem_bytes = 2u; exp_msg_bytes = 8u; matched = true;
        } else if (workload == "adsb_df17_112_2err") {
            exp_in_elems = 112u; exp_elem_bytes = 2u; exp_msg_bytes = 14u; matched = true;
        } else if (workload.rfind("ldpc_", 0) == 0) {
            if (workload.find("ft8") != std::string::npos) {
                exp_in_elems = 174u; exp_elem_bytes = 2u; exp_msg_bytes = 10u; matched = true;
            } else if (workload.find("datac0") != std::string::npos) {
                exp_in_elems = 256u; exp_elem_bytes = 2u; exp_msg_bytes = 14u; matched = true;
            } else if (workload.find("hra112") != std::string::npos) {
                exp_in_elems = 224u; exp_elem_bytes = 2u; exp_msg_bytes = 14u; matched = true;
            } else if (workload.find("tc128") != std::string::npos) {
                exp_in_elems = 128u; exp_elem_bytes = 2u; exp_msg_bytes = 8u; matched = true;
            }
        }
    }
    if (!matched ||
        bank.hdr.num_frames != 64u ||
        bank.hdr.in_elems != exp_in_elems ||
        bank.hdr.elem_bytes != exp_elem_bytes ||
        bank.hdr.msg_bytes != exp_msg_bytes) {
        std::fprintf(stderr,
                     "Vector bank mismatch for workload %s: got (F=%u, in=%u, eb=%u, msg=%u), "
                     "expected (F=64, in=%u, eb=%u, msg=%u)\n",
                     workload.c_str(),
                     bank.hdr.num_frames, bank.hdr.in_elems, bank.hdr.elem_bytes, bank.hdr.msg_bytes,
                     exp_in_elems, exp_elem_bytes, exp_msg_bytes);
        return false;
    }
    return true;
}

static int run_bobcat_workload(
    const BobcatApi &api,
    const std::string &workload,
    const std::string &vec_path,
    const std::string &variant,
    const std::string &git_sha) {
    BobcatVecBank bank{};
    if (bench_read_vec_bank(vec_path.c_str(), &bank) != 0) BOBCAT_ADAPTER_FAIL();
    if (!validate_workload_bank_dims(workload, bank)) { bench_free_vec_bank(&bank); BOBCAT_ADAPTER_FAIL(); }
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    const uint32_t ctx_flags = (workload == "adsb_df17_112_2err") ? BOBCAT_EXPERIMENTAL_ADSB : 0u;
    bobcat_context_t ctx{};
    if (api.context_init_abi(&ctx, BOBCAT_ISA_AUTO, ctx_flags, BOBCAT_ABI_VERSION) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
    const char *active_isa = api.isa_name(static_cast<bobcat_isa_t>(ctx.active_isa));

    AlignedBuf ws(4u * 1024u * 1024u);
    alignas(64) int16_t ref128[128], sums112[112], pre16[16];
    for (int i = 0; i < 128; ++i) ref128[i] = 2400;
    for (int i = 0; i < 112; ++i) sums112[i] = 4096;
    for (int i = 0; i < 16; ++i) pre16[i] = 3200;
    const size_t bank_in_bytes = static_cast<size_t>(F) * bank.hdr.in_elems * bank.hdr.elem_bytes;
    char pre_in_sha[65]{}, pre_ref_sha[65]{}, pre_sums_sha[65]{}, pre_pre_sha[65]{};
    bench_sha256_hex(bank.inputs, bank_in_bytes, pre_in_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(ref128), sizeof(ref128), pre_ref_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(sums112), sizeof(sums112), pre_sums_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(pre16), sizeof(pre16), pre_pre_sha);

    std::vector<uint8_t> all_decoded(static_cast<size_t>(F) * bank.hdr.msg_bytes);
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    {
        AdapterAllocGuard probe;
        void *volatile p_probe = std::malloc(64u);
        if (!p_probe) BOBCAT_ADAPTER_FAIL();
        std::free(p_probe);
        if (probe.stop_and_read() < 2ULL) BOBCAT_ADAPTER_FAIL();
    }
#endif
    std::vector<uint64_t> cycles(BOBCAT_BENCH_SAMPLES);
    std::vector<uint64_t> split_accepted_cycles;
    std::vector<uint8_t> accepted_frame_mask(F, 1u);
    split_accepted_cycles.reserve(BOBCAT_BENCH_SAMPLES);
    uint32_t batch_frames = 1u;
    uint32_t accepted_frames = F;
    uint32_t rejected_frames = 0u;
    uint32_t wrong_frames = 0u;
    std::string impl_name = "bobcat";

    /* Check if Hard RS */
    const RsSpec *rs_match = nullptr;
    for (const auto &rs : kRsSpecs) {
        if (workload == rs.id) {
            rs_match = &rs;
            break;
        }
    }

    if (rs_match) {
        bobcat_rs1b_params_t p{};
        p.n = rs_match->n; p.k = rs_match->k;
        p.polynomial = rs_match->poly; p.fcr = rs_match->fcr;
        p.prim = rs_match->prim; p.basis = rs_match->basis;

        std::vector<uint8_t> expected_cws(static_cast<size_t>(F) * rs_match->n, 0u);
        {
            size_t enc_ws = 0u;
            if (api.rs1b_ws(&p, 1u, &enc_ws) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
            for (uint32_t f = 0; f < F; ++f) {
                if (api.rs1b_encode(&ctx, &p, 1u, { bank.expected_msgs + f * rs_match->k, rs_match->k },
                                    ws.rw(enc_ws), { expected_cws.data() + f * rs_match->n, rs_match->n }) != BOBCAT_OK) {
                    BOBCAT_ADAPTER_FAIL();
                }
            }
        }
        if (variant == "b64") {
            batch_frames = 64u;
            impl_name = "bobcat_b64";
            size_t wbytes = 0u;
            if (api.rs1b_ws(&p, 64u, &wbytes) != BOBCAT_OK || F != 64u) BOBCAT_ADAPTER_FAIL();
            std::vector<uint8_t> out64(64u * rs_match->n, 0u);
            std::vector<bobcat_hard_result_t> rep64(64u);
            if (api.rs1b_decode(&ctx, &p, 64u, { bank.inputs, 64u * rs_match->n }, { nullptr, 0u },
                                ws.rw(wbytes), { out64.data(), out64.size() }, rep64.data(), 64u) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
            if (std::memcmp(out64.data(), expected_cws.data(), out64.size()) != 0) {
                std::fprintf(stderr, "Bobcat B=64 full-codeword mismatch on %s\n", workload.c_str());
                BOBCAT_ADAPTER_FAIL();
            }
            for (uint32_t f = 0; f < 64u; ++f) {
                if (rep64[f].status != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + f * rs_match->k, out64.data() + f * rs_match->n, rs_match->k);
            }
            const std::vector<bobcat_hard_result_t> expected_rep64 = rep64;
            for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
                (void)api.rs1b_decode(&ctx, &p, 64u, { bank.inputs, 64u * rs_match->n }, { nullptr, 0u },
                                      ws.rw(wbytes), { out64.data(), out64.size() }, rep64.data(), 64u);
            }
            {
                AdapterAllocGuard guard;
                for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                    std::memset(out64.data(), 0xA5, out64.size());
                    std::memset(rep64.data(), 0xA5, rep64.size() * sizeof(bobcat_hard_result_t));
                    const uint64_t c0 = bench_tsc_start();
                    const bobcat_status_t st = api.rs1b_decode(&ctx, &p, 64u, { bank.inputs, 64u * rs_match->n },
                                                               { nullptr, 0u }, ws.rw(wbytes),
                                                               { out64.data(), out64.size() }, rep64.data(), 64u);
                    const uint64_t c1 = bench_tsc_stop();
                    if (st != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
                    cycles[s] = c1 - c0;
                    if (std::memcmp(out64.data(), expected_cws.data(), out64.size()) != 0) BOBCAT_ADAPTER_FAIL();
                    if (std::memcmp(rep64.data(), expected_rep64.data(), rep64.size() * sizeof(bobcat_hard_result_t)) != 0) BOBCAT_ADAPTER_FAIL();
                    for (uint32_t f = 0; f < 64u; ++f) {
                        std::memcpy(all_decoded.data() + f * rs_match->k, out64.data() + f * rs_match->n, rs_match->k);
                    }
                }
                if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
            }
        } else {
            size_t wbytes = 0u;
            if (api.rs1b_ws(&p, 1u, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
            uint8_t out1[255]{};
            bobcat_hard_result_t rep1{};
            std::vector<bobcat_hard_result_t> expected_rep1(F);
            for (uint32_t f = 0; f < F; ++f) {
                const uint8_t *rx = bank.inputs + f * rs_match->n;
                if (api.rs1b_decode(&ctx, &p, 1u, { rx, rs_match->n }, { nullptr, 0u },
                                    ws.rw(wbytes), { out1, rs_match->n }, &rep1, 1u) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
                if (rep1.status != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
                if (std::memcmp(out1, expected_cws.data() + f * rs_match->n, rs_match->n) != 0) BOBCAT_ADAPTER_FAIL();
                expected_rep1[f] = rep1;
                std::memcpy(all_decoded.data() + f * rs_match->k, out1, rs_match->k);
            }
            if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
            for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
                const uint8_t *rx = bank.inputs + (i % F) * rs_match->n;
                (void)api.rs1b_decode(&ctx, &p, 1u, { rx, rs_match->n }, { nullptr, 0u },
                                      ws.rw(wbytes), { out1, rs_match->n }, &rep1, 1u);
            }
            {
                AdapterAllocGuard guard;
                for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                    const uint32_t fi = s % F;
                    const uint8_t *rx = bank.inputs + fi * rs_match->n;
                    std::memset(out1, 0xA5, rs_match->n);
                    std::memset(&rep1, 0xA5, sizeof(rep1));
                    const uint64_t c0 = bench_tsc_start();
                    const bobcat_status_t st = api.rs1b_decode(&ctx, &p, 1u, { rx, rs_match->n }, { nullptr, 0u },
                                                               ws.rw(wbytes), { out1, rs_match->n }, &rep1, 1u);
                    const uint64_t c1 = bench_tsc_stop();
                    if (st != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
                    cycles[s] = c1 - c0;
                    if (std::memcmp(out1, expected_cws.data() + fi * rs_match->n, rs_match->n) != 0) BOBCAT_ADAPTER_FAIL();
                    if (std::memcmp(&rep1, &expected_rep1[fi], sizeof(rep1)) != 0) BOBCAT_ADAPTER_FAIL();
                    std::memcpy(all_decoded.data() + fi * rs_match->k, out1, rs_match->k);
                }
                if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
            }
        }
    } else if (workload == "rs_qr_44_28_soft") {
        impl_name = "bobcat_chase64";
        bobcat_rs1b_params_t p{};
        p.n = 44u; p.k = 28u; p.polynomial = 0x11Du; p.fcr = 0u; p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY; p.soft_mode = BOBCAT_RS_GMD_CHASE;
        size_t wbytes = 0u;
        if (api.rs1b_ws(&p, 1u, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        std::vector<uint8_t> expected_cws(static_cast<size_t>(F) * 44u, 0u);
        for (uint32_t f = 0; f < F; ++f) {
            if (api.rs1b_encode(&ctx, &p, 1u, { bank.expected_msgs + f * 28u, 28u },
                                ws.rw(wbytes), { expected_cws.data() + f * 44u, 44u }) != BOBCAT_OK) {
                BOBCAT_ADAPTER_FAIL();
            }
        }
        uint8_t out44[44]{};
        bobcat_soft_result_t rep{};
        std::vector<bobcat_soft_result_t> expected_reps(F);
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_rs1b_cell_tag(p),
                BOBCAT_MODEL_SIGN, 20u, 8u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * 352u, 352u, 16u }, { nullptr, 0u, 0u } };
            if (api.rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, ws.rw(wbytes), { out44, 44u }, &rep, 1u) != BOBCAT_OK || rep.verify.accepted != 1u) BOBCAT_ADAPTER_FAIL();
            if (std::memcmp(out44, expected_cws.data() + f * 44u, 44u) != 0) BOBCAT_ADAPTER_FAIL();
            expected_reps[f] = rep;
            std::memcpy(all_decoded.data() + f * 28u, out44, 28u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * 352u, 352u, 16u }, { nullptr, 0u, 0u } };
            (void)api.rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, ws.rw(wbytes), { out44, 44u }, &rep, 1u);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                const uint32_t fi = s % F;
                bobcat_rx_t rx{ &pol, { in_llrs + fi * 352u, 352u, 16u }, { nullptr, 0u, 0u } };
                std::memset(out44, 0xA5, sizeof(out44));
                std::memset(&rep, 0xA5, sizeof(rep));
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, ws.rw(wbytes), { out44, 44u }, &rep, 1u);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || rep.verify.accepted != 1u) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                if (std::memcmp(out44, expected_cws.data() + fi * 44u, 44u) != 0) BOBCAT_ADAPTER_FAIL();
                if (std::memcmp(&rep, &expected_reps[fi], sizeof(rep)) != 0) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + fi * 28u, out44, 28u);
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
    } else if (workload == "qr_format_30_5") {
        bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
        size_t wbytes = 0u;
        if (api.golay_ws(&qp, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_qr_header_cell_tag(BOBCAT_SHORT_QR_FORMAT, 2u),
                BOBCAT_MODEL_SIGN, 20u, 6u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
        uint8_t val = 0u;
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * 30u, 30u, 16u }, { nullptr, 0u, 0u } };
            if (api.golay_decode_soft(&ctx, &qp, &rx, ws.rw(wbytes), { &val, 1u }, &rep) != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
            all_decoded[f] = static_cast<uint8_t>(val >> 3u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * 30u, 30u, 16u }, { nullptr, 0u, 0u } };
            (void)api.golay_decode_soft(&ctx, &qp, &rx, ws.rw(wbytes), { &val, 1u }, &rep);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                bobcat_rx_t rx{ &pol, { in_llrs + (s % F) * 30u, 30u, 16u }, { nullptr, 0u, 0u } };
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.golay_decode_soft(&ctx, &qp, &rx, ws.rw(wbytes), { &val, 1u }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                const uint8_t sym5 = static_cast<uint8_t>(val >> 3u);
                if (sym5 != bank.expected_msgs[s % F]) BOBCAT_ADAPTER_FAIL();
                all_decoded[s % F] = sym5;
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
    } else if (workload == "golay_m17_24_12_soft") {
        bobcat_golay_short_params_t gp{};
        gp.profile = BOBCAT_SHORT_M17; gp.algorithm = BOBCAT_SHORT_ML;
        size_t wbytes = 0u;
        if (api.golay_ws(&gp, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_golay_short_cell_tag(gp),
                BOBCAT_MODEL_SIGN, 20u, 6u, 2u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
        uint8_t out2[2]{};
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * 24u, 24u, 16u }, { ref128, 64u, 16u } };
            if (api.golay_decode_soft(&ctx, &gp, &rx, ws.rw(wbytes), { out2, 2u }, &rep) != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
            std::memcpy(all_decoded.data() + f * 2u, out2, 2u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * 24u, 24u, 16u }, { ref128, 64u, 16u } };
            (void)api.golay_decode_soft(&ctx, &gp, &rx, ws.rw(wbytes), { out2, 2u }, &rep);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                bobcat_rx_t rx{ &pol, { in_llrs + (s % F) * 24u, 24u, 16u }, { ref128, 64u, 16u } };
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.golay_decode_soft(&ctx, &gp, &rx, ws.rw(wbytes), { out2, 2u }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                if (std::memcmp(out2, bank.expected_msgs + (s % F) * 2u, 2u) != 0) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + (s % F) * 2u, out2, 2u);
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
    } else if (workload == "viterbi_k7_1024_soft" || workload == "wava_k9_64_soft") {
        const bool is_k7 = (workload == "viterbi_k7_1024_soft");
        bobcat_viterbi_wava_params_t pv{};
        pv.constraint = is_k7 ? 7u : 9u;
        pv.data_bits = is_k7 ? 1024u : 64u;
        pv.g0 = is_k7 ? 0x6du : 0x1afu;
        pv.g1 = is_k7 ? 0x4fu : 0x11du;
        pv.termination = is_k7 ? BOBCAT_ZERO_TAIL : BOBCAT_TAIL_BITING;
        pv.puncture = 1ULL; pv.period = 1u; pv.list = 1u;
        size_t wbytes = 0u;
        if (api.vit_ws(&pv, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        const uint32_t n_llr = bank.hdr.in_elems;
        const uint32_t m_bytes = bank.hdr.msg_bytes;
        uint8_t out_m[128]{};
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_viterbi_wava_cell_tag(pv),
                BOBCAT_MODEL_SIGN, 20u, 6u, is_k7 ? 1u : 2u, is_k7 ? 250 : 460, &pol)) BOBCAT_ADAPTER_FAIL();
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * n_llr, n_llr, 16u }, { ref128, 128u, 16u } };
            if (api.vit_decode(&ctx, &pv, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep) != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
            std::memcpy(all_decoded.data() + f * m_bytes, out_m, m_bytes);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * n_llr, n_llr, 16u }, { ref128, 128u, 16u } };
            (void)api.vit_decode(&ctx, &pv, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                bobcat_rx_t rx{ &pol, { in_llrs + (s % F) * n_llr, n_llr, 16u }, { ref128, 128u, 16u } };
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.vit_decode(&ctx, &pv, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                if (std::memcmp(out_m, bank.expected_msgs + (s % F) * m_bytes, m_bytes) != 0) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + (s % F) * m_bytes, out_m, m_bytes);
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
    } else if (workload == "ebch_128_64_soft") {
        const uint32_t ord = (variant == "osd3") ? 3u : 2u;
        impl_name = (ord == 3u) ? "bobcat_osd3" : "bobcat_osd2";
        bobcat_osd_params_t posd{};
        posd.profile = BOBCAT_OSD_EBCH128; posd.order = ord; posd.n = 128u; posd.k = 64u;
        size_t wbytes = 0u;
        if (api.osd_ws(&posd, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        uint8_t out8[8]{};
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_osd_cell_tag(posd),
                BOBCAT_MODEL_SIGN, 20u, 6u, 1u, 800, &pol)) BOBCAT_ADAPTER_FAIL();
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * 128u, 128u, 16u }, { nullptr, 0u, 0u } };
            if (api.osd_decode(&ctx, &posd, &rx, ws.rw(wbytes), { out8, 8u }, &rep) != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
            std::memcpy(all_decoded.data() + f * 8u, out8, 8u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * 128u, 128u, 16u }, { nullptr, 0u, 0u } };
            (void)api.osd_decode(&ctx, &posd, &rx, ws.rw(wbytes), { out8, 8u }, &rep);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                bobcat_rx_t rx{ &pol, { in_llrs + (s % F) * 128u, 128u, 16u }, { nullptr, 0u, 0u } };
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.osd_decode(&ctx, &posd, &rx, ws.rw(wbytes), { out8, 8u }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                if (std::memcmp(out8, bank.expected_msgs + (s % F) * 8u, 8u) != 0) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + (s % F) * 8u, out8, 8u);
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
    } else if (workload.rfind("ldpc_", 0) == 0) {
        uint32_t graph = 0u;
        uint32_t default_osd = 2u;
        if (workload.find("ft8") != std::string::npos) { graph = BOBCAT_LDPC_FT8; default_osd = 2u; }
        else if (workload.find("datac0") != std::string::npos) { graph = BOBCAT_LDPC_DATAC0; default_osd = 2u; }
        else if (workload.find("hra112") != std::string::npos) { graph = BOBCAT_LDPC_HRA112; default_osd = 2u; }
        else if (workload.find("tc128") != std::string::npos) { graph = BOBCAT_LDPC_TC128; default_osd = 3u; }
        else BOBCAT_ADAPTER_FAIL();

        const uint32_t ord = (variant == "osd") ? default_osd : 0u;
        impl_name = (ord == 0u) ? "bobcat_bp25" : ((ord == 3u) ? "bobcat_bp_osd3" : "bobcat_bp_osd2");
        bobcat_ldpc_hf_params_t pl{
            graph, 25u, ord, 0u };
        size_t wbytes = 0u;
        if (api.ldpc_ws(&pl, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        const uint32_t n_llr = bank.hdr.in_elems;
        const uint32_t m_bytes = bank.hdr.msg_bytes;
        uint8_t out_m[16]{};
        if (m_bytes == 0u || m_bytes > sizeof(out_m)) BOBCAT_ADAPTER_FAIL();
        uint8_t poison_m[sizeof(out_m)]{};
        std::memset(poison_m, 0xA5, sizeof(poison_m));
        bobcat_soft_result_t poison_rep{};
        std::memset(&poison_rep, 0xA5, sizeof(poison_rep));
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        const bool is_noisy = (workload.find("_noisy") != std::string::npos);
        const uint32_t odds_req = (ord == 0u && graph != BOBCAT_LDPC_FT8) ? 8u : 6u;
        const int32_t noisy_cdb = (graph == BOBCAT_LDPC_FT8) ? 270
                                : ((graph == BOBCAT_LDPC_DATAC0) ? 300
                                : ((graph == BOBCAT_LDPC_HRA112) ? 340 : 290));
        const int32_t op_es_n0_cdb = is_noisy ? noisy_cdb : 900;
        bobcat_verify_policy_t pol{};
        if (!bind_preregistered_cell_policy(
                api, bobcat::verify::make_ldpc_hf_cell_tag(pl),
                BOBCAT_MODEL_SIGN, 20u, odds_req, 2u, op_es_n0_cdb, &pol)) BOBCAT_ADAPTER_FAIL();
        accepted_frames = 0u;
        rejected_frames = 0u;
        wrong_frames = 0u;
        std::vector<uint8_t> preflight_acc(F, 0u);
        // R5-P1-06: Share exact accepted == 1 and poisoned output/report rejection checks with measured loop.
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * n_llr, n_llr, 16u }, { ref128, 64u, 16u } };
            std::memcpy(out_m, poison_m, m_bytes);
            rep = poison_rep;
            const bobcat_status_t st = api.ldpc_decode(&ctx, &pl, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep);
            if (st == BOBCAT_OK) {
                if (rep.verify.accepted != 1u) BOBCAT_ADAPTER_FAIL();
                ++accepted_frames;
                preflight_acc[f] = 1u;
                std::memcpy(all_decoded.data() + f * m_bytes, out_m, m_bytes);
                if (std::memcmp(out_m, bank.expected_msgs + f * m_bytes, m_bytes) != 0) {
                    ++wrong_frames;
                }
            } else if (is_noisy && (st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE)) {
                if (std::memcmp(out_m, poison_m, m_bytes) != 0) BOBCAT_ADAPTER_FAIL();
                if (std::memcmp(&rep, &poison_rep, sizeof(rep)) != 0) BOBCAT_ADAPTER_FAIL();
                ++rejected_frames;
                preflight_acc[f] = 0u;
            } else {
                BOBCAT_ADAPTER_FAIL();
            }
        }
        if (wrong_frames != 0u || (!is_noisy && accepted_frames != F) || accepted_frames == 0u) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * n_llr, n_llr, 16u }, { ref128, 64u, 16u } };
            (void)api.ldpc_decode(&ctx, &pl, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep);
        }
        std::vector<uint64_t> accepted_cycles;
        std::vector<uint64_t> rejected_cycles;
        accepted_cycles.reserve(BOBCAT_BENCH_SAMPLES);
        rejected_cycles.reserve(BOBCAT_BENCH_SAMPLES);
        std::vector<uint8_t> measured_decoded(all_decoded.size(), 0u);
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                const uint32_t fi = s % F;
                bobcat_rx_t rx{ &pol, { in_llrs + fi * n_llr, n_llr, 16u }, { ref128, 64u, 16u } };
                std::memcpy(out_m, poison_m, m_bytes);
                rep = poison_rep;
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.ldpc_decode(&ctx, &pl, &rx, ws.rw(wbytes), { out_m, m_bytes }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                const uint64_t dt = c1 - c0;
                cycles[s] = dt;
                if (st == BOBCAT_OK) {
                    if (rep.verify.accepted != 1u || preflight_acc[fi] == 0u) BOBCAT_ADAPTER_FAIL();
                    if (std::memcmp(out_m, all_decoded.data() + fi * m_bytes, m_bytes) != 0) BOBCAT_ADAPTER_FAIL();
                    accepted_cycles.push_back(dt);
                    std::memcpy(measured_decoded.data() + fi * m_bytes, out_m, m_bytes);
                } else {
                    if (!is_noisy || (st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE)) {
                        BOBCAT_ADAPTER_FAIL();
                    }
                    if (preflight_acc[fi] != 0u) BOBCAT_ADAPTER_FAIL();
                    if (std::memcmp(out_m, poison_m, m_bytes) != 0) BOBCAT_ADAPTER_FAIL();
                    if (std::memcmp(&rep, &poison_rep, sizeof(rep)) != 0) BOBCAT_ADAPTER_FAIL();
                    rejected_cycles.push_back(dt);
                }
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(measured_decoded.data(), all_decoded.data(), all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        split_accepted_cycles = accepted_cycles;
        accepted_frame_mask = preflight_acc;
        if (is_noisy && !accepted_cycles.empty()) {
            std::vector<uint64_t> acc_sorted = accepted_cycles;
            std::sort(acc_sorted.begin(), acc_sorted.end());
            const double acc_med_ns = static_cast<double>(acc_sorted[acc_sorted.size() / 2u]) / tsc_ghz;
            const double rej_rate = static_cast<double>(rejected_cycles.size()) / static_cast<double>(BOBCAT_BENCH_SAMPLES);
            std::fprintf(stderr, "[adapter_bobcat] %s: accepted_median_ns=%.1f rejected_rate=%.4f (acc=%zu rej=%zu)\n",
                         workload.c_str(), acc_med_ns, rej_rate, accepted_cycles.size(), rejected_cycles.size());
        }
    } else if (workload == "adsb_df17_112_2err") {
        bobcat_adsb_params_t ap{
            BOBCAT_EXPERIMENTAL_ADSB,
            0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
        size_t wbytes = 0u;
        if (api.adsb_ws(&ap, &wbytes) != BOBCAT_OK) BOBCAT_ADAPTER_FAIL();
        bobcat_verify_policy_t pol{};
        init_analytic_policy(api, &pol, 24u, 1u);
        pol.odds_bits = 10u;
        uint8_t out14[14]{};
        bobcat_soft_result_t rep{};
        const int16_t *in_llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        for (uint32_t f = 0; f < F; ++f) {
            bobcat_rx_t rx{ &pol, { in_llrs + f * 112u, 112u, 16u }, { pre16, 16u, 16u } };
            if (api.adsb_decode(&ctx, &ap, &rx, { sums112, sizeof(sums112) }, ws.rw(wbytes), { out14, 14u }, &rep) != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
            std::memcpy(all_decoded.data() + f * 14u, out14, 14u);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            bobcat_rx_t rx{ &pol, { in_llrs + (i % F) * 112u, 112u, 16u }, { pre16, 16u, 16u } };
            (void)api.adsb_decode(&ctx, &ap, &rx, { sums112, sizeof(sums112) }, ws.rw(wbytes), { out14, 14u }, &rep);
        }
        {
            AdapterAllocGuard guard;
            for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
                bobcat_rx_t rx{ &pol, { in_llrs + (s % F) * 112u, 112u, 16u }, { pre16, 16u, 16u } };
                const uint64_t c0 = bench_tsc_start();
                const bobcat_status_t st = api.adsb_decode(&ctx, &ap, &rx, { sums112, sizeof(sums112) }, ws.rw(wbytes), { out14, 14u }, &rep);
                const uint64_t c1 = bench_tsc_stop();
                if (st != BOBCAT_OK || !rep.verify.accepted) BOBCAT_ADAPTER_FAIL();
                cycles[s] = c1 - c0;
                if (std::memcmp(out14, bank.expected_msgs + (s % F) * 14u, 14u) != 0) BOBCAT_ADAPTER_FAIL();
                std::memcpy(all_decoded.data() + (s % F) * 14u, out14, 14u);
            }
            if (!guard.zero_delta()) BOBCAT_ADAPTER_FAIL();
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, all_decoded.size()) != 0) BOBCAT_ADAPTER_FAIL();
    } else {
        std::fprintf(stderr, "Unknown workload %s\n", workload.c_str());
        bench_free_vec_bank(&bank);
        BOBCAT_ADAPTER_FAIL();
    }

    char post_in_sha[65]{}, post_ref_sha[65]{}, post_sums_sha[65]{}, post_pre_sha[65]{};
    bench_sha256_hex(bank.inputs, bank_in_bytes, post_in_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(ref128), sizeof(ref128), post_ref_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(sums112), sizeof(sums112), post_sums_sha);
    bench_sha256_hex(reinterpret_cast<const uint8_t *>(pre16), sizeof(pre16), post_pre_sha);
    if (std::memcmp(pre_in_sha, post_in_sha, 64u) != 0 ||
        std::memcmp(pre_ref_sha, post_ref_sha, 64u) != 0 ||
        std::memcmp(pre_sums_sha, post_sums_sha, 64u) != 0 ||
        std::memcmp(pre_pre_sha, post_pre_sha, 64u) != 0) {
        BOBCAT_ADAPTER_FAIL();
    }

    if (split_accepted_cycles.empty() && rejected_frames == 0u && wrong_frames == 0u && accepted_frames == F) {
        split_accepted_cycles = cycles;
    }
    bench_emit_json_result_split_masked(
        workload.c_str(), impl_name.c_str(), active_isa, "BSD-3-Clause",
        "catid/bobcat", git_sha.c_str(), F, accepted_frames, rejected_frames, wrong_frames,
        batch_frames, cycles.data(), cycles.size(),
        split_accepted_cycles.empty() ? nullptr : split_accepted_cycles.data(),
        split_accepted_cycles.size(),
        accepted_frame_mask.data(), accepted_frame_mask.size(),
        tsc_ghz, all_decoded.data(), all_decoded.size());
    bench_free_vec_bank(&bank);
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    std::string lib_path = "/tmp/bobcat_competitors/build_bobcat/libbobcat.so";
    std::string gen_dir;
    std::string workload;
    std::string vec_path;
    std::string variant = "default";
    std::string git_sha = "HEAD";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--libbobcat" && i + 1 < argc) lib_path = argv[++i];
        else if (a == "--gen-vectors" && i + 1 < argc) gen_dir = argv[++i];
        else if (a == "--workload" && i + 1 < argc) workload = argv[++i];
        else if (a == "--vec" && i + 1 < argc) vec_path = argv[++i];
        else if (a == "--variant" && i + 1 < argc) variant = argv[++i];
        else if (a == "--sha" && i + 1 < argc) git_sha = argv[++i];
        else if (a == "--cell-bounds" && i + 1 < argc) g_cell_bounds_path = argv[++i];
        else {
            std::fprintf(stderr, "Unknown argument: %s\n", a.c_str());
            return 2;
        }
    }

    BobcatApi api;
    if (!api.load(lib_path.c_str())) return 2;

    if (!gen_dir.empty()) {
        return generate_all_vectors(api, gen_dir);
    }
    if (workload.empty() || vec_path.empty()) {
        std::fprintf(stderr, "Usage: %s --libbobcat <so> [--gen-vectors <dir> | --workload <id> --vec <file>]\n", argv[0]);
        return 2;
    }
    return run_bobcat_workload(api, workload, vec_path, variant, git_sha);
}
