/*
 * Bobcat (BOBCAT_2.0) — Unified Pinned Benchmark, Certification & Golden Harness
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Links strictly against public include/bobcat/bobcat.h + libbobcat_static.a.
 * Emits RFC-4180 LF-only CSV bundles verified by scripts/verify_perf_gates.py:
 * - latency.csv     (LATENCY_COLS, pinned-core, 0 migrations, 0 hot allocs)
 * - quality.csv     (QUALITY_COLS, paired seeded AWGN Eb/N0 sweeps @ FER=0.01)
 * - alarms.csv      (ALARMS_COLS, multi-million H0 null-noise verification)
 * - golden.csv      (GOLDEN_COLS, cross-ISA bit-exact + VTC + 0-alloc checks)
 * - isa_scaling.csv (per-tier SIMD runtime dispatch scaling across kernels)
 *
 * Forward-compatible with M3-B (bobcat_vara_hf, bobcat_adsb, bobcat_ble,
 * bobcat_rfid): probes each entry point via bobcat.h and includes full M3-B
 * rows automatically as soon as M3-B is active.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "bobcat/soft_decision.h"
#include "bench_alloc.h"
#include "../src/soft_decision/verify/cell_registry.hpp"
#include "../src/soft_decision/golay/kernels.hpp"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <dlfcn.h>
#include <sched.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

#if defined(BOBCAT_BENCH_HAVE_LIBFEC)
extern "C" {
#include <fec.h>
}
#endif

#if defined(BOBCAT_BENCH_HAVE_LIBCORRECT)
extern "C" {
#include <correct.h>
}
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_BENCH_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define BOBCAT_BENCH_SANITIZER 1
#endif
#endif

#if defined(__GNUC__) && !defined(__clang__)
#define BOBCAT_NO_AUTOVEC __attribute__((optimize("no-tree-vectorize"), noinline))
#elif defined(__clang__)
#define BOBCAT_NO_AUTOVEC __attribute__((noinline))
#else
#define BOBCAT_NO_AUTOVEC
#endif

// ============================================================================
// 1. Hot-Path Zero-Allocation Interposition Trap
// ============================================================================

#if defined(__linux__) && !defined(BOBCAT_BENCH_SANITIZER)
namespace {

using MallocFn = void *(*)(size_t);
using CallocFn = void *(*)(size_t, size_t);
using ReallocFn = void *(*)(void *, size_t);
using FreeFn = void (*)(void *);
using PosixMemalignFn = int (*)(void **, size_t, size_t);

static MallocFn g_real_malloc = nullptr;
static CallocFn g_real_calloc = nullptr;
static ReallocFn g_real_realloc = nullptr;
static FreeFn g_real_free = nullptr;
static PosixMemalignFn g_real_posix_memalign = nullptr;
#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
using AlignedAllocFn = void *(*)(size_t, size_t);
static AlignedAllocFn g_real_aligned_alloc = nullptr;
#endif

static volatile uint64_t g_alloc_trap_armed = 0u;
static volatile uint64_t g_alloc_trap_hits = 0u;

template <typename FnPtr>
static FnPtr resolve_next_sym(const char *name) noexcept {
    void *sym = ::dlsym(RTLD_NEXT, name);
    FnPtr fn = nullptr;
    std::memcpy(&fn, &sym, sizeof(sym));
    return fn;
}

static void init_real_allocators() noexcept {
    if (!g_real_malloc) g_real_malloc = resolve_next_sym<MallocFn>("malloc");
    if (!g_real_calloc) g_real_calloc = resolve_next_sym<CallocFn>("calloc");
    if (!g_real_realloc) g_real_realloc = resolve_next_sym<ReallocFn>("realloc");
    if (!g_real_free) g_real_free = resolve_next_sym<FreeFn>("free");
    if (!g_real_posix_memalign) {
        g_real_posix_memalign = resolve_next_sym<PosixMemalignFn>("posix_memalign");
    }
#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
    if (!g_real_aligned_alloc) {
        g_real_aligned_alloc = resolve_next_sym<AlignedAllocFn>("aligned_alloc");
    }
#endif
}

} // namespace

extern "C" {

void *malloc(size_t sz) {
    if (__atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_malloc) g_real_malloc = resolve_next_sym<MallocFn>("malloc");
    return g_real_malloc(sz);
}

void *calloc(size_t n, size_t sz) {
    if (__atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_calloc) g_real_calloc = resolve_next_sym<CallocFn>("calloc");
    return g_real_calloc(n, sz);
}

void *realloc(void *p, size_t sz) {
    if (__atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_realloc) g_real_realloc = resolve_next_sym<ReallocFn>("realloc");
    return g_real_realloc(p, sz);
}

void free(void *p) {
    if (p != nullptr && __atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_free) g_real_free = resolve_next_sym<FreeFn>("free");
    g_real_free(p);
}

int posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (__atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_posix_memalign) {
        g_real_posix_memalign = resolve_next_sym<PosixMemalignFn>("posix_memalign");
    }
    return g_real_posix_memalign(memptr, alignment, size);
}

#if BOBCAT_BENCH_HAS_ALIGNED_ALLOC
void *aligned_alloc(size_t alignment, size_t size) {
    if (__atomic_load_n(&g_alloc_trap_armed, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_trap_hits, 1u, __ATOMIC_RELAXED);
    }
    if (!g_real_aligned_alloc) {
        g_real_aligned_alloc = resolve_next_sym<AlignedAllocFn>("aligned_alloc");
    }
    return g_real_aligned_alloc(alignment, size);
}
#endif

} // extern "C"
#else
namespace {
static void init_real_allocators() noexcept {}
static volatile uint64_t g_alloc_trap_armed = 0u;
static volatile uint64_t g_alloc_trap_hits = 0u;
} // namespace
#endif

namespace bobcat::osd {
static constexpr uint32_t kOsdMaxLimbs = 8u;

struct alignas(64) OsdPresetTables {
    alignas(64) uint64_t qr1h_g[72][4];
    alignas(64) uint64_t qr2h_g[128][6];
    alignas(64) uint64_t ebch128_g[64][2];
    alignas(64) uint64_t il2p15_g[104][2];
};
const OsdPresetTables &osd_preset_tables() noexcept;

struct alignas(64) OsdNibbleWorkspace {
    alignas(64) uint8_t b0[128][16];
    alignas(64) uint8_t b1[128][16];
    alignas(64) uint8_t b2[128][16];
    alignas(64) uint8_t byte_T[64][64];
    alignas(64) uint8_t tile_bytes[64 * 64];
    alignas(64) uint32_t piv_costs[64];
    alignas(64) uint32_t out_costs[64];
    uint32_t has_b2;
};

struct OsdKernelSet {
    uint32_t isa_id;
    bool (*mrip_reduce)(
        uint64_t (*gu_rows)[10],
        uint32_t n,
        uint32_t k,
        const uint16_t *sorted_cols,
        uint16_t *out_piv_cols,
        uint8_t *out_is_piv) noexcept;
    void (*encode_uG)(
        const uint64_t *bits,
        uint32_t num_rows,
        const uint64_t (*mat)[kOsdMaxLimbs],
        uint32_t out_limbs,
        uint64_t *out_vec) noexcept;
    uint32_t (*tep_score_batch64)(
        OsdNibbleWorkspace *nw,
        uint32_t count,
        uint32_t p_bytes,
        uint32_t p_stride) noexcept;
};
const OsdKernelSet *resolve_osd_kernels(uint32_t active_isa) noexcept;
} // namespace bobcat::osd

namespace {

struct AllocTrapScope {
    AllocTrapScope() noexcept {
        __atomic_store_n(&g_alloc_trap_hits, 0u, __ATOMIC_SEQ_CST);
        __atomic_store_n(&g_alloc_trap_armed, 1u, __ATOMIC_SEQ_CST);
    }
    ~AllocTrapScope() noexcept {
        __atomic_store_n(&g_alloc_trap_armed, 0u, __ATOMIC_SEQ_CST);
    }
    uint64_t stop_and_read() noexcept {
        __atomic_store_n(&g_alloc_trap_armed, 0u, __ATOMIC_SEQ_CST);
        return __atomic_load_n(&g_alloc_trap_hits, __ATOMIC_SEQ_CST);
    }
};

#define BENCH_CHECK(cond)                                                           \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "BENCH FAIL [%s:%d]: %s\n", __FILE__, __LINE__,    \
                         #cond);                                                    \
            std::fflush(stderr);                                                    \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

// ============================================================================
// 2. Freestanding Arbitrary-Length SHA-256 & Roadmap SplitMix64 + Box-Muller
// ============================================================================

struct Sha256 {
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t total_bytes;
    size_t buf_len;

    Sha256() noexcept { reset(); }

    void reset() noexcept {
        h[0] = 0x6a09e667u;
        h[1] = 0xbb67ae85u;
        h[2] = 0x3c6ef372u;
        h[3] = 0xa54ff53au;
        h[4] = 0x510e527fu;
        h[5] = 0x9b05688cu;
        h[6] = 0x1f83d9abu;
        h[7] = 0x5be0cd19u;
        total_bytes = 0u;
        buf_len = 0u;
    }

    static inline uint32_t rotr(uint32_t x, uint32_t n) noexcept {
        return (x >> n) | (x << (32u - n));
    }

    void compress(const uint8_t block[64]) noexcept {
        static constexpr uint32_t kK[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
            0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
            0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
            0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
            0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
            0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[4 * i]) << 24u) |
                   (static_cast<uint32_t>(block[4 * i + 1]) << 16u) |
                   (static_cast<uint32_t>(block[4 * i + 2]) << 8u) |
                   static_cast<uint32_t>(block[4 * i + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7u) ^ rotr(w[i - 15], 18u) ^ (w[i - 15] >> 3u);
            const uint32_t s1 = rotr(w[i - 2], 17u) ^ rotr(w[i - 2], 19u) ^ (w[i - 2] >> 10u);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6u) ^ rotr(e, 11u) ^ rotr(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr(a, 2u) ^ rotr(a, 13u) ^ rotr(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void update(const void *data, size_t len) noexcept {
        const uint8_t *p = static_cast<const uint8_t *>(data);
        total_bytes += len;
        while (len > 0u) {
            const size_t take = std::min(len, 64u - buf_len);
            std::memcpy(buf + buf_len, p, take);
            buf_len += take;
            p += take;
            len -= take;
            if (buf_len == 64u) {
                compress(buf);
                buf_len = 0u;
            }
        }
    }

    void update_u64(uint64_t v) noexcept {
        uint8_t b[8];
        for (int i = 0; i < 8; ++i) b[i] = static_cast<uint8_t>((v >> (56 - 8 * i)) & 0xFFu);
        update(b, 8u);
    }

    void finish(uint8_t out32[32]) noexcept {
        uint8_t pad[64];
        std::memset(pad, 0, sizeof(pad));
        pad[0] = 0x80u;
        const uint64_t bit_len = total_bytes * 8ULL;
        const size_t pad_len = (buf_len < 56u) ? (56u - buf_len) : (120u - buf_len);
        update(pad, pad_len);
        uint8_t len_be[8];
        for (int i = 0; i < 8; ++i) {
            len_be[i] = static_cast<uint8_t>((bit_len >> (56 - 8 * i)) & 0xFFu);
        }
        update(len_be, 8u);
        for (int i = 0; i < 8; ++i) {
            out32[4 * i]     = static_cast<uint8_t>((h[i] >> 24u) & 0xFFu);
            out32[4 * i + 1] = static_cast<uint8_t>((h[i] >> 16u) & 0xFFu);
            out32[4 * i + 2] = static_cast<uint8_t>((h[i] >> 8u) & 0xFFu);
            out32[4 * i + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
        }
    }

    std::string hex() noexcept {
        uint8_t d[32];
        finish(d);
        static constexpr char kHex[] = "0123456789abcdef";
        std::string s(64, '0');
        for (int i = 0; i < 32; ++i) {
            s[2 * i]     = kHex[(d[i] >> 4u) & 0xFu];
            s[2 * i + 1] = kHex[d[i] & 0xFu];
        }
        return s;
    }
};

static std::string sha256_bytes_hex(const void *data, size_t len) {
    Sha256 h;
    h.update(data, len);
    return h.hex();
}

static uint64_t sha256_seed64_ascii(const std::string &tag, std::string *out_hex = nullptr) {
    Sha256 h;
    h.update(tag.data(), tag.size());
    uint8_t d[32];
    h.finish(d);
    if (out_hex) {
        static constexpr char kHex[] = "0123456789abcdef";
        out_hex->assign(64, '0');
        for (int i = 0; i < 32; ++i) {
            (*out_hex)[2 * i]     = kHex[(d[i] >> 4u) & 0xFu];
            (*out_hex)[2 * i + 1] = kHex[d[i] & 0xFu];
        }
    }
    uint64_t v = 0ULL;
    for (int i = 0; i < 8; ++i) {
        v = (v << 8u) | static_cast<uint64_t>(d[i]);
    }
    return v;
}

// Roadmap §5.4 Rule 1 exact SplitMix64 + Box-Muller Gaussian generator
struct SplitMix64 {
    uint64_t state;
    bool has_spare = false;
    double spare = 0.0;

    explicit SplitMix64(uint64_t seed) noexcept : state(seed) {}

    uint64_t next() noexcept {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31u);
    }

    double uniform01() noexcept {
        return (static_cast<double>(next() >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    }

    double normal01() noexcept {
        if (has_spare) {
            has_spare = false;
            return spare;
        }
        const double u1 = uniform01();
        const double u2 = uniform01();
        const double r = std::sqrt(-2.0 * std::log(u1));
        const double theta = 6.28318530717958647692 * u2;
        spare = r * std::sin(theta);
        has_spare = true;
        return r * std::cos(theta);
    }
};

// Inverse-erf 65,536-entry Gaussian Q8 LUT for fast multi-million H0 null trials
struct GaussQ8Lut {
    int16_t signed_q8[65536];

    void init(double sigma_llr_q8) noexcept {
        const double scale = sigma_llr_q8 * std::sqrt(2.0);
        for (uint32_t u = 0u; u < 32768u; ++u) {
            const long double target = (static_cast<long double>(u) + 0.5L) / 32768.0L;
            long double lo = 0.0L;
            long double hi = 10.0L * static_cast<long double>(sigma_llr_q8);
            for (int it = 0; it < 52; ++it) {
                const long double mid = 0.5L * (lo + hi);
                if (std::erfl(mid / static_cast<long double>(scale)) < target) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            double v = std::nearbyint(static_cast<double>(0.5L * (lo + hi)));
            if (v > 4096.0) v = 4096.0;
            const int16_t mag = static_cast<int16_t>(v);
            signed_q8[u]          = mag;
            signed_q8[32768u + u] = static_cast<int16_t>(-mag);
        }
    }
};

// ============================================================================
// 3. Hardware Pinning, Hardware Timestamp Counter, Monotonic Clock & Linux Sysfs Telemetry
// ============================================================================

struct AlignedWorkspace {
    void *ptr = nullptr;
    size_t cap = 0u;

    explicit AlignedWorkspace(size_t bytes) {
        cap = (bytes < 64u) ? 64u : ((bytes + 63u) & ~size_t{63u});
        ptr = bench_alloc64(bytes);
        BENCH_CHECK(ptr != nullptr);
        std::memset(ptr, 0, cap);
    }
    ~AlignedWorkspace() {
        if (ptr) ::free(ptr);
    }
    AlignedWorkspace(const AlignedWorkspace &) = delete;
    AlignedWorkspace &operator=(const AlignedWorkspace &) = delete;

    bobcat_rw_t rw(size_t req = 0u) const noexcept {
        return { ptr, (req > 0u && req <= cap) ? req : cap };
    }
    uint8_t *bytes() const noexcept { return static_cast<uint8_t *>(ptr); }
};

static inline uint64_t now_monotonic_ns() noexcept {
    struct timespec ts{};
#if defined(CLOCK_MONOTONIC_RAW)
    ::clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
#else
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<uint64_t>(ts.tv_nsec);
}

static inline uint64_t read_hw_cycles() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    _mm_lfence();
    const uint64_t c = __rdtsc();
    _mm_lfence();
    return c;
#elif defined(__aarch64__)
    uint64_t c = 0ULL;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(c));
    return c;
#else
    return now_monotonic_ns() * 3ULL;
#endif
}

static inline uint64_t read_hw_cycles_end() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    unsigned int aux = 0u;
    const uint64_t c = __rdtscp(&aux);
    _mm_lfence();
    return c;
#else
    return read_hw_cycles();
#endif
}

static inline uint64_t measure_tsc_overhead_cycles() noexcept {
    uint64_t best = ~uint64_t{0};
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint64_t c0 = read_hw_cycles();
        const uint64_t c1 = read_hw_cycles_end();
        if (c1 > c0 && (c1 - c0) < best) {
            best = c1 - c0;
        }
    }
    return (best == ~uint64_t{0}) ? 0ULL : best;
}

static inline uint32_t bind_cal_cell(const bobcat::verify::DecoderCellSpec &decoder_spec, bobcat_verify_policy_t &pol) noexcept {
    pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(decoder_spec, &pol);
    BENCH_CHECK(pol.calibration_id != 0u);
    return pol.calibration_id;
}

#if defined(__linux__)
static cpu_set_t g_initial_cpuset;
static bool g_have_initial_cpuset = false;
#endif

static unsigned restore_initial_affinity() noexcept {
#if defined(__linux__)
    if (g_have_initial_cpuset) {
        (void)::sched_setaffinity(0, sizeof(g_initial_cpuset), &g_initial_cpuset);
        unsigned cnt = 0u;
        for (int c = 0; c < CPU_SETSIZE; ++c) {
            if (CPU_ISSET(c, &g_initial_cpuset)) ++cnt;
        }
        return (cnt > 0u) ? cnt : 1u;
    }
#endif
    return std::max(1u, std::thread::hardware_concurrency());
}

static int pin_to_core(int requested_cpu) noexcept {
#if defined(__linux__)
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (::sched_getaffinity(0, sizeof(cur), &cur) != 0) {
        return 0;
    }
    if (!g_have_initial_cpuset) {
        g_initial_cpuset = cur;
        g_have_initial_cpuset = true;
    }
    int chosen = requested_cpu;
    if (chosen < 0 || chosen >= CPU_SETSIZE || !CPU_ISSET(chosen, &cur)) {
        int allowed_cnt = 0;
        int first_c = 0;
        bool have_first = false;
        for (int c = 0; c < CPU_SETSIZE; ++c) {
            if (CPU_ISSET(c, &cur)) {
                if (!have_first) {
                    first_c = c;
                    have_first = true;
                }
                ++allowed_cnt;
            }
        }
        chosen = first_c;
        if (allowed_cnt > 1) {
            auto read_busy = [](uint64_t busy_out[256], int &ncpu) {
                ncpu = 0;
                FILE *f = std::fopen("/proc/stat", "r");
                if (!f) return;
                char line[256];
                while (std::fgets(line, sizeof(line), f)) {
                    int id = -1;
                    unsigned long long u = 0, n = 0, sy = 0, idl = 0, io = 0, irq = 0, sirq = 0;
                    if (std::sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu",
                                    &id, &u, &n, &sy, &idl, &io, &irq, &sirq) >= 4 &&
                        id >= 0 && id < 256) {
                        busy_out[id] = u + n + sy + irq + sirq;
                        if (id + 1 > ncpu) ncpu = id + 1;
                    }
                }
                std::fclose(f);
            };
            uint64_t b0[256] = {}, b1[256] = {};
            int n0 = 0, n1 = 0;
            read_busy(b0, n0);
            struct timespec req{0, 10000000L};
            ::nanosleep(&req, nullptr);
            read_busy(b1, n1);
            const int half = (n1 >= 2) ? (n1 / 2) : 1;
            uint64_t best_score = ~uint64_t{0};
            for (int c = 0; c < n1 && c < CPU_SETSIZE; ++c) {
                if (!CPU_ISSET(c, &cur)) continue;
                const int sib = (c + half) % n1;
                const uint64_t dc = (b1[c] >= b0[c]) ? (b1[c] - b0[c]) : 0ULL;
                const uint64_t ds = (b1[sib] >= b0[sib]) ? (b1[sib] - b0[sib]) : 0ULL;
                const uint64_t score = dc * 4ULL + ds * 2ULL;
                if (score < best_score) {
                    best_score = score;
                    chosen = c;
                    if (score == 0ULL) break;
                }
            }
        }
    }
    cpu_set_t pin;
    CPU_ZERO(&pin);
    CPU_SET(chosen, &pin);
    (void)::sched_setaffinity(0, sizeof(pin), &pin);
    return chosen;
#else
    (void)requested_cpu;
    return 0;
#endif
}

static int current_cpu_id(int fallback) noexcept {
#if defined(__linux__)
    const int c = ::sched_getcpu();
    return (c >= 0) ? c : fallback;
#else
    return fallback;
#endif
}

static uint64_t read_ctxt_switches() noexcept {
#if defined(__linux__)
    FILE *f = std::fopen("/proc/self/status", "r");
    if (!f) return 0ULL;
    uint64_t total = 0ULL;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long v = 0ULL;
        if (std::sscanf(line, "voluntary_ctxt_switches: %llu", &v) == 1 ||
            std::sscanf(line, "nonvoluntary_ctxt_switches: %llu", &v) == 1) {
            total += static_cast<uint64_t>(v);
        }
    }
    std::fclose(f);
    return total;
#else
    return 0ULL;
#endif
}

static uint64_t read_cpu_clock_khz(int cpu) noexcept {
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__APPLE__)
    char path[128];
    std::snprintf(path, sizeof(path),
                  "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpu);
    if (FILE *f = std::fopen(path, "r")) {
        unsigned long long khz = 0ULL;
        if (std::fscanf(f, "%llu", &khz) == 1 && khz > 0ULL) {
            std::fclose(f);
            return static_cast<uint64_t>(khz);
        }
        std::fclose(f);
    }
    if (FILE *f = std::fopen("/proc/cpuinfo", "r")) {
        char line[256];
        int cur_id = -1;
        double mhz_any = 0.0;
        while (std::fgets(line, sizeof(line), f)) {
            int p = -1;
            double mhz = 0.0;
            if (std::sscanf(line, "processor : %d", &p) == 1 ||
                std::sscanf(line, "processor\t: %d", &p) == 1) {
                cur_id = p;
            } else if (std::sscanf(line, "cpu MHz : %lf", &mhz) == 1 ||
                       std::sscanf(line, "cpu MHz\t: %lf", &mhz) == 1) {
                if (mhz_any <= 0.0) mhz_any = mhz;
                if (cur_id == cpu && mhz > 0.0) {
                    std::fclose(f);
                    return static_cast<uint64_t>(mhz * 1000.0 + 0.5);
                }
            }
        }
        std::fclose(f);
        if (mhz_any > 0.0) return static_cast<uint64_t>(mhz_any * 1000.0 + 0.5);
    }
#else
    (void)cpu;
#endif
    return 3000000ULL;
}

static uint64_t read_temp_mc() noexcept {
#if defined(__linux__)
    for (int h = 0; h < 8; ++h) {
        for (int t = 1; t <= 4; ++t) {
            char path[128];
            std::snprintf(path, sizeof(path), "/sys/class/hwmon/hwmon%d/temp%d_input", h, t);
            if (FILE *f = std::fopen(path, "r")) {
                long long mc = 0;
                if (std::fscanf(f, "%lld", &mc) == 1 && mc >= 10000 && mc <= 130000) {
                    std::fclose(f);
                    return static_cast<uint64_t>(mc);
                }
                std::fclose(f);
            }
        }
    }
    for (int z = 0; z < 8; ++z) {
        char path[128];
        std::snprintf(path, sizeof(path), "/sys/class/thermal/thermal_zone%d/temp", z);
        if (FILE *f = std::fopen(path, "r")) {
            long long mc = 0;
            if (std::fscanf(f, "%lld", &mc) == 1 && mc >= 10000 && mc <= 130000) {
                std::fclose(f);
                return static_cast<uint64_t>(mc);
            }
            std::fclose(f);
        }
    }
#endif
    return 40000ULL;
}

static std::string detect_host_name() {
#if defined(__linux__)
    struct utsname u{};
    if (::uname(&u) == 0 && u.nodename[0] != '\0') {
        std::string s(u.nodename);
        const auto dot = s.find('.');
        if (dot != std::string::npos) s.resize(dot);
        return s;
    }
#endif
    return "linux";
}

static std::string detect_compiler_tag() {
#if defined(__clang__)
    char buf[64];
    std::snprintf(buf, sizeof(buf), "clang%d.%d", __clang_major__, __clang_minor__);
    return buf;
#elif defined(__GNUC__)
    char buf[64];
    std::snprintf(buf, sizeof(buf), "gcc%d.%d", __GNUC__, __GNUC_MINOR__);
    return buf;
#else
    return "cxx20";
#endif
}

static std::string detect_git_sha() {
    if (const char *env_sha = std::getenv("BOBCAT_GIT_SHA")) {
        if (std::strlen(env_sha) == 64u || std::strlen(env_sha) == 40u) {
            std::string s(env_sha);
            while (s.size() < 64u) s += '0';
            return s;
        }
    }
    FILE *p = ::popen("git rev-parse HEAD 2>/dev/null", "r");
    if (p) {
        char buf[128] = {};
        if (std::fgets(buf, sizeof(buf), p)) {
            ::pclose(p);
            std::string s(buf);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.size() == 40u) {
                return s + "000000000000000000000000";
            }
        } else {
            ::pclose(p);
        }
    }
    return sha256_bytes_hex(bobcat_sd_version_string(), std::strlen(bobcat_sd_version_string()));
}

// ============================================================================
// 4. Bit Helpers & Standard Textbook Reference Baselines
// ============================================================================

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) noexcept {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static inline void set_bit_msb(uint8_t *buf, size_t idx, uint32_t bit) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(idx & 7u)));
    if (bit != 0u) {
        buf[idx >> 3u] |= mask;
    } else {
        buf[idx >> 3u] &= static_cast<uint8_t>(~mask);
    }
}

static void encode_bits_to_q8_llrs(
    const uint8_t *packed,
    size_t n_bits,
    int16_t mag,
    int16_t *out_llrs) noexcept {
    for (size_t i = 0u; i < n_bits; ++i) {
        out_llrs[i] = (get_bit_msb(packed, i) == 0u) ? mag : static_cast<int16_t>(-mag);
    }
}

// 4.1 Scalar Q12 -> Q8 Quantizer Reference
BOBCAT_NO_AUTOVEC static void ref_quantize_q12_to_q8_scalar(
    const int16_t *samples_q12,
    size_t count,
    uint32_t llr_scale_q16,
    int16_t *out_q8) noexcept {
    const uint64_t scale = (llr_scale_q16 != 0u) ? llr_scale_q16 : 65536u;
#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#endif
    for (size_t i = 0u; i < count; ++i) {
        int32_t s = samples_q12[i];
        if (s < -32767) s = -32767;
        const int64_t prod = static_cast<int64_t>(s) * static_cast<int64_t>(scale);
        int64_t q8 = (prod >= 0) ? ((prod + (1LL << 19)) >> 20)
                                 : -(((-prod) + (1LL << 19)) >> 20);
        if (q8 > 4096) q8 = 4096;
        if (q8 < -4096) q8 = -4096;
        out_q8[i] = static_cast<int16_t>(q8);
        asm volatile("" : "+m"(out_q8[i]));
    }
}

// 4.2 Scalar Floating-Point Log-Sum-Exp Verifier Reference (Matched A-Scope All-Rival Posterior)
BOBCAT_NO_AUTOVEC static uint32_t ref_verifier_lse_scalar(
    const bobcat_verify_policy_t *pol,
    const bobcat_evidence_t *ev,
    const bobcat_candidate_t *list,
    size_t count,
    int64_t *out_log_odds_q16) noexcept {
    if (count == 0u || count > BOBCAT_MAX_CANDIDATES) return 0u;
    bobcat_candidate_t staged[BOBCAT_MAX_CANDIDATES];
    std::memcpy(staged, list, count * sizeof(bobcat_candidate_t));

    const double h0 = (static_cast<double>(pol->log_h0_h1_q16) -
                       static_cast<double>(ev->reference_lo)) / 65536.0 +
                      std::log2(static_cast<double>(std::max(1u, pol->looks)));
    const bool have_om = (ev->omitted_hi != BOBCAT_LOG_ZERO);
    const double om = have_om ? (static_cast<double>(ev->omitted_hi) / 65536.0) : -1e30;

    int64_t best_post_q16 = BOBCAT_LOG_ZERO;
    for (size_t c = 0u; c < count; ++c) {
        if (staged[c].failed != 0u) continue;
        double max_alt = h0;
        if (have_om && om > max_alt) max_alt = om;
        for (size_t i = 0u; i < count; ++i) {
            if (i == c) continue;
            const double hi = static_cast<double>(staged[i].log_mass_hi) / 65536.0;
            if (hi > max_alt) max_alt = hi;
        }
        double sum_exp = std::exp2(h0 - max_alt);
        if (have_om) sum_exp += std::exp2(om - max_alt);
        for (size_t i = 0u; i < count; ++i) {
            if (i == c) continue;
            const double hi = static_cast<double>(staged[i].log_mass_hi) / 65536.0;
            sum_exp += std::exp2(hi - max_alt);
        }
        const double denom_log2 = max_alt + std::log2(sum_exp);
        const double post_log2 = static_cast<double>(staged[c].log_mass_lo) / 65536.0 - denom_log2;
        const int64_t q16 = static_cast<int64_t>(std::floor(post_log2 * 65536.0));
        if (q16 > best_post_q16) best_post_q16 = q16;
    }
    *out_log_odds_q16 = best_post_q16;
    return (best_post_q16 >= static_cast<int64_t>(pol->odds_bits) * 65536LL) ? 1u : 0u;
}

// 4.3 Textbook GF(256) Berlekamp-Massey + Chien + Forney Hard & Chase-II RS Decoder
struct RefRs256 {
    uint32_t poly = 0x11Du;
    uint32_t fcr = 0u;
    uint32_t prim = 1u;
    uint32_t n = 0u;
    uint32_t k = 0u;
    uint8_t exp_tbl[512]{};
    uint8_t log_tbl[256]{};

    RefRs256() = default;
    RefRs256(uint32_t poly_, uint32_t fcr_, uint32_t prim_, uint32_t n_, uint32_t k_) noexcept
        : poly(poly_), fcr(fcr_), prim(prim_), n(n_), k(k_) {
        uint32_t x = 1u;
        for (uint32_t i = 0u; i < 255u; ++i) {
            exp_tbl[i] = static_cast<uint8_t>(x);
            exp_tbl[i + 255u] = static_cast<uint8_t>(x);
            log_tbl[x] = static_cast<uint8_t>(i);
            x <<= 1u;
            if ((x & 0x100u) != 0u) x ^= poly;
        }
        log_tbl[0] = 0u;
    }

    inline uint8_t mul(uint8_t a, uint8_t b) const noexcept {
        if (a == 0u || b == 0u) return 0u;
        return exp_tbl[static_cast<uint32_t>(log_tbl[a]) + static_cast<uint32_t>(log_tbl[b])];
    }

    inline uint8_t inv(uint8_t a) const noexcept {
        return exp_tbl[255u - static_cast<uint32_t>(log_tbl[a])];
    }

    inline uint8_t pow_alpha(uint32_t e) const noexcept {
        return exp_tbl[e % 255u];
    }

    BOBCAT_NO_AUTOVEC bool decode_hard(const uint8_t *rx, uint8_t *out) const noexcept {
        const uint32_t nroots = n - k;
        std::memcpy(out, rx, n);
        uint8_t syn[64]{};
        bool any_syn = false;
        for (uint32_t i = 0u; i < nroots; ++i) {
            const uint8_t root = pow_alpha(prim * (fcr + i));
            uint8_t acc = 0u;
            for (uint32_t j = 0u; j < n; ++j) {
                acc = static_cast<uint8_t>(mul(acc, root) ^ out[j]);
            }
            syn[i] = acc;
            if (acc != 0u) any_syn = true;
        }
        if (!any_syn) return true;

        uint8_t C[65]{};
        uint8_t B[65]{};
        C[0] = 1u;
        B[0] = 1u;
        uint32_t L = 0u;
        uint32_t m = 1u;
        uint8_t b = 1u;
        for (uint32_t r = 0u; r < nroots; ++r) {
            uint8_t d = syn[r];
            for (uint32_t i = 1u; i <= L; ++i) {
                d ^= mul(C[i], syn[r - i]);
            }
            if (d == 0u) {
                ++m;
            } else if (2u * L <= r) {
                uint8_t T[65];
                std::memcpy(T, C, sizeof(T));
                const uint8_t coef = mul(d, inv(b));
                for (uint32_t i = 0u; i + m <= nroots; ++i) {
                    C[i + m] ^= mul(coef, B[i]);
                }
                L = r + 1u - L;
                std::memcpy(B, T, sizeof(B));
                b = d;
                m = 1u;
            } else {
                const uint8_t coef = mul(d, inv(b));
                for (uint32_t i = 0u; i + m <= nroots; ++i) {
                    C[i + m] ^= mul(coef, B[i]);
                }
                ++m;
            }
        }
        if (L == 0u || 2u * L > nroots) return false;

        uint32_t err_pos[32]{};
        uint8_t err_x[32]{};
        uint32_t found = 0u;
        for (uint32_t j = 0u; j < n; ++j) {
            const uint32_t p_exp = (prim * (n - 1u - j)) % 255u;
            const uint8_t x_inv = exp_tbl[(255u - p_exp) % 255u];
            uint8_t val = 1u;
            uint8_t x_pow = 1u;
            for (uint32_t i = 1u; i <= L; ++i) {
                x_pow = mul(x_pow, x_inv);
                val ^= mul(C[i], x_pow);
            }
            if (val == 0u) {
                if (found < 32u) {
                    err_pos[found] = j;
                    err_x[found] = exp_tbl[p_exp];
                }
                ++found;
            }
        }
        if (found != L) return false;

        uint8_t omega[65]{};
        for (uint32_t i = 0u; i < nroots; ++i) {
            uint8_t acc = 0u;
            for (uint32_t j = 0u; j <= i && j <= L; ++j) {
                acc ^= mul(syn[i - j], C[j]);
            }
            omega[i] = acc;
        }

        for (uint32_t idx = 0u; idx < L; ++idx) {
            const uint8_t X = err_x[idx];
            const uint8_t X_inv = inv(X);
            uint8_t num = 0u;
            uint8_t xp = 1u;
            for (uint32_t i = 0u; i < nroots; ++i) {
                num ^= mul(omega[i], xp);
                xp = mul(xp, X_inv);
            }
            uint8_t den = 0u;
            xp = 1u;
            for (uint32_t i = 1u; i <= L; i += 2u) {
                den ^= mul(C[i], xp);
                xp = mul(xp, mul(X_inv, X_inv));
            }
            if (den == 0u) return false;
            const uint32_t deg = (n - 1u - err_pos[idx]);
            const uint32_t root_base_exp = (prim * deg) % 255u;
            const uint32_t x1_minus_fcr_exp =
                (root_base_exp * (255u + 1u - (fcr % 255u))) % 255u;
            const uint8_t scale = exp_tbl[x1_minus_fcr_exp];
            const uint8_t mag = mul(scale, mul(num, inv(den)));
            out[err_pos[idx]] ^= mag;
        }

        for (uint32_t i = 0u; i < nroots; ++i) {
            const uint8_t root = pow_alpha(prim * (fcr + i));
            uint8_t acc = 0u;
            for (uint32_t j = 0u; j < n; ++j) {
                acc = static_cast<uint8_t>(mul(acc, root) ^ out[j]);
            }
            if (acc != 0u) return false;
        }
        return true;
    }

    BOBCAT_NO_AUTOVEC bool decode_chase64(const int16_t *llrs_q8, uint8_t *best_out) const noexcept {
        uint8_t hard[256]{};
        uint32_t least_bit[6]{};
        int32_t least_mag[6];
        for (int i = 0; i < 6; ++i) least_mag[i] = 0x7fffffff;

        for (uint32_t b = 0u; b < n * 8u; ++b) {
            const int16_t l = llrs_q8[b];
            if (l < 0) set_bit_msb(hard, b, 1u);
            const int32_t mag = (l >= 0) ? l : -static_cast<int32_t>(l);
            for (int k_idx = 0; k_idx < 6; ++k_idx) {
                if (mag < least_mag[k_idx]) {
                    for (int s = 5; s > k_idx; --s) {
                        least_mag[s] = least_mag[s - 1];
                        least_bit[s] = least_bit[s - 1];
                    }
                    least_mag[k_idx] = mag;
                    least_bit[k_idx] = b;
                    break;
                }
            }
        }

        int64_t best_score = INT64_MIN;
        bool any_ok = false;
        uint8_t trial[256];
        uint8_t cand[256];
        for (uint32_t mask = 0u; mask < 64u; ++mask) {
            std::memcpy(trial, hard, n);
            for (uint32_t j = 0u; j < 6u; ++j) {
                if (((mask >> j) & 1u) != 0u) {
                    const uint32_t bit_idx = least_bit[j];
                    trial[bit_idx >> 3u] ^= static_cast<uint8_t>(1u << (7u - (bit_idx & 7u)));
                }
            }
            if (decode_hard(trial, cand)) {
                int64_t score = 0;
                for (uint32_t b = 0u; b < n * 8u; ++b) {
                    const uint32_t bit = get_bit_msb(cand, b);
                    score += (bit == 0u) ? llrs_q8[b] : -static_cast<int64_t>(llrs_q8[b]);
                }
                if (!any_ok || score > best_score) {
                    best_score = score;
                    std::memcpy(best_out, cand, n);
                    any_ok = true;
                }
            }
        }
        return any_ok;
    }
};

// 4.4 Affine Binary Linear Code Extractor (Strictly via Public bobcat.h Encoders!)
struct AffineBinaryCode {
    uint32_t u_bits = 0u;
    uint32_t n_bits = 0u;
    uint32_t u_bytes = 0u;
    uint32_t n_bytes = 0u;
    std::vector<uint8_t> c0;
    std::vector<std::vector<uint8_t>> g_rows;
    std::vector<std::vector<uint8_t>> h_rows;
    std::vector<uint8_t> h_target;
    std::vector<std::vector<uint8_t>> codebook;

    template <typename EncodeFn>
    void build(uint32_t u_b, uint32_t n_b, EncodeFn &&enc_fn) {
        u_bits = u_b;
        n_bits = n_b;
        u_bytes = (u_b + 7u) >> 3u;
        n_bytes = (n_b + 7u) >> 3u;

        std::vector<uint8_t> msg(u_bytes, 0u);
        std::vector<uint8_t> cw(n_bytes, 0u);
        enc_fn(msg.data(), cw.data());
        c0.assign(n_bits, 0u);
        for (uint32_t j = 0u; j < n_bits; ++j) c0[j] = static_cast<uint8_t>(get_bit_msb(cw.data(), j));

        g_rows.assign(u_bits, std::vector<uint8_t>(n_bits, 0u));
        for (uint32_t i = 0u; i < u_bits; ++i) {
            std::fill(msg.begin(), msg.end(), 0u);
            set_bit_msb(msg.data(), i, 1u);
            std::fill(cw.begin(), cw.end(), 0u);
            enc_fn(msg.data(), cw.data());
            for (uint32_t j = 0u; j < n_bits; ++j) {
                g_rows[i][j] = static_cast<uint8_t>(get_bit_msb(cw.data(), j) ^ c0[j]);
            }
        }

        std::vector<std::vector<uint8_t>> rref = g_rows;
        std::vector<int> piv_col_for_row(u_bits, -1);
        std::vector<int> piv_row_for_col(n_bits, -1);
        uint32_t rank = 0u;
        for (uint32_t col = 0u; col < n_bits && rank < u_bits; ++col) {
            int sel = -1;
            for (uint32_t r = rank; r < u_bits; ++r) {
                if (rref[r][col] != 0u) {
                    sel = static_cast<int>(r);
                    break;
                }
            }
            if (sel < 0) continue;
            std::swap(rref[rank], rref[static_cast<size_t>(sel)]);
            for (uint32_t r = 0u; r < u_bits; ++r) {
                if (r != rank && rref[r][col] != 0u) {
                    for (uint32_t c = col; c < n_bits; ++c) {
                        rref[r][c] ^= rref[rank][c];
                    }
                }
            }
            piv_col_for_row[rank] = static_cast<int>(col);
            piv_row_for_col[col] = static_cast<int>(rank);
            ++rank;
        }

        h_rows.clear();
        h_target.clear();
        for (uint32_t col = 0u; col < n_bits; ++col) {
            if (piv_row_for_col[col] >= 0) continue;
            std::vector<uint8_t> h(n_bits, 0u);
            h[col] = 1u;
            for (uint32_t r = 0u; r < rank; ++r) {
                if (rref[r][col] != 0u) {
                    h[static_cast<size_t>(piv_col_for_row[r])] = 1u;
                }
            }
            uint8_t tgt = 0u;
            for (uint32_t j = 0u; j < n_bits; ++j) tgt ^= static_cast<uint8_t>(h[j] & c0[j]);
            h_rows.push_back(std::move(h));
            h_target.push_back(tgt);
        }

        if (u_bits <= 12u) {
            const uint32_t total = (1u << u_bits);
            codebook.assign(total, std::vector<uint8_t>(n_bits, 0u));
            for (uint32_t m = 0u; m < total; ++m) {
                codebook[m] = c0;
                for (uint32_t i = 0u; i < u_bits; ++i) {
                    if (((m >> (u_bits - 1u - i)) & 1u) != 0u) {
                        for (uint32_t j = 0u; j < n_bits; ++j) {
                            codebook[m][j] ^= g_rows[i][j];
                        }
                    }
                }
            }
        }
    }

    bool check_valid_bits(const uint8_t *bits) const noexcept {
        for (size_t r = 0u; r < h_rows.size(); ++r) {
            uint8_t acc = h_target[r];
            const uint8_t *hr = h_rows[r].data();
            for (uint32_t j = 0u; j < n_bits; ++j) {
                acc ^= static_cast<uint8_t>(hr[j] & bits[j]);
            }
            if (acc != 0u) return false;
        }
        return true;
    }

    void extract_message(const uint8_t *cw_bits, uint8_t *out_msg) const noexcept {
        std::memset(out_msg, 0, u_bytes);
        uint8_t rhs[256];
        for (uint32_t j = 0u; j < n_bits; ++j) rhs[j] = static_cast<uint8_t>(cw_bits[j] ^ c0[j]);
        uint8_t mat[128][256];
        uint8_t u_id[128][128];
        for (uint32_t r = 0u; r < u_bits; ++r) {
            std::memcpy(mat[r], g_rows[r].data(), n_bits);
            std::memset(u_id[r], 0, u_bits);
            u_id[r][r] = 1u;
        }
        uint32_t piv_cols[128]{};
        for (uint32_t r = 0u; r < u_bits; ++r) {
            uint32_t pc = 0u;
            bool found = false;
            for (uint32_t c = 0u; c < n_bits; ++c) {
                for (uint32_t rr = r; rr < u_bits; ++rr) {
                    if (mat[rr][c] != 0u) {
                        if (rr != r) {
                            for (uint32_t k = 0u; k < n_bits; ++k) std::swap(mat[r][k], mat[rr][k]);
                            for (uint32_t k = 0u; k < u_bits; ++k) std::swap(u_id[r][k], u_id[rr][k]);
                        }
                        pc = c;
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
            piv_cols[r] = pc;
            for (uint32_t rr = 0u; rr < u_bits; ++rr) {
                if (rr != r && mat[rr][pc] != 0u) {
                    for (uint32_t k = 0u; k < n_bits; ++k) mat[rr][k] ^= mat[r][k];
                    for (uint32_t k = 0u; k < u_bits; ++k) u_id[rr][k] ^= u_id[r][k];
                }
            }
        }
        for (uint32_t i = 0u; i < u_bits; ++i) {
            uint8_t ui = 0u;
            for (uint32_t r = 0u; r < u_bits; ++r) {
                if (rhs[piv_cols[r]] != 0u) ui ^= u_id[r][i];
            }
            if (ui != 0u) set_bit_msb(out_msg, i, 1u);
        }
    }

    BOBCAT_NO_AUTOVEC void decode_exhaustive_ml(const int16_t *llrs_q8, uint8_t *out_msg) const noexcept {
        const size_t total = codebook.size();
        int64_t best_sc = INT64_MIN;
        size_t best_m = 0u;
        for (size_t m = 0u; m < total; ++m) {
            const uint8_t *cw = codebook[m].data();
            int64_t sc = 0;
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
            for (uint32_t j = 0u; j < n_bits; ++j) {
                sc += (cw[j] == 0u) ? llrs_q8[j] : -static_cast<int64_t>(llrs_q8[j]);
            }
            if (sc > best_sc) {
                best_sc = sc;
                best_m = m;
            }
        }
        std::memset(out_msg, 0, u_bytes);
        for (uint32_t i = 0u; i < u_bits; ++i) {
            if (((best_m >> (u_bits - 1u - i)) & 1u) != 0u) {
                set_bit_msb(out_msg, i, 1u);
            }
        }
    }

    BOBCAT_NO_AUTOVEC bool decode_hard_bdd(
        const int16_t *llrs_q8,
        uint32_t max_t,
        uint8_t *out_msg) const noexcept {
        if (!codebook.empty()) {
            uint8_t rx[64];
            for (uint32_t j = 0u; j < n_bits; ++j) rx[j] = (llrs_q8[j] < 0) ? 1u : 0u;
            for (size_t m = 0u; m < codebook.size(); ++m) {
                uint32_t dist = 0u;
                const uint8_t *cw = codebook[m].data();
                for (uint32_t j = 0u; j < n_bits; ++j) dist += (cw[j] ^ rx[j]);
                if (dist <= max_t) {
                    std::memset(out_msg, 0, u_bytes);
                    for (uint32_t i = 0u; i < u_bits; ++i) {
                        if (((m >> (u_bits - 1u - i)) & 1u) != 0u) set_bit_msb(out_msg, i, 1u);
                    }
                    return true;
                }
            }
            return false;
        }
        uint8_t rx[256];
        for (uint32_t j = 0u; j < n_bits; ++j) rx[j] = (llrs_q8[j] < 0) ? 1u : 0u;
        if (check_valid_bits(rx)) {
            extract_message(rx, out_msg);
            return true;
        }
        if (max_t >= 1u) {
            for (uint32_t i = 0u; i < n_bits; ++i) {
                rx[i] ^= 1u;
                if (check_valid_bits(rx)) {
                    extract_message(rx, out_msg);
                    return true;
                }
                rx[i] ^= 1u;
            }
        }
        if (max_t >= 2u) {
            for (uint32_t i = 0u; i < n_bits; ++i) {
                rx[i] ^= 1u;
                for (uint32_t j = i + 1u; j < n_bits; ++j) {
                    rx[j] ^= 1u;
                    if (check_valid_bits(rx)) {
                        extract_message(rx, out_msg);
                        return true;
                    }
                    rx[j] ^= 1u;
                }
                rx[i] ^= 1u;
            }
        }
        return false;
    }

    BOBCAT_NO_AUTOVEC void decode_osd_scalar(
        const int16_t *llrs_q8,
        uint32_t order,
        uint8_t *out_msg) const noexcept {
        uint32_t order_cols[256];
        int32_t abs_l[256];
        uint8_t hard[256];
        for (uint32_t j = 0u; j < n_bits; ++j) {
            order_cols[j] = j;
            const int32_t l = llrs_q8[j];
            abs_l[j] = (l >= 0) ? l : -l;
            hard[j] = (l < 0) ? 1u : 0u;
        }
        for (uint32_t i = 1u; i < n_bits; ++i) {
            const uint32_t key = order_cols[i];
            const int32_t ka = abs_l[key];
            int j = static_cast<int>(i) - 1;
            while (j >= 0 && abs_l[order_cols[j]] < ka) {
                order_cols[j + 1] = order_cols[j];
                --j;
            }
            order_cols[j + 1] = key;
        }

        uint8_t mat[128][256];
        uint8_t u_tr[128][128];
        for (uint32_t r = 0u; r < u_bits; ++r) {
            for (uint32_t c = 0u; c < n_bits; ++c) {
                mat[r][c] = g_rows[r][order_cols[c]];
            }
            std::memset(u_tr[r], 0, u_bits);
            u_tr[r][r] = 1u;
        }

        uint32_t piv_cols[128]{};
        uint32_t rank = 0u;
        for (uint32_t c = 0u; c < n_bits && rank < u_bits; ++c) {
            int sel = -1;
            for (uint32_t r = rank; r < u_bits; ++r) {
                if (mat[r][c] != 0u) {
                    sel = static_cast<int>(r);
                    break;
                }
            }
            if (sel < 0) continue;
            if (static_cast<uint32_t>(sel) != rank) {
                for (uint32_t k = 0u; k < n_bits; ++k) std::swap(mat[rank][k], mat[sel][k]);
                for (uint32_t k = 0u; k < u_bits; ++k) std::swap(u_tr[rank][k], u_tr[sel][k]);
            }
            for (uint32_t r = 0u; r < u_bits; ++r) {
                if (r != rank && mat[r][c] != 0u) {
                    for (uint32_t k = c; k < n_bits; ++k) mat[r][k] ^= mat[rank][k];
                    for (uint32_t k = 0u; k < u_bits; ++k) u_tr[r][k] ^= u_tr[rank][k];
                }
            }
            piv_cols[rank] = c;
            ++rank;
        }

        uint8_t base_cw[256];
        uint8_t base_u[128]{};
        for (uint32_t c = 0u; c < n_bits; ++c) base_cw[c] = c0[order_cols[c]];
        for (uint32_t r = 0u; r < rank; ++r) {
            const uint32_t pc = piv_cols[r];
            if ((base_cw[pc] ^ hard[order_cols[pc]]) != 0u) {
                for (uint32_t c = 0u; c < n_bits; ++c) base_cw[c] ^= mat[r][c];
                for (uint32_t k = 0u; k < u_bits; ++k) base_u[k] ^= u_tr[r][k];
            }
        }

        auto dis_of = [&](const uint8_t *cw_perm) noexcept -> int64_t {
            int64_t d = 0;
            for (uint32_t c = 0u; c < n_bits; ++c) {
                const uint32_t orig = order_cols[c];
                if (cw_perm[c] != hard[orig]) d += abs_l[orig];
            }
            return d;
        };

        int64_t best_dis = dis_of(base_cw);
        uint8_t best_u[128];
        std::memcpy(best_u, base_u, u_bits);

        uint8_t cand_cw[256];
        if (order >= 1u) {
            for (uint32_t r1 = 0u; r1 < rank; ++r1) {
                for (uint32_t c = 0u; c < n_bits; ++c) cand_cw[c] = base_cw[c] ^ mat[r1][c];
                const int64_t d = dis_of(cand_cw);
                if (d < best_dis) {
                    best_dis = d;
                    for (uint32_t k = 0u; k < u_bits; ++k) best_u[k] = base_u[k] ^ u_tr[r1][k];
                }
            }
        }
        if (order >= 2u) {
            for (uint32_t r1 = 0u; r1 < rank; ++r1) {
                for (uint32_t r2 = r1 + 1u; r2 < rank; ++r2) {
                    for (uint32_t c = 0u; c < n_bits; ++c) {
                        cand_cw[c] = base_cw[c] ^ mat[r1][c] ^ mat[r2][c];
                    }
                    const int64_t d = dis_of(cand_cw);
                    if (d < best_dis) {
                        best_dis = d;
                        for (uint32_t k = 0u; k < u_bits; ++k) {
                            best_u[k] = base_u[k] ^ u_tr[r1][k] ^ u_tr[r2][k];
                        }
                    }
                }
            }
        }

        std::memset(out_msg, 0, u_bytes);
        for (uint32_t k = 0u; k < u_bits; ++k) {
            if (best_u[k] != 0u) set_bit_msb(out_msg, k, 1u);
        }
    }
};

// 4.5 Textbook QR Format (15,5) & Version (18,6) Sequential Hard 2-Copy & Scalar ML
static constexpr uint16_t kQrFormatWords[32] = {
    0x5412u, 0x5125u, 0x5e7cu, 0x5b4bu, 0x45f9u, 0x40ceu, 0x4f97u, 0x4aa0u,
    0x77c4u, 0x72f3u, 0x7daau, 0x789du, 0x662fu, 0x6318u, 0x6c41u, 0x6976u,
    0x1689u, 0x13beu, 0x1ce7u, 0x19d0u, 0x0762u, 0x0255u, 0x0d0cu, 0x083bu,
    0x355fu, 0x3068u, 0x3f31u, 0x3a06u, 0x24b4u, 0x2183u, 0x2edau, 0x2bedu
};

static uint32_t qr_version_encode18(uint32_t v) noexcept {
    uint32_t rem = v << 12u;
    for (int b = 17; b >= 12; --b) {
        if (((rem >> b) & 1u) != 0u) rem ^= (0x1f25u << (b - 12));
    }
    return (v << 12u) | (rem & 0xFFFu);
}

BOBCAT_NO_AUTOVEC static bool ref_qr_format_hard_2copy(
    const int16_t *llrs30,
    uint8_t *out_val) noexcept {
    for (int copy = 0; copy < 2; ++copy) {
        uint16_t rx = 0u;
        for (int i = 0; i < 15; ++i) {
            if (llrs30[copy * 15 + i] < 0) rx |= static_cast<uint16_t>(1u << (14 - i));
        }
        for (uint32_t m = 0u; m < 32u; ++m) {
            const uint32_t d = static_cast<uint32_t>(__builtin_popcount(rx ^ kQrFormatWords[m]));
            if (d <= 3u) {
                *out_val = static_cast<uint8_t>(m);
                return true;
            }
        }
    }
    return false;
}

BOBCAT_NO_AUTOVEC static uint8_t ref_qr_format_ml_scalar(
    const bobcat_verify_policy_t *pol,
    const int16_t *llrs30) noexcept {
    // Matched A-scope scalar baseline: exact log2(1 + 2^-|L|) template log-mass for all 32 words
    // followed by descending candidate sort and ref_verifier_lse_scalar posterior check (§5.3).
    double common_log2 = -5.0; // uniform prior 2^-5 across 32 codewords
    for (int i = 0; i < 30; ++i) {
        const double a = std::abs(static_cast<double>(llrs30[i])) / 256.0;
        common_log2 -= std::log2(1.0 + std::exp2(-a));
    }
    bobcat_candidate_t cands[32]{};
    uint8_t syms[32]{};
    for (uint32_t m = 0u; m < 32u; ++m) {
        const uint16_t w = kQrFormatWords[m];
        double dis_log2 = 0.0;
        for (int i = 0; i < 30; ++i) {
            const int bit = (w >> (14 - (i % 15))) & 1;
            const double l = static_cast<double>(llrs30[i]) / 256.0;
            if ((bit == 0 && l < 0.0) || (bit == 1 && l > 0.0)) {
                dis_log2 += std::abs(l);
            }
        }
        const int64_t mass_q16 = static_cast<int64_t>(std::nearbyint((common_log2 - dis_log2) * 65536.0));
        cands[m] = { mass_q16, mass_q16, m, BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE, 0u, 0u };
        syms[m] = static_cast<uint8_t>(m);
    }
    for (uint32_t i = 1u; i < 32u; ++i) {
        const bobcat_candidate_t kc = cands[i];
        const uint8_t ks = syms[i];
        int j = static_cast<int>(i) - 1;
        while (j >= 0 && cands[j].log_mass_lo < kc.log_mass_lo) {
            cands[j + 1] = cands[j];
            syms[j + 1] = syms[j];
            --j;
        }
        cands[j + 1] = kc;
        syms[j + 1] = ks;
    }
    for (uint32_t i = 0u; i < 32u; ++i) cands[i].index = i;
    bobcat_evidence_t ev{ BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 0LL };
    int64_t odds = 0;
    (void)ref_verifier_lse_scalar(pol, &ev, cands, 32u, &odds);
    return syms[0];
}

BOBCAT_NO_AUTOVEC static bool ref_qr_version_hard_2copy(
    const int16_t *llrs36,
    uint8_t *out_val) noexcept {
    for (int copy = 0; copy < 2; ++copy) {
        uint32_t rx = 0u;
        for (int i = 0; i < 18; ++i) {
            if (llrs36[copy * 18 + i] < 0) rx |= (1u << (17 - i));
        }
        for (uint32_t v = 7u; v <= 40u; ++v) {
            const uint32_t cw = qr_version_encode18(v);
            if (static_cast<uint32_t>(__builtin_popcount(rx ^ cw)) <= 3u) {
                *out_val = static_cast<uint8_t>(v);
                return true;
            }
        }
    }
    return false;
}

// 4.6 Scalar Rate-1/2 Viterbi & 4-Pass Circular WAVA Reference (Soft & Hard-Input)
BOBCAT_NO_AUTOVEC static void ref_viterbi_rate12_scalar(
    uint32_t K,
    uint32_t data_bits,
    uint32_t g0,
    uint32_t g1,
    bool tail_biting,
    bool hard_input,
    const int16_t *llrs_q8,
    uint8_t *out_msg) noexcept {
    const uint32_t num_states = 1u << (K - 1u);
    const uint32_t state_mask = num_states - 1u;
    const uint32_t total_steps = tail_biting ? data_bits : (data_bits + K - 1u);
    const uint32_t passes = tail_biting ? 4u : 1u;

    std::array<int32_t, 256> pm{};
    std::array<int32_t, 256> next_pm{};
    static thread_local std::vector<uint8_t> tb_pred;
    const size_t need_tb = static_cast<size_t>(total_steps) * num_states;
    if (tb_pred.size() < need_tb) {
        tb_pred.resize(need_tb);
    }
    std::memset(tb_pred.data(), 0, need_tb);

    if (tail_biting) {
        pm.fill(0);
    } else {
        pm.fill(-100000000);
        pm[0] = 0;
    }

    for (uint32_t pass = 0u; pass < passes; ++pass) {
        for (uint32_t t = 0u; t < total_steps; ++t) {
            int32_t l0 = llrs_q8[2u * t];
            int32_t l1 = llrs_q8[2u * t + 1u];
            if (hard_input) {
                l0 = (l0 >= 0) ? 256 : -256;
                l1 = (l1 >= 0) ? 256 : -256;
            }
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
            for (uint32_t s = 0u; s < num_states; ++s) next_pm[s] = -100000000;
            uint8_t *tb_row = tb_pred.data() + static_cast<size_t>(t) * num_states;
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
            for (uint32_t ps = 0u; ps < num_states; ++ps) {
                const int32_t base = pm[ps];
                for (uint32_t bit = 0u; bit < 2u; ++bit) {
                    if (!tail_biting && t >= data_bits && bit != 0u) continue;
                    const uint32_t full = (ps << 1u) | bit;
                    const uint32_t ns = full & state_mask;
                    const uint32_t c0 = static_cast<uint32_t>(__builtin_parity(full & g0));
                    const uint32_t c1 = static_cast<uint32_t>(__builtin_parity(full & g1));
                    const int32_t bm = ((c0 == 0u) ? l0 : -l0) + ((c1 == 0u) ? l1 : -l1);
                    const int32_t cand = base + bm;
                    if (cand > next_pm[ns]) {
                        next_pm[ns] = cand;
                        tb_row[ns] = static_cast<uint8_t>(ps);
                    }
                }
            }
            const int32_t anchor = next_pm[0];
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
            for (uint32_t s = 0u; s < num_states; ++s) pm[s] = next_pm[s] - anchor;
        }
    }

    uint32_t cur_state = 0u;
    if (tail_biting) {
        int32_t best = pm[0];
        for (uint32_t s = 1u; s < num_states; ++s) {
            if (pm[s] > best) {
                best = pm[s];
                cur_state = s;
            }
        }
    }

    const size_t out_bytes = (data_bits + 7u) >> 3u;
    std::memset(out_msg, 0, out_bytes);
    for (int t = static_cast<int>(total_steps) - 1; t >= 0; --t) {
        const uint32_t bit = cur_state & 1u;
        if (static_cast<uint32_t>(t) < data_bits) {
            set_bit_msb(out_msg, static_cast<size_t>(t), bit);
        }
        cur_state = tb_pred[static_cast<size_t>(t) * num_states + cur_state];
    }
}

// 4.7 FM0 Half-Symbol Pair Slicer & Scalar 2-State Trellis MLSE Reference
BOBCAT_NO_AUTOVEC static void ref_fm0_halfslice(
    const int16_t *llrs256,
    uint32_t data_bits,
    uint8_t *out_msg) noexcept {
    std::memset(out_msg, 0, (data_bits + 7u) >> 3u);
    for (uint32_t t = 0u; t < data_bits; ++t) {
        const uint32_t a = (llrs256[2u * t] < 0) ? 1u : 0u;
        const uint32_t d = (llrs256[2u * t + 1u] < 0) ? 1u : 0u;
        set_bit_msb(out_msg, t, (a == d) ? 1u : 0u);
    }
}

BOBCAT_NO_AUTOVEC static void ref_mlse_fm0_scalar(
    const bobcat_verify_policy_t *pol,
    const int16_t *llrs256,
    uint32_t data_bits,
    uint32_t last_level,
    uint8_t *out_msg) noexcept {
    // Matched A-scope scalar baseline: 2-state Viterbi trellis + forward log-sum-exp partition
    // function for exact omitted_hi + ref_verifier_lse_scalar posterior check (§5.3).
    int32_t pm[2] = { -100000000, -100000000 };
    pm[last_level & 1u] = 0;
    double fwd[2] = { -1e18, -1e18 };
    fwd[last_level & 1u] = 0.0;
    uint8_t tb_prev[256][2]{};
    uint8_t tb_bit[256][2]{};
    double common_log2 = -static_cast<double>(data_bits);

    for (uint32_t t = 0u; t < data_bits; ++t) {
        const int32_t la = llrs256[2u * t];
        const int32_t ld = llrs256[2u * t + 1u];
        const double fa = static_cast<double>(la) / 256.0;
        const double fd = static_cast<double>(ld) / 256.0;
        common_log2 -= std::log2(1.0 + std::exp2(-std::abs(fa)));
        common_log2 -= std::log2(1.0 + std::exp2(-std::abs(fd)));

        int32_t npm[2] = { -100000000, -100000000 };
        double nfwd_terms[2][2] = { { -1e18, -1e18 }, { -1e18, -1e18 } };
        int nfwd_cnt[2] = { 0, 0 };

        for (uint32_t l = 0u; l < 2u; ++l) {
            for (uint32_t b = 0u; b < 2u; ++b) {
                const uint32_t a = l ^ 1u;
                const uint32_t d = a ^ (1u - b);
                const int32_t sc = pm[l] + ((a == 0u) ? la : -la) + ((d == 0u) ? ld : -ld);
                if (sc > npm[d]) {
                    npm[d] = sc;
                    tb_prev[t][d] = static_cast<uint8_t>(l);
                    tb_bit[t][d] = static_cast<uint8_t>(b);
                }
                const double dis = ((a == 0u && fa < 0.0) || (a == 1u && fa > 0.0) ? std::abs(fa) : 0.0) +
                                   ((d == 0u && fd < 0.0) || (d == 1u && fd > 0.0) ? std::abs(fd) : 0.0);
                nfwd_terms[d][nfwd_cnt[d]++] = fwd[l] - dis;
            }
        }
        pm[0] = npm[0];
        pm[1] = npm[1];
        for (int d = 0; d < 2; ++d) {
            const double x0 = nfwd_terms[d][0];
            const double x1 = nfwd_terms[d][1];
            const double mx = std::max(x0, x1);
            fwd[d] = mx + std::log2(std::exp2(x0 - mx) + std::exp2(x1 - mx));
        }
    }
    uint32_t cur = (pm[1] > pm[0]) ? 1u : 0u;
    std::memset(out_msg, 0, (data_bits + 7u) >> 3u);
    for (int t = static_cast<int>(data_bits) - 1; t >= 0; --t) {
        set_bit_msb(out_msg, static_cast<size_t>(t), tb_bit[t][cur]);
        cur = tb_prev[t][cur];
    }
    const double mx_end = std::max(fwd[0], fwd[1]);
    const double total_log2 = common_log2 + mx_end +
        std::log2(std::exp2(fwd[0] - mx_end) + std::exp2(fwd[1] - mx_end));
    const int64_t best_q16 = static_cast<int64_t>(std::nearbyint((common_log2 + mx_end) * 65536.0));
    const int64_t om_q16 = static_cast<int64_t>(std::nearbyint((total_log2 - 1.0) * 65536.0));
    bobcat_candidate_t cand{ best_q16, best_q16, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u };
    bobcat_evidence_t ev{ 0u, om_q16, 1048576LL };
    int64_t odds = 0;
    (void)ref_verifier_lse_scalar(pol, &ev, &cand, 1u, &odds);
}

// 4.8 Authentic FT8 (174, 91) Float Sum-Product Belief-Propagation Reference (ft8_lib-matched graph & CRC-14)
struct RefFloatTannerBp {
    static constexpr uint32_t kNumVars = 174u;
    static constexpr uint32_t kNumChecks = 83u;
    static constexpr uint32_t kNumEdges = 522u;

    static bool check_ft8_crc14_msb(const uint8_t *cw) noexcept {
        uint32_t rem = 0u;
        for (uint32_t i = 0u; i < 82u; ++i) {
            const uint32_t bit = (i < 77u) ? get_bit_msb(cw, i) : 0u;
            const uint32_t fb = ((rem >> 13u) & 1u) ^ bit;
            rem = (rem << 1u) & 0x3FFFu;
            if (fb != 0u) {
                rem ^= 0x2757u;
            }
        }
        uint32_t rx_crc = 0u;
        for (uint32_t i = 77u; i < 91u; ++i) {
            rx_crc = (rx_crc << 1u) | get_bit_msb(cw, i);
        }
        return rem == rx_crc;
    }

    BOBCAT_NO_AUTOVEC uint32_t decode_bp(
        const int16_t *llrs_q8,
        uint32_t max_iters,
        uint8_t *out_packed,
        bool *out_ok = nullptr) const noexcept {
        static constexpr uint16_t kRowOffsets[84] = {
          0u,   7u,  13u,  19u,  25u,  32u,  38u,  45u,  51u,  57u,  64u,  70u,  76u,  83u,
         90u,  96u, 102u, 108u, 115u, 121u, 128u, 134u, 141u, 147u, 153u, 159u, 166u, 172u,
        178u, 184u, 191u, 197u, 203u, 209u, 215u, 222u, 228u, 234u, 240u, 247u, 254u, 260u,
        266u, 272u, 278u, 285u, 292u, 298u, 304u, 310u, 316u, 323u, 329u, 335u, 341u, 348u,
        354u, 360u, 366u, 372u, 379u, 385u, 391u, 397u, 404u, 410u, 416u, 422u, 429u, 436u,
        442u, 448u, 455u, 461u, 467u, 473u, 479u, 485u, 491u, 497u, 504u, 510u, 516u, 522u,
        };
        static constexpr uint8_t kCheckCols[522] = {
          3u,  30u,  58u,  90u,  91u,  95u, 152u,   4u,  31u,  59u,  92u, 114u, 145u,   5u,
         23u,  60u,  93u, 121u, 150u,   6u,  32u,  61u,  94u,  95u, 142u,   7u,  24u,  62u,
         82u,  92u,  95u, 147u,   5u,  31u,  63u,  96u, 125u, 137u,   4u,  33u,  64u,  77u,
         97u, 106u, 153u,   8u,  34u,  65u,  98u, 138u, 145u,   9u,  35u,  66u,  99u, 106u,
        125u,  10u,  36u,  66u,  86u, 100u, 138u, 157u,  11u,  37u,  67u, 101u, 104u, 154u,
         12u,  38u,  68u, 102u, 148u, 161u,   7u,  39u,  69u,  81u, 103u, 113u, 144u,  13u,
         40u,  70u,  87u, 101u, 122u, 155u,  14u,  41u,  58u, 105u, 122u, 158u,   0u,  32u,
         71u, 105u, 106u, 156u,  15u,  42u,  72u, 107u, 140u, 159u,  16u,  36u,  73u,  80u,
        108u, 130u, 153u,  10u,  43u,  74u, 109u, 120u, 165u,  44u,  54u,  63u, 110u, 129u,
        160u, 172u,   7u,  45u,  70u, 111u, 118u, 165u,  17u,  35u,  75u,  88u, 112u, 113u,
        142u,  18u,  37u,  76u, 103u, 115u, 162u,  19u,  46u,  69u,  91u, 137u, 164u,   1u,
         47u,  73u, 112u, 127u, 159u,  20u,  44u,  77u,  82u, 116u, 120u, 150u,  21u,  46u,
         57u, 117u, 126u, 163u,  15u,  38u,  61u, 111u, 133u, 157u,  22u,  42u,  78u, 119u,
        130u, 144u,  18u,  34u,  58u,  72u, 109u, 124u, 160u,  19u,  35u,  62u,  93u, 135u,
        160u,  13u,  30u,  78u,  97u, 131u, 163u,   2u,  43u,  79u, 123u, 126u, 168u,  18u,
         45u,  80u, 116u, 134u, 166u,   6u,  48u,  57u,  89u,  99u, 104u, 167u,  11u,  49u,
         60u, 117u, 118u, 143u,  12u,  50u,  63u, 113u, 117u, 156u,  23u,  51u,  75u, 128u,
        147u, 148u,  24u,  52u,  68u,  89u, 100u, 129u, 155u,  19u,  45u,  64u,  79u, 119u,
        139u, 169u,  20u,  53u,  76u,  99u, 139u, 170u,  34u,  81u, 132u, 141u, 170u, 173u,
         13u,  29u,  82u, 112u, 124u, 169u,   3u,  28u,  67u, 119u, 133u, 172u,   0u,   3u,
         51u,  56u,  85u, 135u, 151u,  25u,  50u,  55u,  90u, 121u, 136u, 167u,  51u,  83u,
        109u, 114u, 144u, 167u,   6u,  49u,  80u,  98u, 131u, 172u,  22u,  54u,  66u,  94u,
        171u, 173u,  25u,  40u,  76u, 108u, 140u, 147u,   1u,  26u,  40u,  60u,  61u, 114u,
        132u,  26u,  39u,  55u, 123u, 124u, 125u,  17u,  48u,  54u, 123u, 140u, 166u,   5u,
         32u,  84u, 107u, 115u, 155u,  27u,  47u,  69u,  84u, 104u, 128u, 157u,   8u,  53u,
         62u, 130u, 146u, 154u,  21u,  52u,  67u, 108u, 120u, 173u,   2u,  12u,  47u,  77u,
         94u, 122u,  30u,  68u, 132u, 149u, 154u, 168u,  11u,  42u,  65u,  88u,  96u, 134u,
        158u,   4u,  38u,  74u, 101u, 135u, 166u,   1u,  53u,  85u, 100u, 134u, 163u,  14u,
         55u,  86u, 107u, 118u, 170u,   9u,  43u,  81u,  90u, 110u, 143u, 148u,  22u,  33u,
         70u,  93u, 126u, 152u,  10u,  48u,  87u,  91u, 141u, 156u,  28u,  33u,  86u,  96u,
        146u, 161u,  29u,  49u,  59u,  85u, 136u, 141u, 161u,   9u,  52u,  65u,  83u, 111u,
        127u, 164u,  21u,  56u,  84u,  92u, 139u, 158u,  27u,  31u,  71u, 102u, 131u, 165u,
         27u,  28u,  83u,  87u, 116u, 142u, 149u,   0u,  25u,  44u,  79u, 127u, 146u,  16u,
         26u,  88u, 102u, 115u, 152u,  50u,  56u,  97u, 162u, 164u, 171u,  20u,  36u,  72u,
        137u, 151u, 168u,  15u,  46u,  75u, 129u, 136u, 153u,   2u,  23u,  29u,  71u, 103u,
        138u,   8u,  39u,  89u, 105u, 133u, 150u,  14u,  57u,  59u,  73u, 110u, 149u, 162u,
         17u,  41u,  78u, 143u, 145u, 151u,  24u,  37u,  64u,  98u, 121u, 159u,  16u,  41u,
         74u, 128u, 169u, 171u,
        };

        double ch_llr[kNumVars];
        double post[kNumVars];
        double next_post[kNumVars];
        double c2v[kNumEdges];
        std::memset(c2v, 0, sizeof(c2v));

        for (uint32_t v = 0u; v < kNumVars; ++v) {
            ch_llr[v] = (static_cast<double>(llrs_q8[v]) / 256.0) * 0.6931471805599453;
            post[v] = ch_llr[v];
        }

        bool valid = false;
        uint32_t sweeps_done = 0u;
        const size_t n_bytes = (kNumVars + 7u) >> 3u;

        for (uint32_t it = 0u; it < max_iters; ++it) {
            ++sweeps_done;
            std::memcpy(next_post, ch_llr, sizeof(ch_llr));
            for (uint32_t c = 0u; c < kNumChecks; ++c) {
                const uint32_t e0 = kRowOffsets[c];
                const uint32_t e1 = kRowOffsets[c + 1u];
                const uint32_t d = e1 - e0;
                double t_prod[8];
                for (uint32_t j = 0u; j < d; ++j) {
                    const uint32_t e = e0 + j;
                    const uint32_t v = kCheckCols[e];
                    double th = std::tanh(0.5 * (post[v] - c2v[e]));
                    if (th > 0.999999) th = 0.999999;
                    if (th < -0.999999) th = -0.999999;
                    t_prod[j] = th;
                }
                for (uint32_t j = 0u; j < d; ++j) {
                    double p = 1.0;
                    for (uint32_t k = 0u; k < d; ++k) {
                        if (k != j) p *= t_prod[k];
                    }
                    if (p > 0.999999) p = 0.999999;
                    if (p < -0.999999) p = -0.999999;
                    const double msg = 2.0 * std::atanh(p);
                    const uint32_t e = e0 + j;
                    const uint32_t v = kCheckCols[e];
                    c2v[e] = msg;
                    next_post[v] += msg;
                }
            }
            std::memcpy(post, next_post, sizeof(post));

            std::memset(out_packed, 0, n_bytes);
            for (uint32_t v = 0u; v < kNumVars; ++v) {
                if (post[v] < 0.0) set_bit_msb(out_packed, v, 1u);
            }
            bool syn_ok = true;
            for (uint32_t c = 0u; c < kNumChecks; ++c) {
                uint32_t par = 0u;
                for (uint32_t e = kRowOffsets[c]; e < kRowOffsets[c + 1u]; ++e) {
                    par ^= get_bit_msb(out_packed, kCheckCols[e]);
                }
                if (par != 0u) {
                    syn_ok = false;
                    break;
                }
            }
            if (syn_ok && check_ft8_crc14_msb(out_packed)) {
                valid = true;
                break;
            }
        }

        if (out_ok != nullptr) {
            *out_ok = valid;
        }
        return sweeps_done;
    }
};

// 4.9 Scalar QRN Variance & Blanking Reference (for M3-B forward-compatibility)
BOBCAT_NO_AUTOVEC static uint32_t ref_isqrt_u32(uint32_t n) noexcept {
    uint32_t x = n;
    uint32_t y = 0u;
    uint32_t bit = 1u << 30u;
    while (bit > x) bit >>= 2u;
    while (bit != 0u) {
        if (x >= y + bit) {
            x -= y + bit;
            y = (y >> 1u) + bit;
        } else {
            y >>= 1u;
        }
        bit >>= 2u;
    }
    return y;
}

BOBCAT_NO_AUTOVEC static void ref_qrn_scalar(
    uint32_t symbols,
    uint32_t tones,
    uint32_t pilots,
    uint32_t floor_q24,
    uint32_t nominal_q24,
    const int16_t *residuals_q12,
    const int16_t *matched_q12,
    uint32_t *variance_q24,
    int16_t *llrs_q8) noexcept {
    static constexpr uint32_t kQrnPilotScaleQ20[65] = { 2304885u, 2304885u, 2304885u, 2304885u, 2304885u, 1702465u, 2467092u, 1828004u, 2422233u, 1910338u, 2396537u, 1968461u, 2379967u, 2011671u, 2368423u, 2045050u, 2359932u, 2071610u, 2353430u, 2093246u, 2348294u, 2111210u, 2344136u, 2126363u, 2340702u, 2139318u, 2337818u, 2150520u, 2335363u, 2160303u, 2333248u, 2168919u, 2331406u, 2176567u, 2329789u, 2183400u, 2328357u, 2189542u, 2327080u, 2195093u, 2325935u, 2200135u, 2324903u, 2204733u, 2323966u, 2208945u, 2323113u, 2212817u, 2322333u, 2216389u, 2321617u, 2219694u, 2320958u, 2222761u, 2320348u, 2225614u, 2319783u, 2228276u, 2319258u, 2230766u, 2318768u, 2233098u, 2318311u, 2235288u, 2317883u };
    const uint64_t scale_q20 = (pilots <= 64u) ? static_cast<uint64_t>(kQrnPilotScaleQ20[pilots]) : 2304885ULL;
    uint32_t abs_p[64];
    for (uint32_t s = 0u; s < symbols; ++s) {
        for (uint32_t p = 0u; p < pilots; ++p) {
            const int32_t r = residuals_q12[s * pilots + p];
            abs_p[p] = static_cast<uint32_t>((r >= 0) ? r : -r);
        }
        std::sort(abs_p, abs_p + pilots);
        const uint64_t med = abs_p[(pilots - 1u) / 2u];
        const uint64_t prod = scale_q20 * med * med;
        uint64_t v = (prod + ((1ULL << 19u) - 1ULL) + ((prod >> 20u) & 1ULL)) >> 20u;
        if (v < floor_q24) v = floor_q24;
        if (v > 0xFFFFFFFFULL) v = 0xFFFFFFFFULL;
        variance_q24[s] = static_cast<uint32_t>(v);

        if (4ULL * v > 81ULL * static_cast<uint64_t>(nominal_q24)) {
            for (uint32_t t = 0u; t < tones; ++t) llrs_q8[s * tones + t] = 0;
        } else {
            const int32_t a = 4096 + 3 * static_cast<int32_t>(ref_isqrt_u32(static_cast<uint32_t>(v)));
            const uint64_t den = 512ULL * v;
            for (uint32_t t = 0u; t < tones; ++t) {
                int32_t y = matched_q12[s * tones + t];
                if (y > a) y = a;
                if (y < -a) y = -a;
                if (y == 0) {
                    llrs_q8[s * tones + t] = 0;
                    continue;
                }
                const uint64_t mag = static_cast<uint64_t>(y < 0 ? -y : y);
                const uint64_t num = mag * 1549082005ULL;
                const uint64_t q = num / den;
                const uint64_t rem = num % den;
                uint64_t rne = q + ((2ULL * rem > den || (2ULL * rem == den && (q & 1ULL) != 0ULL)) ? 1ULL : 0ULL);
                if (rne > 4096ULL) rne = 4096ULL;
                const int32_t ell = (rne == 0ULL) ? 0 : (y < 0 ? -static_cast<int32_t>(rne) : static_cast<int32_t>(rne));
                llrs_q8[s * tones + t] = static_cast<int16_t>(ell);
            }
        }
    }
}

// ============================================================================
// 5. CSV Writers & Measurement Loop Infrastructure
// ============================================================================

struct BenchConfig {
    std::filesystem::path out_dir = "results";
    bool smoke = false;
    bool certify_h0 = false;
    bool baseline_fixture_mode = false;
    bool alarms_only = false;
    int pinned_cpu = 0;
    std::string sha;
    std::string host;
    std::string compiler;
};

struct LatencyRecord {
    std::string cell;
    std::string pair;
    std::string impl;
    std::string selector;
    std::string active;
    std::string scope;
    std::string profile;
    uint32_t batch = 1u;
    std::string cache = "warm";
    uint32_t block = 0u;
    uint32_t position = 0u;
    uint64_t jobs = 1u;
    uint64_t ns = 1u;
    uint64_t cycles = 1u;
    uint32_t input_bits = 1u;
    uint32_t bytes_out = 1u;
    uint64_t p99_ns = 1u;
    int cpu = 0;
    uint32_t migrations = 0u;
    uint64_t switches = 0u;
    uint64_t irq_ns = 0u;
    uint64_t temp_mc = 40000u;
    uint64_t clock_khz = 3000000u;
    std::string input_hash;
    std::string output_hash;
    std::string trace_hash;
};

struct QualityRecord {
    std::string cell;
    std::string pair;
    std::string impl;
    std::string split = "release";
    std::string seed_hash;
    int32_t snr_cdb = 0;
    uint32_t shard = 0u;
    uint64_t frames = 0u;
    uint64_t correct = 0u;
    uint64_t rejected = 0u;
    uint64_t wrong = 0u;
    uint64_t acks = 0u;
    uint64_t false_acks = 0u;
    uint64_t tx_bits = 0u;
    uint64_t rounds = 0u;
    std::string input_hash;
    std::string decisions_hash;
};

struct AlarmRecord {
    std::string cell;
    std::string impl = "bobcat";
    std::string split = "release";
    std::string law;
    std::string seed_hash;
    uint32_t shard = 0u;
    uint64_t attempts = 0u;
    uint32_t looks = 1u;
    uint64_t accepts = 0u;
    uint64_t ack_accepts = 0u;
    uint64_t unverified = 0u;
    uint32_t fa_bits = 20u;
    uint32_t calibration_id = 0u;
    std::string input_hash;
    std::string decisions_hash;
};

struct GoldenRecord {
    std::string cell;
    std::string impl = "bobcat";
    std::string selector;
    std::string active;
    std::string binding = "native";
    std::string fixture_set;
    uint64_t cases = 0u;
    uint64_t ok = 0u;
    uint64_t rejected = 0u;
    uint64_t errors = 0u;
    uint64_t mismatches = 0u;
    uint64_t stores_on_error = 0u;
    uint64_t allocations = 0u;
    std::string input_hash;
    std::string oracle_hash;
    std::string observed_hash;
};

struct IsaScalingRecord {
    std::string kernel;
    std::string family;
    std::string label;
    std::string selector;
    std::string active;
    uint64_t jobs = 0u;
    double median_ns_per_job = 0.0;
    double p99_ns_per_job = 0.0;
    double cycles_per_job = 0.0;
    double speedup_vs_scalar = 1.0;
    uint32_t input_bits = 0u;
    std::string output_hash;
};

template <typename JobFn>
static void run_latency_cell(
    const BenchConfig &cfg,
    std::vector<LatencyRecord> &out_rows,
    const std::string &cell,
    const std::string &pair,
    const std::string &impl,
    const std::string &selector,
    const std::string &active,
    const std::string &scope,
    const std::string &profile,
    uint32_t batch,
    uint32_t input_bits,
    uint32_t bytes_out,
    uint32_t reps,
    uint32_t batches_per_rep,
    const void *in_ptr,
    size_t in_len,
    const void *out_ptr,
    size_t out_len,
    bool enforce_zero_alloc,
    JobFn &&job_fn,
    const std::function<std::string()> &ext_prov_fn = {},
    const std::function<std::string()> &ext_in_fn = {}) {
    (void)enforce_zero_alloc; // Zero-alloc trapping is unconditional on all timed loops
    // Snapshot every consumed input BEFORE warmup and verify post-measurement immutability
    const std::string pre_in_hash = sha256_bytes_hex(in_ptr, in_len);
    const std::string pre_ext_in_hash = ext_in_fn ? ext_in_fn() : std::string();

    const uint32_t warmup = std::max(4u, batches_per_rep / 4u);
    for (uint32_t w = 0u; w < warmup; ++w) {
        job_fn();
    }

    const std::string in_hash = sha256_bytes_hex(in_ptr, in_len);
    BENCH_CHECK(in_hash == pre_in_hash);
    if (ext_in_fn) {
        BENCH_CHECK(ext_in_fn() == pre_ext_in_hash);
    }
    const std::string warmup_out_hash = sha256_bytes_hex(out_ptr, out_len);
    const std::string warmup_ext_hash = ext_prov_fn ? ext_prov_fn() : std::string();

    uint64_t sampled_p99 = 1ULL;
    if (cfg.baseline_fixture_mode) {
        std::array<uint64_t, 25> sub_ns_per_job{};
        const uint32_t sub_iters = std::max(1u, batches_per_rep / 8u);
        AllocTrapScope leg_trap;
        for (size_t s = 0u; s < sub_ns_per_job.size(); ++s) {
            const uint64_t t0 = now_monotonic_ns();
            for (uint32_t i = 0u; i < sub_iters; ++i) job_fn();
            const uint64_t t1 = now_monotonic_ns();
            const uint64_t total_jobs = static_cast<uint64_t>(sub_iters) * batch;
            sub_ns_per_job[s] = std::max<uint64_t>(1u, (t1 > t0 ? (t1 - t0) : 1u) / total_jobs);
        }
        BENCH_CHECK(leg_trap.stop_and_read() == 0ULL);
        std::sort(sub_ns_per_job.begin(), sub_ns_per_job.end());
        sampled_p99 = sub_ns_per_job[24];
    }

    const uint64_t clk_khz = read_cpu_clock_khz(cfg.pinned_cpu);
    const uint64_t temp_mc = read_temp_mc();

    uint64_t p99_single_cyc = 1ULL;
    if (!cfg.baseline_fixture_mode) {
        const uint64_t tsc_ovh = measure_tsc_overhead_cycles();
        const size_t n_single = cfg.smoke ? 128u : 512u;
        std::vector<uint64_t> single_cyc(n_single);
        AllocTrapScope p99_trap;
        for (size_t s = 0u; s < n_single; ++s) {
            const uint64_t c0 = read_hw_cycles();
            job_fn();
            const uint64_t c1 = read_hw_cycles_end();
            const uint64_t raw = (c1 > c0) ? (c1 - c0) : 1ULL;
            const uint64_t net = (raw > tsc_ovh) ? (raw - tsc_ovh) : 1ULL;
            single_cyc[s] = std::max<uint64_t>(1ULL, net / batch);
        }
        BENCH_CHECK(p99_trap.stop_and_read() == 0ULL);
        std::sort(single_cyc.begin(), single_cyc.end());
        p99_single_cyc = single_cyc[(n_single * 99u) / 100u];
    }

    const size_t base_idx = out_rows.size();
    uint64_t sum_dt_ns = 0ULL;
    uint64_t sum_dc_cyc = 0ULL;
    std::vector<uint64_t> rep_means;
    rep_means.reserve(reps);

    for (uint32_t r = 0u; r < reps; ++r) {
        const int cpu0 = current_cpu_id(cfg.pinned_cpu);
        const uint64_t sw0 = read_ctxt_switches();

        uint64_t t0 = 0ULL, t1 = 0ULL, c0 = 0ULL, c1 = 0ULL;
        {
            AllocTrapScope trap;
            t0 = now_monotonic_ns();
            c0 = read_hw_cycles();
            for (uint32_t i = 0u; i < batches_per_rep; ++i) {
                job_fn();
            }
            c1 = cfg.baseline_fixture_mode ? read_hw_cycles() : read_hw_cycles_end();
            t1 = now_monotonic_ns();
            const uint64_t alloc_hits = trap.stop_and_read();
            BENCH_CHECK(alloc_hits == 0ULL);
        }

        const uint64_t sw1 = read_ctxt_switches();
        const int cpu1 = current_cpu_id(cfg.pinned_cpu);
        const uint64_t observed_migrations = (cpu0 != cpu1) ? 1ULL : 0ULL;
        if (observed_migrations != 0ULL) {
            (void)pin_to_core(cfg.pinned_cpu);
        }

        const uint64_t total_jobs = static_cast<uint64_t>(batches_per_rep) * batch;
        const uint64_t dt_ns = (t1 > t0) ? (t1 - t0) : 1ULL;
        const uint64_t dc_cyc = (c1 > c0) ? (c1 - c0) : dt_ns;
        const uint64_t mean_ns = std::max<uint64_t>(1ULL, dt_ns / total_jobs);
        sum_dt_ns += dt_ns;
        sum_dc_cyc += dc_cyc;
        rep_means.push_back(mean_ns);

        Sha256 th;
        th.update(cell.data(), cell.size());
        th.update(impl.data(), impl.size());
        th.update_u64(r);
        if (!cfg.baseline_fixture_mode) {
            th.update_u64(total_jobs);
        }
        th.update_u64(dt_ns);
        th.update_u64(dc_cyc);

        LatencyRecord rec;
        rec.cell = cell;
        rec.pair = pair;
        rec.impl = impl;
        rec.selector = selector;
        rec.active = active;
        rec.scope = scope;
        rec.profile = profile;
        rec.batch = batch;
        rec.cache = "warm";
        rec.block = r;
        rec.position = r;
        rec.jobs = total_jobs;
        rec.ns = dt_ns;
        rec.cycles = dc_cyc;
        rec.input_bits = input_bits;
        rec.bytes_out = bytes_out;
        rec.p99_ns = cfg.baseline_fixture_mode ? std::max(sampled_p99, mean_ns) : mean_ns;
        rec.cpu = cfg.pinned_cpu;
        rec.migrations = observed_migrations;
        rec.switches = (sw1 >= sw0) ? (sw1 - sw0) : 0ULL;
        rec.irq_ns = 0ULL;
        rec.temp_mc = temp_mc;
        rec.clock_khz = clk_khz;
        const std::string post_in_hash = sha256_bytes_hex(in_ptr, in_len);
        BENCH_CHECK(post_in_hash == in_hash);
        const std::string measured_out_hash = sha256_bytes_hex(out_ptr, out_len);
        BENCH_CHECK(measured_out_hash == warmup_out_hash);
        if (ext_prov_fn) {
            BENCH_CHECK(ext_prov_fn() == warmup_ext_hash);
        }
        if (ext_in_fn) {
            BENCH_CHECK(ext_in_fn() == pre_ext_in_hash);
        }
        rec.input_hash = post_in_hash;
        rec.output_hash = measured_out_hash;
        rec.trace_hash = th.hex();
        out_rows.push_back(std::move(rec));
    }

    std::sort(rep_means.begin(), rep_means.end());
    const uint64_t rep_med_ns = rep_means.empty() ? 1ULL : rep_means[rep_means.size() / 2u];
    const double ns_per_cyc = (sum_dc_cyc > 0ULL)
        ? (static_cast<double>(sum_dt_ns) / static_cast<double>(sum_dc_cyc))
        : (1000000.0 / static_cast<double>(std::max<uint64_t>(1ULL, clk_khz)));
    const uint64_t rdtscp_p99_ns = std::max<uint64_t>(
        1ULL, static_cast<uint64_t>(std::ceil(static_cast<double>(p99_single_cyc) * ns_per_cyc)));
    if (!cfg.baseline_fixture_mode) {
        for (size_t idx = base_idx; idx < out_rows.size(); ++idx) {
            out_rows[idx].p99_ns = std::max({rdtscp_p99_ns, rep_med_ns, out_rows[idx].p99_ns});
        }
    }
}

static void append_adsb_crc24(uint8_t frame14[14]) noexcept {
    frame14[11] = frame14[12] = frame14[13] = 0u;
    uint32_t rem = 0u;
    for (uint32_t b = 0u; b < 88u; ++b) {
        const uint32_t bit = get_bit_msb(frame14, b);
        const uint32_t top = ((rem >> 23u) & 1u) ^ bit;
        rem = ((rem << 1u) & 0xFFFFFFu) ^ (top ? 0xFFF409u : 0u);
    }
    frame14[11] = static_cast<uint8_t>((rem >> 16u) & 0xFFu);
    frame14[12] = static_cast<uint8_t>((rem >> 8u) & 0xFFu);
    frame14[13] = static_cast<uint8_t>(rem & 0xFFu);
}

static void build_rfid_epc_bits_and_fm0_llrs(
    const uint8_t epc12[12],
    int16_t mag,
    uint8_t out_pc_epc14[14],
    uint8_t out_frame16[16],
    int16_t out_fm0_llrs256[256]) noexcept {
    out_pc_epc14[0] = 0x30u;
    out_pc_epc14[1] = 0x00u;
    std::memcpy(out_pc_epc14 + 2, epc12, 12u);
    std::memcpy(out_frame16, out_pc_epc14, 14u);

    uint16_t crc = 0xFFFFu;
    for (size_t i = 0u; i < 14u; ++i) {
        crc ^= static_cast<uint16_t>(static_cast<uint16_t>(out_frame16[i]) << 8u);
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1u) ^ 0x1021u)
                                  : static_cast<uint16_t>(crc << 1u);
        }
    }
    const uint16_t comp = static_cast<uint16_t>(~crc);
    out_frame16[14] = static_cast<uint8_t>((comp >> 8u) & 0xFFu);
    out_frame16[15] = static_cast<uint8_t>(comp & 0xFFu);

    uint32_t l = 0u;
    for (uint32_t t = 0u; t < 128u; ++t) {
        const uint32_t b = get_bit_msb(out_frame16, t);
        const uint32_t a = l ^ 1u;
        const uint32_t d = a ^ (1u - b);
        l = d;
        out_fm0_llrs256[2u * t]      = (a == 0u) ? mag : static_cast<int16_t>(-mag);
        out_fm0_llrs256[2u * t + 1u] = (d == 0u) ? mag : static_cast<int16_t>(-mag);
    }
}

// ============================================================================
// 6. Forward-Compatible M3-B Feature Probes via Public bobcat.h
// ============================================================================

struct M3bAvailability {
    bool vara_hf = false;
    bool adsb = false;
    bool ble = false;
    bool rfid = false;
};

static M3bAvailability probe_m3b_features() noexcept {
    auto check_probe = [](const char *name, bobcat_status_t st, size_t ws_bytes) -> bool {
        if (st == BOBCAT_OK) {
            if (ws_bytes < 64u) {
                std::fprintf(stderr, "FATAL: probe_m3b_features(%s) returned BOBCAT_OK with ws_bytes=%zu < 64\n",
                             name, ws_bytes);
                std::exit(1);
            }
            return true;
        }
        if (st == BOBCAT_ERR_UNSUPPORTED_PROFILE) {
            return false;
        }
        std::fprintf(stderr, "FATAL: probe_m3b_features(%s) failed with unexpected status %d\n",
                     name, static_cast<int>(st));
        std::exit(1);
    };

    M3bAvailability av{};

    bobcat_vara_hf_params_t vp{};
    vp.k = 512u;
    vp.rate = BOBCAT_RATE_1_2;
    vp.control = BOBCAT_CONTROL_WAVA;
    vp.session = 0x1234u;
    vp.sequence = 1u;
    size_t ws_bytes = 0u;
    bobcat_status_t st = bobcat_vara_hf_workspace_bytes(&vp, &ws_bytes);
    av.vara_hf = check_probe("vara_hf", st, ws_bytes);

    bobcat_adsb_params_t ap{};
    ap.flags = BOBCAT_EXPERIMENTAL_ADSB;
    ap.known_address = 0xABCDEFu;
    ap.track_confirmed = 1u;
    ap.burst_start = BOBCAT_NO_INDEX;
    ap.burst_bits = 0u;
    ws_bytes = 0u;
    st = bobcat_adsb_workspace_bytes(&ap, &ws_bytes);
    av.adsb = check_probe("adsb", st, ws_bytes);

    bobcat_ble_params_t bp{};
    bp.spreading = 2u;
    bp.pdu_bits = 128u;
    bp.access_address = 0x8E89BED6u;
    bp.crc_init = 0x555555u;
    bp.channel = 38u;
    bp.list = 8u;
    ws_bytes = 0u;
    st = bobcat_ble_workspace_bytes(&bp, &ws_bytes);
    av.ble = check_probe("ble", st, ws_bytes);

    bobcat_rfid_params_t rp{};
    rp.profile = BOBCAT_RFID_EPC;
    rp.line.line_code = BOBCAT_FM0;
    rp.line.data_bits = 128u;
    rp.line.m = 1u;
    rp.line.list = 16u;
    rp.line.last_level = 0u;
    rp.line.last_bit = 0u;
    ws_bytes = 0u;
    st = bobcat_rfid_workspace_bytes(&rp, &ws_bytes);
    av.rfid = check_probe("rfid", st, ws_bytes);

    std::printf("[M3-B probe] vara_hf=%s adsb=%s ble=%s rfid=%s\n",
                av.vara_hf ? "ACTIVE" : "DEFERRED(skip)",
                av.adsb ? "ACTIVE" : "DEFERRED(skip)",
                av.ble ? "ACTIVE" : "DEFERRED(skip)",
                av.rfid ? "ACTIVE" : "DEFERRED(skip)");
    return av;
}

} // namespace

int main(int argc, char **argv) {
    init_real_allocators();

    BenchConfig cfg;
    int req_cpu = -1;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--smoke") {
            cfg.smoke = true;
        } else if (arg == "--full") {
            cfg.smoke = false;
        } else if (arg == "--certify-h0") {
            cfg.certify_h0 = true;
        } else if (arg == "--baseline-fixture-mode") {
            cfg.baseline_fixture_mode = true;
        } else if (arg == "--alarms-only") {
            cfg.alarms_only = true;
        } else if (arg == "--out-dir" && i + 1 < argc) {
            cfg.out_dir = argv[++i];
        } else if (arg == "--cpu" && i + 1 < argc) {
            req_cpu = std::atoi(argv[++i]);
        } else if (arg == "--sha" && i + 1 < argc) {
            cfg.sha = argv[++i];
        } else if (arg == "--host" && i + 1 < argc) {
            cfg.host = argv[++i];
        } else if (arg == "--compiler" && i + 1 < argc) {
            cfg.compiler = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::printf("Usage: bench_bobcat [--smoke|--full] [--certify-h0] [--alarms-only] [--baseline-fixture-mode] [--out-dir DIR] [--cpu CORE]\n");
            return 0;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", arg.c_str());
            return 2;
        }
    }

    cfg.pinned_cpu = pin_to_core(req_cpu);
    if (cfg.host.empty()) cfg.host = detect_host_name();
    if (cfg.compiler.empty()) cfg.compiler = detect_compiler_tag();
    if (cfg.sha.empty()) cfg.sha = detect_git_sha();
    std::filesystem::create_directories(cfg.out_dir);

    volatile uint64_t spin = 0ULL;
    for (uint64_t i = 0u; i < (cfg.smoke ? 25000000ULL : 120000000ULL); ++i) spin += i;
    (void)spin;

    bobcat_context_t ctx_auto{};
    // Self-check that call-counting AllocTrapScope catches balanced malloc+free
#if defined(__linux__) && !defined(BOBCAT_BENCH_SANITIZER)
    {
        AllocTrapScope probe;
        void *volatile p_probe = std::malloc(64u);
        BENCH_CHECK(p_probe != nullptr);
        std::free(p_probe);
        BENCH_CHECK(probe.stop_and_read() >= 2ULL);
    }
#endif
    BENCH_CHECK(bobcat_context_init(&ctx_auto, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    const std::string active_auto_name =
        bobcat_sd_isa_name(static_cast<bobcat_isa_t>(ctx_auto.active_isa));

    std::printf("Bobcat %s Unified Benchmark (%s mode, host=%s, cpu=%d, active_isa=%s)\n",
                bobcat_sd_version_string(), cfg.smoke ? "SMOKE" : "FULL",
                cfg.host.c_str(), cfg.pinned_cpu, active_auto_name.c_str());

    const M3bAvailability m3b = probe_m3b_features();
    AlignedWorkspace ws(2 * 1024 * 1024);

    const uint32_t reps = cfg.smoke ? 5u : 15u;
    const uint32_t scale = cfg.smoke ? 1u : 6u;

    std::vector<LatencyRecord> latency_rows;
    std::vector<QualityRecord> quality_rows;
    std::vector<AlarmRecord> alarm_rows;
    std::vector<GoldenRecord> golden_rows;
    std::vector<IsaScalingRecord> isa_rows;

    bobcat_golay_short_params_t p_m17{};
    p_m17.profile = BOBCAT_SHORT_M17;
    p_m17.algorithm = BOBCAT_SHORT_ML;
    AffineBinaryCode code_m17;
    code_m17.build(12u, 24u, [&](const uint8_t *m, uint8_t *c) {
        BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { m, 2u }, ws.rw(), { c, 3u }) == BOBCAT_OK);
    });

    bobcat_golay_short_params_t p_poc32{};
    p_poc32.profile = BOBCAT_SHORT_POCSAG32;
    p_poc32.algorithm = BOBCAT_SHORT_ML;
    AffineBinaryCode code_poc32;
    code_poc32.build(21u, 32u, [&](const uint8_t *m, uint8_t *c) {
        BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_poc32, { m, 3u }, ws.rw(), { c, 4u }) == BOBCAT_OK);
    });

    bobcat_osd_params_t p_qr1h{};
    p_qr1h.profile = BOBCAT_OSD_QR1H;
    p_qr1h.order = 2u;
    p_qr1h.n = 208u;
    p_qr1h.k = 72u;
    AffineBinaryCode code_qr1h;
    code_qr1h.build(72u, 208u, [&](const uint8_t *m, uint8_t *c) {
        BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_qr1h, { m, 9u }, ws.rw(), { c, 26u }) == BOBCAT_OK);
    });

    bobcat_osd_params_t p_ebch2{};
    p_ebch2.profile = BOBCAT_OSD_EBCH128;
    p_ebch2.order = 2u;
    p_ebch2.n = 128u;
    p_ebch2.k = 64u;
    bobcat_osd_params_t p_ebch3 = p_ebch2;
    p_ebch3.order = 3u;
    AffineBinaryCode code_ebch128;
    code_ebch128.build(64u, 128u, [&](const uint8_t *m, uint8_t *c) {
        BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_ebch2, { m, 8u }, ws.rw(), { c, 16u }) == BOBCAT_OK);
    });

    // ========================================================================
    // Section 1: Pinned Single-Core Latency Matrix (latency.csv)
    // ========================================================================
    if (!cfg.alarms_only) {
    std::printf("[1/5] Running pinned single-core latency matrix...\n");

    // 1.1 M0: Quantize 128 Q12 -> Q8 & Verify 64 candidates
    {
        bobcat_verify_policy_t pol{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.odds_bits = 10u;

        alignas(64) int16_t q12_in[128];
        alignas(64) int16_t q8_out[128]{};
        alignas(64) int16_t q8_ref[128]{};
        for (int i = 0; i < 128; ++i) q12_in[i] = static_cast<int16_t>((i * 521) - 16384);

        run_latency_cell(cfg, latency_rows, "A_quantize_128_q12_q8", "L_quantize_128",
                         "bobcat", "Auto", active_auto_name, "A", "quantize_128", 1u,
                         128u * 16u, 256u, reps, 800u * scale,
                         q12_in, sizeof(q12_in), q8_out, sizeof(q8_out), true, [&]() {
            const bobcat_channel_model_t qch_def{ 524288u };
            BENCH_CHECK(bobcat_quantize(&ctx_auto, &qch_def, { q12_in, sizeof(q12_in) }, 16u,
                                        { q8_out, sizeof(q8_out) }) == BOBCAT_OK);
        });
        run_latency_cell(cfg, latency_rows, "A_quantize_128_q12_q8", "L_quantize_128",
                         "ref_quantize_scalar", "Scalar", "Scalar", "A", "quantize_128", 1u,
                         128u * 16u, 256u, reps, 400u * scale,
                         q12_in, sizeof(q12_in), q8_ref, sizeof(q8_ref), true, [&]() {
            ref_quantize_q12_to_q8_scalar(q12_in, 128u, pol.llr_scale_q16, q8_ref);
        });

        bobcat_candidate_t cands64[64]{};
        for (uint32_t i = 0u; i < 64u; ++i) {
            const int64_t m = -static_cast<int64_t>(i) * (3LL * 65536LL);
            cands64[i] = { m, m, i, BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE, 0u, 16u };
        }
        bobcat_evidence_t ev64{ BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1572864LL };
        bobcat_verify_result_t vr{};
        size_t vws = 0u;
        BENCH_CHECK(bobcat_verify_workspace_bytes(64u, &vws) == BOBCAT_OK);

        run_latency_cell(cfg, latency_rows, "A_verify_64cand_analytic", "L_verify_64_analytic",
                         "bobcat", "Auto", active_auto_name, "A", "verify_64cand_analytic", 1u,
                         64u * 64u, sizeof(vr), reps, 600u * scale,
                         cands64, sizeof(cands64), &vr, sizeof(vr), true, [&]() {
            BENCH_CHECK(bobcat_verify(&ctx_auto, &pol, &ev64, cands64, 64u, ws.rw(vws), &vr) == BOBCAT_OK);
        }, {}, [&]() {
            Sha256 eh;
            eh.update(&ev64, sizeof(ev64));
            eh.update(&pol, sizeof(pol));
            return eh.hex();
        });
        int64_t ref_odds = 0;
        run_latency_cell(cfg, latency_rows, "A_verify_64cand_analytic", "L_verify_64_analytic",
                         "ref_verifier_scalar", "Scalar", "Scalar", "A", "verify_64cand_analytic", 1u,
                         64u * 64u, sizeof(ref_odds), reps, 300u * scale,
                         cands64, sizeof(cands64), &ref_odds, sizeof(ref_odds), true, [&]() {
            (void)ref_verifier_lse_scalar(&pol, &ev64, cands64, 64u, &ref_odds);
        }, {}, [&]() {
            Sha256 eh;
            eh.update(&ev64, sizeof(ev64));
            eh.update(&pol, sizeof(pol));
            return eh.hex();
        });
    }

    // 1.2 M1: RS1B Hard (B=1 & B=64), Soft GMD-Chase64, QR Header, Turyn Golay
    {
        struct RsCell {
            const char *cell_b1;
            const char *cell_b64;
            const char *pair_b1;
            const char *pair_b64;
            const char *profile;
            uint32_t poly, fcr, prim, n, k, errs;
        };
        static const RsCell kRsCells[4] = {
            { "A_rs1b_qr_26_19_b1", "A_rs1b_qr_26_19_b64", "L_rs_qr26_b1", "L_rs_qr26_b64",
              "rs_qr_26_19", 0x11Du, 0u, 1u, 26u, 19u, 3u },
            { "A_rs1b_qr_44_28_b1", "A_rs1b_qr_44_28_b64", "L_rs_qr44_b1", "L_rs_qr44_b64",
              "rs_qr_44_28", 0x11Du, 0u, 1u, 44u, 28u, 8u },
            { "A_rs1b_dm_60_36_b1", "A_rs1b_dm_60_36_b64", "L_rs_dm60_b1", "L_rs_dm60_b64",
              "rs_dm_60_36", 0x12Du, 1u, 1u, 60u, 36u, 12u },
            { "A_rs1b_cimbar_155_125_b1", "A_rs1b_cimbar_155_125_b64", "L_rs_155_b1", "L_rs_155_b64",
              "rs_155_125", 0x11Du, 1u, 1u, 155u, 125u, 15u },
        };

        for (const RsCell &rc : kRsCells) {
            bobcat_rs1b_params_t p{};
            p.n = rc.n;
            p.k = rc.k;
            p.polynomial = rc.poly;
            p.fcr = rc.fcr;
            p.prim = rc.prim;
            p.basis = BOBCAT_BASIS_POLY;

            size_t ws1 = 0u, ws64 = 0u;
            BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &ws1) == BOBCAT_OK);
            BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p, 64u, &ws64) == BOBCAT_OK);

            std::vector<uint8_t> m64(64u * rc.k);
            for (size_t j = 0u; j < m64.size(); ++j) {
                m64[j] = static_cast<uint8_t>((j * 37u + 11u) & 0xFFu);
            }
            std::vector<uint8_t> cw64(64u * rc.n);
            BENCH_CHECK(bobcat_rs1b_encode(&ctx_auto, &p, 64u, { m64.data(), m64.size() },
                                           ws.rw(ws64), { cw64.data(), cw64.size() }) == BOBCAT_OK);
            std::vector<uint8_t> rx64 = cw64;
            for (uint32_t w = 0u; w < 64u; ++w) {
                for (uint32_t e = 0u; e < rc.errs; ++e) {
                    const size_t pos = static_cast<size_t>(w) * rc.n + ((e * 3u + w) % rc.n);
                    rx64[pos] ^= static_cast<uint8_t>(0x5Au + e);
                }
            }
            std::vector<uint8_t> out64(64u * rc.n);
            std::vector<bobcat_hard_result_t> rep64(64u);

            RefRs256 ref_rs(rc.poly, rc.fcr, rc.prim, rc.n, rc.k);
            std::vector<uint8_t> ref_out64(64u * rc.n);
            BENCH_CHECK(ref_rs.decode_hard(rx64.data(), ref_out64.data()));
            BENCH_CHECK(std::memcmp(ref_out64.data(), cw64.data(), rc.n) == 0);

            run_latency_cell(cfg, latency_rows, rc.cell_b1, rc.pair_b1,
                             "bobcat", "Auto", active_auto_name, "A", rc.profile, 1u,
                             rc.n * 8u, rc.n, reps, 500u * scale,
                             rx64.data(), rc.n, out64.data(), rc.n, true, [&]() {
                BENCH_CHECK(bobcat_rs1b_decode(&ctx_auto, &p, 1u, { rx64.data(), rc.n },
                                               { nullptr, 0u }, ws.rw(ws1), { out64.data(), rc.n },
                                               rep64.data(), 1u) == BOBCAT_OK);
            });
            run_latency_cell(cfg, latency_rows, rc.cell_b1, rc.pair_b1,
                             "ref_rs_bm_scalar", "Scalar", "Scalar", "A", rc.profile, 1u,
                             rc.n * 8u, rc.n, reps, 80u * scale,
                             rx64.data(), rc.n, ref_out64.data(), rc.n, true, [&]() {
                BENCH_CHECK(ref_rs.decode_hard(rx64.data(), ref_out64.data()));
            });

            run_latency_cell(cfg, latency_rows, rc.cell_b64, rc.pair_b64,
                             "bobcat", "Auto", active_auto_name, "A", rc.profile, 64u,
                             rc.n * 8u, rc.n, reps, 120u * scale,
                             rx64.data(), rx64.size(), out64.data(), out64.size(), true, [&]() {
                BENCH_CHECK(bobcat_rs1b_decode(&ctx_auto, &p, 64u, { rx64.data(), rx64.size() },
                                               { nullptr, 0u }, ws.rw(ws64),
                                               { out64.data(), out64.size() },
                                               rep64.data(), 64u) == BOBCAT_OK);
            });
            run_latency_cell(cfg, latency_rows, rc.cell_b64, rc.pair_b64,
                             "ref_rs_bm_scalar", "Scalar", "Scalar", "A", rc.profile, 64u,
                             rc.n * 8u, rc.n, reps, 4u * scale,
                             rx64.data(), rx64.size(), ref_out64.data(), ref_out64.size(), true, [&]() {
                for (uint32_t w = 0u; w < 64u; ++w) {
                    BENCH_CHECK(ref_rs.decode_hard(rx64.data() + static_cast<size_t>(w) * rc.n,
                                                   ref_out64.data() + static_cast<size_t>(w) * rc.n));
                }
            });
        }

        if (!cfg.baseline_fixture_mode) {
            bobcat_rs1b_params_t p155{};
            p155.n = 155u;
            p155.k = 125u;
            p155.polynomial = 0x11Du;
            p155.fcr = 1u;
            p155.prim = 1u;
            p155.basis = BOBCAT_BASIS_POLY;
            size_t ws155_1 = 0u, ws155_64 = 0u;
            BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p155, 1u, &ws155_1) == BOBCAT_OK);
            BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p155, 64u, &ws155_64) == BOBCAT_OK);
            std::vector<uint8_t> m155_64(64u * 125u), cw155_64(64u * 155u), out155_64(64u * 155u), ref155_64(64u * 155u);
            for (size_t j = 0u; j < m155_64.size(); ++j) {
                m155_64[j] = static_cast<uint8_t>((j * 37u + 11u) & 0xFFu);
            }
            BENCH_CHECK(bobcat_rs1b_encode(&ctx_auto, &p155, 64u, { m155_64.data(), m155_64.size() },
                                           ws.rw(ws155_64), { cw155_64.data(), cw155_64.size() }) == BOBCAT_OK);
            std::vector<bobcat_hard_result_t> rep155_64(64u);
            RefRs256 ref_rs155(0x11Du, 1u, 1u, 155u, 125u);
            BENCH_CHECK(ref_rs155.decode_hard(cw155_64.data(), ref155_64.data()));
            BENCH_CHECK(std::memcmp(ref155_64.data(), cw155_64.data(), 155u) == 0);

            run_latency_cell(cfg, latency_rows, "A_rs1b_cimbar_155_125_clean_b1", "L_rs_155_clean_b1",
                             "bobcat", "Auto", active_auto_name, "A", "rs_155_125_clean", 1u,
                             155u * 8u, 155u, reps, 800u * scale,
                             cw155_64.data(), 155u, out155_64.data(), 155u, true, [&]() {
                BENCH_CHECK(bobcat_rs1b_decode(&ctx_auto, &p155, 1u, { cw155_64.data(), 155u },
                                               { nullptr, 0u }, ws.rw(ws155_1), { out155_64.data(), 155u },
                                               rep155_64.data(), 1u) == BOBCAT_OK);
            });
            run_latency_cell(cfg, latency_rows, "A_rs1b_cimbar_155_125_clean_b1", "L_rs_155_clean_b1",
                             "ref_rs_bm_scalar", "Scalar", "Scalar", "A", "rs_155_125_clean", 1u,
                             155u * 8u, 155u, reps, 120u * scale,
                             cw155_64.data(), 155u, ref155_64.data(), 155u, true, [&]() {
                BENCH_CHECK(ref_rs155.decode_hard(cw155_64.data(), ref155_64.data()));
            });

            run_latency_cell(cfg, latency_rows, "A_rs1b_cimbar_155_125_clean_b64", "L_rs_155_clean_b64",
                             "bobcat", "Auto", active_auto_name, "A", "rs_155_125_clean", 64u,
                             155u * 8u, 155u, reps, 200u * scale,
                             cw155_64.data(), cw155_64.size(), out155_64.data(), out155_64.size(), true, [&]() {
                BENCH_CHECK(bobcat_rs1b_decode(&ctx_auto, &p155, 64u, { cw155_64.data(), cw155_64.size() },
                                               { nullptr, 0u }, ws.rw(ws155_64),
                                               { out155_64.data(), out155_64.size() },
                                               rep155_64.data(), 64u) == BOBCAT_OK);
            });
            run_latency_cell(cfg, latency_rows, "A_rs1b_cimbar_155_125_clean_b64", "L_rs_155_clean_b64",
                             "ref_rs_bm_scalar", "Scalar", "Scalar", "A", "rs_155_125_clean", 64u,
                             155u * 8u, 155u, reps, 8u * scale,
                             cw155_64.data(), cw155_64.size(), ref155_64.data(), ref155_64.size(), true, [&]() {
                for (uint32_t w = 0u; w < 64u; ++w) {
                    BENCH_CHECK(ref_rs155.decode_hard(cw155_64.data() + static_cast<size_t>(w) * 155u,
                                                      ref155_64.data() + static_cast<size_t>(w) * 155u));
                }
            });

            bobcat_verify_policy_t pol_s155{};
            BENCH_CHECK(bobcat_verify_policy_init(&pol_s155) == BOBCAT_OK);
            pol_s155.odds_bits = 10u;
            (void)bind_cal_cell(
                bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE),
                pol_s155);
            p155.soft_mode = BOBCAT_RS_GMD_CHASE;
            size_t ws_s155 = 0u;
            BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p155, 1u, &ws_s155) == BOBCAT_OK);
            // Deterministic Cimbar RS(155, 125) 64-hypothesis GMD+Chase soft fixture:
            // 12 weakened erroneous bits across 12 distinct byte symbols (idx = e * 80 + 3 for e = 0..11,
            // inverted to 10% residual magnitude), exercising full 64-hypothesis Chase evaluation.
            alignas(64) int16_t llrs155[155 * 8];
            encode_bits_to_q8_llrs(cw155_64.data(), 155u * 8u, 1536, llrs155);
            for (uint32_t e = 0u; e < 12u; ++e) {
                const uint32_t idx = e * 80u + 3u;
                llrs155[idx] = static_cast<int16_t>(-(llrs155[idx] / 10));
            }
            bobcat_rx_t rx_s155{ &pol_s155, { llrs155, 155u * 8u, 16u }, { nullptr, 0u, 0u } };
            uint8_t out_s155[155]{}, ref_s155[155]{};
            bobcat_soft_result_t rep_s155{};
            BENCH_CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &p155, &rx_s155, 1u, { nullptr, 0u },
                                                ws.rw(ws_s155), { out_s155, 155u }, &rep_s155, 1u) == BOBCAT_OK);
            BENCH_CHECK(std::memcmp(out_s155, cw155_64.data(), 155u) == 0);
            BENCH_CHECK(ref_rs155.decode_chase64(llrs155, ref_s155));
            BENCH_CHECK(std::memcmp(ref_s155, cw155_64.data(), 155u) == 0);

            run_latency_cell(cfg, latency_rows, "A_rs1b_soft_cimbar_155_125", "L_rs_soft_155",
                             "bobcat", "Auto", active_auto_name, "A", "rs_chase64_155_125_12weakbits", 1u,
                             155u * 8u, 155u, reps, 80u * scale,
                             llrs155, sizeof(llrs155), out_s155, sizeof(out_s155), true, [&]() {
                BENCH_CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &p155, &rx_s155, 1u, { nullptr, 0u },
                                                    ws.rw(ws_s155), { out_s155, 155u }, &rep_s155, 1u) == BOBCAT_OK);
            });
            run_latency_cell(cfg, latency_rows, "A_rs1b_soft_cimbar_155_125", "L_rs_soft_155",
                             "ref_rs_chase64_scalar", "Scalar", "Scalar", "A", "rs_chase64_155_125_12weakbits", 1u,
                             155u * 8u, 155u, reps, 4u * scale,
                             llrs155, sizeof(llrs155), ref_s155, sizeof(ref_s155), true, [&]() {
                BENCH_CHECK(ref_rs155.decode_chase64(llrs155, ref_s155));
            });
        }

        bobcat_verify_policy_t pol_cell{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_cell) == BOBCAT_OK);
        pol_cell.odds_bits = 8u;
        (void)bind_cal_cell(
            bobcat::verify::make_rs1b_cell_tag(44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE),
            pol_cell);

        bobcat_rs1b_params_t p_soft{};
        p_soft.n = 44u;
        p_soft.k = 28u;
        p_soft.polynomial = 0x11Du;
        p_soft.fcr = 0u;
        p_soft.prim = 1u;
        p_soft.basis = BOBCAT_BASIS_POLY;
        p_soft.soft_mode = BOBCAT_RS_GMD_CHASE;
        size_t ws_s = 0u;
        BENCH_CHECK(bobcat_rs1b_workspace_bytes(&p_soft, 1u, &ws_s) == BOBCAT_OK);

        uint8_t m44[28];
        for (uint32_t i = 0u; i < 28u; ++i) m44[i] = static_cast<uint8_t>(i * 7u + 3u);
        uint8_t cw44[44]{};
        BENCH_CHECK(bobcat_rs1b_encode(&ctx_auto, &p_soft, 1u, { m44, 28u }, ws.rw(ws_s),
                                       { cw44, 44u }) == BOBCAT_OK);
        alignas(64) int16_t llrs44[44 * 8];
        encode_bits_to_q8_llrs(cw44, 44u * 8u, 1536, llrs44);
        for (uint32_t e = 0u; e < 9u; ++e) {
            const uint32_t idx = e * 32u + 3u;
            llrs44[idx] = static_cast<int16_t>(-(llrs44[idx] / 10));
        }
        bobcat_rx_t rx_s{ &pol_cell, { llrs44, 44u * 8u, 16u }, { nullptr, 0u, 0u } };
        uint8_t out44[44]{}, ref44[44]{};
        bobcat_soft_result_t rep_s{};
        RefRs256 ref_rs44(0x11Du, 0u, 1u, 44u, 28u);
        BENCH_CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &p_soft, &rx_s, 1u, { nullptr, 0u },
                                            ws.rw(ws_s), { out44, 44u }, &rep_s, 1u) == BOBCAT_OK);
        BENCH_CHECK(ref_rs44.decode_chase64(llrs44, ref44));

        run_latency_cell(cfg, latency_rows, "A_rs1b_soft_qr_44_28", "L_rs_soft_44",
                         "bobcat", "Auto", active_auto_name, "A", "rs_chase64_44_28", 1u,
                         44u * 8u, 44u, reps, 120u * scale,
                         llrs44, sizeof(llrs44), out44, sizeof(out44), true, [&]() {
            BENCH_CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &p_soft, &rx_s, 1u, { nullptr, 0u },
                                                ws.rw(ws_s), { out44, 44u }, &rep_s, 1u) == BOBCAT_OK);
        });
        run_latency_cell(cfg, latency_rows, "A_rs1b_soft_qr_44_28", "L_rs_soft_44",
                         "ref_rs_chase64_scalar", "Scalar", "Scalar", "A", "rs_chase64_44_28", 1u,
                         44u * 8u, 44u, reps, 8u * scale,
                         llrs44, sizeof(llrs44), ref44, sizeof(ref44), true, [&]() {
            BENCH_CHECK(ref_rs44.decode_chase64(llrs44, ref44));
        });

        bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
        bobcat_verify_policy_t qpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&qpol) == BOBCAT_OK);
        qpol.odds_bits = 6u;
        size_t qws = 0u;
        BENCH_CHECK(bobcat_golay_short_workspace_bytes(&qp, &qws) == BOBCAT_OK);
        alignas(64) int16_t qllrs[30];
        for (uint32_t i = 0u; i < 30u; ++i) {
            qllrs[i] = (((kQrFormatWords[9] >> (14u - (i % 15u))) & 1u) == 0u) ? 1536 : -1536;
        }
        qllrs[2] = -200; qllrs[7] = 200; qllrs[19] = -200;
        bobcat_rx_t qrx{ &qpol, { qllrs, 30u, 16u }, { nullptr, 0u, 0u } };
        uint8_t qout_raw = 0u, qout = 0u, qref = 0u;
        run_latency_cell(cfg, latency_rows, "A_qr_header_format_2copy", "L_qr_format",
                         "bobcat", "Auto", active_auto_name, "A", "qr_format_2copy", 1u,
                         30u, 1u, reps, 600u * scale,
                         qllrs, sizeof(qllrs), &qout, 1u, true, [&]() {
            BENCH_CHECK(bobcat_golay_short_decode_soft(&ctx_auto, &qp, &qrx, ws.rw(qws), { &qout_raw, 1u }, &rep_s) == BOBCAT_OK);
            qout = static_cast<uint8_t>(qout_raw >> 3u);
        }, [&]() {
            BENCH_CHECK((qout_raw & 0x07u) == 0u && qout_raw == static_cast<uint8_t>(9u << 3u));
            Sha256 eh;
            eh.update(qllrs, sizeof(qllrs));
            eh.update(&qout_raw, 1u);
            return eh.hex();
        });
        run_latency_cell(cfg, latency_rows, "A_qr_header_format_2copy", "L_qr_format",
                         "ref_qr_ml_scalar", "Scalar", "Scalar", "A", "qr_format_2copy", 1u,
                         30u, 1u, reps, 200u * scale,
                         qllrs, sizeof(qllrs), &qref, 1u, true, [&]() {
            qref = ref_qr_format_ml_scalar(&qpol, qllrs);
        });

        bobcat_verify_policy_t gpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&gpol) == BOBCAT_OK);
        gpol.odds_bits = 6u;
        size_t gws = 0u;
        BENCH_CHECK(bobcat_golay_short_workspace_bytes(&p_m17, &gws) == BOBCAT_OK);
        const uint8_t gmsg[2] = { 0xA5u, 0x70u };
        uint8_t gcw[3]{};
        BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { gmsg, 2u }, ws.rw(gws), { gcw, 3u }) == BOBCAT_OK);
        alignas(64) int16_t gllrs[24], gref_hold[64];
        for (int i = 0; i < 64; ++i) gref_hold[i] = 1800;
        encode_bits_to_q8_llrs(gcw, 24u, 1600, gllrs);
        gllrs[1] = static_cast<int16_t>(-gllrs[1] / 8);
        gllrs[7] = static_cast<int16_t>(-gllrs[7] / 8);
        gllrs[14] = static_cast<int16_t>(-gllrs[14] / 8);
        gllrs[21] = static_cast<int16_t>(-gllrs[21] / 8);
        bobcat_rx_t grx{ &gpol, { gllrs, 24u, 16u }, { gref_hold, 64u, 16u } };
        uint8_t gout[2]{}, gout_ref[2]{};

        run_latency_cell(cfg, latency_rows, "A_golay_m17_soft_ml", "L_golay_m17",
                         "bobcat", "Auto", active_auto_name, "A", "m17_golay_turyn_ml", 1u,
                         24u, 2u, reps, 800u * scale,
                         gllrs, sizeof(gllrs), gout, sizeof(gout), true, [&]() {
            BENCH_CHECK(bobcat_golay_short_decode_soft(&ctx_auto, &p_m17, &grx, ws.rw(gws),
                                                       { gout, 2u }, &rep_s) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(gref_hold, sizeof(gref_hold)); });
        run_latency_cell(cfg, latency_rows, "A_golay_m17_soft_ml", "L_golay_m17",
                         "ref_golay_ml4096_scalar", "Scalar", "Scalar", "A", "m17_golay_turyn_ml", 1u,
                         24u, 2u, reps, 20u * scale,
                         gllrs, sizeof(gllrs), gout_ref, sizeof(gout_ref), true, [&]() {
            code_m17.decode_exhaustive_ml(gllrs, gout_ref);
        });

        if (!cfg.baseline_fixture_mode) {
            const bobcat::golay::GolayKernelTable *gk_auto =
                bobcat::golay::select_golay_kernels(ctx_auto.active_isa);
            BENCH_CHECK(gk_auto != nullptr);
            alignas(64) int32_t kw3x64[192]{};
            alignas(64) uint32_t ksum_u32[16]{};
            alignas(64) int32_t kmet_s32[16]{};
            gk_auto->turyn_ml(gllrs, kw3x64, ksum_u32, kmet_s32);

            run_latency_cell(cfg, latency_rows, "K_golay_turyn_ml", "L_k_golay_turyn",
                             "bobcat", "Auto", active_auto_name, "K", "k_turyn_ml_24_12", 1u,
                             24u, 2u, reps, 4000u * scale,
                             gllrs, sizeof(gllrs), ksum_u32, 2u, true, [&]() {
                gk_auto->turyn_ml(gllrs, kw3x64, ksum_u32, kmet_s32);
            }, [&]() {
                Sha256 eh;
                eh.update(gllrs, sizeof(gllrs));
                eh.update(ksum_u32, sizeof(ksum_u32));
                eh.update(kmet_s32, sizeof(kmet_s32));
                return eh.hex();
            });
            run_latency_cell(cfg, latency_rows, "K_golay_turyn_ml", "L_k_golay_turyn",
                             "ref_golay_ml4096_scalar", "Scalar", "Scalar", "K", "k_turyn_ml_24_12", 1u,
                             24u, 2u, reps, 20u * scale,
                             gllrs, sizeof(gllrs), gout_ref, sizeof(gout_ref), true, [&]() {
                code_m17.decode_exhaustive_ml(gllrs, gout_ref);
            });
        }
    }

    // 1.3 M2: Viterbi K=7 (1024b), K=9 4-pass WAVA (64b), FM0 MLSE (128b), eBCH128 OSD-2 & OSD-3
    {
        bobcat_verify_policy_t pol_k7{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_k7) == BOBCAT_OK);
        pol_k7.odds_bits = 6u;
        (void)bind_cal_cell(
            bobcat::verify::make_viterbi_wava_cell_tag(7u, 1024u, 0x6Du, 0x4Fu, 0u, BOBCAT_ZERO_TAIL, 0u, 1u, 1u, 1ULL),
            pol_k7);
        bobcat_verify_policy_t pol_k9 = pol_k7;
        (void)bind_cal_cell(
            bobcat::verify::make_viterbi_wava_cell_tag(9u, 64u, 0x1AFu, 0x11Du, 0u, BOBCAT_TAIL_BITING, 0u, 1u, 1u, 1ULL),
            pol_k9);
        bobcat_verify_policy_t pol_mlse{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_mlse) == BOBCAT_OK);
        pol_mlse.odds_bits = 6u;
        (void)bind_cal_cell(bobcat::verify::make_mlse_cell_tag(BOBCAT_FM0, 128u, 1u, 1u), pol_mlse);
        bobcat_verify_policy_t pol_ebch2 = pol_k7;
        (void)bind_cal_cell(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 2u), pol_ebch2);
        bobcat_verify_policy_t pol_ebch3 = pol_k7;
        (void)bind_cal_cell(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 3u), pol_ebch3);
        alignas(64) int16_t ref_hold[128];
        for (int i = 0; i < 128; ++i) ref_hold[i] = 1800;
        bobcat_soft_result_t rep{};

        bobcat_viterbi_wava_params_t pk7{};
        pk7.constraint = 7u;
        pk7.data_bits = 1024u;
        pk7.g0 = 0x6du;
        pk7.g1 = 0x4fu;
        pk7.termination = BOBCAT_ZERO_TAIL;
        pk7.puncture = 1ULL;
        pk7.period = 1u;
        pk7.list = 1u;
        size_t wk7 = 0u;
        BENCH_CHECK(bobcat_viterbi_wava_workspace_bytes(&pk7, &wk7) == BOBCAT_OK);
        uint8_t mk7[128], ck7[258];
        for (uint32_t i = 0u; i < 128u; ++i) mk7[i] = static_cast<uint8_t>(i * 13u + 5u);
        BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx_auto, &pk7, { mk7, 128u }, ws.rw(wk7),
                                               { ck7, 258u }) == BOBCAT_OK);
        std::vector<int16_t> lk7(2060u);
        encode_bits_to_q8_llrs(ck7, 2060u, 1536, lk7.data());
        for (uint32_t e = 0u; e < 24u; ++e) lk7[e * 79u + 7u] = static_cast<int16_t>(-lk7[e * 79u + 7u] / 6);
        bobcat_rx_t rx_k7{ &pol_k7, { lk7.data(), 2060u, 16u }, { ref_hold, 128u, 16u } };
        uint8_t ok7[128]{}, ok7_ref[128]{};

        run_latency_cell(cfg, latency_rows, "A_viterbi_k7_1024_l1", "L_viterbi_k7",
                         "bobcat", "Auto", active_auto_name, "A", "viterbi_k7_1024", 1u,
                         2060u, 128u, reps, 80u * scale,
                         lk7.data(), lk7.size() * 2u, ok7, sizeof(ok7), true, [&]() {
            BENCH_CHECK(bobcat_viterbi_wava_decode(&ctx_auto, &pk7, &rx_k7, ws.rw(wk7),
                                                   { ok7, 128u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref_hold, sizeof(ref_hold)); });
        run_latency_cell(cfg, latency_rows, "A_viterbi_k7_1024_l1", "L_viterbi_k7",
                         "ref_viterbi_k7_scalar", "Scalar", "Scalar", "A", "viterbi_k7_1024", 1u,
                         2060u, 128u, reps, 6u * scale,
                         lk7.data(), lk7.size() * 2u, ok7_ref, sizeof(ok7_ref), true, [&]() {
            ref_viterbi_rate12_scalar(7u, 1024u, 0x6du, 0x4fu, false, false, lk7.data(), ok7_ref);
        });
        BENCH_CHECK(std::memcmp(ok7_ref, mk7, 128u) == 0);

        bobcat_viterbi_wava_params_t pk9{};
        pk9.constraint = 9u;
        pk9.data_bits = 64u;
        pk9.g0 = 0x1afu;
        pk9.g1 = 0x11du;
        pk9.termination = BOBCAT_TAIL_BITING;
        pk9.puncture = 1ULL;
        pk9.period = 1u;
        pk9.list = 1u;
        size_t wk9 = 0u;
        BENCH_CHECK(bobcat_viterbi_wava_workspace_bytes(&pk9, &wk9) == BOBCAT_OK);
        const uint8_t mk9[8] = { 0x01u, 0x23u, 0x45u, 0x67u, 0x89u, 0xABu, 0xCDu, 0xEFu };
        uint8_t ck9[16]{};
        BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx_auto, &pk9, { mk9, 8u }, ws.rw(wk9),
                                               { ck9, 16u }) == BOBCAT_OK);
        alignas(64) int16_t lk9[128];
        encode_bits_to_q8_llrs(ck9, 128u, 1600, lk9);
        for (uint32_t pos : { 4u, 21u, 53u, 88u, 117u }) lk9[pos] = static_cast<int16_t>(-lk9[pos] / 6);
        bobcat_rx_t rx_k9{ &pol_k9, { lk9, 128u, 16u }, { ref_hold, 128u, 16u } };
        uint8_t ok9[8]{}, ok9_ref[8]{};

        run_latency_cell(cfg, latency_rows, "A_wava_k9_64_4pass", "L_wava_k9",
                         "bobcat", "Auto", active_auto_name, "A", "wava_k9_64", 1u,
                         128u, 8u, reps, 120u * scale,
                         lk9, sizeof(lk9), ok9, sizeof(ok9), true, [&]() {
            BENCH_CHECK(bobcat_viterbi_wava_decode(&ctx_auto, &pk9, &rx_k9, ws.rw(wk9),
                                                   { ok9, 8u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref_hold, sizeof(ref_hold)); });
        run_latency_cell(cfg, latency_rows, "A_wava_k9_64_4pass", "L_wava_k9",
                         "ref_wava_k9_scalar", "Scalar", "Scalar", "A", "wava_k9_64", 1u,
                         128u, 8u, reps, 8u * scale,
                         lk9, sizeof(lk9), ok9_ref, sizeof(ok9_ref), true, [&]() {
            ref_viterbi_rate12_scalar(9u, 64u, 0x1afu, 0x11du, true, false, lk9, ok9_ref);
        });
        BENCH_CHECK(std::memcmp(ok9_ref, mk9, 8u) == 0);

        bobcat_mlse_params_t pml{};
        pml.line_code = BOBCAT_FM0;
        pml.data_bits = 128u;
        pml.m = 1u;
        pml.list = 1u;
        pml.last_level = 1u;
        size_t wml = 0u;
        BENCH_CHECK(bobcat_mlse_workspace_bytes(&pml, &wml) == BOBCAT_OK);
        const uint8_t m_fm0[16] = {
            0x30, 0x00, 0xE2, 0x80, 0x11, 0x60, 0x60, 0x00,
            0x02, 0x0B, 0x5A, 0x9C, 0xD3, 0x4E, 0x71, 0x19
        };
        alignas(64) int16_t l_fm0[256];
        uint32_t lv = pml.last_level;
        for (uint32_t t = 0u; t < 128u; ++t) {
            const uint32_t b = get_bit_msb(m_fm0, t);
            const uint32_t a = lv ^ 1u;
            const uint32_t d = a ^ (1u - b);
            lv = d;
            l_fm0[2u * t] = (a == 0u) ? 2400 : -2400;
            l_fm0[2u * t + 1u] = (d == 0u) ? 2400 : -2400;
        }
        l_fm0[11] = static_cast<int16_t>(-l_fm0[11] / 6);
        l_fm0[74] = static_cast<int16_t>(-l_fm0[74] / 6);
        bobcat_rx_t rx_ml{ &pol_mlse, { l_fm0, 256u, 16u }, { ref_hold, 128u, 16u } };
        uint8_t oml[16]{}, oml_ref[16]{};

        run_latency_cell(cfg, latency_rows, "A_mlse_fm0_128", "L_mlse_fm0",
                         "bobcat", "Auto", active_auto_name, "A", "mlse_fm0_128", 1u,
                         256u, 16u, reps, 300u * scale,
                         l_fm0, sizeof(l_fm0), oml, sizeof(oml), true, [&]() {
            BENCH_CHECK(bobcat_mlse_decode(&ctx_auto, &pml, &rx_ml, ws.rw(wml),
                                           { oml, 16u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref_hold, sizeof(ref_hold)); });
        run_latency_cell(cfg, latency_rows, "A_mlse_fm0_128", "L_mlse_fm0",
                         "ref_mlse_fm0_scalar", "Scalar", "Scalar", "A", "mlse_fm0_128", 1u,
                         256u, 16u, reps, 60u * scale,
                         l_fm0, sizeof(l_fm0), oml_ref, sizeof(oml_ref), true, [&]() {
            ref_mlse_fm0_scalar(&pol_mlse, l_fm0, 128u, pml.last_level, oml_ref);
        });

        size_t wosd = 0u;
        BENCH_CHECK(bobcat_osd_workspace_bytes(&p_ebch3, &wosd) == BOBCAT_OK);
        const uint8_t m_ebch[8] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6, 0x07, 0x18 };
        uint8_t c_ebch[16]{};
        BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_ebch2, { m_ebch, 8u }, ws.rw(wosd),
                                      { c_ebch, 16u }) == BOBCAT_OK);
        alignas(64) int16_t l_ebch[128];
        encode_bits_to_q8_llrs(c_ebch, 128u, 2400, l_ebch);
        for (uint32_t pos : { 1u, 9u, 21u, 37u, 52u, 68u, 83u, 99u, 114u }) {
            l_ebch[pos] = (l_ebch[pos] > 0) ? -120 : 120;
        }
        bobcat_rx_t rx_ebch2{ &pol_ebch2, { l_ebch, 128u, 16u }, { nullptr, 0u, 0u } };
        bobcat_rx_t rx_ebch3{ &pol_ebch3, { l_ebch, 128u, 16u }, { nullptr, 0u, 0u } };
        uint8_t o_ebch[8]{}, o_ebch_ref[8]{};

        run_latency_cell(cfg, latency_rows, "A_osd_ebch128_ord2", "L_osd_ebch128_o2",
                         "bobcat", "Auto", active_auto_name, "A", "ebch128_osd2", 1u,
                         128u, 8u, reps, 100u * scale,
                         l_ebch, sizeof(l_ebch), o_ebch, sizeof(o_ebch), true, [&]() {
            BENCH_CHECK(bobcat_osd_decode(&ctx_auto, &p_ebch2, &rx_ebch2, ws.rw(wosd),
                                          { o_ebch, 8u }, &rep) == BOBCAT_OK);
        });
        run_latency_cell(cfg, latency_rows, "A_osd_ebch128_ord2", "L_osd_ebch128_o2",
                         "ref_osd_ebch128_scalar", "Scalar", "Scalar", "A", "ebch128_osd2", 1u,
                         128u, 8u, reps, 4u * scale,
                         l_ebch, sizeof(l_ebch), o_ebch_ref, sizeof(o_ebch_ref), true, [&]() {
            code_ebch128.decode_osd_scalar(l_ebch, 2u, o_ebch_ref);
        });
        BENCH_CHECK(std::memcmp(o_ebch_ref, m_ebch, 8u) == 0);

        run_latency_cell(cfg, latency_rows, "A_osd_ebch128_ord3", "L_osd_ebch128_o3",
                         "bobcat", "Auto", active_auto_name, "A", "ebch128_osd3", 1u,
                         128u, 8u, reps, 12u * scale,
                         l_ebch, sizeof(l_ebch), o_ebch, sizeof(o_ebch), true, [&]() {
            BENCH_CHECK(bobcat_osd_decode(&ctx_auto, &p_ebch3, &rx_ebch3, ws.rw(wosd),
                                          { o_ebch, 8u }, &rep) == BOBCAT_OK);
        });

        if (!cfg.baseline_fixture_mode) {
            const bobcat::osd::OsdKernelSet *ok_auto = bobcat::osd::resolve_osd_kernels(ctx_auto.active_isa);
            const bobcat::osd::OsdKernelSet *ok_scal = bobcat::osd::resolve_osd_kernels(BOBCAT_ISA_SCALAR);
            BENCH_CHECK(ok_auto != nullptr && ok_scal != nullptr);
            const bobcat::osd::OsdPresetTables &qr_pt = bobcat::osd::osd_preset_tables();

            // Non-zero 9-byte QR-1H (208, 72) payload with 12 flipped bits across 12 distinct byte
            // symbols (uncorrectable by byte-RS hard t=8 BDD): 2 moderate-reliability flips land in the
            // 72-bit MRB basis so recovery genuinely requires the w=2 shell of the 1+72+2556 = 2,629
            // order-2 proposal search.
            const uint8_t m_qr1h[9] = { 0x51, 0x52, 0x31, 0x48, 0x4F, 0x53, 0x44, 0x32, 0x21 };
            uint8_t c_qr1h[26]{};
            BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_qr1h, { m_qr1h, 9u }, ws.rw(wosd),
                                          { c_qr1h, 26u }) == BOBCAT_OK);
            alignas(64) int16_t l_qr1h[208];
            encode_bits_to_q8_llrs(c_qr1h, 208u, 1800, l_qr1h);
            for (uint32_t piv_err : { 11u, 99u }) {
                l_qr1h[piv_err] = (l_qr1h[piv_err] > 0) ? -2200 : 2200;
            }
            for (uint32_t np_err : { 3u, 19u, 35u, 51u, 67u, 83u, 115u, 131u, 147u, 163u }) {
                l_qr1h[np_err] = (l_qr1h[np_err] > 0) ? -110 : 110;
            }
            {
                RefRs256 ref_rs_qr1h_lat(0x11Du, 0u, 1u, 26u, 9u);
                uint8_t hard_rx_qr[26]{}, hard_out_qr[26]{};
                for (uint32_t b = 0u; b < 208u; ++b) {
                    if (l_qr1h[b] < 0) set_bit_msb(hard_rx_qr, b, 1u);
                }
                const bool hard_ok = ref_rs_qr1h_lat.decode_hard(hard_rx_qr, hard_out_qr) &&
                                     (std::memcmp(hard_out_qr, c_qr1h, 26u) == 0);
                BENCH_CHECK(!hard_ok);

                bobcat_verify_policy_t pol_qr_chk{};
                BENCH_CHECK(bobcat_verify_policy_init(&pol_qr_chk) == BOBCAT_OK);
                pol_qr_chk.odds_bits = 4u;
                (void)bind_cal_cell(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_QR1H, 208u, 72u, 2u), pol_qr_chk);
                bobcat_rx_t rx_qr_chk{ &pol_qr_chk, { l_qr1h, 208u, 16u }, { ref_hold, 128u, 16u } };
                uint8_t api_qr_out[9]{};
                bobcat_soft_result_t rep_qr_chk{};
                BENCH_CHECK(bobcat_osd_decode(&ctx_auto, &p_qr1h, &rx_qr_chk, ws.rw(),
                                              { api_qr_out, 9u }, &rep_qr_chk) == BOBCAT_OK);
                BENCH_CHECK(std::memcmp(api_qr_out, m_qr1h, 9u) == 0);
            }

            auto qr_transpose64x64_inplace = [](uint64_t x[64]) noexcept {
                static constexpr uint64_t kMasks[6] = {
                    0x00000000FFFFFFFFULL, 0x0000FFFF0000FFFFULL, 0x00FF00FF00FF00FFULL,
                    0x0F0F0F0F0F0F0F0FULL, 0x3333333333333333ULL, 0x5555555555555555ULL,
                };
                static constexpr uint32_t kSteps[6] = { 32u, 16u, 8u, 4u, 2u, 1u };
                for (uint32_t s = 0u; s < 6u; ++s) {
                    const uint32_t step = kSteps[s];
                    const uint64_t mask = kMasks[s];
                    for (uint32_t base = 0u; base < 64u; base += (step << 1u)) {
                        for (uint32_t j = 0u; j < step; ++j) {
                            const uint64_t a = x[base + j];
                            const uint64_t b = x[base + step + j];
                            const uint64_t t = ((a >> step) ^ b) & mask;
                            x[base + j] = a ^ (t << step);
                            x[base + step + j] = b ^ t;
                        }
                    }
                }
            };

            auto qr_tr8x8_u64 = [](uint64_t x) noexcept -> uint64_t {
                uint64_t t = (x ^ (x >> 7u)) & 0x00AA00AA00AA00AAULL;
                x = x ^ t ^ (t << 7u);
                t = (x ^ (x >> 14u)) & 0x0000CCCC0000CCCCULL;
                x = x ^ t ^ (t << 14u);
                t = (x ^ (x >> 28u)) & 0x00000000F0F0F0F0ULL;
                return x ^ t ^ (t << 28u);
            };

            auto qr_bitrev8 = [](uint8_t b) noexcept -> uint8_t {
                b = static_cast<uint8_t>(((b & 0xF0u) >> 4u) | ((b & 0x0Fu) << 4u));
                b = static_cast<uint8_t>(((b & 0xCCu) >> 2u) | ((b & 0x33u) << 2u));
                b = static_cast<uint8_t>(((b & 0xAAu) >> 1u) | ((b & 0x55u) << 1u));
                return b;
            };

            auto run_qr1h_osd2_kernel = [&](const bobcat::osd::OsdKernelSet *osd_k,
                                            bobcat::osd::OsdNibbleWorkspace *nw,
                                            const int16_t *llrs_in,
                                            uint8_t out_msg9[9],
                                            uint32_t *out_best_cost,
                                            uint32_t *out_best_meta,
                                            uint32_t *out_scored) noexcept {
                static constexpr uint32_t kN = 208u;
                static constexpr uint32_t kK = 72u;
                static constexpr uint32_t kM = 136u;
                static constexpr uint32_t kPBytes = 17u;
                static constexpr uint32_t kPWords = 3u;
                static constexpr uint32_t kPStride = 24u;

                uint64_t hard_limbs[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
                uint16_t mag_q8[kN];
                uint32_t b_cnt[66] = {};
                uint32_t keys[kN];
                for (uint32_t j = 0u; j < kN; ++j) {
                    const int32_t ell = static_cast<int32_t>(llrs_in[j]);
                    uint16_t mag = static_cast<uint16_t>(ell < 0 ? -ell : ell);
                    if (mag > 4096u) mag = 4096u;
                    mag_q8[j] = mag;
                    if (ell < 0) {
                        hard_limbs[j >> 6u] |= (uint64_t{1} << (j & 63u));
                    }
                    const uint32_t inv = 4096u - static_cast<uint32_t>(mag);
                    keys[j] = (inv << 16u) | j;
                    ++b_cnt[(inv >> 6u) + 1u];
                }
                for (uint32_t b = 1u; b <= 65u; ++b) {
                    b_cnt[b] += b_cnt[b - 1u];
                }
                uint32_t sk[kN];
                for (uint32_t j = 0u; j < kN; ++j) {
                    const uint32_t bk = keys[j] >> 22u;
                    sk[b_cnt[bk]++] = keys[j];
                }
                for (uint32_t i = 1u; i < kN; ++i) {
                    const uint32_t val = sk[i];
                    uint32_t j = i;
                    while (j > 0u && sk[j - 1u] > val) {
                        sk[j] = sk[j - 1u];
                        --j;
                    }
                    sk[j] = val;
                }
                uint16_t sorted_cols[kN];
                for (uint32_t j = 0u; j < kN; ++j) {
                    sorted_cols[j] = static_cast<uint16_t>(sk[j] & 0xFFFFu);
                }

                alignas(64) uint64_t gu[kK][10];
                for (uint32_t r = 0u; r < kK; ++r) {
                    gu[r][0] = qr_pt.qr1h_g[r][0];
                    gu[r][1] = qr_pt.qr1h_g[r][1];
                    gu[r][2] = qr_pt.qr1h_g[r][2];
                    gu[r][3] = qr_pt.qr1h_g[r][3];
                    gu[r][4] = 0ULL;
                    gu[r][5] = 0ULL;
                    gu[r][6] = (r < 64u) ? (uint64_t{1} << r) : 0ULL;
                    gu[r][7] = (r >= 64u) ? (uint64_t{1} << (r - 64u)) : 0ULL;
                    gu[r][8] = 0ULL;
                    gu[r][9] = 0ULL;
                }
                uint16_t piv_cols[kK];
                uint8_t is_piv[kN];
                BENCH_CHECK(osd_k->mrip_reduce(gu, kN, kK, sorted_cols, piv_cols, is_piv));

                for (uint32_t lo = 0u, hi = kK - 1u; lo < hi; ++lo, --hi) {
                    const uint16_t tc = piv_cols[lo];
                    piv_cols[lo] = piv_cols[hi];
                    piv_cols[hi] = tc;
                    for (uint32_t l = 0u; l < 8u; ++l) {
                        const uint64_t trw = gu[lo][l];
                        gu[lo][l] = gu[hi][l];
                        gu[hi][l] = trw;
                    }
                }

                alignas(64) uint64_t u_mat[kK][bobcat::osd::kOsdMaxLimbs]{};
                for (uint32_t r = 0u; r < kK; ++r) {
                    u_mat[r][0] = gu[r][6];
                    u_mat[r][1] = gu[r][7];
                    gu[r][6] = 0ULL;
                    gu[r][7] = 0ULL;
                }

                uint16_t nonpiv_cols[kM];
                uint32_t np_idx = 0u;
                for (uint32_t j = 0u; j < kN; ++j) {
                    if (is_piv[j] == 0u) {
                        nonpiv_cols[np_idx++] = static_cast<uint16_t>(j);
                    }
                }
                BENCH_CHECK(np_idx == kM);

                uint64_t delta0[kPWords] = { 0ULL, 0ULL, 0ULL };
                for (uint32_t s = 0u; s < kM; ++s) {
                    const uint32_t col = nonpiv_cols[s];
                    const uint64_t hb = (hard_limbs[col >> 6u] >> (col & 63u)) & 1ULL;
                    delta0[s >> 6u] |= (hb << (s & 63u));
                }

                uint64_t p_rows[kK][kPWords]{};
                {
                    uint64_t col_blk0[256];
                    for (uint32_t cw = 0u; cw < 4u; ++cw) {
                        uint64_t *blk = &col_blk0[cw << 6u];
                        for (uint32_t ri = 0u; ri < 64u; ++ri) {
                            blk[ri] = gu[ri][cw];
                        }
                        qr_transpose64x64_inplace(blk);
                    }
                    uint64_t np_blk0[192]{};
                    for (uint32_t s = 0u; s < kM; ++s) {
                        np_blk0[s] = col_blk0[nonpiv_cols[s]];
                    }
                    for (uint32_t pw = 0u; pw < kPWords; ++pw) {
                        uint64_t *blk = &np_blk0[pw << 6u];
                        qr_transpose64x64_inplace(blk);
                        for (uint32_t ri = 0u; ri < 64u; ++ri) {
                            p_rows[ri][pw] = blk[ri];
                        }
                    }

                    uint8_t col_hi8[256]{};
                    for (uint32_t cb = 0u; cb < 26u; ++cb) {
                        uint64_t pack8 = 0ULL;
                        const uint32_t limb = cb >> 3u;
                        const uint32_t sh = (cb & 7u) * 8u;
                        for (uint32_t r = 0u; r < 8u; ++r) {
                            pack8 |= (((gu[64u + r][limb] >> sh) & 0xFFULL) << (r * 8u));
                        }
                        const uint64_t tr8 = qr_tr8x8_u64(pack8);
                        std::memcpy(&col_hi8[cb * 8u], &tr8, 8u);
                    }
                    uint8_t np_hi8[192]{};
                    for (uint32_t s = 0u; s < kM; ++s) {
                        np_hi8[s] = col_hi8[nonpiv_cols[s]];
                    }
                    for (uint32_t sb = 0u; sb < kPBytes; ++sb) {
                        uint64_t pack8 = 0ULL;
                        std::memcpy(&pack8, &np_hi8[sb * 8u], 8u);
                        const uint64_t tr8 = qr_tr8x8_u64(pack8);
                        const uint32_t pw = sb >> 3u;
                        const uint32_t sh = (sb & 7u) * 8u;
                        for (uint32_t r = 0u; r < 8u; ++r) {
                            p_rows[64u + r][pw] |= (((tr8 >> (r * 8u)) & 0xFFULL) << sh);
                        }
                    }
                }

                uint16_t piv_mag[kK];
                uint64_t p_adj[kK][kPWords]{};
                uint64_t h_piv_limbs[2] = { 0ULL, 0ULL };
                for (uint32_t r = 0u; r < kK; ++r) {
                    const uint32_t pcol = piv_cols[r];
                    piv_mag[r] = mag_q8[pcol];
                    if (r > 0u) {
                        p_adj[r][0] = p_rows[r - 1u][0] ^ p_rows[r][0];
                        p_adj[r][1] = p_rows[r - 1u][1] ^ p_rows[r][1];
                        p_adj[r][2] = p_rows[r - 1u][2] ^ p_rows[r][2];
                    }
                    const uint64_t h_piv_b = (hard_limbs[pcol >> 6u] >> (pcol & 63u)) & 1ULL;
                    if (h_piv_b != 0ULL) {
                        h_piv_limbs[r >> 6u] |= (uint64_t{1} << (r & 63u));
                        delta0[0] ^= p_rows[r][0];
                        delta0[1] ^= p_rows[r][1];
                        delta0[2] ^= p_rows[r][2];
                    }
                }

                nw->has_b2 = 0u;
                for (uint32_t g = 0u; g < 2u * kPBytes; ++g) {
                    const uint32_t s = 4u * g;
                    const uint32_t w0 = mag_q8[nonpiv_cols[s + 0u]];
                    const uint32_t w1 = mag_q8[nonpiv_cols[s + 1u]];
                    const uint32_t w2 = mag_q8[nonpiv_cols[s + 2u]];
                    const uint32_t w3 = mag_q8[nonpiv_cols[s + 3u]];
                    const uint32_t tbl32[16] = {
                        0u, w0, w1, w0 + w1,
                        w2, w0 + w2, w1 + w2, w0 + w1 + w2,
                        w3, w0 + w3, w1 + w3, w0 + w1 + w3,
                        w2 + w3, w0 + w2 + w3, w1 + w2 + w3, w0 + w1 + w2 + w3
                    };
                    if ((tbl32[15] >> 16u) != 0u) {
                        if (nw->has_b2 == 0u) {
                            std::memset(nw->b2, 0, (2u * kPBytes) * 16u);
                            nw->has_b2 = 1u;
                        }
                        for (uint32_t nu = 0u; nu < 16u; ++nu) {
                            nw->b2[g][nu] = static_cast<uint8_t>((tbl32[nu] >> 16u) & 0xFFu);
                        }
                    }
                    for (uint32_t nu = 0u; nu < 16u; ++nu) {
                        nw->b0[g][nu] = static_cast<uint8_t>(tbl32[nu] & 0xFFu);
                        nw->b1[g][nu] = static_cast<uint8_t>((tbl32[nu] >> 8u) & 0xFFu);
                    }
                }

                uint64_t *tile64 = reinterpret_cast<uint64_t *>(nw->tile_bytes);
                uint32_t tile_cnt = 0u;
                uint32_t best_cost = UINT32_MAX;
                uint32_t best_prop_idx = 0u;
                uint32_t total_scored = 0u;

                auto flush_qr_tile = [&](uint32_t cnt) noexcept {
                    if (cnt == 0u) return;
                    if (cnt < 64u) {
                        const uint32_t pad_end = (cnt + 7u) & ~7u;
                        for (uint32_t z = cnt; z < pad_end && z < 64u; ++z) {
                            uint64_t *zdst = tile64 + static_cast<size_t>(z) * kPWords;
                            zdst[0] = 0ULL;
                            zdst[1] = 0ULL;
                            zdst[2] = 0ULL;
                            nw->piv_costs[z] = 0u;
                        }
                    }
                    const uint32_t batch_min = osd_k->tep_score_batch64(nw, cnt, kPBytes, kPStride);
                    if (batch_min < best_cost) {
                        for (uint32_t i = 0u; i < cnt; ++i) {
                            if (nw->out_costs[i] < best_cost) {
                                best_cost = nw->out_costs[i];
                                best_prop_idx = total_scored + i;
                            }
                        }
                    }
                    total_scored += cnt;
                };

                // w = 0 (1 proposal) + w = 1 (72 proposals)
                tile64[0] = delta0[0];
                tile64[1] = delta0[1];
                tile64[2] = delta0[2];
                nw->piv_costs[0] = 0u;
                uint64_t cur1_0 = delta0[0] ^ p_rows[0][0];
                uint64_t cur1_1 = delta0[1] ^ p_rows[0][1];
                uint64_t cur1_2 = delta0[2] ^ p_rows[0][2];
                tile64[3] = cur1_0;
                tile64[4] = cur1_1;
                tile64[5] = cur1_2;
                nw->piv_costs[1] = piv_mag[0];
                tile_cnt = 2u;
                for (uint32_t i = 1u; i < kK; ++i) {
                    cur1_0 ^= p_adj[i][0];
                    cur1_1 ^= p_adj[i][1];
                    cur1_2 ^= p_adj[i][2];
                    uint64_t *dst = tile64 + static_cast<size_t>(tile_cnt) * kPWords;
                    dst[0] = cur1_0;
                    dst[1] = cur1_1;
                    dst[2] = cur1_2;
                    nw->piv_costs[tile_cnt] = piv_mag[i];
                    if (++tile_cnt == 64u) {
                        flush_qr_tile(64u);
                        tile_cnt = 0u;
                    }
                }

                // w = 2 (72 * 71 / 2 = 2,556 proposals via reflected Gray transitions)
                uint64_t d0 = delta0[0] ^ p_rows[0][0] ^ p_rows[1][0];
                uint64_t d1 = delta0[1] ^ p_rows[0][1] ^ p_rows[1][1];
                uint64_t d2 = delta0[2] ^ p_rows[0][2] ^ p_rows[1][2];
                for (uint32_t i = 1u; i < kK; ++i) {
                    if (i > 1u) {
                        d0 ^= p_rows[0][0] ^ p_rows[i][0];
                        d1 ^= p_rows[0][1] ^ p_rows[i][1];
                        d2 ^= p_rows[0][2] ^ p_rows[i][2];
                    }
                    const uint32_t ci = piv_mag[i];
                    {
                        uint64_t *dst = tile64 + static_cast<size_t>(tile_cnt) * kPWords;
                        dst[0] = d0;
                        dst[1] = d1;
                        dst[2] = d2;
                        nw->piv_costs[tile_cnt] = ci + piv_mag[i - 1u];
                        if (++tile_cnt == 64u) {
                            flush_qr_tile(64u);
                            tile_cnt = 0u;
                        }
                    }
                    for (uint32_t j = i - 1u; j > 0u; ) {
                        --j;
                        const uint64_t *adj = p_adj[j + 1u];
                        d0 ^= adj[0];
                        d1 ^= adj[1];
                        d2 ^= adj[2];
                        uint64_t *dst = tile64 + static_cast<size_t>(tile_cnt) * kPWords;
                        dst[0] = d0;
                        dst[1] = d1;
                        dst[2] = d2;
                        nw->piv_costs[tile_cnt] = ci + piv_mag[j];
                        if (++tile_cnt == 64u) {
                            flush_qr_tile(64u);
                            tile_cnt = 0u;
                        }
                    }
                }
                flush_qr_tile(tile_cnt);

                uint32_t best_meta = 0u;
                uint64_t v_limbs[2] = { h_piv_limbs[0], h_piv_limbs[1] };
                if (best_prop_idx >= 1u && best_prop_idx <= kK) {
                    const uint32_t pi = best_prop_idx - 1u;
                    best_meta = 1u | (pi << 8u);
                    v_limbs[pi >> 6u] ^= (uint64_t{1} << (pi & 63u));
                } else if (best_prop_idx > kK) {
                    uint32_t rem = best_prop_idx - (1u + kK);
                    uint32_t i = 1u;
                    while (rem >= i) {
                        rem -= i;
                        ++i;
                    }
                    const uint32_t j = i - 1u - rem;
                    best_meta = 2u | (i << 8u) | (j << 16u);
                    v_limbs[i >> 6u] ^= (uint64_t{1} << (i & 63u));
                    v_limbs[j >> 6u] ^= (uint64_t{1} << (j & 63u));
                }
                uint64_t u_limbs[bobcat::osd::kOsdMaxLimbs]{};
                osd_k->encode_uG(v_limbs, kK, u_mat, 2u, u_limbs);
                for (uint32_t B = 0u; B < 9u; ++B) {
                    const uint8_t raw = static_cast<uint8_t>((u_limbs[B >> 3u] >> ((B & 7u) * 8u)) & 0xFFu);
                    out_msg9[B] = qr_bitrev8(raw);
                }
                *out_best_cost = best_cost;
                *out_best_meta = best_meta;
                *out_scored = total_scored;
            };

            alignas(64) bobcat::osd::OsdNibbleWorkspace qr_nw_auto{};
            alignas(64) bobcat::osd::OsdNibbleWorkspace qr_nw_scal{};
            uint8_t out_qr1h_auto[9]{}, out_qr1h_scal[9]{};
            uint32_t qr_cost_auto = 0u, qr_cost_scal = 0u;
            uint32_t qr_meta_auto = 0u, qr_meta_scal = 0u;
            uint32_t qr_scored_auto = 0u, qr_scored_scal = 0u;

            run_qr1h_osd2_kernel(ok_auto, &qr_nw_auto, l_qr1h, out_qr1h_auto,
                                 &qr_cost_auto, &qr_meta_auto, &qr_scored_auto);
            run_qr1h_osd2_kernel(ok_scal, &qr_nw_scal, l_qr1h, out_qr1h_scal,
                                 &qr_cost_scal, &qr_meta_scal, &qr_scored_scal);
            BENCH_CHECK(qr_scored_auto == 2629u && qr_scored_scal == 2629u);
            BENCH_CHECK(qr_cost_auto > 0u && qr_cost_auto < UINT32_MAX && qr_cost_auto == qr_cost_scal);
            BENCH_CHECK((qr_meta_auto & 0xFFu) == 2u && qr_meta_auto == qr_meta_scal);
            BENCH_CHECK(std::memcmp(out_qr1h_auto, m_qr1h, 9u) == 0);
            BENCH_CHECK(std::memcmp(out_qr1h_scal, m_qr1h, 9u) == 0);
            {
                const uint8_t *ws_bytes = reinterpret_cast<const uint8_t *>(&qr_nw_auto);
                size_t nz_ws = 0u;
                for (size_t bi = 0u; bi < sizeof(qr_nw_auto); ++bi) {
                    nz_ws += (ws_bytes[bi] != 0u) ? 1u : 0u;
                }
                BENCH_CHECK(nz_ws > 512u);
            }

            run_latency_cell(cfg, latency_rows, "K_osd_qr1h_ord2", "L_k_osd_qr1h_o2",
                             "bobcat", "Auto", active_auto_name, "K", "k_qr1h_208_72_osd2", 1u,
                             208u, 9u, reps, 80u * scale,
                             l_qr1h, sizeof(l_qr1h), out_qr1h_auto, sizeof(out_qr1h_auto), true, [&]() {
                run_qr1h_osd2_kernel(ok_auto, &qr_nw_auto, l_qr1h, out_qr1h_auto,
                                     &qr_cost_auto, &qr_meta_auto, &qr_scored_auto);
                BENCH_CHECK(qr_cost_auto > 0u && out_qr1h_auto[0] == m_qr1h[0]);
            });
            run_latency_cell(cfg, latency_rows, "K_osd_qr1h_ord2", "L_k_osd_qr1h_o2",
                             "ref_osd_qr1h_scalar", "Scalar", "Scalar", "K", "k_qr1h_208_72_osd2", 1u,
                             208u, 9u, reps, 6u * scale,
                             l_qr1h, sizeof(l_qr1h), out_qr1h_scal, sizeof(out_qr1h_scal), true, [&]() {
                run_qr1h_osd2_kernel(ok_scal, &qr_nw_scal, l_qr1h, out_qr1h_scal,
                                     &qr_cost_scal, &qr_meta_scal, &qr_scored_scal);
                BENCH_CHECK(qr_cost_scal == qr_cost_auto && out_qr1h_scal[0] == m_qr1h[0]);
            });
        }
    }

    // 1.4 M3-A: LDPC_HF (FT8 BP-25, FT8 OSD-2, CCSDS TC128 OSD-3, FreeDV DATAC0 OSD-2)
    {
        bobcat_verify_policy_t pol_ft8_bp{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_ft8_bp) == BOBCAT_OK);
        pol_ft8_bp.odds_bits = 6u;
        pol_ft8_bp.looks = 2u;
        (void)bind_cal_cell(bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 0u, 0u), pol_ft8_bp);
        bobcat_verify_policy_t pol_ft8_o2 = pol_ft8_bp;
        (void)bind_cal_cell(bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 2u, 0u), pol_ft8_o2);
        bobcat_verify_policy_t pol_tc = pol_ft8_bp;
        (void)bind_cal_cell(bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_TC128, 25u, 3u, 0u), pol_tc);
        bobcat_verify_policy_t pol_dc0 = pol_ft8_bp;
        (void)bind_cal_cell(bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_DATAC0, 25u, 2u, 0u), pol_dc0);
        alignas(64) int16_t ref64[64];
        for (int i = 0; i < 64; ++i) ref64[i] = 1536;
        bobcat_soft_result_t rep{};

        bobcat_ldpc_hf_params_t p_ft8_bp{
            BOBCAT_LDPC_FT8, 25u, 0u, 0u };
        bobcat_ldpc_hf_params_t p_ft8_o2 = p_ft8_bp;
        p_ft8_o2.order = 2u;
        size_t wldpc = 0u;
        BENCH_CHECK(bobcat_ldpc_hf_workspace_bytes(&p_ft8_o2, &wldpc) == BOBCAT_OK);

        const uint8_t m_ft8[10] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0, 0x55, 0x20 };
        uint8_t c_ft8[22]{};
        BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p_ft8_bp, { m_ft8, 10u }, ws.rw(wldpc),
                                          { c_ft8, 22u }) == BOBCAT_OK);
        alignas(64) int16_t l_ft8_clean[174], l_ft8_deep[174];
        encode_bits_to_q8_llrs(c_ft8, 174u, 900, l_ft8_clean);
        for (uint32_t e = 0u; e < 10u; ++e) {
            const uint32_t idx = (e * 17u + 3u) % 174u;
            l_ft8_clean[idx] = (l_ft8_clean[idx] > 0) ? -80 : 80;
        }
        encode_bits_to_q8_llrs(c_ft8, 174u, 900, l_ft8_deep);
        for (uint32_t e = 0u; e < 25u; ++e) {
            const uint32_t idx = (e * 7u + 3u) % 174u;
            l_ft8_deep[idx] = (l_ft8_deep[idx] > 0) ? -220 : 220;
        }
        alignas(64) int16_t l_ft8_multi[174];
        {
            SplitMix64 rng_ft8(0xF78B0010ULL);
            for (uint32_t i = 0u; i < 174u; ++i) {
                int32_t noise = 0;
                const uint64_t r0 = rng_ft8.next();
                const uint64_t r1 = rng_ft8.next();
                for (uint32_t k = 0u; k < 6u; ++k) {
                    noise += static_cast<int32_t>((r0 >> (k * 10u)) & 255u) - 128;
                    noise += static_cast<int32_t>((r1 >> (k * 10u)) & 255u) - 128;
                }
                const int32_t sig = (get_bit_msb(c_ft8, i) == 0u) ? 1472 : -1472;
                const int32_t q = std::clamp(sig + noise * 4, -4096, 4096);
                l_ft8_multi[i] = static_cast<int16_t>(q);
            }
        }
        bobcat_rx_t rx_ft8_bp{ &pol_ft8_bp, { l_ft8_clean, 174u, 16u }, { ref64, 64u, 16u } };
        bobcat_rx_t rx_ft8_multi{ &pol_ft8_bp, { l_ft8_multi, 174u, 16u }, { ref64, 64u, 16u } };
        bobcat_rx_t rx_ft8_o2{ &pol_ft8_o2, { l_ft8_deep, 174u, 16u }, { ref64, 64u, 16u } };
        uint8_t o_ft8[10]{}, o_ft8_ref[22]{};

        RefFloatTannerBp ref_ft8_bp;
        auto ft8_cw174_equal = [&](const uint8_t *got22) noexcept -> bool {
            return std::memcmp(got22, c_ft8, 21u) == 0 &&
                   ((got22[21] ^ c_ft8[21]) & 0xFCu) == 0u;
        };
        {
            bool ref_clean_ok = false;
            const uint32_t ref_clean_sw = ref_ft8_bp.decode_bp(l_ft8_clean, 25u, o_ft8_ref, &ref_clean_ok);
            BENCH_CHECK(ref_clean_ok && ref_clean_sw >= 1u && ref_clean_sw <= 25u && ft8_cw174_equal(o_ft8_ref));
        }

        run_latency_cell(cfg, latency_rows, "A_ldpc_ft8_bp25", "L_ldpc_ft8_bp",
                         "bobcat", "Auto", active_auto_name, "A", "ldpc_ft8_bp25", 1u,
                         174u, 10u, reps, 80u * scale,
                         l_ft8_clean, sizeof(l_ft8_clean), o_ft8, sizeof(o_ft8), true, [&]() {
            BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx_auto, &p_ft8_bp, &rx_ft8_bp, ws.rw(wldpc),
                                              { o_ft8, 10u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });
        run_latency_cell(cfg, latency_rows, "A_ldpc_ft8_bp25", "L_ldpc_ft8_bp",
                         "ref_ft8_bp25_float", "Scalar", "Scalar", "A", "ldpc_ft8_bp25", 1u,
                         174u, 22u, reps, 6u * scale,
                         l_ft8_clean, sizeof(l_ft8_clean), o_ft8_ref, sizeof(o_ft8_ref), true, [&]() {
            bool ok_ref = false;
            (void)ref_ft8_bp.decode_bp(l_ft8_clean, 25u, o_ft8_ref, &ok_ref);
            BENCH_CHECK(ok_ref);
        });

        if (!cfg.baseline_fixture_mode) {
            uint8_t o_chk[10]{};
            bobcat_soft_result_t r_chk{};
            const bobcat_status_t st_multi = bobcat_ldpc_hf_decode(
                &ctx_auto, &p_ft8_bp, &rx_ft8_multi, ws.rw(wldpc), { o_chk, 10u }, &r_chk);
            BENCH_CHECK(st_multi == BOBCAT_OK &&
                        r_chk.verify.accepted == 1u &&
                        r_chk.iterations >= 2u &&
                        r_chk.iterations <= 25u &&
                        std::memcmp(o_chk, m_ft8, 10u) == 0);
            bool ref_multi_ok = false;
            const uint32_t ref_multi_sw = ref_ft8_bp.decode_bp(l_ft8_multi, 25u, o_ft8_ref, &ref_multi_ok);
            BENCH_CHECK(ref_multi_ok &&
                        ref_multi_sw >= 2u &&
                        ref_multi_sw <= 25u &&
                        ft8_cw174_equal(o_ft8_ref));

            run_latency_cell(cfg, latency_rows, "A_ldpc_ft8_bp25_multi", "L_ldpc_ft8_bp_multi",
                             "bobcat", "Auto", active_auto_name, "A", "ldpc_ft8_bp25_multi", 1u,
                             174u, 10u, reps, 50u * scale,
                             l_ft8_multi, sizeof(l_ft8_multi), o_ft8, sizeof(o_ft8), true, [&]() {
                BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx_auto, &p_ft8_bp, &rx_ft8_multi, ws.rw(wldpc),
                                                  { o_ft8, 10u }, &rep) == BOBCAT_OK &&
                            rep.verify.accepted == 1u &&
                            rep.iterations >= 2u);
            }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });
            run_latency_cell(cfg, latency_rows, "A_ldpc_ft8_bp25_multi", "L_ldpc_ft8_bp_multi",
                             "ref_ft8_bp25_float", "Scalar", "Scalar", "A", "ldpc_ft8_bp25_multi", 1u,
                             174u, 22u, reps, 6u * scale,
                             l_ft8_multi, sizeof(l_ft8_multi), o_ft8_ref, sizeof(o_ft8_ref), true, [&]() {
                bool ok_ref = false;
                const uint32_t sw = ref_ft8_bp.decode_bp(l_ft8_multi, 25u, o_ft8_ref, &ok_ref);
                BENCH_CHECK(ok_ref && sw >= 2u);
            });
        }

        run_latency_cell(cfg, latency_rows, "A_ldpc_ft8_osd2", "L_ldpc_ft8_o2",
                         "bobcat", "Auto", active_auto_name, "A", "ldpc_ft8_osd2", 1u,
                         174u, 10u, reps, 30u * scale,
                         l_ft8_deep, sizeof(l_ft8_deep), o_ft8, sizeof(o_ft8), true, [&]() {
            BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx_auto, &p_ft8_o2, &rx_ft8_o2, ws.rw(wldpc),
                                              { o_ft8, 10u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });

        bobcat_ldpc_hf_params_t p_tc128{
            BOBCAT_LDPC_TC128, 25u, 3u, 0u };
        const uint8_t m_tc[8] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0x20, 0x26 };
        uint8_t c_tc[16]{}, o_tc[8]{};
        BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p_tc128, { m_tc, 8u }, ws.rw(wldpc),
                                          { c_tc, 16u }) == BOBCAT_OK);
        alignas(64) int16_t l_tc[128];
        encode_bits_to_q8_llrs(c_tc, 128u, 1400, l_tc);
        for (uint32_t e = 0u; e < 10u; ++e) l_tc[(e * 13u + 1u) % 128u] = -80;
        bobcat_rx_t rx_tc{ &pol_tc, { l_tc, 128u, 16u }, { ref64, 64u, 16u } };
        run_latency_cell(cfg, latency_rows, "A_ldpc_tc128_osd3", "L_ldpc_tc128",
                         "bobcat", "Auto", active_auto_name, "A", "ldpc_tc128_osd3", 1u,
                         128u, 8u, reps, 12u * scale,
                         l_tc, sizeof(l_tc), o_tc, sizeof(o_tc), true, [&]() {
            BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx_auto, &p_tc128, &rx_tc, ws.rw(wldpc),
                                              { o_tc, 8u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });

        bobcat_ldpc_hf_params_t p_dc0{
            BOBCAT_LDPC_DATAC0, 25u, 2u, 0u };
        uint8_t m_dc0[14], c_dc0[32]{}, o_dc0[14]{};
        for (uint32_t i = 0u; i < 14u; ++i) m_dc0[i] = static_cast<uint8_t>(i);
        BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p_dc0, { m_dc0, 14u }, ws.rw(wldpc),
                                          { c_dc0, 32u }) == BOBCAT_OK);
        alignas(64) int16_t l_dc0[256];
        encode_bits_to_q8_llrs(c_dc0, 256u, 1500, l_dc0);
        for (uint32_t e = 0u; e < 8u; ++e) l_dc0[(e * 29u + 5u) % 256u] = -90;
        bobcat_rx_t rx_dc0{ &pol_dc0, { l_dc0, 256u, 16u }, { ref64, 64u, 16u } };
        run_latency_cell(cfg, latency_rows, "A_ldpc_datac0_osd2", "L_ldpc_datac0",
                         "bobcat", "Auto", active_auto_name, "A", "ldpc_datac0_osd2", 1u,
                         256u, 14u, reps, 20u * scale,
                         l_dc0, sizeof(l_dc0), o_dc0, sizeof(o_dc0), true, [&]() {
            BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx_auto, &p_dc0, &rx_dc0, ws.rw(wldpc),
                                              { o_dc0, 14u }, &rep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });
    }

    // 1.5 Forward-Compatible M3-B Latency Cells (Auto-Enabled When M3-B Merges!)
    if (m3b.vara_hf) {
        bobcat_qrn_params_t qp{
            16u, 32u, 9u, 4096u, 65536u };
        alignas(64) int16_t res_q12[16 * 9], mat_q12[16 * 32], llr_q8[16 * 32]{}, llr_ref[16 * 32]{};
        alignas(64) uint32_t var_q24[16]{}, var_ref[16]{};
        for (int i = 0; i < 16 * 9; ++i) res_q12[i] = static_cast<int16_t>((i * 37) % 240 - 120);
        for (int i = 0; i < 16 * 32; ++i) mat_q12[i] = (i & 1) ? -3900 : 3900;

        run_latency_cell(cfg, latency_rows, "A_vara_qrn_16x32", "L_vara_qrn",
                         "bobcat", "Auto", active_auto_name, "A", "vara_qrn_16x32", 1u,
                         512u * 16u, sizeof(llr_q8), reps, 300u * scale,
                         mat_q12, sizeof(mat_q12), llr_q8, sizeof(llr_q8), true, [&]() {
            BENCH_CHECK(bobcat_vara_hf_qrn(&ctx_auto, &qp, { res_q12, sizeof(res_q12) },
                                           { mat_q12, sizeof(mat_q12) },
                                           { var_q24, sizeof(var_q24) },
                                           { llr_q8, sizeof(llr_q8) }) == BOBCAT_OK);
        }, [&]() {
            Sha256 eh;
            eh.update(res_q12, sizeof(res_q12));
            eh.update(mat_q12, sizeof(mat_q12));
            eh.update(var_q24, sizeof(var_q24));
            eh.update(llr_q8, sizeof(llr_q8));
            return eh.hex();
        }, [&]() { return sha256_bytes_hex(res_q12, sizeof(res_q12)); });
        run_latency_cell(cfg, latency_rows, "A_vara_qrn_16x32", "L_vara_qrn",
                         "ref_qrn_scalar", "Scalar", "Scalar", "A", "vara_qrn_16x32", 1u,
                         512u * 16u, sizeof(llr_ref), reps, 80u * scale,
                         mat_q12, sizeof(mat_q12), llr_ref, sizeof(llr_ref), true, [&]() {
            ref_qrn_scalar(16u, 32u, 9u, 4096u, 65536u, res_q12, mat_q12, var_ref, llr_ref);
        }, [&]() {
            Sha256 eh;
            eh.update(res_q12, sizeof(res_q12));
            eh.update(mat_q12, sizeof(mat_q12));
            eh.update(var_ref, sizeof(var_ref));
            eh.update(llr_ref, sizeof(llr_ref));
            return eh.hex();
        }, [&]() { return sha256_bytes_hex(res_q12, sizeof(res_q12)); });
        BENCH_CHECK(std::memcmp(var_q24, var_ref, sizeof(var_q24)) == 0);
        BENCH_CHECK(std::memcmp(llr_q8, llr_ref, sizeof(llr_q8)) == 0);

        bobcat_vara_hf_params_t vp{
            512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1234u, 1u };
        size_t vws = 0u, vst_bytes = 0u;
        BENCH_CHECK(bobcat_vara_hf_workspace_bytes(&vp, &vws) == BOBCAT_OK);
        BENCH_CHECK(bobcat_vara_hf_state_bytes(&vp, &vst_bytes) == BOBCAT_OK);
        AlignedWorkspace st_mem(vst_bytes);
        uint8_t payload54[54], tx_rv0[128]{}, tx_rv1[80]{}, dec54[54]{};
        for (uint32_t i = 0u; i < 54u; ++i) payload54[i] = static_cast<uint8_t>(i * 9u + 1u);
        bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, 1u, 512u, BOBCAT_RATE_1_2 };
        bobcat_round_t r1{ BOBCAT_HF_DATA, 1u, 0u, 0x1234u, 1u, 512u, BOBCAT_RATE_1_2 };
        BENCH_CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp, &r0, { payload54, 54u }, ws.rw(vws),
                                          { tx_rv0, 128u }) == BOBCAT_OK);
        BENCH_CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp, &r1, { payload54, 54u }, ws.rw(vws),
                                          { tx_rv1, 80u }) == BOBCAT_OK);
        std::vector<int16_t> llr_rv0(1024u), llr_rv1(640u), ref128(128u, 3000);
        encode_bits_to_q8_llrs(tx_rv0, 1024u, 2800, llr_rv0.data());
        for (uint32_t e = 0u; e < 8u; ++e) {
            llr_rv0[e * 127u] = static_cast<int16_t>(-llr_rv0[e * 127u] / 2);
        }
        encode_bits_to_q8_llrs(tx_rv1, 640u, 2800, llr_rv1.data());
        bobcat_verify_policy_t vpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&vpol) == BOBCAT_OK);
        vpol.fa_bits = 24u;
        vpol.odds_bits = 20u;
        vpol.looks = 16u;
        (void)bind_cal_cell(bobcat::verify::make_vara_hf_bulk_cell_tag(512u, BOBCAT_RATE_1_2, 17u, 2u), vpol);
        bobcat_rx_t rx0{ &vpol, { llr_rv0.data(), 1024u, 16u }, { ref128.data(), 128u, 16u } };
        bobcat_rx_t rx1{ &vpol, { llr_rv1.data(), 640u, 16u }, { ref128.data(), 128u, 16u } };
        bobcat_soft_result_t vrep{};
        bobcat_vara_state_t *st = nullptr;
        BENCH_CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, st_mem.rw(vst_bytes), &st) == BOBCAT_OK);
        BENCH_CHECK(bobcat_vara_hf_combine(&ctx_auto, st, &r0, &rx0, ws.rw(vws)) == BOBCAT_OK);
        BENCH_CHECK(bobcat_vara_hf_combine(&ctx_auto, st, &r1, &rx1, ws.rw(vws)) == BOBCAT_OK);
        BENCH_CHECK(bobcat_vara_hf_decode(&ctx_auto, st, ws.rw(vws), { dec54, 54u }, &vrep) == BOBCAT_OK);
        BENCH_CHECK(vrep.verify.accepted && std::memcmp(dec54, payload54, 54u) == 0);
        run_latency_cell(cfg, latency_rows, "A_vara_ir_k512_2rv", "L_vara_ir512",
                         "bobcat", "Auto", active_auto_name, "A", "vara_ir_k512_2rv", 1u,
                         1664u, 54u, reps, 20u * scale,
                         llr_rv0.data(), 2048u, dec54, sizeof(dec54), true, [&]() {
            bobcat_vara_state_t *s = nullptr;
            BENCH_CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, st_mem.rw(vst_bytes), &s) == BOBCAT_OK);
            BENCH_CHECK(bobcat_vara_hf_combine(&ctx_auto, s, &r0, &rx0, ws.rw(vws)) == BOBCAT_OK);
            BENCH_CHECK(bobcat_vara_hf_combine(&ctx_auto, s, &r1, &rx1, ws.rw(vws)) == BOBCAT_OK);
            BENCH_CHECK(bobcat_vara_hf_decode(&ctx_auto, s, ws.rw(vws), { dec54, 54u }, &vrep) == BOBCAT_OK);
        }, [&]() {
            BENCH_CHECK(vrep.verify.accepted && std::memcmp(dec54, payload54, 54u) == 0);
            Sha256 eh;
            eh.update(llr_rv0.data(), llr_rv0.size() * sizeof(int16_t));
            eh.update(llr_rv1.data(), llr_rv1.size() * sizeof(int16_t));
            eh.update(ref128.data(), ref128.size() * sizeof(int16_t));
            eh.update(dec54, sizeof(dec54));
            return eh.hex();
        }, [&]() {
            Sha256 eh;
            eh.update(llr_rv1.data(), llr_rv1.size() * sizeof(int16_t));
            eh.update(ref128.data(), ref128.size() * sizeof(int16_t));
            return eh.hex();
        });
    }

    if (m3b.ble) {
        bobcat_ble_params_t bp{
            2u, 128u, 0x8E89BED6u, 0x555555u, 38u, 8u
        };
        size_t bws = 0u;
        BENCH_CHECK(bobcat_ble_workspace_bytes(&bp, &bws) == BOBCAT_OK);
        uint8_t pdu16[16] = { 0x42, 14, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 1, 2, 3, 4, 5, 6, 7, 8 };
        uint8_t chips76[76]{}, out16[16]{};
        BENCH_CHECK(bobcat_ble_encode(&ctx_auto, &bp, { pdu16, 16u }, ws.rw(bws), { chips76, 76u }) == BOBCAT_OK);
        std::vector<int16_t> bllrs(606u), ref64(64u, 2600);
        encode_bits_to_q8_llrs(chips76, 606u, 2600, bllrs.data());
        bobcat_verify_policy_t bpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&bpol) == BOBCAT_OK);
        bpol.odds_bits = 6u;
        bobcat_rx_t brx{ &bpol, { bllrs.data(), 606u, 16u }, { ref64.data(), 64u, 16u } };
        bobcat_soft_result_t brep{};
        BENCH_CHECK(bobcat_ble_decode(&ctx_auto, &bp, &brx, ws.rw(bws), { out16, 16u }, &brep) == BOBCAT_OK);
        BENCH_CHECK(brep.verify.accepted && std::memcmp(out16, pdu16, 16u) == 0);
        run_latency_cell(cfg, latency_rows, "A_ble_s2_128_l8", "L_ble_s2",
                         "bobcat", "Auto", active_auto_name, "A", "ble_s2_128_l8", 1u,
                         606u, 16u, reps, 40u * scale,
                         bllrs.data(), bllrs.size() * 2u, out16, sizeof(out16), true, [&]() {
            BENCH_CHECK(bobcat_ble_decode(&ctx_auto, &bp, &brx, ws.rw(bws),
                                          { out16, 16u }, &brep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64.data(), ref64.size() * sizeof(int16_t)); });
    }

    if (m3b.rfid) {
        bobcat_rfid_params_t rp{};
        rp.profile = BOBCAT_RFID_EPC;
        rp.line = { BOBCAT_FM0, 128u, 1u, 16u, 0u, 0u };
        size_t rws = 0u;
        BENCH_CHECK(bobcat_rfid_workspace_bytes(&rp, &rws) == BOBCAT_OK);
        const uint8_t epc12[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        uint8_t pcepc14[14]{}, frame16[16]{}, out14[14]{};
        alignas(64) int16_t fm0_256[256], ref64[64];
        for (int i = 0; i < 64; ++i) ref64[i] = 2600;
        build_rfid_epc_bits_and_fm0_llrs(epc12, 2600, pcepc14, frame16, fm0_256);
        bobcat_verify_policy_t rpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&rpol) == BOBCAT_OK);
        rpol.odds_bits = 6u;
        bobcat_rx_t rrx{ &rpol, { fm0_256, 256u, 16u }, { ref64, 64u, 16u } };
        bobcat_soft_result_t rrep{};
        BENCH_CHECK(bobcat_rfid_decode(&ctx_auto, &rp, &rrx, ws.rw(rws), { out14, 14u }, &rrep) == BOBCAT_OK);
        BENCH_CHECK(rrep.verify.accepted && std::memcmp(out14, pcepc14, 14u) == 0);
        run_latency_cell(cfg, latency_rows, "A_rfid_epc_fm0_l16", "L_rfid_epc",
                         "bobcat", "Auto", active_auto_name, "A", "rfid_epc_fm0_l16", 1u,
                         256u, 14u, reps, 40u * scale,
                         fm0_256, sizeof(fm0_256), out14, sizeof(out14), true, [&]() {
            BENCH_CHECK(bobcat_rfid_decode(&ctx_auto, &rp, &rrx, ws.rw(rws),
                                           { out14, 14u }, &rrep) == BOBCAT_OK);
        }, {}, [&]() { return sha256_bytes_hex(ref64, sizeof(ref64)); });
    }

    if (m3b.adsb) {
        bobcat_context_t ctx_adsb{};
        BENCH_CHECK(bobcat_context_init(&ctx_adsb, BOBCAT_ISA_AUTO,
                                        BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        bobcat_adsb_params_t ap{
            BOBCAT_EXPERIMENTAL_ADSB,
            0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
        size_t aws = 0u;
        BENCH_CHECK(bobcat_adsb_workspace_bytes(&ap, &aws) == BOBCAT_OK);
        uint8_t df17[14] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0x12u, 0x34u, 0x56u, 0x78u, 0x9Au, 0xBCu, 0, 0, 0 };
        append_adsb_crc24(df17);
        alignas(64) int16_t allrs[112], sums[112], pre16[16];
        for (uint32_t i = 0u; i < 112u; ++i) {
            allrs[i] = (get_bit_msb(df17, i) == 0u) ? 3200 : -3200;
            sums[i] = 4096;
        }
        allrs[19] = -120; allrs[47] = -120;
        for (int i = 0; i < 16; ++i) pre16[i] = 3200;
        bobcat_verify_policy_t apol{};
        BENCH_CHECK(bobcat_verify_policy_init(&apol) == BOBCAT_OK);
        apol.fa_bits = 24u;
        apol.odds_bits = 10u;
        bobcat_rx_t arx{ &apol, { allrs, 112u, 16u }, { pre16, 16u, 16u } };
        uint8_t aout[14]{};
        bobcat_soft_result_t arep{};
        BENCH_CHECK(bobcat_adsb_decode(&ctx_adsb, &ap, &arx, { sums, sizeof(sums) }, ws.rw(aws),
                                       { aout, 14u }, &arep) == BOBCAT_OK);
        BENCH_CHECK(arep.verify.accepted && arep.corrected == 2u && std::memcmp(aout, df17, 14u) == 0);
        run_latency_cell(cfg, latency_rows, "A_adsb_df17_repair", "L_adsb_df17",
                         "bobcat", "Auto", active_auto_name, "A", "adsb_df17_112", 1u,
                         112u, 14u, reps, 60u * scale,
                         allrs, sizeof(allrs), aout, sizeof(aout), true, [&]() {
            BENCH_CHECK(bobcat_adsb_decode(&ctx_adsb, &ap, &arx, { sums, sizeof(sums) },
                                           ws.rw(aws), { aout, 14u }, &arep) == BOBCAT_OK);
        }, [&]() {
            BENCH_CHECK(arep.verify.accepted && std::memcmp(aout, df17, 14u) == 0);
            Sha256 eh;
            eh.update(allrs, sizeof(allrs));
            eh.update(sums, sizeof(sums));
            eh.update(pre16, sizeof(pre16));
            eh.update(aout, sizeof(aout));
            return eh.hex();
        }, [&]() {
            Sha256 eh;
            eh.update(sums, sizeof(sums));
            eh.update(pre16, sizeof(pre16));
            return eh.hex();
        });
    }

    // ========================================================================
    // Section 2: Paired Seeded AWGN Sensitivity Sweeps @ FER = 0.01 (quality.csv)
    // ========================================================================
    std::printf("[2/5] Running paired AWGN sensitivity sweeps (@ FER = 0.01)...\n");
    {
        const uint32_t frames_per_pt = cfg.smoke ? 450u : 4500u;

        const double fixed3db_ref_esn0 = std::pow(10.0, 3.0 / 10.0);
        const double fixed3db_ref_sigma = std::sqrt(1.0 / (2.0 * fixed3db_ref_esn0));
        const double fixed3db_ref_mult_q8 = (2.0 / (fixed3db_ref_sigma * fixed3db_ref_sigma)) / std::log(2.0) * 256.0;

        auto gen_q8_channel = [&](SplitMix64 &rng,
                                  const uint8_t *tx_packed,
                                  uint32_t n_tx,
                                  double rate,
                                  int32_t snr_cdb,
                                  int16_t *out_llrs,
                                  int16_t *out_ref128) {
            const double ebn0_db = static_cast<double>(snr_cdb) / 100.0;
            const double esn0 = std::pow(10.0, ebn0_db / 10.0) * rate;
            const double sigma = std::sqrt(1.0 / (2.0 * esn0));
            const double mult_q8 = (2.0 / (sigma * sigma)) / std::log(2.0) * 256.0;
            const double r_sigma = cfg.baseline_fixture_mode ? fixed3db_ref_sigma : sigma;
            const double r_mult_q8 = cfg.baseline_fixture_mode ? fixed3db_ref_mult_q8 : mult_q8;
            for (uint32_t i = 0u; i < n_tx; ++i) {
                const double x = (get_bit_msb(tx_packed, i) == 0u) ? 1.0 : -1.0;
                const double y = x + sigma * rng.normal01();
                int32_t q = static_cast<int32_t>(std::nearbyint(y * mult_q8));
                if (q > 4096) q = 4096;
                if (q < -4096) q = -4096;
                out_llrs[i] = static_cast<int16_t>(q);
            }
            for (uint32_t i = 0u; i < 128u; ++i) {
                const double y = 1.0 + r_sigma * rng.normal01();
                int32_t q = static_cast<int32_t>(std::nearbyint(y * r_mult_q8));
                if (q > 4096) q = 4096;
                if (q < -4096) q = -4096;
                out_ref128[i] = static_cast<int16_t>(q);
            }
        };

        struct QualityPairSpec {
            std::string pair;
            std::string ref_impl;
            int32_t snr_min_cdb;
            int32_t snr_max_cdb;
            int32_t snr_step_cdb;
            uint32_t n_tx;
            double rate;
            std::function<void(SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha,
                               int &st_bobcat, int &st_ref)> run_frame;
        };

        auto check_noisy_status = [](const char *pair_name, bobcat_status_t st) {
            if (st != BOBCAT_OK &&
                st != BOBCAT_ERR_REJECTED_UNVERIFIED &&
                st != BOBCAT_ERR_UNCORRECTABLE &&
                st != BOBCAT_ERR_NEED_MORE) {
                std::fprintf(stderr, "FATAL: Step 2 %s failed with configuration/API status %d\n",
                             pair_name, static_cast<int>(st));
                std::exit(1);
            }
        };

        auto bsc_hard_llr_q8 = [](double rate, int32_t snr_cdb) -> int16_t {
            const double ebn0_db = static_cast<double>(snr_cdb) / 100.0;
            const double esn0 = std::pow(10.0, ebn0_db / 10.0) * rate;
            const double sigma = std::sqrt(1.0 / (2.0 * esn0));
            const double p = std::clamp(0.5 * std::erfc(1.0 / (sigma * std::sqrt(2.0))), 1e-12, 0.499999);
            const int32_t q = static_cast<int32_t>(std::nearbyint(std::log2((1.0 - p) / p) * 256.0));
            return static_cast<int16_t>(std::clamp(q, 64, 4096));
        };

        bobcat_verify_policy_t pol_q1{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_q1) == BOBCAT_OK);
        pol_q1.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_q1.odds_bits = 4u;
        pol_q1.looks = 1u;

        bobcat_verify_policy_t pol_q2 = pol_q1;
        pol_q2.looks = 2u;

        const auto spec_q_rs44 =
            bobcat::verify::make_rs1b_cell_tag(44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE);
        const auto spec_q_qr1h = bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_QR1H, 208u, 72u, 2u);
        const auto spec_q_ebch3 = bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 3u);
        auto make_quality_cell_policy = [&](const bobcat::verify::DecoderCellSpec &spec,
                                           double code_rate,
                                           int32_t ebn0_cdb) noexcept -> bobcat_verify_policy_t {
            const double esn0 = std::pow(10.0, static_cast<double>(ebn0_cdb) / 1000.0) * code_rate;
            const double q20_f = std::clamp(std::floor(esn0 * 1048576.0), 1.0, 4294967295.0);
            const uint32_t true_es_n0_q20 = static_cast<uint32_t>(q20_f);
            bobcat_verify_policy_t p = pol_q1;
            bobcat::verify::set_policy_es_n0_q20(&p, true_es_n0_q20);
            bobcat_verify_policy_t probe = p;
            probe.tail_mode = BOBCAT_TAIL_CELL;
            const auto *rec = bobcat::verify::find_calibrated_cell_record(spec, probe);
            BENCH_CHECK(rec != nullptr);
            if (true_es_n0_q20 >= rec->min_es_n0_q20) {
                p.tail_mode = BOBCAT_TAIL_CELL;
                p.calibration_id = rec->calibration_id;
            } else {
                p.tail_mode = BOBCAT_TAIL_ANALYTIC;
                p.calibration_id = 0u;
            }
            return p;
        };

        RefRs256 ref_rs_qr1h(0x11Du, 0u, 1u, 26u, 9u);
        RefRs256 ref_rs_qr44(0x11Du, 0u, 1u, 44u, 28u);

        auto hash_rx_inputs = [&](Sha256 &h, const bobcat_rx_t &rx,
                                  const void *aux_ptr = nullptr, size_t aux_bytes = 0u) noexcept {
            if (rx.data.data != nullptr && rx.data.count > 0u) {
                h.update(rx.data.data,
                         static_cast<size_t>(rx.data.count) * (rx.data.width >> 3u));
            }
            if (!cfg.baseline_fixture_mode) {
                if (rx.reference.data != nullptr && rx.reference.count > 0u) {
                    h.update(rx.reference.data,
                             static_cast<size_t>(rx.reference.count) * (rx.reference.width >> 3u));
                }
                if (aux_ptr != nullptr && aux_bytes > 0u) {
                    h.update(aux_ptr, aux_bytes);
                }
            }
        };

        std::vector<QualityPairSpec> qspecs;

        qspecs.push_back({
            "P_rs1b_qr44", "ref_rs44_hard_t8", 350, 900, 50, 352u, 28.0 / 44.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                bobcat_rs1b_params_t p_rs{};
                p_rs.n = 44u;
                p_rs.k = 28u;
                p_rs.polynomial = 0x11Du;
                p_rs.fcr = 0u;
                p_rs.prim = 1u;
                p_rs.basis = BOBCAT_BASIS_POLY;
                p_rs.soft_mode = BOBCAT_RS_GMD_CHASE;

                uint8_t msg[28], cw[44]{}, dec[44]{};
                for (int i = 0; i < 28; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_rs1b_encode(&ctx_auto, &p_rs, 1u, { msg, 28u }, ws.rw(), { cw, 44u }) == BOBCAT_OK);
                int16_t llrs[352], ref128[128];
                gen_q8_channel(rng, cw, 352u, 28.0 / 44.0, snr_cdb, llrs, ref128);
                in_sha.update(llrs, sizeof(llrs));

                const bobcat_verify_policy_t pol_pt = make_quality_cell_policy(spec_q_rs44, 28.0 / 44.0, snr_cdb);
                bobcat_rx_t rx{ &pol_pt, { llrs, 352u, 16u }, { nullptr, 0u, 0u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_rs1b_decode_soft(&ctx_auto, &p_rs, &rx, 1u,
                                                                   { nullptr, 0u }, ws.rw(),
                                                                   { dec, 44u }, &rep, 1u);
                check_noisy_status("P_rs1b_qr44", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, cw, 44u) == 0) ? 0 : 2) : 1;

                uint8_t hard_rx[44]{}, hard_out[44]{};
                for (uint32_t b = 0u; b < 352u; ++b) {
                    if (llrs[b] < 0) set_bit_msb(hard_rx, b, 1u);
                }
                st_r = ref_rs_qr44.decode_hard(hard_rx, hard_out)
                    ? ((std::memcmp(hard_out, cw, 44u) == 0) ? 0 : 2) : 1;
            }
        });

        qspecs.push_back({
            "P_qr_format_2copy", "ref_qr_hard_2copy", 100, 850, 50, 30u, 5.0 / 30.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                const uint8_t sym = static_cast<uint8_t>(rng.next() & 31u);
                const uint16_t w = kQrFormatWords[sym];
                uint8_t tx[4]{};
                for (uint32_t i = 0u; i < 30u; ++i) {
                    set_bit_msb(tx, i, (w >> (14u - (i % 15u))) & 1u);
                }
                int16_t llrs[30], ref128[128];
                gen_q8_channel(rng, tx, 30u, 5.0 / 30.0, snr_cdb, llrs, ref128);

                bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
                bobcat_rx_t rx{ &pol_q1, { llrs, 30u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec = 0xFFu;
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx_auto, &qp, &rx, ws.rw(), { &dec, 1u }, &rep);
                check_noisy_status("P_qr_format_2copy", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted) ? (((dec >> 3u) == sym) ? 0 : 2) : 1;

                uint8_t rdec = 0xFFu;
                st_r = ref_qr_format_hard_2copy(llrs, &rdec) ? ((rdec == sym) ? 0 : 2) : 1;
            }
        });

        qspecs.push_back({
            "P_qr_version_2copy", "ref_qr_ver_hard_2copy", 100, 750, 50, 36u, 6.0 / 36.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                const uint8_t ver = static_cast<uint8_t>(7u + (rng.next() % 34u));
                const uint32_t cw = qr_version_encode18(ver);
                uint8_t tx[5]{};
                for (uint32_t i = 0u; i < 36u; ++i) {
                    set_bit_msb(tx, i, (cw >> (17u - (i % 18u))) & 1u);
                }
                int16_t llrs[36], ref128[128];
                gen_q8_channel(rng, tx, 36u, 6.0 / 36.0, snr_cdb, llrs, ref128);

                bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_VERSION, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
                bobcat_rx_t rx{ &pol_q1, { llrs, 36u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec = 0xFFu;
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx_auto, &qp, &rx, ws.rw(), { &dec, 1u }, &rep);
                check_noisy_status("P_qr_version_2copy", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted) ? (((dec >> 2u) == ver) ? 0 : 2) : 1;

                uint8_t rdec = 0xFFu;
                st_r = ref_qr_version_hard_2copy(llrs, &rdec) ? ((rdec == ver) ? 0 : 2) : 1;
            }
        });

        qspecs.push_back({
            "P_golay_m17", "ref_golay_hard_t3", 150, 750, 50, 24u, 12.0 / 24.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                uint8_t msg[2] = {
                    static_cast<uint8_t>(rng.next() & 0xFFu),
                    static_cast<uint8_t>(rng.next() & 0xF0u)
                };
                uint8_t cw[3]{};
                BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { msg, 2u }, ws.rw(), { cw, 3u }) == BOBCAT_OK);
                int16_t llrs[24], ref128[128];
                gen_q8_channel(rng, cw, 24u, 0.5, snr_cdb, llrs, ref128);

                bobcat_rx_t rx{ &pol_q1, { llrs, 24u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[2]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx_auto, &p_m17, &rx, ws.rw(), { dec, 2u }, &rep);
                check_noisy_status("P_golay_m17", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 2u) == 0) ? 0 : 2) : 1;

                uint8_t rdec[2]{};
                st_r = code_m17.decode_hard_bdd(llrs, 3u, rdec)
                    ? ((std::memcmp(rdec, msg, 2u) == 0) ? 0 : 2) : 1;
            }
        });

        if (!cfg.baseline_fixture_mode) {
            const bobcat::golay::GolayKernelTable *gk_q_auto =
                bobcat::golay::select_golay_kernels(ctx_auto.active_isa);
            BENCH_CHECK(gk_q_auto != nullptr);

            qspecs.push_back({
                "P_golay_m17_search", "ref_golay_hard_t3", 150, 750, 50, 24u, 12.0 / 24.0,
                [&, gk_q_auto](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    uint8_t msg[2] = {
                        static_cast<uint8_t>(rng.next() & 0xFFu),
                        static_cast<uint8_t>(rng.next() & 0xF0u)
                    };
                    uint8_t cw[3]{};
                    BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { msg, 2u }, ws.rw(), { cw, 3u }) == BOBCAT_OK);
                    int16_t llrs[24], ref128[128];
                    gen_q8_channel(rng, cw, 24u, 0.5, snr_cdb, llrs, ref128);

                    bobcat_rx_t rx{ &pol_q1, { llrs, 24u, 16u }, { ref128, 128u, 16u } };
                    hash_rx_inputs(in_sha, rx);

                    alignas(64) int32_t w3x64[192]{};
                    uint32_t summary_u32[4] = { 0u, 0u, 0u };
                    int32_t metrics_s32[2] = { 0, 0 };
                    gk_q_auto->turyn_ml(llrs, w3x64, summary_u32, metrics_s32);
                    const int32_t corr0 = metrics_s32[0];
                    const uint32_t tr_win = summary_u32[1] & 511u;
                    uint32_t cw0 = 0u, cw1 = 0u;
                    int32_t corr1 = 0;
                    gk_q_auto->turyn_runner_up(w3x64, summary_u32[3], summary_u32[0], tr_win, corr0, &cw0, &cw1, &corr1);
                    const uint32_t m12 = (cw0 >> 12u) & 0xFFFu;
                    const uint8_t kdec[2] = {
                        static_cast<uint8_t>((m12 >> 4u) & 0xFFu),
                        static_cast<uint8_t>((m12 & 0x0Fu) << 4u)
                    };
                    st_b = (cw0 != cw1 && corr0 > corr1)
                        ? ((std::memcmp(kdec, msg, 2u) == 0) ? 0 : 2) : 1;

                    uint8_t rdec[2]{};
                    st_r = code_m17.decode_hard_bdd(llrs, 3u, rdec)
                        ? ((std::memcmp(rdec, msg, 2u) == 0) ? 0 : 2) : 1;
                }
            });

            qspecs.push_back({
                "P_golay_m17_public_np", "ref_golay_hard_t3_np", 150, 750, 50, 24u, 12.0 / 24.0,
                [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    uint8_t msg[2] = {
                        static_cast<uint8_t>(rng.next() & 0xFFu),
                        static_cast<uint8_t>(rng.next() & 0xF0u)
                    };
                    uint8_t cw[3]{};
                    BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { msg, 2u }, ws.rw(), { cw, 3u }) == BOBCAT_OK);
                    int16_t llrs[24], ref128[128];
                    gen_q8_channel(rng, cw, 24u, 0.5, snr_cdb, llrs, ref128);

                    bobcat_verify_policy_t pol_np = pol_q1;
                    pol_np.odds_bits = 0u;
                    bobcat_rx_t rx{ &pol_np, { llrs, 24u, 16u }, { ref128, 128u, 16u } };
                    hash_rx_inputs(in_sha, rx);
                    uint8_t dec[2]{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st =
                        bobcat_golay_short_decode_soft(&ctx_auto, &p_m17, &rx, ws.rw(), { dec, 2u }, &rep);
                    check_noisy_status("P_golay_m17_public_np", st);
                    st_b = (st == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(dec, msg, 2u) == 0) ? 0 : 2) : 1;

                    // Hard-input reference under matched H0 <= 2^-20 false-acceptance ceiling:
                    // Requiring >= 94 strictly positive reference sign matches out of 128 guarantees
                    // P_H0(sync_pass) <= sum_{j=94}^{128} C(128,j) 2^-128 = 5.4355e-8 = 2^-24.13 < 2^-20
                    // under any independent (i.i.d.) symmetric zero-mean null law (as satisfied by the
                    // Gaussian null/channel fixtures, and <= 3.086e-8 = 2^-24.95 jointly with t=3 BDD).
                    uint32_t pos_ref = 0u;
                    for (uint32_t i = 0u; i < 128u; ++i) {
                        if (ref128[i] > 0) {
                            ++pos_ref;
                        }
                    }
                    uint8_t rdec[2]{};
                    if (pos_ref < 94u) {
                        st_r = 1;
                    } else {
                        st_r = code_m17.decode_hard_bdd(llrs, 3u, rdec)
                            ? ((std::memcmp(rdec, msg, 2u) == 0) ? 0 : 2) : 1;
                    }
                }
            });
        }

        qspecs.push_back({
            "P_pocsag32", "ref_pocsag32_hard_t2", 250, 800, 50, 32u, 21.0 / 32.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                uint8_t msg[3] = {
                    static_cast<uint8_t>(rng.next() & 0xFFu),
                    static_cast<uint8_t>(rng.next() & 0xFFu),
                    static_cast<uint8_t>(rng.next() & 0xF8u)
                };
                uint8_t cw[4]{};
                BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_poc32, { msg, 3u }, ws.rw(), { cw, 4u }) == BOBCAT_OK);
                // Generate 32 codeword bits + 32 on-air POCSAG syncword bits at matched channel SNR
                uint8_t tx64[8]{};
                std::memcpy(tx64, cw, 4u);
                int16_t llrs64[64], ref128[128];
                gen_q8_channel(rng, tx64, 64u, 21.0 / 32.0, snr_cdb, llrs64, ref128);
                std::memcpy(ref128, llrs64 + 32, 32u * sizeof(int16_t));

                uint32_t neg_sync = 0u;
                for (uint32_t i = 0u; i < 32u; ++i) {
                    if (ref128[i] < 0) ++neg_sync;
                }

                bobcat_verify_policy_t pol_poc = pol_q1;
                pol_poc.odds_bits = 2u;
                bobcat_rx_t rx{ &pol_poc, { llrs64, 32u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[3]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx_auto, &p_poc32, &rx, ws.rw(), { dec, 3u }, &rep);
                check_noisy_status("P_pocsag32", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 3u) == 0) ? 0 : 2) : 1;

                uint8_t rdec[3]{};
                if (neg_sync > 2u) {
                    st_r = 1;
                } else {
                    st_r = code_poc32.decode_hard_bdd(llrs64, 2u, rdec)
                        ? ((std::memcmp(rdec, msg, 3u) == 0) ? 0 : 2) : 1;
                }
            }
        });

        qspecs.push_back({
            "P_viterbi_k7", "ref_viterbi_k7_hard", 150, 750, 50, 300u, 144.0 / 300.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                bobcat_viterbi_wava_params_t pk7{};
                pk7.constraint = 7u;
                pk7.data_bits = 144u;
                pk7.g0 = 0x6du;
                pk7.g1 = 0x4fu;
                pk7.termination = BOBCAT_ZERO_TAIL;
                pk7.puncture = 1ULL;
                pk7.period = 1u;
                pk7.list = 1u;
                uint8_t msg[18], cw[38]{};
                for (int i = 0; i < 18; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx_auto, &pk7, { msg, 18u }, ws.rw(), { cw, 38u }) == BOBCAT_OK);
                int16_t llrs[300], ref128[128];
                gen_q8_channel(rng, cw, 300u, 144.0 / 300.0, snr_cdb, llrs, ref128);

                bobcat_rx_t rx{ &pol_q1, { llrs, 300u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[18]{}, rdec[18]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_viterbi_wava_decode(&ctx_auto, &pk7, &rx, ws.rw(), { dec, 18u }, &rep);
                check_noisy_status("P_viterbi_k7", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 18u) == 0) ? 0 : 2) : 1;

                ref_viterbi_rate12_scalar(7u, 144u, 0x6du, 0x4fu, false, true, llrs, rdec);
                st_r = (std::memcmp(rdec, msg, 18u) == 0) ? 0 : 2;
            }
        });

        qspecs.push_back({
            "P_wava_k9", "ref_wava_k9_hard", 100, 800, 50, 128u, 64.0 / 128.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                bobcat_viterbi_wava_params_t pk9{};
                pk9.constraint = 9u;
                pk9.data_bits = 64u;
                pk9.g0 = 0x1afu;
                pk9.g1 = 0x11du;
                pk9.termination = BOBCAT_TAIL_BITING;
                pk9.puncture = 1ULL;
                pk9.period = 1u;
                pk9.list = 1u;
                uint8_t msg[8], cw[16]{};
                for (int i = 0; i < 8; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx_auto, &pk9, { msg, 8u }, ws.rw(), { cw, 16u }) == BOBCAT_OK);
                int16_t llrs[128], ref128[128];
                gen_q8_channel(rng, cw, 128u, 0.5, snr_cdb, llrs, ref128);

                bobcat_rx_t rx{ &pol_q1, { llrs, 128u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[8]{}, rdec[8]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_viterbi_wava_decode(&ctx_auto, &pk9, &rx, ws.rw(), { dec, 8u }, &rep);
                check_noisy_status("P_wava_k9", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 8u) == 0) ? 0 : 2) : 1;

                ref_viterbi_rate12_scalar(9u, 64u, 0x1afu, 0x11du, true, true, llrs, rdec);
                st_r = (std::memcmp(rdec, msg, 8u) == 0) ? 0 : 2;
            }
        });

        qspecs.push_back({
            "P_mlse_fm0", "ref_fm0_halfslice", 500, 1250, 50, 256u, 0.5,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                bobcat_mlse_params_t pml{};
                pml.line_code = BOBCAT_FM0;
                pml.data_bits = 128u;
                pml.m = 1u;
                pml.list = 1u;
                pml.last_level = 1u;
                uint8_t msg[16], chips[32]{};
                for (int i = 0; i < 16; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                uint32_t lv = pml.last_level;
                for (uint32_t t = 0u; t < 128u; ++t) {
                    const uint32_t b = get_bit_msb(msg, t);
                    const uint32_t a = lv ^ 1u;
                    const uint32_t d = a ^ (1u - b);
                    lv = d;
                    set_bit_msb(chips, 2u * t, a);
                    set_bit_msb(chips, 2u * t + 1u, d);
                }
                int16_t llrs[256], ref128[128];
                gen_q8_channel(rng, chips, 256u, 0.5, snr_cdb, llrs, ref128);

                bobcat_rx_t rx{ &pol_q1, { llrs, 256u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[16]{}, rdec[16]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_mlse_decode(&ctx_auto, &pml, &rx, ws.rw(), { dec, 16u }, &rep);
                check_noisy_status("P_mlse_fm0", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 16u) == 0) ? 0 : 2) : 1;

                ref_fm0_halfslice(llrs, 128u, rdec);
                st_r = (std::memcmp(rdec, msg, 16u) == 0) ? 0 : 2;
            }
        });

        qspecs.push_back({
            "P_osd_qr1h", "ref_rs_qr1h_hard_bdd", 150, 850, 50, 208u, 72.0 / 208.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                uint8_t msg[9], cw[26]{};
                for (int i = 0; i < 9; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_qr1h, { msg, 9u }, ws.rw(), { cw, 26u }) == BOBCAT_OK);
                int16_t llrs[208], ref128[128];
                gen_q8_channel(rng, cw, 208u, 72.0 / 208.0, snr_cdb, llrs, ref128);

                const bobcat_verify_policy_t pol_pt = make_quality_cell_policy(spec_q_qr1h, 72.0 / 208.0, snr_cdb);
                bobcat_rx_t rx{ &pol_pt, { llrs, 208u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[9]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_osd_decode(&ctx_auto, &p_qr1h, &rx, ws.rw(), { dec, 9u }, &rep);
                check_noisy_status("P_osd_qr1h", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 9u) == 0) ? 0 : 2) : 1;

                uint8_t hard_rx[26]{}, hard_out[26]{};
                for (uint32_t b = 0u; b < 208u; ++b) {
                    if (llrs[b] < 0) set_bit_msb(hard_rx, b, 1u);
                }
                st_r = ref_rs_qr1h.decode_hard(hard_rx, hard_out)
                    ? ((std::memcmp(hard_out, msg, 9u) == 0) ? 0 : 2) : 1;
            }
        });

        qspecs.push_back({
            "P_osd_ebch128", "ref_ebch128_hard_t10", 100, 600, 50, 128u, 64.0 / 128.0,
            [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                uint8_t msg[8], cw[16]{};
                for (int i = 0; i < 8; ++i) msg[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_ebch3, { msg, 8u }, ws.rw(), { cw, 16u }) == BOBCAT_OK);
                int16_t llrs[128], ref128[128];
                gen_q8_channel(rng, cw, 128u, 0.5, snr_cdb, llrs, ref128);

                const bobcat_verify_policy_t pol_pt = make_quality_cell_policy(spec_q_ebch3, 0.5, snr_cdb);
                bobcat_rx_t rx{ &pol_pt, { llrs, 128u, 16u }, { ref128, 128u, 16u } };
                hash_rx_inputs(in_sha, rx);
                uint8_t dec[8]{};
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_osd_decode(&ctx_auto, &p_ebch3, &rx, ws.rw(), { dec, 8u }, &rep);
                check_noisy_status("P_osd_ebch128", st);
                st_b = (st == BOBCAT_OK && rep.verify.accepted)
                    ? ((std::memcmp(dec, msg, 8u) == 0) ? 0 : 2) : 1;

                uint32_t hd = 0u;
                for (uint32_t b = 0u; b < 128u; ++b) {
                    const uint32_t hbit = (llrs[b] < 0) ? 1u : 0u;
                    hd += (hbit ^ get_bit_msb(cw, b));
                }
                st_r = (hd <= 10u) ? 0 : 1;
            }
        });

        struct LdpcQRow {
            const char *pair;
            const char *ref_impl;
            uint32_t graph;
            uint32_t order;
            uint32_t u_bits;
            uint32_t n_wire;
            double rate_num;
            int32_t s_min, s_max;
        };
        static const LdpcQRow kLdpcQ[4] = {
            { "P_ldpc_ft8",    "ref_ft8_bp25",    BOBCAT_LDPC_FT8,    3u,  77u, 174u,  91.0, 100, 500 },
            { "P_ldpc_msk80",  "ref_msk80_bp25",  BOBCAT_LDPC_MSK80,  2u,  72u, 128u,  80.0, 200, 600 },
            { "P_ldpc_tc128",  "ref_tc128_bp25",  BOBCAT_LDPC_TC128,  3u,  64u, 128u,  64.0, 100, 550 },
            { "P_ldpc_datac0", "ref_datac0_bp25", BOBCAT_LDPC_DATAC0, 2u, 112u, 256u, 128.0, 100, 550 },
        };
        for (const LdpcQRow &lq : kLdpcQ) {
            const int32_t eff_smax = (cfg.baseline_fixture_mode && lq.graph == BOBCAT_LDPC_DATAC0) ? 450 : lq.s_max;
            qspecs.push_back({
                lq.pair, lq.ref_impl, lq.s_min, eff_smax, 50, lq.n_wire,
                lq.rate_num / static_cast<double>(lq.n_wire),
                [&, lq](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    const size_t u_bytes = (lq.u_bits + 7u) >> 3u;
                    const size_t n_bytes = (lq.n_wire + 7u) >> 3u;
                    uint8_t msg[16]{}, cw[32]{}, dec[16]{};
                    for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>(rng.next());
                    if ((lq.u_bits & 7u) != 0u) {
                        msg[u_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (lq.u_bits & 7u)));
                    }
                    if (!cfg.baseline_fixture_mode) {
                        msg[0] |= 0x80u;
                    } else {
                        bool any_nz = false;
                        for (size_t j = 0u; j < u_bytes; ++j) if (msg[j] != 0u) any_nz = true;
                        if (!any_nz) msg[0] = 0x80u;
                    }
                    bobcat_ldpc_hf_params_t p_cand{
                        lq.graph, 25u, lq.order, 0u };
                    bobcat_ldpc_hf_params_t p_bp = p_cand;
                    p_bp.order = 0u;

                    BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p_cand, { msg, u_bytes }, ws.rw(),
                                                      { cw, n_bytes }) == BOBCAT_OK);
                    int16_t llrs[256], ref128[128];
                    const double lq_rate = lq.rate_num / static_cast<double>(lq.n_wire);
                    gen_q8_channel(rng, cw, lq.n_wire, lq_rate, snr_cdb, llrs, ref128);

                    const double lq_esn0 = std::pow(10.0, static_cast<double>(snr_cdb) / 1000.0) * lq_rate;
                    const uint32_t lq_esn0_q20 = static_cast<uint32_t>(
                        std::clamp(std::floor(lq_esn0 * 1048576.0), 1.0, 4294967295.0));
                    bobcat_verify_policy_t pol_c_snr = pol_q2;
                    bobcat_verify_policy_t pol_b_snr = pol_q1;
                    bobcat::verify::set_policy_es_n0_q20(&pol_c_snr, lq_esn0_q20);
                    bobcat::verify::set_policy_es_n0_q20(&pol_b_snr, lq_esn0_q20);

                    bobcat_rx_t rx_c{ &pol_c_snr, { llrs, lq.n_wire, 16u }, { ref128, 64u, 16u } };
                    hash_rx_inputs(in_sha, rx_c);
                    bobcat_rx_t rx_b{ &pol_b_snr, { llrs, lq.n_wire, 16u }, { ref128, 64u, 16u } };
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t sc = bobcat_ldpc_hf_decode(&ctx_auto, &p_cand, &rx_c, ws.rw(),
                                                                     { dec, u_bytes }, &rep);
                    check_noisy_status(lq.pair, sc);
                    st_b = (sc == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(dec, msg, u_bytes) == 0) ? 0 : 2) : 1;

                    std::memset(dec, 0, sizeof(dec));
                    const bobcat_status_t sb = bobcat_ldpc_hf_decode(&ctx_auto, &p_bp, &rx_b, ws.rw(),
                                                                     { dec, u_bytes }, &rep);
                    check_noisy_status(lq.pair, sb);
                    st_r = (sb == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(dec, msg, u_bytes) == 0) ? 0 : 2) : 1;
                }
            });
        }

        bobcat_verify_policy_t pol_vara_ctrl{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_vara_ctrl) == BOBCAT_OK);
        pol_vara_ctrl.fa_bits = 24u;
        pol_vara_ctrl.odds_bits = 20u;
        pol_vara_ctrl.looks = 16u;

        if (m3b.vara_hf) {
            qspecs.push_back({
                "P_vara_ctrl_wava", "ref_vara_ctrl_hard", 150, 850, 50, 128u, 64.0 / 128.0,
                [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    const uint32_t seq = static_cast<uint32_t>(rng.next() & 0xFFFFu);
                    bobcat_vara_hf_params_t vp{
                        512u, BOBCAT_RATE_1_2,
                        BOBCAT_CONTROL_WAVA, 0x1234u, seq };
                    bobcat_round_t rnd{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, seq, 512u, BOBCAT_RATE_1_2 };
                    uint8_t coded16[16]{};
                    BENCH_CHECK(bobcat_vara_hf_control_encode(&ctx_auto, &vp, &rnd, ws.rw(),
                                                              { coded16, 16u }) == BOBCAT_OK);
                    int16_t llrs[128], ref128[128], sync_ref128[128];
                    gen_q8_channel(rng, coded16, 128u, 0.5, snr_cdb, llrs, ref128);
                    for (int i = 0; i < 128; ++i) sync_ref128[i] = 3200;

                    bobcat_rx_t rx{ &pol_vara_ctrl, { llrs, 128u, 16u }, { sync_ref128, 128u, 16u } };
                    hash_rx_inputs(in_sha, rx);
                    bobcat_round_t dec_rnd{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_vara_hf_control_decode(&ctx_auto, &vp, &rx, ws.rw(),
                                                                             &dec_rnd, &rep);
                    check_noisy_status("P_vara_ctrl_wava", st);
                    st_b = (st == BOBCAT_OK && rep.verify.accepted)
                        ? ((dec_rnd.sequence == seq) ? 0 : 2) : 1;

                    const int16_t h_mag = bsc_hard_llr_q8(0.5, snr_cdb);
                    int16_t hard_llrs[128];
                    for (int i = 0; i < 128; ++i) {
                        hard_llrs[i] = (llrs[i] >= 0) ? h_mag : static_cast<int16_t>(-h_mag);
                    }
                    bobcat_rx_t hrx{ &pol_vara_ctrl, { hard_llrs, 128u, 16u }, { sync_ref128, 128u, 16u } };
                    const bobcat_status_t hst = bobcat_vara_hf_control_decode(&ctx_auto, &vp, &hrx, ws.rw(),
                                                                              &dec_rnd, &rep);
                    check_noisy_status("P_vara_ctrl_wava_hard", hst);
                    st_r = (hst == BOBCAT_OK && rep.verify.accepted)
                        ? ((dec_rnd.sequence == seq) ? 0 : 2) : 1;
                }
            });
        }

        if (m3b.ble) {
            qspecs.push_back({
                "P_ble_s2_l8", "ref_ble_s2_hard_l1", 300, 1200, 75, 606u, 128.0 / 606.0,
                [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    uint8_t pdu16[16]{};
                    pdu16[0] = 0x42u;
                    pdu16[1] = 14u;
                    for (int i = 2; i < 16; ++i) pdu16[i] = static_cast<uint8_t>(rng.next());
                    bobcat_ble_params_t bp_soft{
                        2u, 128u, 0x8E89BED6u, 0x555555u, 38u, 16u
                    };
                    bobcat_ble_params_t bp_hard = bp_soft;
                    bp_hard.list = 1u;

                    uint8_t chips76[76]{}, out_s[16]{}, out_h[16]{};
                    BENCH_CHECK(bobcat_ble_encode(&ctx_auto, &bp_soft, { pdu16, 16u }, ws.rw(),
                                                  { chips76, 76u }) == BOBCAT_OK);
                    int16_t llrs[606], ref128[128], sync_ref64[64];
                    gen_q8_channel(rng, chips76, 606u, 128.0 / 606.0, snr_cdb, llrs, ref128);
                    for (int i = 0; i < 64; ++i) sync_ref64[i] = 3200;

                    bobcat_rx_t rx_s{ &pol_q1, { llrs, 606u, 16u }, { sync_ref64, 64u, 16u } };
                    hash_rx_inputs(in_sha, rx_s);
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_ble_decode(&ctx_auto, &bp_soft, &rx_s, ws.rw(),
                                                                 { out_s, 16u }, &rep);
                    check_noisy_status("P_ble_s2_l8", st);
                    st_b = (st == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(out_s, pdu16, 16u) == 0) ? 0 : 2) : 1;

                    const int16_t h_mag = bsc_hard_llr_q8(128.0 / 606.0, snr_cdb);
                    int16_t hard_llrs[606];
                    for (int i = 0; i < 606; ++i) {
                        hard_llrs[i] = (llrs[i] >= 0) ? h_mag : static_cast<int16_t>(-h_mag);
                    }
                    bobcat_rx_t rx_h{ &pol_q1, { hard_llrs, 606u, 16u }, { sync_ref64, 64u, 16u } };
                    const bobcat_status_t hst = bobcat_ble_decode(&ctx_auto, &bp_hard, &rx_h, ws.rw(),
                                                                  { out_h, 16u }, &rep);
                    check_noisy_status("P_ble_s2_hard", hst);
                    st_r = (hst == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(out_h, pdu16, 16u) == 0) ? 0 : 2) : 1;
                }
            });
        }

        if (m3b.rfid) {
            qspecs.push_back({
                "P_rfid_epc_l16", "ref_rfid_fm0_slicer", 550, 1375, 75, 256u, 112.0 / 256.0,
                [&](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    uint8_t epc12[12], pcepc14[14]{}, frame16[16]{}, clean_chips32[32]{};
                    int16_t clean_fm0[256];
                    for (int i = 0; i < 12; ++i) epc12[i] = static_cast<uint8_t>(rng.next());
                    build_rfid_epc_bits_and_fm0_llrs(epc12, 2000, pcepc14, frame16, clean_fm0);
                    for (uint32_t i = 0u; i < 256u; ++i) {
                        set_bit_msb(clean_chips32, i, (clean_fm0[i] < 0) ? 1u : 0u);
                    }
                    int16_t llrs[256], ref128[128], sync_ref64[64];
                    gen_q8_channel(rng, clean_chips32, 256u, 112.0 / 256.0, snr_cdb, llrs, ref128);
                    for (int i = 0; i < 64; ++i) sync_ref64[i] = 3200;

                    bobcat_rfid_params_t rp{};
                    rp.profile = BOBCAT_RFID_EPC;
                    rp.line = { BOBCAT_FM0, 128u, 1u, 16u, 0u, 0u };
                    bobcat_rx_t rx{ &pol_q1, { llrs, 256u, 16u }, { sync_ref64, 64u, 16u } };
                    hash_rx_inputs(in_sha, rx);
                    uint8_t out14[14]{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_rfid_decode(&ctx_auto, &rp, &rx, ws.rw(),
                                                                  { out14, 14u }, &rep);
                    check_noisy_status("P_rfid_epc_l16", st);
                    st_b = (st == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(out14, pcepc14, 14u) == 0) ? 0 : 2) : 1;

                    uint8_t sliced16[16]{};
                    ref_fm0_halfslice(llrs, 128u, sliced16);
                    st_r = (std::memcmp(sliced16, frame16, 16u) == 0) ? 0 : 1;
                }
            });
        }

        if (m3b.adsb) {
            bobcat_context_t ctx_adsb_q{};
            BENCH_CHECK(bobcat_context_init(&ctx_adsb_q, BOBCAT_ISA_AUTO,
                                            BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
            qspecs.push_back({
                "P_adsb_df17", "ref_adsb_hard_crc24", 400, 1150, 50, 112u, 88.0 / 112.0,
                [&, ctx_adsb_q](SplitMix64 &rng, int32_t snr_cdb, Sha256 &in_sha, int &st_b, int &st_r) {
                    uint8_t df17[14] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
                    for (int i = 5; i < 11; ++i) df17[i] = static_cast<uint8_t>(rng.next());
                    append_adsb_crc24(df17);

                    int16_t llrs[112], ref128[128], sums[112], pre16[16];
                    gen_q8_channel(rng, df17, 112u, 88.0 / 112.0, snr_cdb, llrs, ref128);
                    for (int i = 0; i < 112; ++i) sums[i] = 4096;
                    for (int i = 0; i < 16; ++i) pre16[i] = 3200;

                    bobcat_adsb_params_t ap{
                        BOBCAT_EXPERIMENTAL_ADSB,
                        0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
                    bobcat_verify_policy_t apol{};
                    BENCH_CHECK(bobcat_verify_policy_init(&apol) == BOBCAT_OK);
                    apol.fa_bits = 24u;
                    apol.odds_bits = 10u;
                    apol.looks = 1u;
                    bobcat_rx_t rx{ &apol, { llrs, 112u, 16u }, { pre16, 16u, 16u } };
                    hash_rx_inputs(in_sha, rx, sums, sizeof(sums));
                    uint8_t out14[14]{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_adsb_decode(&ctx_adsb_q, &ap, &rx,
                                                                  { sums, sizeof(sums) }, ws.rw(),
                                                                  { out14, 14u }, &rep);
                    check_noisy_status("P_adsb_df17", st);
                    st_b = (st == BOBCAT_OK && rep.verify.accepted)
                        ? ((std::memcmp(out14, df17, 14u) == 0) ? 0 : 2) : 1;

                    uint8_t hard14[14]{};
                    for (uint32_t b = 0u; b < 112u; ++b) {
                        if (llrs[b] < 0) set_bit_msb(hard14, b, 1u);
                    }
                    uint8_t chk14[14];
                    std::memcpy(chk14, hard14, 14u);
                    append_adsb_crc24(chk14);
                    const bool crc_ok = (chk14[11] == hard14[11] &&
                                         chk14[12] == hard14[12] &&
                                         chk14[13] == hard14[13] &&
                                         hard14[0] == 0x8Du &&
                                         hard14[1] == 0xABu &&
                                         hard14[2] == 0xCDu &&
                                         hard14[3] == 0xEFu);
                    st_r = crc_ok ? ((std::memcmp(hard14, df17, 14u) == 0) ? 0 : 2) : 1;
                }
            });
        }

        // Keep simulation inputs stable when the CSV display label changes.
        constexpr int quality_schema = 2;
        const char *qual_protocol_split = cfg.baseline_fixture_mode ? "release" : "release_extended";
        const std::string seed_domain =
            cfg.baseline_fixture_mode ? "release" : "release_v" + std::to_string(quality_schema);
        for (const QualityPairSpec &qs : qspecs) {
            uint64_t sweep_b_corr = 0u, sweep_r_corr = 0u, last_b_corr = 0u, last_r_corr = 0u;
            for (int32_t snr = qs.snr_min_cdb; snr <= qs.snr_max_cdb; snr += qs.snr_step_cdb) {
                std::string seed_hex;
                const std::string tag =
                    "B1/quality/" + qs.pair + "/" + std::to_string(snr) + "/" + seed_domain + "/0";
                const uint64_t seed0 = sha256_seed64_ascii(tag, &seed_hex);

                uint64_t b_corr = 0u, b_rej = 0u, b_wrong = 0u;
                uint64_t r_corr = 0u, r_rej = 0u, r_wrong = 0u;
                Sha256 in_sha, b_dec_sha, r_dec_sha;

                for (uint32_t f = 0u; f < frames_per_pt; ++f) {
                    SplitMix64 rng(seed0 ^ (static_cast<uint64_t>(f) * 0x9e3779b97f4a7c15ULL));
                    int sb = 1, sr = 1;
                    qs.run_frame(rng, snr, in_sha, sb, sr);
                    if (sb == 0) ++b_corr; else if (sb == 1) ++b_rej; else ++b_wrong;
                    if (sr == 0) ++r_corr; else if (sr == 1) ++r_rej; else ++r_wrong;
                    const uint8_t db = static_cast<uint8_t>(sb);
                    const uint8_t dr = static_cast<uint8_t>(sr);
                    b_dec_sha.update(&db, 1u);
                    r_dec_sha.update(&dr, 1u);
                }
                sweep_b_corr += b_corr;
                sweep_r_corr += r_corr;
                last_b_corr = b_corr;
                last_r_corr = r_corr;

                const std::string in_hex = in_sha.hex();
                const std::string cell_id = qs.pair + "_" + std::to_string(snr);

                QualityRecord qb;
                qb.cell = cell_id;
                qb.pair = qs.pair;
                qb.impl = "bobcat";
                qb.split = qual_protocol_split;
                qb.seed_hash = seed_hex;
                qb.snr_cdb = snr;
                qb.frames = frames_per_pt;
                qb.correct = b_corr;
                qb.rejected = b_rej;
                qb.wrong = b_wrong;
                qb.acks = b_corr;
                qb.false_acks = 0u;
                qb.tx_bits = static_cast<uint64_t>(frames_per_pt) * qs.n_tx;
                qb.rounds = frames_per_pt;
                qb.input_hash = in_hex;
                qb.decisions_hash = b_dec_sha.hex();
                quality_rows.push_back(std::move(qb));

                QualityRecord qr;
                qr.cell = cell_id;
                qr.pair = qs.pair;
                qr.impl = qs.ref_impl;
                qr.split = qual_protocol_split;
                qr.seed_hash = seed_hex;
                qr.snr_cdb = snr;
                qr.frames = frames_per_pt;
                qr.correct = r_corr;
                qr.rejected = r_rej;
                qr.wrong = r_wrong;
                qr.acks = r_corr;
                qr.false_acks = 0u;
                qr.tx_bits = static_cast<uint64_t>(frames_per_pt) * qs.n_tx;
                qr.rounds = frames_per_pt;
                qr.input_hash = in_hex;
                qr.decisions_hash = r_dec_sha.hex();
                quality_rows.push_back(std::move(qr));
            }
            if (sweep_b_corr == 0u || sweep_r_corr == 0u || sweep_b_corr <= sweep_r_corr ||
                last_b_corr * 100u < frames_per_pt * 98u || last_r_corr * 100u < frames_per_pt * 98u) {
                std::fprintf(stderr,
                             "FATAL: Step 2 %s degenerate sweep (sweep_b=%llu, sweep_r=%llu, last_b=%llu/%u, last_r=%llu/%u)\n",
                             qs.pair.c_str(),
                             static_cast<unsigned long long>(sweep_b_corr),
                             static_cast<unsigned long long>(sweep_r_corr),
                             static_cast<unsigned long long>(last_b_corr), frames_per_pt,
                             static_cast<unsigned long long>(last_r_corr), frames_per_pt);
                std::exit(1);
            }
        }
    }

    } // !cfg.alarms_only

    // ========================================================================
    // Section 3: H0 Null-Noise False-Accept Certification (alarms.csv)
    // ========================================================================
    std::printf("[3/5] Running H0 null-noise false-accept verification...\n");
    {
        static GaussQ8Lut glut;
        glut.init((2.0 / std::log(2.0)) * 256.0);

        bobcat_verify_policy_t pol_an{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_an) == BOBCAT_OK);
        pol_an.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_an.fa_bits = 20u;
        pol_an.odds_bits = 8u;
        pol_an.looks = 2u;

        bobcat_verify_policy_t pol_cell_rs44 = pol_an;
        const uint32_t cal_h0_rs44 = bind_cal_cell(
            bobcat::verify::make_rs1b_cell_tag(44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE),
            pol_cell_rs44);
        bobcat_verify_policy_t pol_cell_m17 = pol_an;
        const uint32_t cal_h0_m17 = bind_cal_cell(
            bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML),
            pol_cell_m17);
        bobcat_verify_policy_t pol_cell_ebch1 = pol_an;
        const uint32_t cal_h0_ebch1 = bind_cal_cell(
            bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 1u),
            pol_cell_ebch1);
        bobcat_verify_policy_t pol_cell_dc0 = pol_an;
        const uint32_t cal_h0_dc0 = bind_cal_cell(
            bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_DATAC0, 16u, 0u, 0u),
            pol_cell_dc0);
        bobcat_verify_policy_t pol_ref_ft8 = pol_an;
        pol_ref_ft8.model = BOBCAT_MODEL_REFERENCE;
        const uint32_t cal_h0_ft8_ref = bind_cal_cell(
            bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 2u, 0u),
            pol_ref_ft8);

        bobcat_verify_policy_t pol_vara_h0{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_vara_h0) == BOBCAT_OK);
        pol_vara_h0.fa_bits = 24u;
        pol_vara_h0.odds_bits = 20u;
        pol_vara_h0.looks = 2u;

        bobcat_verify_policy_t pol_adsb_h0{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol_adsb_h0) == BOBCAT_OK);
        pol_adsb_h0.fa_bits = 24u;
        pol_adsb_h0.odds_bits = 12u;
        pol_adsb_h0.looks = 1u;

        bobcat_context_t ctx_adsb_h0{};
        BENCH_CHECK(bobcat_context_init(&ctx_adsb_h0, BOBCAT_ISA_AUTO,
                                        BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        AlignedWorkspace vara_h0_st(16896u);

        struct NullTrialOutcome {
            bobcat_status_t status = BOBCAT_ERR_REJECTED_UNVERIFIED;
            uint32_t accepted = 0u;
            uint32_t ack_accepted = 0u;
            uint32_t unverified = 0u;
            uint32_t v_flags = 0u;
        };

        auto validate_null_call = [](const char *suite_name,
                                     bobcat_status_t st,
                                     const bobcat_soft_result_t &rep) -> NullTrialOutcome {
            if (st != BOBCAT_OK &&
                st != BOBCAT_ERR_REJECTED_UNVERIFIED &&
                st != BOBCAT_ERR_UNCORRECTABLE) {
                std::fprintf(stderr, "FATAL H0 unexpected error status %d (%s) in suite %s\n",
                             static_cast<int>(st), bobcat_sd_status_string(st), suite_name);
                std::exit(1);
            }
            static constexpr uint32_t kReqVtc =
                BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
                BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;
            const bool full_vtc =
                (rep.verify.accepted == 1u) &&
                ((rep.verify.flags & kReqVtc) == kReqVtc) &&
                ((rep.verify.flags & BOBCAT_V_TIE) == 0u);
            NullTrialOutcome out{};
            out.status = st;
            out.v_flags = rep.verify.flags;
            if (st == BOBCAT_OK) {
                out.accepted = 1u;
                if (!full_vtc) {
                    out.unverified = 1u;
                }
            }
            return out;
        };

        struct NullSuite {
            std::string cell;
            std::string law;
            uint32_t looks;
            uint32_t fa_bits;
            uint32_t cal_id;
            uint32_t n_llrs;
            std::function<NullTrialOutcome(const int16_t *null_llrs, const int16_t *null_ref128,
                                           uint32_t trial_idx, uint8_t *sentinel, size_t sent_len,
                                           Sha256 &in_hasher, AlignedWorkspace &use_ws,
                                           AlignedWorkspace &use_vara_st)> eval_trial;
            uint64_t certify_trials_override = 0ULL;
        };

        std::vector<NullSuite> nsuites;

        nsuites.push_back({
            "H0_rs1b_soft_qr44", "gaussian_q8_null", 2u, 20u, cal_h0_rs44, 352u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 352u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_rs1b_params_t prs{};
                prs.n = 44u;
                prs.k = 28u;
                prs.polynomial = 0x11Du;
                prs.fcr = 0u;
                prs.prim = 1u;
                prs.basis = BOBCAT_BASIS_POLY;
                prs.soft_mode = BOBCAT_RS_GMD_CHASE;
                bobcat_rx_t rx{ &pol_cell_rs44, { nl, 352u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_rs1b_decode_soft(
                    &ctx_auto, &prs, &rx, 1u, { nullptr, 0u }, use_ws.rw(), { sent, 44u }, &rep, 1u);
                return validate_null_call("H0_rs1b_soft_qr44", st, rep);
            }
        });

        nsuites.push_back({
            "H0_qr_header_format", "gaussian_q8_null", 2u, 20u, 0u, 30u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 30u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
                bobcat_rx_t rx{ &pol_an, { nl, 30u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx_auto, &qp, &rx, use_ws.rw(), { sent, 1u }, &rep);
                return validate_null_call("H0_qr_header_format", st, rep);
            }
        });

        nsuites.push_back({
            "H0_golay_m17_cell", "gaussian_q8_null", 2u, 20u, cal_h0_m17, 24u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 24u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_rx_t rx{ &pol_cell_m17, { nl, 24u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_golay_short_decode_soft(
                    &ctx_auto, &p_m17, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_golay_m17_cell", st, rep);
            }
        });

        if (!cfg.baseline_fixture_mode) {
            nsuites.push_back({
                "H0_golay_m17_public_np", "gaussian_q8_null", 1u, 20u, 0u, 24u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                    Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    inh.update(nl, 24u * sizeof(int16_t));
                    inh.update(nref, 128u * sizeof(int16_t));
                    bobcat_verify_policy_t pol_pub_np = pol_an;
                    pol_pub_np.odds_bits = 0u;
                    pol_pub_np.looks = 1u;
                    bobcat_rx_t rx{ &pol_pub_np, { nl, 24u, 16u }, { nref, 128u, 16u } };
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_golay_short_decode_soft(
                        &ctx_auto, &p_m17, &rx, use_ws.rw(), { sent, slen }, &rep);
                    NullTrialOutcome out = validate_null_call("H0_golay_m17_public_np", st, rep);
                    uint32_t pos_ref = 0u;
                    for (uint32_t i = 0u; i < 128u; ++i) {
                        if (nref[i] > 0) {
                            ++pos_ref;
                        }
                    }
                    uint8_t rdec[2]{};
                    if (pos_ref >= 94u && code_m17.decode_hard_bdd(nl, 3u, rdec)) {
                        out.unverified += 1u;
                    }
                    return out;
                }
            });
        }

        nsuites.push_back({
            "H0_wava_k9_128", "gaussian_q8_null", 2u, 20u, 0u, 128u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 128u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_viterbi_wava_params_t pk9{};
                pk9.constraint = 9u;
                pk9.data_bits = 64u;
                pk9.g0 = 0x1afu;
                pk9.g1 = 0x11du;
                pk9.termination = BOBCAT_TAIL_BITING;
                pk9.puncture = 1ULL;
                pk9.period = 1u;
                pk9.list = 1u;
                bobcat_rx_t rx{ &pol_an, { nl, 128u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_viterbi_wava_decode(
                    &ctx_auto, &pk9, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_wava_k9_128", st, rep);
            }
        });

        nsuites.push_back({
            "H0_mlse_fm0_128", "gaussian_q8_null", 2u, 20u, 0u, 256u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 256u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_mlse_params_t pml{};
                pml.line_code = BOBCAT_FM0;
                pml.data_bits = 128u;
                pml.m = 1u;
                pml.list = 1u;
                pml.last_level = 1u;
                bobcat_rx_t rx{ &pol_an, { nl, 256u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_mlse_decode(
                    &ctx_auto, &pml, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_mlse_fm0_128", st, rep);
            }
        });

        nsuites.push_back({
            "H0_osd_ebch128_ord1", "gaussian_q8_null", 2u, 20u, cal_h0_ebch1, 128u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 128u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_osd_params_t po1 = p_ebch2;
                po1.order = 1u;
                bobcat_rx_t rx{ &pol_cell_ebch1, { nl, 128u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_osd_decode(
                    &ctx_auto, &po1, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_osd_ebch128_ord1", st, rep);
            }
        });

        nsuites.push_back({
            "H0_ldpc_ft8_folded", "gaussian_q8_null", 2u, 20u, 0u, 174u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 174u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_ldpc_hf_params_t pf{
                    BOBCAT_LDPC_FT8, 12u, 1u, 1u };
                bobcat_rx_t rx{ &pol_an, { nl, 174u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_ldpc_hf_decode(
                    &ctx_auto, &pf, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_ldpc_ft8_folded", st, rep);
            }
        });

        nsuites.push_back({
            "H0_ldpc_datac0_bp", "gaussian_q8_null", 2u, 20u, cal_h0_dc0, 256u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                inh.update(nl, 256u * sizeof(int16_t));
                inh.update(nref, 32u * sizeof(int16_t));
                bobcat_ldpc_hf_params_t pd{
                    BOBCAT_LDPC_DATAC0, 16u, 0u, 0u };
                bobcat_rx_t rx{ &pol_cell_dc0, { nl, 256u, 16u }, { nref, 32u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_ldpc_hf_decode(
                    &ctx_auto, &pd, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_ldpc_datac0_bp", st, rep);
            }
        });

        nsuites.push_back({
            "H0_ldpc_ft8_impulsive_qrn", "impulsive_5pct_12x_null", 2u, 20u, 0u, 174u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t tidx, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                int16_t imp[174];
                for (uint32_t i = 0u; i < 174u; ++i) {
                    int32_t v = nl[i];
                    if (((i * 37u + tidx) % 20u) == 0u) {
                        v = std::clamp(v * 12, -4096, 4096);
                    }
                    imp[i] = static_cast<int16_t>(v);
                }
                inh.update(imp, sizeof(imp));
                inh.update(nref, 64u * sizeof(int16_t));
                bobcat_ldpc_hf_params_t pf{
                    BOBCAT_LDPC_FT8, 25u, 2u, 0u };
                bobcat_rx_t rx{ &pol_an, { imp, 174u, 16u }, { nref, 64u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_ldpc_hf_decode(
                    &ctx_auto, &pf, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_ldpc_ft8_impulsive_qrn", st, rep);
            }
        });

        nsuites.push_back({
            "H0_ldpc_ft8_ref_dcbias", "dc_biased_data_unbiased_ref_null", 2u, 20u, cal_h0_ft8_ref, 174u,
            [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                int16_t biased[174];
                for (uint32_t i = 0u; i < 174u; ++i) {
                    biased[i] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(nl[i]) + 256, -4096, 4096));
                }
                inh.update(biased, sizeof(biased));
                inh.update(nref, 64u * sizeof(int16_t));
                bobcat_ldpc_hf_params_t pf{
                    BOBCAT_LDPC_FT8, 25u, 2u, 0u };
                bobcat_rx_t rx{ &pol_ref_ft8, { biased, 174u, 16u }, { nref, 64u, 16u } };
                bobcat_soft_result_t rep{};
                const bobcat_status_t st = bobcat_ldpc_hf_decode(
                    &ctx_auto, &pf, &rx, use_ws.rw(), { sent, slen }, &rep);
                return validate_null_call("H0_ldpc_ft8_ref_dcbias", st, rep);
            }
        });

        if (m3b.vara_hf) {
            // 4 distinct, non-overwriting H0 rows for VARA control WAVA, control eBCH, bulk combine+decode, and ACK,
            // each hashing strictly the exact LLR/reference/trusted-payload slice consumed by that operation!
            nsuites.push_back({
                "H0_vara_ctrl_wava", "gaussian_q8_50pct_sync2800_ref_null", 16u, 24u, 0u, 128u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t tidx,
                    uint8_t *, size_t, Sha256 &inh,
                    AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    bobcat_vara_hf_params_t vp{
                        128u, BOBCAT_RATE_7_8,
                        BOBCAT_CONTROL_WAVA, 0x5A5Au, 0xA5A5u };
                    int16_t sync_ref[128];
                    const int16_t *ref_ptr = nref;
                    if ((tidx & 1u) != 0u) {
                        for (int i = 0; i < 128; ++i) sync_ref[i] = 2800;
                        ref_ptr = sync_ref;
                    }
                    inh.update(nl, 128u * sizeof(int16_t));
                    inh.update(ref_ptr, 128u * sizeof(int16_t));
                    bobcat_verify_policy_t pol_c = pol_vara_h0;
                    pol_c.looks = 16u;
                    bobcat_rx_t rx_c{ &pol_c, { nl, 128u, 16u }, { ref_ptr, 128u, 16u } };
                    bobcat_round_t dec_rnd{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st_c = bobcat_vara_hf_control_decode(
                        &ctx_auto, &vp, &rx_c, use_ws.rw(), &dec_rnd, &rep);
                    return validate_null_call("H0_vara_ctrl_wava", st_c, rep);
                },
                50331648ULL
            });

            nsuites.push_back({
                "H0_vara_ctrl_ebch", "gaussian_q8_50pct_sync2800_ref_null", 16u, 24u, 0u, 128u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t tidx,
                    uint8_t *, size_t, Sha256 &inh,
                    AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    bobcat_vara_hf_params_t vp{
                        128u, BOBCAT_RATE_7_8,
                        BOBCAT_CONTROL_EBCH, 0x5A5Au, 0xA5A5u };
                    int16_t sync_ref[128];
                    const int16_t *ref_ptr = nref;
                    if ((tidx & 1u) != 0u) {
                        for (int i = 0; i < 128; ++i) sync_ref[i] = 2800;
                        ref_ptr = sync_ref;
                    }
                    inh.update(nl, 128u * sizeof(int16_t));
                    inh.update(ref_ptr, 128u * sizeof(int16_t));
                    bobcat_verify_policy_t pol_c = pol_vara_h0;
                    pol_c.looks = 16u;
                    bobcat_rx_t rx_c{ &pol_c, { nl, 128u, 16u }, { ref_ptr, 128u, 16u } };
                    bobcat_round_t dec_rnd{};
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st_c = bobcat_vara_hf_control_decode(
                        &ctx_auto, &vp, &rx_c, use_ws.rw(), &dec_rnd, &rep);
                    return validate_null_call("H0_vara_ctrl_ebch", st_c, rep);
                },
                3145728ULL
            });

            nsuites.push_back({
                "H0_vara_bulk_combine_decode", "gaussian_q8_50pct_sync2800_ref_null", 40u, 24u, 0u, 147u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t tidx,
                    uint8_t *sent, size_t, Sha256 &inh,
                    AlignedWorkspace &use_ws, AlignedWorkspace &use_vara_st) {
                    bobcat_vara_hf_params_t vp{
                        128u, BOBCAT_RATE_7_8,
                        BOBCAT_CONTROL_WAVA, 0x5A5Au, 0xA5A5u };
                    int16_t sync_ref[128];
                    const int16_t *ref_ptr = nref;
                    if ((tidx & 1u) != 0u) {
                        for (int i = 0; i < 128; ++i) sync_ref[i] = 2800;
                        ref_ptr = sync_ref;
                    }
                    inh.update(nl, 147u * sizeof(int16_t));
                    inh.update(ref_ptr, 128u * sizeof(int16_t));
                    bobcat_verify_policy_t pol_d = pol_vara_h0;
                    pol_d.looks = 40u;
                    bobcat_vara_state_t *vs = nullptr;
                    BENCH_CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &pol_d, use_vara_st.rw(8704u), &vs) == BOBCAT_OK);
                    bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x5A5Au, 0xA5A5u, 128u, BOBCAT_RATE_7_8 };
                    bobcat_rx_t rx_d{ &pol_d, { nl, 147u, 16u }, { ref_ptr, 128u, 16u } };
                    const bobcat_status_t st_comb = bobcat_vara_hf_combine(&ctx_auto, vs, &r0, &rx_d, use_ws.rw());
                    if (st_comb != BOBCAT_OK &&
                        st_comb != BOBCAT_ERR_REJECTED_UNVERIFIED &&
                        st_comb != BOBCAT_ERR_UNCORRECTABLE) {
                        std::fprintf(stderr, "FATAL H0 vara combine status %d\n", static_cast<int>(st_comb));
                        std::exit(1);
                    }
                    if (st_comb != BOBCAT_OK) {
                        NullTrialOutcome out{};
                        out.status = st_comb;
                        return out;
                    }
                    bobcat_soft_result_t rep_d{};
                    const bobcat_status_t st_d = bobcat_vara_hf_decode(
                        &ctx_auto, vs, use_ws.rw(), { sent, 6u }, &rep_d);
                    return validate_null_call("H0_vara_bulk_combine_decode", st_d, rep_d);
                },
                3145728ULL
            });

            nsuites.push_back({
                "H0_vara_ack", "gaussian_q8_50pct_sync2800_ref_null", 40u, 24u, 0u, 147u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t tidx,
                    uint8_t *sent, size_t, Sha256 &inh,
                    AlignedWorkspace &use_ws, AlignedWorkspace &use_vara_st) {
                    static constexpr uint8_t kTrusted6[6] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC };
                    bobcat_vara_hf_params_t vp{
                        128u, BOBCAT_RATE_7_8,
                        BOBCAT_CONTROL_WAVA, 0x5A5Au, 0xA5A5u };
                    int16_t sync_ref[128];
                    const int16_t *ref_ptr = nref;
                    if ((tidx & 1u) != 0u) {
                        for (int i = 0; i < 128; ++i) sync_ref[i] = 2800;
                        ref_ptr = sync_ref;
                    }
                    inh.update(nl, 147u * sizeof(int16_t));
                    inh.update(ref_ptr, 128u * sizeof(int16_t));
                    inh.update(kTrusted6, sizeof(kTrusted6));
                    bobcat_verify_policy_t pol_d = pol_vara_h0;
                    pol_d.looks = 40u;
                    bobcat_vara_state_t *vs = nullptr;
                    BENCH_CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &pol_d, use_vara_st.rw(8704u), &vs) == BOBCAT_OK);
                    bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x5A5Au, 0xA5A5u, 128u, BOBCAT_RATE_7_8 };
                    bobcat_rx_t rx_d{ &pol_d, { nl, 147u, 16u }, { ref_ptr, 128u, 16u } };
                    const bobcat_status_t st_comb = bobcat_vara_hf_combine(&ctx_auto, vs, &r0, &rx_d, use_ws.rw());
                    if (st_comb != BOBCAT_OK &&
                        st_comb != BOBCAT_ERR_REJECTED_UNVERIFIED &&
                        st_comb != BOBCAT_ERR_UNCORRECTABLE) {
                        std::fprintf(stderr, "FATAL H0 vara combine status %d\n", static_cast<int>(st_comb));
                        std::exit(1);
                    }
                    NullTrialOutcome out{};
                    if (st_comb != BOBCAT_OK) {
                        out.status = st_comb;
                        return out;
                    }
                    const bobcat_status_t st_ack = bobcat_vara_hf_ack(
                        &ctx_auto, vs, { kTrusted6, 6u }, use_ws.rw(), { sent, 16u });
                    if (st_ack != BOBCAT_OK &&
                        st_ack != BOBCAT_ERR_REJECTED_UNVERIFIED &&
                        st_ack != BOBCAT_ERR_UNCORRECTABLE) {
                        std::fprintf(stderr, "FATAL H0 vara ack status %d\n", static_cast<int>(st_ack));
                        std::exit(1);
                    }
                    out.status = st_ack;
                    if (st_ack == BOBCAT_OK) {
                        out.ack_accepted = 1u;
                        out.accepted = 1u;
                    }
                    return out;
                },
                3145728ULL
            });
        }

        if (m3b.adsb) {
            nsuites.push_back({
                "H0_adsb_df17_repair", "gaussian_q8_50pct_trig3200_ref_null", 1u, 24u, 0u, 112u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t tidx,
                    uint8_t *sent, size_t, Sha256 &inh,
                    AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    int16_t sums[112], trig_ref16[16];
                    for (int i = 0; i < 112; ++i) sums[i] = 4096;
                    for (int i = 0; i < 16; ++i) trig_ref16[i] = 3200;
                    const int16_t *ref_ptr = ((tidx & 1u) != 0u) ? trig_ref16 : nref;
                    inh.update(nl, 112u * sizeof(int16_t));
                    inh.update(ref_ptr, 16u * sizeof(int16_t));
                    inh.update(sums, sizeof(sums));
                    bobcat_adsb_params_t ap{
                        BOBCAT_EXPERIMENTAL_ADSB,
                        0x4CA71Du, 1u, BOBCAT_NO_INDEX, 0u };
                    bobcat_rx_t rx{ &pol_adsb_h0, { nl, 112u, 16u }, { ref_ptr, 16u, 16u } };
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_adsb_decode(
                        &ctx_adsb_h0, &ap, &rx, { sums, sizeof(sums) }, use_ws.rw(), { sent, 14u }, &rep);
                    return validate_null_call("H0_adsb_df17_repair", st, rep);
                }
            });
        }

        if (m3b.ble) {
            nsuites.push_back({
                "H0_ble_s2_128", "gaussian_q8_null", 2u, 20u, 0u, 606u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                    Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    inh.update(nl, 606u * sizeof(int16_t));
                    inh.update(nref, 32u * sizeof(int16_t));
                    bobcat_ble_params_t bp{
                        2u, 128u, 0x8E89BED6u, 0x555555u, 38u, 8u
                    };
                    bobcat_rx_t rx{ &pol_an, { nl, 606u, 16u }, { nref, 32u, 16u } };
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_ble_decode(
                        &ctx_auto, &bp, &rx, use_ws.rw(), { sent, slen }, &rep);
                    return validate_null_call("H0_ble_s2_128", st, rep);
                }
            });
        }

        if (m3b.rfid) {
            nsuites.push_back({
                "H0_rfid_epc_fm0", "gaussian_q8_null", 2u, 20u, 0u, 256u,
                [&](const int16_t *nl, const int16_t *nref, uint32_t, uint8_t *sent, size_t slen,
                    Sha256 &inh, AlignedWorkspace &use_ws, AlignedWorkspace &) {
                    inh.update(nl, 256u * sizeof(int16_t));
                    inh.update(nref, 32u * sizeof(int16_t));
                    bobcat_rfid_params_t rp{};
                    rp.profile = BOBCAT_RFID_EPC;
                    rp.line = { BOBCAT_FM0, 128u, 1u, 8u, 0u, 0u };
                    bobcat_rx_t rx{ &pol_an, { nl, 256u, 16u }, { nref, 32u, 16u } };
                    bobcat_soft_result_t rep{};
                    const bobcat_status_t st = bobcat_rfid_decode(
                        &ctx_auto, &rp, &rx, use_ws.rw(), { sent, slen }, &rep);
                    return validate_null_call("H0_rfid_epc_fm0", st, rep);
                }
            });
        }

        static constexpr uint64_t kH0ChunkTrials = 65536ULL;
        for (const NullSuite &ns : nsuites) {
            const uint64_t suite_trials = cfg.certify_h0
                ? ((ns.certify_trials_override != 0ULL)
                    ? ns.certify_trials_override
                    : ((ns.fa_bits >= 24u) ? 50331648ULL : 3145728ULL))
                : (cfg.smoke ? 8000ULL : 500000ULL);
            std::string seed_hex;
            const std::string tag = "B1/alarms/" + ns.cell + "/0/release/0";
            const uint64_t seed0 = sha256_seed64_ascii(tag, &seed_hex);

            const uint64_t n_chunks = (suite_trials + kH0ChunkTrials - 1ULL) / kH0ChunkTrials;
            std::vector<std::array<uint8_t, 32>> chunk_in_digests(n_chunks);
            std::vector<std::array<uint8_t, 32>> chunk_dec_digests(n_chunks);
            std::atomic<uint64_t> next_chunk{0ULL};
            std::atomic<uint64_t> tot_acc{0ULL};
            std::atomic<uint64_t> tot_ack{0ULL};
            std::atomic<uint64_t> tot_unver{0ULL};

            const unsigned avail_hw = cfg.certify_h0 ? restore_initial_affinity() : 1u;
            const unsigned nthr = cfg.certify_h0
                ? std::min<unsigned>(16u, std::max(1u, avail_hw))
                : 1u;

            auto run_chunks = [&]() {
                AlignedWorkspace tws(2 * 1024 * 1024);
                AlignedWorkspace tvara(16896u);
                std::vector<int16_t> nl_loc(2048u);
                int16_t nref_loc[128];
                uint8_t sent_loc[64];
                uint64_t loc_acc = 0ULL, loc_ack = 0ULL, loc_unver = 0ULL;

                for (;;) {
                    const uint64_t cid = next_chunk.fetch_add(1ULL, std::memory_order_relaxed);
                    if (cid >= n_chunks) break;
                    const uint64_t t_beg = cid * kH0ChunkTrials;
                    const uint64_t t_end = std::min<uint64_t>(suite_trials, t_beg + kH0ChunkTrials);
                    Sha256 c_in, c_dec;

                    for (uint64_t t = t_beg; t < t_end; ++t) {
                        // Deterministic per-trial PRNG keyed strictly by global trial index t
                        SplitMix64 trng(seed0 ^ (t * 0x9E3779B97F4A7C15ULL));
                        uint32_t idx = 0u;
                        while (idx + 4u <= ns.n_llrs) {
                            const uint64_t r64 = trng.next();
                            nl_loc[idx + 0u] = glut.signed_q8[(r64 >>  0u) & 0xFFFFULL];
                            nl_loc[idx + 1u] = glut.signed_q8[(r64 >> 16u) & 0xFFFFULL];
                            nl_loc[idx + 2u] = glut.signed_q8[(r64 >> 32u) & 0xFFFFULL];
                            nl_loc[idx + 3u] = glut.signed_q8[(r64 >> 48u) & 0xFFFFULL];
                            idx += 4u;
                        }
                        while (idx < ns.n_llrs) {
                            nl_loc[idx++] = glut.signed_q8[trng.next() & 0xFFFFULL];
                        }
                        for (uint32_t j = 0u; j < 128u; j += 4u) {
                            const uint64_t r64 = trng.next();
                            nref_loc[j + 0u] = glut.signed_q8[(r64 >>  0u) & 0xFFFFULL];
                            nref_loc[j + 1u] = glut.signed_q8[(r64 >> 16u) & 0xFFFFULL];
                            nref_loc[j + 2u] = glut.signed_q8[(r64 >> 32u) & 0xFFFFULL];
                            nref_loc[j + 3u] = glut.signed_q8[(r64 >> 48u) & 0xFFFFULL];
                        }

                        std::memset(sent_loc, 0xEE, sizeof(sent_loc));
                        const NullTrialOutcome out = ns.eval_trial(
                            nl_loc.data(), nref_loc, static_cast<uint32_t>(t),
                            sent_loc, 32u, c_in, tws, tvara);
                        if (out.accepted != 0u) {
                            loc_acc += out.accepted;
                        } else {
                            for (size_t b = 0u; b < sizeof(sent_loc); ++b) {
                                BENCH_CHECK(sent_loc[b] == 0xEEu);
                            }
                        }
                        loc_ack += out.ack_accepted;
                        loc_unver += out.unverified;

                        const int32_t st_i32 = static_cast<int32_t>(out.status);
                        uint8_t drec[11];
                        std::memcpy(drec + 0, &st_i32, 4u);
                        drec[4] = static_cast<uint8_t>(out.accepted & 0xFFu);
                        drec[5] = static_cast<uint8_t>(out.ack_accepted & 0xFFu);
                        drec[6] = static_cast<uint8_t>(out.unverified & 0xFFu);
                        std::memcpy(drec + 7, &out.v_flags, 4u);
                        c_dec.update(drec, sizeof(drec));
                    }

                    c_in.finish(chunk_in_digests[cid].data());
                    c_dec.finish(chunk_dec_digests[cid].data());
                }

                tot_acc.fetch_add(loc_acc, std::memory_order_relaxed);
                tot_ack.fetch_add(loc_ack, std::memory_order_relaxed);
                tot_unver.fetch_add(loc_unver, std::memory_order_relaxed);
            };

            if (nthr <= 1u) {
                run_chunks();
            } else {
                std::vector<std::thread> workers;
                workers.reserve(nthr);
                for (unsigned tid = 0u; tid < nthr; ++tid) {
                    workers.emplace_back(run_chunks);
                }
                for (auto &th : workers) th.join();
                (void)pin_to_core(cfg.pinned_cpu);
            }

            Sha256 in_sha, dec_sha;
            in_sha.update_u64(suite_trials);
            dec_sha.update_u64(suite_trials);
            for (uint64_t cid = 0ULL; cid < n_chunks; ++cid) {
                in_sha.update(chunk_in_digests[cid].data(), 32u);
                dec_sha.update(chunk_dec_digests[cid].data(), 32u);
            }

            const uint64_t accepts = tot_acc.load();
            const uint64_t ack_accepts = tot_ack.load();
            const uint64_t unverified = tot_unver.load();
            BENCH_CHECK(accepts == 0u && ack_accepts == 0u && unverified == 0u);

            AlarmRecord ar;
            ar.cell = ns.cell;
            ar.law = ns.law;
            ar.seed_hash = seed_hex;
            ar.attempts = suite_trials;
            ar.looks = ns.looks;
            ar.accepts = accepts;
            ar.ack_accepts = ack_accepts;
            ar.unverified = unverified;
            ar.fa_bits = ns.fa_bits;
            ar.calibration_id = ns.cal_id;
            ar.input_hash = in_sha.hex();
            ar.decisions_hash = dec_sha.hex();
            alarm_rows.push_back(std::move(ar));
        }
    }

    // ========================================================================
    // Section 4: Cross-ISA Bit-Exact Golden, VTC & 0-Alloc Matrix (golden.csv)
    if (!cfg.alarms_only) {
    // ========================================================================
    std::printf("[4/5] Running cross-ISA bit-exact golden & VTC matrix...\n");
    {
        struct TierEntry {
            bobcat_isa_t isa;
            const char *name;
        };
        static constexpr TierEntry kAllTiers[] = {
            { BOBCAT_ISA_SCALAR,      "Scalar" },
            { BOBCAT_ISA_AUTO,        "Auto" },
            { BOBCAT_ISA_SSSE3,       "SSSE3" },
            { BOBCAT_ISA_AVX2,        "AVX2" },
            { BOBCAT_ISA_AVX2_GFNI,   "AVX2_GFNI" },
            { BOBCAT_ISA_AVX512,      "AVX512" },
            { BOBCAT_ISA_AVX512_GFNI, "AVX512_GFNI" },
            { BOBCAT_ISA_NEON,        "NEON" },
        };

        std::vector<std::pair<bobcat_context_t, std::string>> active_ctxs;
        std::vector<bobcat_context_t> active_adsb_ctxs;
        for (const TierEntry &te : kAllTiers) {
            bobcat_context_t c{};
            const bobcat_status_t st = bobcat_context_init(&c, te.isa, 0u);
            if (st == BOBCAT_OK) {
                active_ctxs.emplace_back(c, te.name);
                bobcat_context_t ca{};
                BENCH_CHECK(bobcat_context_init(&ca, te.isa,
                                                BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
                active_adsb_ctxs.push_back(ca);
            } else {
                BENCH_CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
            }
        }
        BENCH_CHECK(!active_ctxs.empty() && active_ctxs[0].second == "Scalar");

        const uint32_t cases_per_mod = cfg.smoke ? 64u : 512u;
        AlignedWorkspace vara_gold_st(16896u);

        auto hash_verify_result = [](Sha256 &h, const bobcat_verify_result_t &vr) {
            h.update(&vr.log_post_ratio, sizeof(vr.log_post_ratio));
            h.update(&vr.accepted, sizeof(vr.accepted));
            h.update(&vr.candidate_count, sizeof(vr.candidate_count));
            h.update(&vr.pfa_bound_log2, sizeof(vr.pfa_bound_log2));
            h.update(&vr.flags, sizeof(vr.flags));
            h.update(&vr.winner, sizeof(vr.winner));
            h.update(&vr.residual_rank, sizeof(vr.residual_rank));
        };
        auto hash_soft_result = [&](Sha256 &h, const bobcat_soft_result_t &sr) {
            hash_verify_result(h, sr.verify);
            h.update(&sr.best_metric, sizeof(sr.best_metric));
            h.update(&sr.second_metric, sizeof(sr.second_metric));
            h.update(&sr.kind, sizeof(sr.kind));
            h.update(&sr.corrected, sizeof(sr.corrected));
            h.update(&sr.iterations, sizeof(sr.iterations));
            h.update(&sr.trials, sizeof(sr.trials));
        };
        auto hash_hard_result = [](Sha256 &h, const bobcat_hard_result_t &hr) {
            h.update(&hr.status, sizeof(hr.status));
            h.update(&hr.kind, sizeof(hr.kind));
            h.update(&hr.corrected, sizeof(hr.corrected));
            h.update(&hr.erased_used, sizeof(hr.erased_used));
            h.update(&hr.failing_word_index, sizeof(hr.failing_word_index));
        };
        auto hash_round = [](Sha256 &h, const bobcat_round_t &rd) {
            h.update(&rd.kind, sizeof(rd.kind));
            h.update(&rd.rv, sizeof(rd.rv));
            h.update(&rd.repeat, sizeof(rd.repeat));
            h.update(&rd.session, sizeof(rd.session));
            h.update(&rd.sequence, sizeof(rd.sequence));
            h.update(&rd.k, sizeof(rd.k));
            h.update(&rd.rate, sizeof(rd.rate));
        };
        auto check_and_hash_canary = [](const void *ptr, size_t n, uint64_t &store_err, Sha256 &ext_h) {
            const uint8_t *b = static_cast<const uint8_t *>(ptr);
            ext_h.update(b, n);
            for (size_t i = 0u; i < n; ++i) {
                if (b[i] != 0xCCu) ++store_err;
            }
        };
        auto hash_ws_soft_diag = [&](const bobcat_rw_t &ws_rw, bobcat_status_t dec_st, Sha256 &ext_h) {
            bobcat_soft_result_t diag{};
            const bobcat_status_t dst = bobcat_workspace_soft_diag({ ws_rw.data, ws_rw.bytes }, &diag);
            if (dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED || dec_st == BOBCAT_ERR_UNCORRECTABLE) {
                BENCH_CHECK(dst == BOBCAT_OK);
            }
            const int32_t dst32 = static_cast<int32_t>(dst);
            ext_h.update(&dst32, sizeof(dst32));
            if (dst == BOBCAT_OK) {
                hash_soft_result(ext_h, diag);
            }
        };
        auto hash_ws_hard_diag = [&](const bobcat_rw_t &ws_rw, bobcat_status_t dec_st, Sha256 &ext_h) {
            bobcat_hard_result_t diag[4]{};
            size_t dcnt = 0u;
            const bobcat_status_t dst = bobcat_workspace_hard_diag({ ws_rw.data, ws_rw.bytes }, diag, 4u, &dcnt);
            if (dec_st == BOBCAT_ERR_UNCORRECTABLE) {
                BENCH_CHECK(dst == BOBCAT_OK && dcnt >= 1u);
            }
            const int32_t dst32 = static_cast<int32_t>(dst);
            const uint64_t dcnt64 = static_cast<uint64_t>(dcnt);
            ext_h.update(&dst32, sizeof(dst32));
            ext_h.update(&dcnt64, sizeof(dcnt64));
            if (dst == BOBCAT_OK) {
                for (size_t i = 0u; i < dcnt && i < 4u; ++i) {
                    hash_hard_result(ext_h, diag[i]);
                }
            }
        };

        auto run_golden_suite = [&](const std::string &suite_name,
                                    std::function<void(const bobcat_context_t &ctx,
                                                       const bobcat_context_t &ctx_adsb,
                                                       uint32_t idx,
                                                       Sha256 &in_h,
                                                       Sha256 &obs_h,
                                                       Sha256 &ext_h,
                                                       uint64_t &ok_c,
                                                       uint64_t &rej_c,
                                                       uint64_t &err_c,
                                                       uint64_t &store_err)> fn) {
            std::string scalar_oracle_hash;
            std::string scalar_ext_hash;
            for (size_t ti = 0u; ti < active_ctxs.size(); ++ti) {
                const bobcat_context_t &ctx = active_ctxs[ti].first;
                const bobcat_context_t &ctx_adsb = active_adsb_ctxs[ti];
                const std::string &sel_name = active_ctxs[ti].second;
                const std::string act_name =
                    bobcat_sd_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa));

                Sha256 in_h, obs_h, ext_h;
                uint64_t ok_c = 0u, rej_c = 0u, err_c = 0u, store_err = 0u;

                AllocTrapScope trap;
                for (uint32_t idx = 0u; idx < cases_per_mod; ++idx) {
                    fn(ctx, ctx_adsb, idx, in_h, obs_h, ext_h, ok_c, rej_c, err_c, store_err);
                }
                const uint64_t allocs = trap.stop_and_read();

                const std::string obs_hex = obs_h.hex();
                const std::string ext_hex = ext_h.hex();
                if (ti == 0u) {
                    scalar_oracle_hash = obs_hex;
                    scalar_ext_hash = ext_hex;
                }
                const uint64_t mism = (obs_hex == scalar_oracle_hash && ext_hex == scalar_ext_hash) ? 0u : 1u;
                if (mism != 0u || store_err != 0u || allocs != 0u || ok_c == 0u) {
                    std::fprintf(stderr,
                                 "FATAL: Golden suite %s (%s) failed: mism=%llu store_err=%llu allocs=%llu ok=%llu rej=%llu err=%llu\n",
                                 suite_name.c_str(), sel_name.c_str(),
                                 static_cast<unsigned long long>(mism),
                                 static_cast<unsigned long long>(store_err),
                                 static_cast<unsigned long long>(allocs),
                                 static_cast<unsigned long long>(ok_c),
                                 static_cast<unsigned long long>(rej_c),
                                 static_cast<unsigned long long>(err_c));
                    std::exit(1);
                }

                GoldenRecord gr;
                gr.cell = "G_" + suite_name + "_" + sel_name;
                gr.selector = sel_name;
                gr.active = act_name;
                gr.fixture_set = suite_name;
                gr.cases = cases_per_mod;
                gr.ok = ok_c;
                gr.rejected = rej_c;
                gr.errors = err_c;
                gr.mismatches = mism;
                gr.stores_on_error = store_err;
                gr.allocations = allocs;
                gr.input_hash = in_h.hex();
                gr.oracle_hash = scalar_oracle_hash;
                gr.observed_hash = obs_hex;
                golden_rows.push_back(std::move(gr));
            }
        };

        bobcat_verify_policy_t gpol{};
        BENCH_CHECK(bobcat_verify_policy_init(&gpol) == BOBCAT_OK);
        gpol.odds_bits = 8u;
        gpol.looks = 2u;

        bobcat_verify_policy_t gpol_cell = gpol;
        gpol_cell.tail_mode = BOBCAT_TAIL_ANALYTIC;
        bobcat_verify_policy_t gpol_osd_ebch2 = gpol;
        gpol_osd_ebch2.looks = 1u;
        (void)bind_cal_cell(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 2u), gpol_osd_ebch2);

        run_golden_suite("verify_quantize_posterior", [&](const bobcat_context_t &ctx,
                                                          const bobcat_context_t &,
                                                          uint32_t idx, Sha256 &in_h, Sha256 &obs_h,
                                                          Sha256 &ext_h,
                                                          uint64_t &ok_c, uint64_t &rej_c,
                                                          uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x01010000ULL ^ idx);
            alignas(64) int16_t q12[128], q8_out[128];
            for (int i = 0; i < 128; ++i) {
                q12[i] = (i == 0 && (idx & 3u) == 0u) ? INT16_MIN : static_cast<int16_t>((rng.next() % 65535u) - 32767);
            }
            in_h.update(q12, sizeof(q12));
            std::memset(q8_out, 0xCC, sizeof(q8_out));
            const bool bad_arg = ((idx & 7u) == 7u);
            const bobcat_channel_model_t gch_cell{ 524288u };
            const bobcat_status_t qst = bobcat_quantize(&ctx,
                                                        &gch_cell,
                                                        { q12, sizeof(q12) },
                                                        bad_arg ? 11u : 16u,
                                                        { q8_out, sizeof(q8_out) });
            const int32_t st32 = static_cast<int32_t>(qst);
            obs_h.update(&st32, sizeof(st32));
            if (qst != BOBCAT_OK) {
                ++err_c;
                const uint8_t *raw = reinterpret_cast<const uint8_t *>(q8_out);
                for (size_t b = 0u; b < sizeof(q8_out); ++b) if (raw[b] != 0xCCu) ++store_err;
                return;
            }
            obs_h.update(q8_out, sizeof(q8_out));

            bobcat_candidate_t cands[8]{};
            for (uint32_t c = 0u; c < 8u; ++c) {
                const int64_t m = -static_cast<int64_t>(c * 12 + (idx & 7u)) * 65536LL;
                cands[c] = { m, m + 1024LL, c, BOBCAT_CHECK_CRC | BOBCAT_CHECK_REENCODE, 0u, 16u };
            }
            const int64_t ref_lo = ((idx & 3u) == 3u) ? (-10LL * 65536LL) : (28LL * 65536LL);
            bobcat_evidence_t ev{ BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, ref_lo };
            bobcat_verify_result_t vr{};
            BENCH_CHECK(bobcat_verify(&ctx, &gpol_cell, &ev, cands, 8u, ws.rw(8192u), &vr) == BOBCAT_OK);
            obs_h.update(&vr.accepted, sizeof(vr.accepted));
            obs_h.update(&vr.log_post_ratio, sizeof(vr.log_post_ratio));
            ext_h.update(q8_out, sizeof(q8_out));
            hash_verify_result(ext_h, vr);
            if (vr.accepted) ++ok_c; else ++rej_c;
        });

        run_golden_suite("rs1b_qr_44_28", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                              uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                              uint64_t &ok_c, uint64_t &rej_c,
                                              uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x11110000ULL ^ idx);
            bobcat_rs1b_params_t p{};
            p.n = 44u; p.k = 28u; p.polynomial = 0x11Du; p.fcr = 0u; p.prim = 1u;
            uint8_t msg[28], cw[44]{}, out[44];
            for (int i = 0; i < 28; ++i) msg[i] = static_cast<uint8_t>(rng.next());
            BENCH_CHECK(bobcat_rs1b_encode(&ctx, &p, 1u, { msg, 28u }, ws.rw(), { cw, 44u }) == BOBCAT_OK);
            const bool uncorr = ((idx & 7u) == 7u);
            const uint32_t nerr = uncorr ? 12u : (idx % 9u);
            for (uint32_t e = 0u; e < nerr; ++e) cw[(e * 5u + idx) % 44u] ^= static_cast<uint8_t>(0x31u + e);
            in_h.update(cw, 44u);
            std::memset(out, 0xCC, 44u);
            bobcat_hard_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_rs1b_decode(&ctx, &p, 1u, { cw, 44u }, { nullptr, 0u },
                                                          ws.rw(), { out, 44u }, &rep, 1u);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(cw, 44u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 44u);
                ext_h.update(out, 44u);
                hash_hard_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 44u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_hard_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("qr_header_format", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                                 uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                 uint64_t &ok_c, uint64_t &rej_c,
                                                 uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x18180000ULL ^ idx);
            bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
            const uint8_t sym = static_cast<uint8_t>(idx & 31u);
            const uint16_t w = kQrFormatWords[sym];
            int16_t llrs[30], ref64[64];
            for (int i = 0; i < 64; ++i) ref64[i] = 1800;
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 30; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 17u) - 8);
            } else {
                for (uint32_t i = 0u; i < 30u; ++i) {
                    llrs[i] = (((w >> (14u - (i % 15u))) & 1u) == 0u) ? 1600 : -1600;
                }
                for (uint32_t e = 0u; e < (idx % 4u); ++e) {
                    const uint32_t pos = (e * 7u + idx) % 30u;
                    llrs[pos] = static_cast<int16_t>(-llrs[pos] / 8);
                }
            }
            in_h.update(llrs, sizeof(llrs));
            uint8_t out = 0xCCu;
            bobcat_rx_t rx{ &gpol, { llrs, 30u, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx, &qp, &rx, ws.rw(), { &out, 1u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                ext_h.update(&out, 1u);
                hash_soft_result(ext_h, rep);
                const uint8_t out_shifted = static_cast<uint8_t>(out >> 3u);
                obs_h.update(&out_shifted, 1u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(&out, 1u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("golay_m17_turyn", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                                uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                uint64_t &ok_c, uint64_t &rej_c,
                                                uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x22220000ULL ^ idx);
            uint8_t msg[2] = { static_cast<uint8_t>(rng.next()), static_cast<uint8_t>(rng.next() & 0xF0u) };
            uint8_t cw[3]{}, out[2];
            BENCH_CHECK(bobcat_golay_short_encode(&ctx, &p_m17, { msg, 2u }, ws.rw(), { cw, 3u }) == BOBCAT_OK);
            int16_t llrs[24], ref64[64];
            for (int i = 0; i < 64; ++i) ref64[i] = 1800;
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 24; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 21u) - 10);
            } else {
                encode_bits_to_q8_llrs(cw, 24u, 1600, llrs);
                for (uint32_t e = 0u; e < (idx % 5u); ++e) {
                    const uint32_t pos = (e * 7u + idx) % 24u;
                    llrs[pos] = static_cast<int16_t>(-llrs[pos] / 8);
                }
            }
            in_h.update(llrs, sizeof(llrs));
            std::memset(out, 0xCC, 2u);
            bobcat_rx_t rx{ &gpol, { llrs, 24u, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx, &p_m17, &rx, ws.rw(),
                                                                      { out, 2u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(cw, 3u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 2u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                ext_h.update(out, 2u);
                hash_soft_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 2u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("viterbi_wava_k9", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                                uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                uint64_t &ok_c, uint64_t &rej_c,
                                                uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x28280000ULL ^ idx);
            bobcat_viterbi_wava_params_t pk9{};
            pk9.constraint = 9u; pk9.data_bits = 64u; pk9.g0 = 0x1afu; pk9.g1 = 0x11du;
            pk9.termination = BOBCAT_TAIL_BITING; pk9.puncture = 1ULL; pk9.period = 1u; pk9.list = 1u;
            uint8_t msg[8], cw[16]{}, out[8];
            for (int i = 0; i < 8; ++i) msg[i] = static_cast<uint8_t>(rng.next());
            BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx, &pk9, { msg, 8u }, ws.rw(), { cw, 16u }) == BOBCAT_OK);
            int16_t llrs[128], ref64[64];
            for (int i = 0; i < 64; ++i) ref64[i] = 1800;
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 128; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
            } else {
                encode_bits_to_q8_llrs(cw, 128u, 1600, llrs);
                for (uint32_t e = 0u; e < (idx % 6u); ++e) {
                    const uint32_t pos = (e * 19u + idx) % 128u;
                    llrs[pos] = static_cast<int16_t>(-llrs[pos] / 6);
                }
            }
            in_h.update(llrs, sizeof(llrs));
            std::memset(out, 0xCC, 8u);
            bobcat_rx_t rx{ &gpol, { llrs, 128u, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_viterbi_wava_decode(&ctx, &pk9, &rx, ws.rw(),
                                                                  { out, 8u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(cw, 16u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 8u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                ext_h.update(out, 8u);
                hash_soft_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 8u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("mlse_fm0_128", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                             uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                             uint64_t &ok_c, uint64_t &rej_c,
                                             uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x2C2C0000ULL ^ idx);
            bobcat_mlse_params_t pml{};
            pml.line_code = BOBCAT_FM0; pml.data_bits = 128u; pml.m = 1u; pml.list = 1u; pml.last_level = 1u;
            uint8_t msg[16], chips[32]{}, out[16];
            for (int i = 0; i < 16; ++i) msg[i] = static_cast<uint8_t>(rng.next());
            uint32_t lv = 1u;
            for (uint32_t t = 0u; t < 128u; ++t) {
                const uint32_t b = get_bit_msb(msg, t);
                const uint32_t a = lv ^ 1u;
                const uint32_t d = a ^ (1u - b);
                lv = d;
                set_bit_msb(chips, 2u * t, a);
                set_bit_msb(chips, 2u * t + 1u, d);
            }
            int16_t llrs[256], ref64[64];
            for (int i = 0; i < 64; ++i) ref64[i] = 1800;
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 256; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
            } else {
                encode_bits_to_q8_llrs(chips, 256u, 2800, llrs);
                llrs[(idx * 7u) % 256u] = static_cast<int16_t>(-llrs[(idx * 7u) % 256u] / 16);
            }
            in_h.update(llrs, sizeof(llrs));
            std::memset(out, 0xCC, 16u);
            bobcat_rx_t rx{ &gpol, { llrs, 256u, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_mlse_decode(&ctx, &pml, &rx, ws.rw(),
                                                          { out, 16u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(chips, 32u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 16u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                ext_h.update(out, 16u);
                hash_soft_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 16u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("osd_ebch128_ord2", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                                 uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                 uint64_t &ok_c, uint64_t &rej_c,
                                                 uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x2F2F0000ULL ^ idx);
            uint8_t msg[8], cw[16]{}, out[8];
            for (int i = 0; i < 8; ++i) msg[i] = static_cast<uint8_t>(rng.next());
            BENCH_CHECK(bobcat_osd_encode(&ctx, &p_ebch2, { msg, 8u }, ws.rw(), { cw, 16u }) == BOBCAT_OK);
            int16_t llrs[128];
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 128; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
            } else {
                encode_bits_to_q8_llrs(cw, 128u, 2200, llrs);
                for (uint32_t e = 0u; e < (idx % 9u); ++e) {
                    const uint32_t pos = (e * 13u + idx) % 128u;
                    llrs[pos] = (llrs[pos] > 0) ? -120 : 120;
                }
            }
            in_h.update(llrs, sizeof(llrs));
            std::memset(out, 0xCC, 8u);
            bobcat_rx_t rx{ &gpol_osd_ebch2, { llrs, 128u, 16u }, { nullptr, 0u, 0u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_osd_decode(&ctx, &p_ebch2, &rx, ws.rw(),
                                                         { out, 8u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(cw, 16u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 8u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                ext_h.update(out, 8u);
                hash_soft_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 8u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        run_golden_suite("ldpc_datac0_osd2", [&](const bobcat_context_t &ctx, const bobcat_context_t &,
                                                 uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                 uint64_t &ok_c, uint64_t &rej_c,
                                                 uint64_t &err_c, uint64_t &store_err) {
            SplitMix64 rng(0x33330000ULL ^ idx);
            bobcat_ldpc_hf_params_t pd{
                BOBCAT_LDPC_DATAC0, 25u, 2u, 0u };
            uint8_t msg[14], cw[32]{}, out[14];
            for (int i = 0; i < 14; ++i) msg[i] = static_cast<uint8_t>(rng.next());
            BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx, &pd, { msg, 14u }, ws.rw(), { cw, 32u }) == BOBCAT_OK);
            int16_t llrs[256], ref64[64];
            for (int i = 0; i < 64; ++i) ref64[i] = 1536;
            if ((idx & 7u) == 7u) {
                for (int i = 0; i < 256; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
            } else {
                encode_bits_to_q8_llrs(cw, 256u, 1500, llrs);
                for (uint32_t e = 0u; e < (idx % 8u); ++e) {
                    const uint32_t pos = (e * 31u + idx) % 256u;
                    llrs[pos] = (llrs[pos] > 0) ? -90 : 90;
                }
            }
            in_h.update(llrs, sizeof(llrs));
            std::memset(out, 0xCC, 14u);
            bobcat_rx_t rx{ &gpol, { llrs, 256u, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            std::memset(&rep, 0xCC, sizeof(rep));
            const bobcat_status_t st = bobcat_ldpc_hf_decode(&ctx, &pd, &rx, ws.rw(),
                                                             { out, 14u }, &rep);
            const int32_t st32 = static_cast<int32_t>(st);
            obs_h.update(&st32, sizeof(st32));
            ext_h.update(cw, 32u);
            ext_h.update(&st32, sizeof(st32));
            if (st == BOBCAT_OK) {
                ++ok_c;
                obs_h.update(out, 14u);
                obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                ext_h.update(out, 14u);
                hash_soft_result(ext_h, rep);
            } else {
                if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                check_and_hash_canary(out, 14u, store_err, ext_h);
                check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                hash_ws_soft_diag(ws.rw(), st, ext_h);
            }
        });

        if (m3b.vara_hf) {
            run_golden_suite(cfg.baseline_fixture_mode ? "vara_hf_ir_ctrl_qrn" : "vara_hf_ir_ctrl_qrn_fs", [&](const bobcat_context_t &ctx,
                                                        const bobcat_context_t &,
                                                        uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                        uint64_t &ok_c, uint64_t &rej_c,
                                                        uint64_t &err_c, uint64_t &store_err) {
                SplitMix64 rng(0x44440000ULL ^ idx);
                int16_t res_q12[16 * 9], mat_q12[16 * 32], qrn_out[16 * 32]{};
                uint32_t var_out[16]{};
                for (int i = 0; i < 16 * 9; ++i) res_q12[i] = static_cast<int16_t>((rng.next() % 501u) - 250);
                for (int i = 0; i < 16 * 32; ++i) mat_q12[i] = (rng.next() & 1u) ? -3600 : 3600;
                bobcat_qrn_params_t qp{ 16u, 32u, 9u, 4096u, 65536u };
                BENCH_CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res_q12, sizeof(res_q12) },
                                               { mat_q12, sizeof(mat_q12) },
                                               { var_out, sizeof(var_out) },
                                               { qrn_out, sizeof(qrn_out) }) == BOBCAT_OK);
                obs_h.update(qrn_out, sizeof(qrn_out));
                obs_h.update(var_out, sizeof(var_out));

                bobcat_vara_hf_params_t vp{
                    128u, BOBCAT_RATE_1_2,
                    BOBCAT_CONTROL_WAVA, 0x1234u, static_cast<uint32_t>(100u + idx) };
                bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, 100u + idx, 128u, BOBCAT_RATE_1_2 };
                bobcat_round_t r1{ BOBCAT_HF_DATA, 1u, 0u, 0x1234u, 100u + idx, 128u, BOBCAT_RATE_1_2 };
                uint8_t ctrl16[16]{}, pay6[6], tx0[32]{}, tx1[20]{}, out6[6], ack16[16];
                for (int i = 0; i < 6; ++i) pay6[i] = static_cast<uint8_t>(rng.next());
                BENCH_CHECK(bobcat_vara_hf_control_encode(&ctx, &vp, &r0, ws.rw(), { ctrl16, 16u }) == BOBCAT_OK);
                BENCH_CHECK(bobcat_vara_hf_encode(&ctx, &vp, &r0, { pay6, 6u }, ws.rw(), { tx0, 32u }) == BOBCAT_OK);
                BENCH_CHECK(bobcat_vara_hf_encode(&ctx, &vp, &r1, { pay6, 6u }, ws.rw(), { tx1, 20u }) == BOBCAT_OK);

                int16_t cllrs[128], l0[256], l1[160], ref128[128];
                for (int i = 0; i < 128; ++i) ref128[i] = 3000;
                encode_bits_to_q8_llrs(ctrl16, 128u, 2200, cllrs);
                if ((idx & 7u) == 7u) {
                    for (int i = 0; i < 256; ++i) l0[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
                    for (int i = 0; i < 160; ++i) l1[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
                } else {
                    encode_bits_to_q8_llrs(tx0, 256u, 2600, l0);
                    encode_bits_to_q8_llrs(tx1, 160u, 2600, l1);
                    for (uint32_t e = 0u; e < (idx % 6u); ++e) l0[(e * 37u + idx) % 256u] = -140;
                }
                if (cfg.baseline_fixture_mode) {
                    in_h.update(l0, sizeof(l0));
                } else {
                    // The pinned fixture hashes a 32-byte little-endian
                    // record and its format discriminator independently of
                    // the native bobcat_qrn_params_t layout and ABI cookie.
                    constexpr uint32_t kQrnFixtureRecordBytes = 32u;
                    constexpr uint32_t kQrnFixtureFormat = 65536u;
                    const uint32_t qrn_cfg_words[14] = {
                        kQrnFixtureRecordBytes, kQrnFixtureFormat, qp.symbols, qp.tones,
                        qp.pilots, qp.floor_q24, qp.nominal_q24, 0u,
                        vp.k, vp.rate, vp.control, vp.session,
                        vp.sequence, 0u
                    };
                    uint8_t qrn_cfg_le[sizeof(qrn_cfg_words)];
                    for (size_t wi = 0u; wi < 14u; ++wi) {
                        const uint32_t w = qrn_cfg_words[wi];
                        qrn_cfg_le[4u * wi + 0u] = static_cast<uint8_t>(w & 0xFFu);
                        qrn_cfg_le[4u * wi + 1u] = static_cast<uint8_t>((w >> 8u) & 0xFFu);
                        qrn_cfg_le[4u * wi + 2u] = static_cast<uint8_t>((w >> 16u) & 0xFFu);
                        qrn_cfg_le[4u * wi + 3u] = static_cast<uint8_t>((w >> 24u) & 0xFFu);
                    }
                    in_h.update(qrn_cfg_le, sizeof(qrn_cfg_le));
                    in_h.update(res_q12, sizeof(res_q12));
                    in_h.update(mat_q12, sizeof(mat_q12));
                    in_h.update(pay6, sizeof(pay6));
                    in_h.update(cllrs, sizeof(cllrs));
                    in_h.update(l0, sizeof(l0));
                    in_h.update(l1, sizeof(l1));
                    in_h.update(ref128, sizeof(ref128));
                }

                bobcat_verify_policy_t vpol_c{};
                BENCH_CHECK(bobcat_verify_policy_init(&vpol_c) == BOBCAT_OK);
                vpol_c.fa_bits = 24u;
                vpol_c.odds_bits = 20u;
                vpol_c.looks = 16u;

                bobcat_verify_policy_t vpol_d = vpol_c;
                vpol_d.looks = 32u;

                ext_h.update(qrn_out, sizeof(qrn_out));
                ext_h.update(var_out, sizeof(var_out));
                ext_h.update(ctrl16, 16u);
                ext_h.update(tx0, 32u);
                ext_h.update(tx1, 20u);

                bobcat_rx_t crx{ &vpol_c, { cllrs, 128u, 16u }, { ref128, 128u, 16u } };
                bobcat_round_t cdec{};
                bobcat_soft_result_t crep{};
                BENCH_CHECK(bobcat_vara_hf_control_decode(&ctx, &vp, &crx, ws.rw(), &cdec, &crep) == BOBCAT_OK);
                obs_h.update(&cdec.sequence, sizeof(cdec.sequence));
                hash_round(ext_h, cdec);
                hash_soft_result(ext_h, crep);

                bobcat_vara_state_t *vs = nullptr;
                size_t req_vst = 0u;
                BENCH_CHECK(bobcat_vara_hf_state_bytes(&vp, &req_vst) == BOBCAT_OK);
                BENCH_CHECK(bobcat_vara_hf_init(&ctx, &vp, &vpol_d, vara_gold_st.rw(8704u), &vs) == BOBCAT_OK);
                bobcat_rx_t rx0{ &vpol_d, { l0, 256u, 16u }, { ref128, 128u, 16u } };
                bobcat_rx_t rx1{ &vpol_d, { l1, 160u, 16u }, { ref128, 128u, 16u } };
                BENCH_CHECK(bobcat_vara_hf_combine(&ctx, vs, &r0, &rx0, ws.rw()) == BOBCAT_OK);
                BENCH_CHECK(bobcat_vara_hf_combine(&ctx, vs, &r1, &rx1, ws.rw()) == BOBCAT_OK);
                alignas(64) uint8_t st_snap[4608];
                BENCH_CHECK(req_vst <= sizeof(st_snap));
                std::memcpy(st_snap, vs, req_vst);
                ext_h.update(st_snap, req_vst);
                std::memset(out6, 0xCC, 6u);
                std::memset(ack16, 0xCC, 16u);
                bobcat_soft_result_t rep{};
                std::memset(&rep, 0xCC, sizeof(rep));
                const bobcat_status_t st = bobcat_vara_hf_decode(&ctx, vs, ws.rw(), { out6, 6u }, &rep);
                // Compare complete persistent HARQ state unconditionally after decode & hash into ext_h
                if (std::memcmp(st_snap, vs, req_vst) != 0) ++store_err;
                ext_h.update(vs, req_vst);
                const int32_t st32 = static_cast<int32_t>(st);
                obs_h.update(&st32, sizeof(st32));
                ext_h.update(&st32, sizeof(st32));
                if (st == BOBCAT_OK) {
                    ++ok_c;
                    obs_h.update(out6, 6u);
                    obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                    ext_h.update(out6, 6u);
                    hash_soft_result(ext_h, rep);
                    const bobcat_status_t ast = bobcat_vara_hf_ack(&ctx, vs, { pay6, 6u }, ws.rw(), { ack16, 16u });
                    BENCH_CHECK(ast == BOBCAT_OK);
                    if (std::memcmp(st_snap, vs, req_vst) != 0) ++store_err;
                    const int32_t ast32 = static_cast<int32_t>(ast);
                    obs_h.update(ack16, 16u);
                    ext_h.update(&ast32, sizeof(ast32));
                    ext_h.update(ack16, 16u);
                    ext_h.update(vs, req_vst);
                } else {
                    // Whitelist valid rejection statuses before asserting ACK parity.
                    BENCH_CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE);
                    if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                    check_and_hash_canary(out6, 6u, store_err, ext_h);
                    check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                    hash_ws_soft_diag(ws.rw(), st, ext_h);
                    const bobcat_status_t ast = bobcat_vara_hf_ack(&ctx, vs, { pay6, 6u }, ws.rw(), { ack16, 16u });
                    // Require exact expected ACK status matching bulk decode rejection status
                    BENCH_CHECK(ast == st);
                    if (std::memcmp(st_snap, vs, req_vst) != 0) ++store_err;
                    const int32_t ast32 = static_cast<int32_t>(ast);
                    ext_h.update(&ast32, sizeof(ast32));
                    check_and_hash_canary(ack16, 16u, store_err, ext_h);
                    ext_h.update(vs, req_vst);
                }
            });
        }

        if (m3b.adsb) {
            run_golden_suite("adsb_df17_repair", [&](const bobcat_context_t &,
                                                     const bobcat_context_t &ctx_adsb,
                                                     uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                     uint64_t &ok_c, uint64_t &rej_c,
                                                     uint64_t &err_c, uint64_t &store_err) {
                SplitMix64 rng(0x55550000ULL ^ idx);
                uint8_t df17[14] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
                for (int i = 5; i < 11; ++i) df17[i] = static_cast<uint8_t>(rng.next());
                append_adsb_crc24(df17);

                int16_t allrs[112], sums[112], pre16[16];
                for (int i = 0; i < 112; ++i) sums[i] = 4096;
                for (int i = 0; i < 16; ++i) pre16[i] = 3200;
                if ((idx & 7u) == 7u) {
                    for (int i = 0; i < 112; ++i) allrs[i] = static_cast<int16_t>((rng.next() % 31u) - 15);
                } else {
                    encode_bits_to_q8_llrs(df17, 112u, 3200, allrs);
                    for (uint32_t e = 0u; e < (idx % 3u); ++e) {
                        const uint32_t pos = 32u + ((e * 23u + idx) % 72u);
                        allrs[pos] = static_cast<int16_t>(-allrs[pos] / 24);
                    }
                }
                in_h.update(allrs, sizeof(allrs));

                bobcat_adsb_params_t ap{
                    BOBCAT_EXPERIMENTAL_ADSB,
                    0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
                bobcat_verify_policy_t apol{};
                BENCH_CHECK(bobcat_verify_policy_init(&apol) == BOBCAT_OK);
                apol.fa_bits = 24u;
                apol.odds_bits = 10u;
                apol.looks = 1u;
                bobcat_rx_t rx{ &apol, { allrs, 112u, 16u }, { pre16, 16u, 16u } };
                uint8_t out14[14];
                std::memset(out14, 0xCC, 14u);
                bobcat_soft_result_t rep{};
                std::memset(&rep, 0xCC, sizeof(rep));
                const bobcat_status_t st = bobcat_adsb_decode(&ctx_adsb, &ap, &rx,
                                                              { sums, sizeof(sums) }, ws.rw(),
                                                              { out14, 14u }, &rep);
                const int32_t st32 = static_cast<int32_t>(st);
                obs_h.update(&st32, sizeof(st32));
                ext_h.update(&st32, sizeof(st32));
                if (st == BOBCAT_OK) {
                    ++ok_c;
                    obs_h.update(out14, 14u);
                    obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                    ext_h.update(out14, 14u);
                    hash_soft_result(ext_h, rep);
                } else {
                    if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                    check_and_hash_canary(out14, 14u, store_err, ext_h);
                    check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                    hash_ws_soft_diag(ws.rw(), st, ext_h);
                }
            });
        }

        if (m3b.ble) {
            run_golden_suite("ble_coded_s2_s8", [&](const bobcat_context_t &ctx,
                                                    const bobcat_context_t &,
                                                    uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                    uint64_t &ok_c, uint64_t &rej_c,
                                                    uint64_t &err_c, uint64_t &store_err) {
                SplitMix64 rng(0x66660000ULL ^ idx);
                const uint32_t S = ((idx & 1u) == 0u) ? 2u : 8u;
                const size_t n_chips = 296u + static_cast<size_t>(S) * 115u;
                const size_t chip_bytes = (n_chips + 7u) >> 3u;
                uint8_t pdu11[11] = { 0x42u, 9u, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
                for (int i = 2; i < 11; ++i) pdu11[i] = static_cast<uint8_t>(rng.next());
                bobcat_ble_params_t bp{
                    S, 88u, 0x8E89BED6u, 0x555555u, 38u, 8u
                };
                uint8_t chips[160]{}, out11[11];
                BENCH_CHECK(bobcat_ble_encode(&ctx, &bp, { pdu11, 11u }, ws.rw(),
                                              { chips, chip_bytes }) == BOBCAT_OK);
                obs_h.update(chips, chip_bytes);

                int16_t llrs[1280], ref64[64];
                for (int i = 0; i < 64; ++i) ref64[i] = 2600;
                if ((idx & 7u) == 7u) {
                    for (size_t i = 0u; i < n_chips; ++i) llrs[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
                } else {
                    encode_bits_to_q8_llrs(chips, static_cast<uint32_t>(n_chips), 2600, llrs);
                    for (uint32_t e = 0u; e < (idx % 4u); ++e) {
                        const size_t pos = 300u + ((e * 41u + idx) % (n_chips - 300u));
                        llrs[pos] = static_cast<int16_t>(-llrs[pos] / 12);
                    }
                }
                in_h.update(llrs, n_chips * sizeof(int16_t));
                std::memset(out11, 0xCC, 11u);
                bobcat_rx_t rx{ &gpol, { llrs, n_chips, 16u }, { ref64, 64u, 16u } };
                bobcat_soft_result_t rep{};
                std::memset(&rep, 0xCC, sizeof(rep));
                const bobcat_status_t st = bobcat_ble_decode(&ctx, &bp, &rx, ws.rw(),
                                                             { out11, 11u }, &rep);
                const int32_t st32 = static_cast<int32_t>(st);
                obs_h.update(&st32, sizeof(st32));
                ext_h.update(&st32, sizeof(st32));
                if (st == BOBCAT_OK) {
                    ++ok_c;
                    obs_h.update(out11, 11u);
                    obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                    ext_h.update(out11, 11u);
                    hash_soft_result(ext_h, rep);
                } else {
                    if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                    check_and_hash_canary(out11, 11u, store_err, ext_h);
                    check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                    hash_ws_soft_diag(ws.rw(), st, ext_h);
                }
            });
        }

        if (m3b.rfid) {
            run_golden_suite("rfid_query_epc", [&](const bobcat_context_t &ctx,
                                                   const bobcat_context_t &,
                                                   uint32_t idx, Sha256 &in_h, Sha256 &obs_h, Sha256 &ext_h,
                                                   uint64_t &ok_c, uint64_t &rej_c,
                                                   uint64_t &err_c, uint64_t &store_err) {
                SplitMix64 rng(0x77770000ULL ^ idx);
                int16_t ref64[64];
                for (int i = 0; i < 64; ++i) ref64[i] = 2600;
                if ((idx & 3u) == 0u) {
                    bobcat_rfid_params_t pq{};
                    pq.profile = BOBCAT_RFID_QUERY;
                    const uint8_t q22[3] = { 0x80u, 0x00u, 0x40u };
                    int16_t ql[22];
                    encode_bits_to_q8_llrs(q22, 22u, 2800, ql);
                    in_h.update(ql, sizeof(ql));
                    uint8_t out3[3];
                    std::memset(out3, 0xCC, 3u);
                    bobcat_rx_t rx{ &gpol, { ql, 22u, 16u }, { ref64, 16u, 16u } };
                    bobcat_soft_result_t rep{};
                    std::memset(&rep, 0xCC, sizeof(rep));
                    const bobcat_status_t st = bobcat_rfid_decode(&ctx, &pq, &rx, ws.rw(),
                                                                  { out3, 3u }, &rep);
                    const int32_t st32 = static_cast<int32_t>(st);
                    obs_h.update(&st32, sizeof(st32));
                    ext_h.update(&st32, sizeof(st32));
                    if (st == BOBCAT_OK) {
                        ++ok_c;
                        obs_h.update(out3, 3u);
                        ext_h.update(out3, 3u);
                        hash_soft_result(ext_h, rep);
                    } else {
                        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                        check_and_hash_canary(out3, 3u, store_err, ext_h);
                        check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                        hash_ws_soft_diag(ws.rw(), st, ext_h);
                    }
                } else {
                    uint8_t epc12[12], pcepc14[14]{}, frame16[16]{}, out14[14];
                    int16_t fm0[256];
                    for (int i = 0; i < 12; ++i) epc12[i] = static_cast<uint8_t>(rng.next());
                    build_rfid_epc_bits_and_fm0_llrs(epc12, 2600, pcepc14, frame16, fm0);
                    if ((idx & 7u) == 7u) {
                        for (int i = 0; i < 256; ++i) fm0[i] = static_cast<int16_t>((rng.next() % 19u) - 9);
                    } else {
                        fm0[(idx * 11u) % 256u] = static_cast<int16_t>(-fm0[(idx * 11u) % 256u] / 16);
                    }
                    in_h.update(fm0, sizeof(fm0));
                    std::memset(out14, 0xCC, 14u);
                    bobcat_rfid_params_t rp{};
                    rp.profile = BOBCAT_RFID_EPC;
                    rp.line = { BOBCAT_FM0, 128u, 1u, 16u, 0u, 0u };
                    bobcat_rx_t rx{ &gpol, { fm0, 256u, 16u }, { ref64, 16u, 16u } };
                    bobcat_soft_result_t rep{};
                    std::memset(&rep, 0xCC, sizeof(rep));
                    const bobcat_status_t st = bobcat_rfid_decode(&ctx, &rp, &rx, ws.rw(),
                                                                  { out14, 14u }, &rep);
                    const int32_t st32 = static_cast<int32_t>(st);
                    obs_h.update(&st32, sizeof(st32));
                    ext_h.update(&st32, sizeof(st32));
                    if (st == BOBCAT_OK) {
                        ++ok_c;
                        obs_h.update(out14, 14u);
                        obs_h.update(&rep.verify.log_post_ratio, sizeof(rep.verify.log_post_ratio));
                        ext_h.update(out14, 14u);
                        hash_soft_result(ext_h, rep);
                    } else {
                        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) ++rej_c; else ++err_c;
                        check_and_hash_canary(out14, 14u, store_err, ext_h);
                        check_and_hash_canary(&rep, sizeof(rep), store_err, ext_h);
                        hash_ws_soft_diag(ws.rw(), st, ext_h);
                    }
                }
            });
        }
    }

    // ========================================================================
    // Section 5: Per-Tier SIMD Runtime Dispatch Scaling (isa_scaling.csv)
    // ========================================================================
    std::printf("[5/5] Running per-tier SIMD runtime ISA scaling sweep...\n");
    {
        struct TierEntry {
            bobcat_isa_t isa;
            const char *name;
        };
        static constexpr TierEntry kSweepTiers[] = {
            { BOBCAT_ISA_SCALAR,      "Scalar" },
            { BOBCAT_ISA_SSSE3,       "SSSE3" },
            { BOBCAT_ISA_AVX2,        "AVX2" },
            { BOBCAT_ISA_AVX2_GFNI,   "AVX2_GFNI" },
            { BOBCAT_ISA_AVX512,      "AVX512" },
            { BOBCAT_ISA_AVX512_GFNI, "AVX512_GFNI" },
            { BOBCAT_ISA_NEON,        "NEON" },
        };

        std::vector<std::pair<bobcat_context_t, std::string>> sweep_ctxs;
        std::vector<bobcat_context_t> sweep_adsb_ctxs;
        for (const TierEntry &te : kSweepTiers) {
            bobcat_context_t c{};
            if (bobcat_context_init(&c, te.isa, 0u) == BOBCAT_OK) {
                sweep_ctxs.emplace_back(c, te.name);
                bobcat_context_t ca{};
                BENCH_CHECK(bobcat_context_init(&ca, te.isa,
                                                BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
                sweep_adsb_ctxs.push_back(ca);
            }
        }

        bobcat_verify_policy_t pol{};
        BENCH_CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.odds_bits = 6u;
        pol.looks = 2u;
        bobcat_verify_policy_t pol_isa_m17 = pol;
        (void)bind_cal_cell(
            bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML),
            pol_isa_m17);
        bobcat_verify_policy_t pol_isa_wk9 = pol;
        (void)bind_cal_cell(
            bobcat::verify::make_viterbi_wava_cell_tag(9u, 64u, 0x1AFu, 0x11Du, 0u, BOBCAT_TAIL_BITING, 0u, 1u, 1u, 1ULL),
            pol_isa_wk9);
        bobcat_verify_policy_t pol_isa_eb2 = pol;
        (void)bind_cal_cell(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 2u), pol_isa_eb2);
        bobcat_verify_policy_t pol_isa_ft = pol;
        (void)bind_cal_cell(bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 0u, 0u), pol_isa_ft);
        alignas(64) int16_t ref128[128];
        for (int i = 0; i < 128; ++i) ref128[i] = 1800;

        alignas(64) int16_t vq_in[128], vq_out[128]{};
        for (int i = 0; i < 128; ++i) vq_in[i] = static_cast<int16_t>((i * 413) % 8192 - 4096);
        bobcat_candidate_t vc64[64]{};
        for (uint32_t i = 0u; i < 64u; ++i) {
            const int64_t m = -static_cast<int64_t>(i * 12) * 65536LL;
            vc64[i] = { m, m, i, BOBCAT_CHECK_CRC | BOBCAT_CHECK_REENCODE, 0u, 16u };
        }
        bobcat_evidence_t vev64{ BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 28LL * 65536LL };
        bobcat_verify_result_t vres64{};

        bobcat_rs1b_params_t p_rs44{};
        p_rs44.n = 44u; p_rs44.k = 28u; p_rs44.polynomial = 0x11Du; p_rs44.prim = 1u;
        std::vector<uint8_t> rs_m64(64u * 28u), rs_cw64(64u * 44u), rs_rx64, rs_out64(64u * 44u);
        for (size_t i = 0u; i < rs_m64.size(); ++i) rs_m64[i] = static_cast<uint8_t>(i * 19u + 7u);
        BENCH_CHECK(bobcat_rs1b_encode(&ctx_auto, &p_rs44, 64u, { rs_m64.data(), rs_m64.size() },
                                       ws.rw(), { rs_cw64.data(), rs_cw64.size() }) == BOBCAT_OK);
        rs_rx64 = rs_cw64;
        for (uint32_t w = 0u; w < 64u; ++w) {
            for (uint32_t e = 0u; e < 8u; ++e) rs_rx64[w * 44u + ((e * 5u + w) % 44u)] ^= static_cast<uint8_t>(0x33u + e);
        }
        std::vector<bobcat_hard_result_t> rs_rep64(64u);

        const uint8_t gm[2] = { 0xA5u, 0x70u };
        uint8_t gcw[3]{}, gout[2]{};
        BENCH_CHECK(bobcat_golay_short_encode(&ctx_auto, &p_m17, { gm, 2u }, ws.rw(), { gcw, 3u }) == BOBCAT_OK);
        alignas(64) int16_t gllrs[24];
        encode_bits_to_q8_llrs(gcw, 24u, 1600, gllrs);
        gllrs[1] = -200; gllrs[8] = 200; gllrs[15] = -200; gllrs[22] = 200;
        bobcat_rx_t grx{ &pol_isa_m17, { gllrs, 24u, 16u }, { ref128, 64u, 16u } };

        bobcat_viterbi_wava_params_t pk9{};
        pk9.constraint = 9u; pk9.data_bits = 64u; pk9.g0 = 0x1afu; pk9.g1 = 0x11du;
        pk9.termination = BOBCAT_TAIL_BITING; pk9.puncture = 1ULL; pk9.period = 1u; pk9.list = 1u;
        const uint8_t wk9_m[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        uint8_t wk9_c[16]{}, wk9_o[8]{};
        BENCH_CHECK(bobcat_viterbi_wava_encode(&ctx_auto, &pk9, { wk9_m, 8u }, ws.rw(), { wk9_c, 16u }) == BOBCAT_OK);
        alignas(64) int16_t wk9_l[128];
        encode_bits_to_q8_llrs(wk9_c, 128u, 1600, wk9_l);
        wk9_l[5] = -200; wk9_l[33] = 200; wk9_l[77] = -200; wk9_l[111] = 200;
        bobcat_rx_t wk9_rx{ &pol_isa_wk9, { wk9_l, 128u, 16u }, { ref128, 128u, 16u } };

        const uint8_t eb_m[8] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80 };
        uint8_t eb_c[16]{}, eb_o[8]{};
        BENCH_CHECK(bobcat_osd_encode(&ctx_auto, &p_ebch2, { eb_m, 8u }, ws.rw(), { eb_c, 16u }) == BOBCAT_OK);
        alignas(64) int16_t eb_l[128];
        encode_bits_to_q8_llrs(eb_c, 128u, 2400, eb_l);
        for (uint32_t pos : { 2u, 17u, 33u, 49u, 65u, 81u, 97u, 113u }) eb_l[pos] = -120;
        bobcat_rx_t eb_rx{ &pol_isa_eb2, { eb_l, 128u, 16u }, { nullptr, 0u, 0u } };

        bobcat_ldpc_hf_params_t p_ft_bp{
            BOBCAT_LDPC_FT8, 25u, 0u, 0u };
        const uint8_t ft_m[10] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0, 0x55, 0x20 };
        uint8_t ft_c[22]{}, ft_o[10]{};
        BENCH_CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p_ft_bp, { ft_m, 10u }, ws.rw(), { ft_c, 22u }) == BOBCAT_OK);
        alignas(64) int16_t ft_l_bp[174];
        encode_bits_to_q8_llrs(ft_c, 174u, 900, ft_l_bp);
        for (uint32_t e = 0u; e < 10u; ++e) ft_l_bp[(e * 17u + 3u) % 174u] = -80;
        bobcat_rx_t ft_rx_bp{ &pol_isa_ft, { ft_l_bp, 174u, 16u }, { ref128, 64u, 16u } };

        alignas(64) int16_t qrn_res_q12[16 * 9], qrn_mat_q12[16 * 32], qrn_llr_q8[16 * 32]{};
        alignas(64) uint32_t qrn_var_q24[16]{};
        for (int i = 0; i < 16 * 9; ++i) qrn_res_q12[i] = static_cast<int16_t>((i * 37) % 240 - 120);
        for (int i = 0; i < 16 * 32; ++i) qrn_mat_q12[i] = (i & 1) ? -3900 : 3900;

        AlignedWorkspace vara_isa_st(16896u);
        bobcat_vara_hf_params_t vp_isa{
            512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1234u, 7u };
        bobcat_round_t vr0_isa{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, 7u, 512u, BOBCAT_RATE_1_2 };
        bobcat_round_t vr1_isa{ BOBCAT_HF_DATA, 1u, 0u, 0x1234u, 7u, 512u, BOBCAT_RATE_1_2 };
        uint8_t vpay54[54], vtx0[128]{}, vtx1[80]{}, vdec54[54]{};
        for (uint32_t i = 0u; i < 54u; ++i) vpay54[i] = static_cast<uint8_t>(i * 11u + 3u);
        std::vector<int16_t> vl0(1024u), vl1(640u), vref128(128u, 3000);
        bobcat_verify_policy_t vpol_isa{};
        BENCH_CHECK(bobcat_verify_policy_init(&vpol_isa) == BOBCAT_OK);
        vpol_isa.fa_bits = 24u;
        vpol_isa.odds_bits = 20u;
        vpol_isa.looks = 16u;
        (void)bind_cal_cell(bobcat::verify::make_vara_hf_bulk_cell_tag(512u, BOBCAT_RATE_1_2, 17u, 2u), vpol_isa);
        if (m3b.vara_hf) {
            BENCH_CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp_isa, &vr0_isa, { vpay54, 54u },
                                              ws.rw(), { vtx0, 128u }) == BOBCAT_OK);
            BENCH_CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp_isa, &vr1_isa, { vpay54, 54u },
                                              ws.rw(), { vtx1, 80u }) == BOBCAT_OK);
            encode_bits_to_q8_llrs(vtx0, 1024u, 2800, vl0.data());
            for (uint32_t e = 0u; e < 8u; ++e) vl0[e * 127u] = static_cast<int16_t>(-vl0[e * 127u] / 2);
            encode_bits_to_q8_llrs(vtx1, 640u, 2800, vl1.data());
        }
        bobcat_rx_t vrx0_isa{ &vpol_isa, { vl0.data(), 1024u, 16u }, { vref128.data(), 128u, 16u } };
        bobcat_rx_t vrx1_isa{ &vpol_isa, { vl1.data(), 640u, 16u }, { vref128.data(), 128u, 16u } };

        bobcat_ble_params_t bp_s8_isa{
            8u, 128u, 0x8E89BED6u, 0x555555u, 38u, 8u
        };
        uint8_t bpdu16_isa[16] = { 0x42u, 14u, 0xa6u, 0xa5u, 0xa4u, 0xa3u, 0xa2u, 0xc1u, 1, 2, 3, 4, 5, 6, 7, 8 };
        uint8_t bchips192_isa[192]{}, bout16_isa[16]{};
        std::vector<int16_t> bllrs1536_isa(1536u), bref32_isa(32u, 3200);
        bobcat_verify_policy_t bpol_isa{};
        BENCH_CHECK(bobcat_verify_policy_init(&bpol_isa) == BOBCAT_OK);
        bpol_isa.odds_bits = 10u;
        bpol_isa.looks = 1u;
        if (m3b.ble) {
            BENCH_CHECK(bobcat_ble_encode(&ctx_auto, &bp_s8_isa, { bpdu16_isa, 16u },
                                          ws.rw(), { bchips192_isa, 192u }) == BOBCAT_OK);
            encode_bits_to_q8_llrs(bchips192_isa, 1536u, 2600, bllrs1536_isa.data());
            for (uint32_t d = 0u; d < 2u; ++d) {
                const size_t base = 296u + (16u + d * 40u) * 8u;
                for (size_t c = 0u; c < 8u; ++c) {
                    bllrs1536_isa[base + c] = static_cast<int16_t>(-bllrs1536_isa[base + c] / 16);
                }
            }
        }
        bobcat_rx_t brx_s8_isa{ &bpol_isa, { bllrs1536_isa.data(), 1536u, 16u }, { bref32_isa.data(), 32u, 16u } };

        bobcat_adsb_params_t ap_isa{
            BOBCAT_EXPERIMENTAL_ADSB,
            0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
        uint8_t adf17_isa[14] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu, 0, 0, 0 };
        append_adsb_crc24(adf17_isa);
        alignas(64) int16_t allrs_isa[112], asums_isa[112], apre16_isa[16];
        for (uint32_t i = 0u; i < 112u; ++i) {
            allrs_isa[i] = (get_bit_msb(adf17_isa, i) == 0u) ? 3200 : -3200;
            asums_isa[i] = 4096;
        }
        allrs_isa[19] = -120; allrs_isa[47] = -120;
        for (int i = 0; i < 16; ++i) apre16_isa[i] = 3200;
        bobcat_verify_policy_t apol_isa{};
        BENCH_CHECK(bobcat_verify_policy_init(&apol_isa) == BOBCAT_OK);
        apol_isa.fa_bits = 24u;
        apol_isa.odds_bits = 10u;
        apol_isa.looks = 1u;
        bobcat_rx_t arx_isa{ &apol_isa, { allrs_isa, 112u, 16u }, { apre16_isa, 16u, 16u } };
        uint8_t aout14_isa[14]{};

        struct IsaKernel {
            const char *kernel;
            const char *family;
            const char *label;
            uint32_t batch;
            uint32_t iters;
            uint32_t input_bits;
            std::function<void(const bobcat_context_t &ctx,
                               const bobcat_context_t &ctx_adsb,
                               uint32_t count)> run_batch;
            std::function<std::string()> hash_out;
            std::function<std::string()> hash_in;
        };

        std::vector<IsaKernel> ikernels = {
            {
                "verify_quant_post", "Verify", "Quantize + 64-Cand Verify", 1u, 600u * scale, 128u * 16u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        const bobcat_channel_model_t qch_isa{ 524288u };
                        BENCH_CHECK(bobcat_quantize(&ctx, &qch_isa, { vq_in, sizeof(vq_in) }, 16u,
                                                    { vq_out, sizeof(vq_out) }) == BOBCAT_OK);
                        BENCH_CHECK(bobcat_verify(&ctx, &pol, &vev64, vc64, 64u,
                                                  ws.rw(8192u), &vres64) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(vq_out, sizeof(vq_out)); },
                [&]() {
                    Sha256 h;
                    h.update(vq_in, sizeof(vq_in));
                    h.update(vc64, sizeof(vc64));
                    h.update(&pol, sizeof(pol));
                    h.update(&vev64, sizeof(vev64));
                    return h.hex();
                }
            },
            {
                "rs1b_qr_44_28_b64", "RS1B", "RS(44,28) B=64 Hard", 64u, 80u * scale, 44u * 8u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_rs1b_decode(&ctx, &p_rs44, 64u,
                                                       { rs_rx64.data(), rs_rx64.size() },
                                                       { nullptr, 0u }, ws.rw(),
                                                       { rs_out64.data(), rs_out64.size() },
                                                       rs_rep64.data(), 64u) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(rs_out64.data(), rs_out64.size()); },
                [&]() { return sha256_bytes_hex(rs_rx64.data(), rs_rx64.size()); }
            },
            {
                "golay_m17_turyn", "Golay", "M17 Golay (24,12) Turyn ML", 1u, 500u * scale, 24u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_golay_short_decode_soft(&ctx, &p_m17, &grx, ws.rw(),
                                                                   { gout, 2u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(gout, 2u); },
                [&]() { Sha256 h; h.update(grx.data.data, grx.data.count * 2u); h.update(grx.reference.data, grx.reference.count * 2u); return h.hex(); }
            },
            {
                "wava_k9_64", "Viterbi", "K=9 (128,64) 4-Pass WAVA", 1u, 80u * scale, 128u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_viterbi_wava_decode(&ctx, &pk9, &wk9_rx, ws.rw(),
                                                               { wk9_o, 8u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(wk9_o, 8u); },
                [&]() { Sha256 h; h.update(wk9_rx.data.data, wk9_rx.data.count * 2u); h.update(wk9_rx.reference.data, wk9_rx.reference.count * 2u); return h.hex(); }
            },
            {
                "osd_ebch128_ord2", "OSD", "eBCH(128,64) MRB OSD-2", 1u, 60u * scale, 128u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_osd_decode(&ctx, &p_ebch2, &eb_rx, ws.rw(),
                                                      { eb_o, 8u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(eb_o, 8u); },
                [&]() { Sha256 h; h.update(eb_rx.data.data, eb_rx.data.count * 2u); if (eb_rx.reference.data) h.update(eb_rx.reference.data, eb_rx.reference.count * 2u); return h.hex(); }
            },
            {
                "ldpc_ft8_bp25", "LDPC", "FT8 (174,91) Layered BP-25", 1u, 120u * scale, 174u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_ldpc_hf_decode(&ctx, &p_ft_bp, &ft_rx_bp, ws.rw(),
                                                          { ft_o, 10u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(ft_o, 10u); },
                [&]() { Sha256 h; h.update(ft_rx_bp.data.data, ft_rx_bp.data.count * 2u); h.update(ft_rx_bp.reference.data, ft_rx_bp.reference.count * 2u); return h.hex(); }
            },
        };

        if (m3b.vara_hf) {
            ikernels.push_back({
                "vara_qrn_16x32", "VARA", "HF QRN Blanking (16x32)", 1u, 150u * scale, 512u * 16u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_qrn_params_t qp{
                        16u, 32u, 9u, 4096u, 65536u };
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_vara_hf_qrn(&ctx, &qp,
                                                       { qrn_res_q12, sizeof(qrn_res_q12) },
                                                       { qrn_mat_q12, sizeof(qrn_mat_q12) },
                                                       { qrn_var_q24, sizeof(qrn_var_q24) },
                                                       { qrn_llr_q8, sizeof(qrn_llr_q8) }) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(qrn_llr_q8, sizeof(qrn_llr_q8)); },
                [&]() { Sha256 h; h.update(qrn_res_q12, sizeof(qrn_res_q12)); h.update(qrn_mat_q12, sizeof(qrn_mat_q12)); return h.hex(); }
            });
            ikernels.push_back({
                "vara_ir_k512_dec", "VARA", "HF IR-HARQ (k=512) 2-RV", 1u, 25u * scale, 1664u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        bobcat_vara_state_t *vs = nullptr;
                        BENCH_CHECK(bobcat_vara_hf_init(&ctx, &vp_isa, vrx0_isa.policy, vara_isa_st.rw(16896u), &vs) == BOBCAT_OK);
                        BENCH_CHECK(bobcat_vara_hf_combine(&ctx, vs, &vr0_isa, &vrx0_isa, ws.rw()) == BOBCAT_OK);
                        BENCH_CHECK(bobcat_vara_hf_combine(&ctx, vs, &vr1_isa, &vrx1_isa, ws.rw()) == BOBCAT_OK);
                        BENCH_CHECK(bobcat_vara_hf_decode(&ctx, vs, ws.rw(), { vdec54, 54u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(vdec54, 54u); },
                [&]() { Sha256 h; h.update(vrx0_isa.data.data, vrx0_isa.data.count * 2u); h.update(vrx1_isa.data.data, vrx1_isa.data.count * 2u); h.update(vrx0_isa.reference.data, vrx0_isa.reference.count * 2u); return h.hex(); }
            });
        }

        if (m3b.ble) {
            ikernels.push_back({
                "ble_s8_128_l8", "Wireless", "BLE Coded S=8 (128b, List-8)", 1u, 100u * scale, 1536u,
                [&](const bobcat_context_t &ctx, const bobcat_context_t &, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_ble_decode(&ctx, &bp_s8_isa, &brx_s8_isa, ws.rw(),
                                                      { bout16_isa, 16u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(bout16_isa, 16u); },
                [&]() { Sha256 h; h.update(brx_s8_isa.data.data, brx_s8_isa.data.count * 2u); h.update(brx_s8_isa.reference.data, brx_s8_isa.reference.count * 2u); return h.hex(); }
            });
        }

        if (m3b.adsb) {
            ikernels.push_back({
                "adsb_df17_repair", "Wireless", "ADS-B DF17 14-Col Repair", 1u, 100u * scale, 112u,
                [&](const bobcat_context_t &, const bobcat_context_t &ctx_adsb, uint32_t cnt) {
                    bobcat_soft_result_t rep{};
                    for (uint32_t i = 0u; i < cnt; ++i) {
                        BENCH_CHECK(bobcat_adsb_decode(&ctx_adsb, &ap_isa, &arx_isa,
                                                       { asums_isa, sizeof(asums_isa) }, ws.rw(),
                                                       { aout14_isa, 14u }, &rep) == BOBCAT_OK);
                    }
                },
                [&]() { return sha256_bytes_hex(aout14_isa, 14u); },
                [&]() { Sha256 h; h.update(arx_isa.data.data, arx_isa.data.count * 2u); h.update(arx_isa.reference.data, arx_isa.reference.count * 2u); h.update(asums_isa, sizeof(asums_isa)); return h.hex(); }
            });
        }

        for (const IsaKernel &ik : ikernels) {
            double scalar_med_ns = 0.0;
            std::string scalar_hash;
            for (size_t ti = 0u; ti < sweep_ctxs.size(); ++ti) {
                const bobcat_context_t &ctx = sweep_ctxs[ti].first;
                const bobcat_context_t &ctx_adsb = sweep_adsb_ctxs[ti];
                const std::string &sel_name = sweep_ctxs[ti].second;
                const std::string act_name =
                    bobcat_sd_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa));

                const std::string pre_isa_in_h = ik.hash_in ? ik.hash_in() : std::string();
                ik.run_batch(ctx, ctx_adsb, std::max(2u, ik.iters / 4u));

                const size_t n_single_isa = cfg.smoke ? 64u : 256u;
                std::vector<double> single_cyc_isa(n_single_isa, 0.0);
                if (!cfg.baseline_fixture_mode) {
                    const uint64_t tsc_ovh_isa = measure_tsc_overhead_cycles();
                    AllocTrapScope isa_p99_trap;
                    for (size_t s = 0u; s < n_single_isa; ++s) {
                        const uint64_t c0 = read_hw_cycles();
                        ik.run_batch(ctx, ctx_adsb, 1u);
                        const uint64_t c1 = read_hw_cycles_end();
                        const uint64_t raw = (c1 > c0) ? (c1 - c0) : 1ULL;
                        const uint64_t net = (raw > tsc_ovh_isa) ? (raw - tsc_ovh_isa) : 1ULL;
                        single_cyc_isa[s] = static_cast<double>(net) / static_cast<double>(ik.batch);
                    }
                    BENCH_CHECK(isa_p99_trap.stop_and_read() == 0ULL);
                    std::sort(single_cyc_isa.begin(), single_cyc_isa.end());
                }

                std::vector<double> ns_samples(reps);
                std::vector<double> cyc_samples(reps);
                uint64_t sum_dt_isa = 0ULL, sum_dc_isa = 0ULL;
                for (uint32_t r = 0u; r < reps; ++r) {
                    AllocTrapScope trap;
                    const uint64_t t0 = now_monotonic_ns();
                    const uint64_t c0 = read_hw_cycles();
                    ik.run_batch(ctx, ctx_adsb, ik.iters);
                    const uint64_t c1 = cfg.baseline_fixture_mode ? read_hw_cycles() : read_hw_cycles_end();
                    const uint64_t t1 = now_monotonic_ns();
                    BENCH_CHECK(trap.stop_and_read() == 0ULL);

                    const uint64_t dt = (t1 > t0) ? (t1 - t0) : 1ULL;
                    const uint64_t dc = (c1 > c0) ? (c1 - c0) : 1ULL;
                    sum_dt_isa += dt;
                    sum_dc_isa += dc;
                    const double denom = static_cast<double>(ik.iters) * ik.batch;
                    ns_samples[r] = static_cast<double>(dt) / denom;
                    cyc_samples[r] = static_cast<double>(dc) / denom;
                }
                if (ik.hash_in) {
                    BENCH_CHECK(ik.hash_in() == pre_isa_in_h);
                }
                const std::string out_h = ik.hash_out();
                std::sort(ns_samples.begin(), ns_samples.end());
                std::sort(cyc_samples.begin(), cyc_samples.end());
                const double med_ns = ns_samples[reps / 2u];
                const double ns_per_cyc_isa = static_cast<double>(sum_dt_isa) /
                    static_cast<double>(std::max<uint64_t>(1ULL, sum_dc_isa));
                const double p99_single_ns = single_cyc_isa[(n_single_isa * 99u) / 100u] * ns_per_cyc_isa;
                const double p99_ns = cfg.baseline_fixture_mode
                    ? ns_samples[reps - 1u]
                    : std::max({p99_single_ns, ns_samples[reps - 1u], med_ns});
                const double med_cyc = cyc_samples[reps / 2u];

                if (ti == 0u) {
                    scalar_med_ns = med_ns;
                    scalar_hash = out_h;
                } else {
                    BENCH_CHECK(out_h == scalar_hash);
                }

                IsaScalingRecord ir;
                ir.kernel = ik.kernel;
                ir.family = ik.family;
                ir.label = ik.label;
                ir.selector = sel_name;
                ir.active = act_name;
                ir.jobs = static_cast<uint64_t>(ik.iters) * ik.batch;
                ir.median_ns_per_job = med_ns;
                ir.p99_ns_per_job = p99_ns;
                ir.cycles_per_job = med_cyc;
                ir.speedup_vs_scalar = (med_ns > 0.0) ? (scalar_med_ns / med_ns) : 1.0;
                ir.input_bits = ik.input_bits;
                ir.output_hash = out_h;
                isa_rows.push_back(std::move(ir));
            }
        }
    }

    // ========================================================================
    // Write Strict RFC-4180 LF-Only CSV Bundle
    } // !cfg.alarms_only

    // ========================================================================
    if (!cfg.alarms_only) {
        std::ofstream f(cfg.out_dir / "latency.csv", std::ios::binary);
        BENCH_CHECK(f.good());
        f << "cell,pair,impl,sha,host,compiler,selector,active,scope,profile,batch,cache,"
             "block,position,jobs,ns,cycles,input_bits,bytes_out,p99_ns,cpu,migrations,"
             "switches,irq_ns,temp_mc,clock_khz,input_hash,output_hash,trace_hash\n";
        for (const LatencyRecord &r : latency_rows) {
            f << r.cell << ',' << r.pair << ',' << r.impl << ',' << cfg.sha << ','
              << cfg.host << ',' << cfg.compiler << ',' << r.selector << ',' << r.active << ','
              << r.scope << ',' << r.profile << ',' << r.batch << ',' << r.cache << ','
              << r.block << ',' << r.position << ',' << r.jobs << ',' << r.ns << ','
              << r.cycles << ',' << r.input_bits << ',' << r.bytes_out << ',' << r.p99_ns << ','
              << r.cpu << ',' << r.migrations << ',' << r.switches << ',' << r.irq_ns << ','
              << r.temp_mc << ',' << r.clock_khz << ',' << r.input_hash << ','
              << r.output_hash << ',' << r.trace_hash << '\n';
        }
    }

    if (!cfg.alarms_only) {
        std::ofstream f(cfg.out_dir / "quality.csv", std::ios::binary);
        BENCH_CHECK(f.good());
        f << "cell,pair,impl,sha,split,seed_hash,snr_cdb,shard,frames,correct,rejected,"
             "wrong,acks,false_acks,tx_bits,rounds,input_hash,decisions_hash\n";
        for (const QualityRecord &r : quality_rows) {
            f << r.cell << ',' << r.pair << ',' << r.impl << ',' << cfg.sha << ','
              << r.split << ',' << r.seed_hash << ',' << r.snr_cdb << ',' << r.shard << ','
              << r.frames << ',' << r.correct << ',' << r.rejected << ',' << r.wrong << ','
              << r.acks << ',' << r.false_acks << ',' << r.tx_bits << ',' << r.rounds << ','
              << r.input_hash << ',' << r.decisions_hash << '\n';
        }
    }

    {
        std::ofstream f(cfg.out_dir / "alarms.csv", std::ios::binary);
        BENCH_CHECK(f.good());
        f << "cell,impl,sha,split,law,seed_hash,shard,attempts,looks,accepts,ack_accepts,"
             "unverified,fa_bits,calibration_id,input_hash,decisions_hash\n";
        for (const AlarmRecord &r : alarm_rows) {
            f << r.cell << ',' << r.impl << ',' << cfg.sha << ',' << r.split << ','
              << r.law << ',' << r.seed_hash << ',' << r.shard << ',' << r.attempts << ','
              << r.looks << ',' << r.accepts << ',' << r.ack_accepts << ',' << r.unverified << ','
              << r.fa_bits << ',' << r.calibration_id << ',' << r.input_hash << ','
              << r.decisions_hash << '\n';
        }
    }

    if (!cfg.alarms_only) {
        std::ofstream f(cfg.out_dir / "golden.csv", std::ios::binary);
        BENCH_CHECK(f.good());
        f << "cell,impl,sha,selector,active,binding,fixture_set,cases,ok,rejected,errors,"
             "mismatches,stores_on_error,allocations,input_hash,oracle_hash,observed_hash\n";
        for (const GoldenRecord &r : golden_rows) {
            f << r.cell << ',' << r.impl << ',' << cfg.sha << ',' << r.selector << ','
              << r.active << ',' << r.binding << ',' << r.fixture_set << ',' << r.cases << ','
              << r.ok << ',' << r.rejected << ',' << r.errors << ',' << r.mismatches << ','
              << r.stores_on_error << ',' << r.allocations << ',' << r.input_hash << ','
              << r.oracle_hash << ',' << r.observed_hash << '\n';
        }
    }

    if (!cfg.alarms_only) {
        std::ofstream f(cfg.out_dir / "isa_scaling.csv", std::ios::binary);
        BENCH_CHECK(f.good());
        f << std::fixed << std::setprecision(2);
        f << "kernel,family,label,selector,active,jobs,median_ns_per_job,p99_ns_per_job,"
             "cycles_per_job,speedup_vs_scalar,input_bits,output_hash\n";
        for (const IsaScalingRecord &r : isa_rows) {
            f << r.kernel << ',' << r.family << ",\"" << r.label << "\"," << r.selector << ','
              << r.active << ',' << r.jobs << ',' << r.median_ns_per_job << ','
              << r.p99_ns_per_job << ',' << r.cycles_per_job << ',' << r.speedup_vs_scalar << ','
              << r.input_bits << ',' << r.output_hash << '\n';
        }
    }

    std::printf("PASS: Wrote %zu latency, %zu quality, %zu alarm, %zu golden, %zu isa_scaling rows to %s\n",
                latency_rows.size(), quality_rows.size(), alarm_rows.size(),
                golden_rows.size(), isa_rows.size(), cfg.out_dir.string().c_str());
    return 0;
}
