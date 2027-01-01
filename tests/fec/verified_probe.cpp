// Bobcat 2.0 public decode measurements. Host channel and client code only.
// SPDX-License-Identifier: BSD-3-Clause
#include <stdint.h>

// Independent fixed-key SipHash-2-4 tag. The last five bytes are inside k.
// This verifier sees the proposal and dimension only.
namespace channel {
using u64 = uint64_t;
using byte = uint8_t;
inline u64 sip24(const byte *p, unsigned len) {
    constexpr u64 x = 0x0706050403020100ULL, y = 0x0f0e0d0c0b0a0908ULL;
    u64 a = 0x736f6d6570736575ULL ^ x, b = 0x646f72616e646f6dULL ^ y;
    u64 c = 0x6c7967656e657261ULL ^ x, d = 0x7465646279746573ULL ^ y;
    auto rot = [](u64 v, int s) { return (v << s) | (v >> (64 - s)); };
    auto rnd = [&]() {
        a += b;
        b = rot(b, 13) ^ a;
        a = rot(a, 32);
        c += d;
        d = rot(d, 16) ^ c;
        a += d;
        d = rot(d, 21) ^ a;
        c += b;
        b = rot(b, 17) ^ c;
        c = rot(c, 32);
    };
    auto absorb = [&](u64 v) {
        d ^= v;
        rnd();
        rnd();
        a ^= v;
    };
    u64 tail = u64(len) << 56;
    while (len >= 8) {
        u64 m = 0;
        for (int i = 0; i < 8; i++)
            m |= u64(p[i]) << (8 * i);
        absorb(m);
        p += 8;
        len -= 8;
    }
    for (unsigned i = 0; i < len; i++)
        tail |= u64(p[i]) << (8 * i);
    absorb(tail);
    c ^= 255;
    for (int j = 0; j < 4; j++)
        rnd();
    return a ^ b ^ c ^ d;
}
inline bool verify(const byte *msg, int k) {
    if (!msg || k < 48 || k > 65536 || k % 8)
        return false;
    const int size = k / 8 - 5;
    u64 h = sip24(msg, size);
    unsigned diff = 0;
    for (int j = 0; j < 5; j++)
        diff |= msg[size + j] ^ byte(h >> (8 * j));
    return !diff;
}
} // namespace channel

#ifdef __wasm__
// A separate client module shares the codec memory and occupies one
// callback slot. The shipped codec needs no host imports or test hooks.
extern "C" bool client_check(const uint8_t *p, uint32_t k, uint32_t *ctx) {
    if (ctx[0] >= 64 || k != ctx[2] || ctx[1])
        __builtin_trap();
    ++ctx[0];
    return (ctx[1] = channel::verify(p, k)) != 0;
}
#else
#include <bobcat/bobcat.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace channel {
using llr_t = int8_t;
constexpr int main_seed = 52000000, repeat = 52100000, floor_seed = 52200000;
inline bool allowed(u64 first, u64 count = 1) {
    auto fits = [&](u64 base, u64 n) {
        return count && count <= n && first >= base && first - base <= n - count;
    };
    return fits(91000000, 90000000) || fits(main_seed, 25000) || fits(repeat, 25000) || fits(floor_seed, 25000);
}
struct SplitMix64 {
    u64 state;
    u64 next() {
        u64 z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    double unit() { return (double(next() >> 12) + 0.5) * 0x1p-52; }
};
inline void message(u64 seed, int k, byte *msg) {
    if (!allowed(seed) || !msg || k < 48 || k > 65536 || k % 8)
        std::abort();
    SplitMix64 s{seed ^ 0x6d73672d31366b21ULL};
    const int size = k / 8 - 5;
    for (int i = 0; i < size; i += 8) {
        u64 v = s.next();
        for (int j = 0; j < 8 && i + j < size; j++)
            msg[i + j] = byte(v >> (8 * j));
    }
    u64 h = sip24(msg, size);
    for (int j = 0; j < 5; j++)
        msg[size + j] = byte(h >> (8 * j));
}
inline int bit(const byte *code, int i) {
    return (code[i / 8] >> (i % 8)) & 1;
}
inline llr_t quantize(double v) {
    if (v >= 127)
        return 127;
    if (v <= -127)
        return -127;
    return llr_t(int(v + (v < 0 ? -0.5 : 0.5)));
}
inline void awgn(u64 seed, double db, int n, const byte *code, llr_t *llr) {
    if (!allowed(seed) || !code || !llr || n <= 0 || n > 65536 || !std::isfinite(db) || std::abs(db) > 100)
        std::abort();
    const double variance = 0.5 * std::pow(10.0, -db / 10.0), sigma = std::sqrt(variance);
    SplitMix64 s{seed};
    auto sample = [&](int i, double z) {
        double y = (bit(code, i) ? -1.0 : 1.0) + sigma * z;
        llr[i] = quantize(16.0 * y / variance);
    };
    for (int i = 0; i < n; i += 2) {
        double r = std::sqrt(-2.0 * std::log(s.unit()));
        double theta = 0x1.921fb54442d18p+2 * s.unit();
        sample(i, r * std::cos(theta));
        if (i + 1 < n)
            sample(i + 1, r * std::sin(theta));
    }
}
inline void clean(int n, const byte *code, llr_t *llr) {
    for (int i = 0; i < n; i++)
        llr[i] = bit(code, i) ? -80 : 80;
}
} // namespace channel
namespace {
using namespace channel;
using Clock = std::chrono::steady_clock;
void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Probe invariant failed on line %d\n", line);
        std::exit(3);
    }
}
#define CHECK(expr) check((expr), __LINE__)

unsigned number(const char *arg) {
    unsigned x;
    auto end = arg + std::strlen(arg);
    const auto parsed = std::from_chars(arg, end, x);
    CHECK(parsed.ec == std::errc{} && end == parsed.ptr);
    return x;
}
struct Verifier {
    unsigned k;
    byte *history;
    unsigned calls = 0, opens = 0, duplicates = 0;
    static bool cb(const byte *p, uint32_t bits, void *ctx) {
        auto &v = *static_cast<Verifier *>(ctx);
        CHECK(bits == v.k && v.calls < 64 && v.opens == 0);
        if (v.history) {
            unsigned len = bits / 8;
            for (unsigned t = 0; t < v.calls; ++t)
                if (!std::memcmp(v.history + t * len, p, len)) {
                    ++v.duplicates;
                    break;
                }
            std::memcpy(v.history + v.calls * len, p, len);
        }
        ++v.calls;
        bool yes = verify(p, bits);
        v.opens += yes;
        return yes;
    }
};
template <class T> void save(const char *file, const std::vector<T> &data) {
    if (!file || !std::strcmp(file, "-"))
        return;
    auto f = std::fopen(file, "wb");
    CHECK(f != nullptr);
    CHECK(std::fwrite(data.data(), sizeof(T), data.size(), f) == data.size());
    CHECK(std::fclose(f) == 0);
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 9) {
        std::fprintf(stderr, "Usage verified_probe n k mode isa first count es_n0_db|clean masks.bin|-\n");
        return 2;
    }
    const unsigned n = number(argv[1]), k = number(argv[2]), mode = number(argv[3]), isa = number(argv[4]);
    const unsigned first = number(argv[5]), count = number(argv[6]);
    CHECK(allowed(first, count) && count <= 25000);
    CHECK(mode <= 4 && isa <= 8 && 48 <= k && k <= n && n <= 65536 && k % 8 == 0 && n % 8 == 0);
    const bool tidy = !std::strcmp(argv[7], "clean");
    char *end = nullptr;
    double db = std::strtod(argv[7], &end);
    CHECK(tidy || (*end == 0 && end != argv[7] && std::isfinite(db) && std::abs(db) <= 50));
    const unsigned length = k / 8;
    const bool emit = std::getenv("BOBCAT_EMIT") != nullptr;
    const bool audit = std::getenv("BOBCAT_AUDIT") != nullptr;
    const auto input = std::getenv("BOBCAT_REPLAY");
    const auto timing = std::getenv("BOBCAT_NS");
    const auto warm_file = std::getenv("BOBCAT_WARM");
    CHECK(!(input && emit) && !(audit && timing));
    constexpr unsigned warm_seed = 127000000, warm_records = 8;
    CHECK(!timing || (input && warm_file && (first + count <= warm_seed || first >= warm_seed + warm_records)));
    const size_t stride = n + length;
    auto load = [&](const char *name, unsigned frames) {
        std::vector<byte> rows;
        if (name) {
            auto src = std::fopen(name, "rb");
            CHECK(src != nullptr);
            rows.resize(frames * stride);
            CHECK(std::fread(rows.data(), stride, frames, src) == frames && std::fgetc(src) == EOF);
            CHECK(!std::ferror(src) && std::fclose(src) == 0);
        }
        return rows;
    };
    const auto observations = load(input, count);
    const auto warmup = load(warm_file, warm_records);
    std::vector<byte> history(audit ? 64 * length : 0), errors(count), trace(4 * count);
    std::vector<int64_t> ns(count);
    unsigned duplicate = 0, changed = 0, loss = 0, wrong = 0, checks = 0, used[4] = {}, maxcalls = 0;
    alignas(64) static byte msg[8192], code[8192], out[8192], arena[524288 + 128];
    alignas(64) static llr_t y[65536];
    for (unsigned j = 0; j < 16; ++j)
        msg[j] = byte(j);
    CHECK(sip24(msg, 0) == 0x726fdb47dd0e0e31ULL && sip24(msg, 15) == 0xa129ca6149be45e5ULL);
    auto o = bobcat_decode_opts_default();
    o.isa = bobcat_isa_t(isa);
    o.flags = mode == 4 ? BOBCAT_FLAG_LOW_RAM_32K : 0;
    o.effort = bobcat_effort_t(std::min(mode, 3u));
    o.verify_cb = Verifier::cb;
    o.max_verify_calls = 64;
    size_t sz = bobcat_scratch_bytes(n, k, o.effort, o.flags);
    CHECK(sz && sz <= (mode == 4 ? 32768u : 524288u));
    std::memset(arena, 0xa7, sz + 128);
    const auto wire = static_cast<unsigned long long>(bobcat_wire_fingerprint(n, k));
    CHECK(wire != 0);
    long interrupted = 0;
#ifdef __linux__
    rusage begin{}, finish{};
#endif
    // Warm up on disjoint permitted frame IDs. Only the public decode
    // and application verifier are inside the timed interval.
    const auto ready = Clock::now() + std::chrono::milliseconds(12);
    const int warm = timing ? (mode == 4 && n == 65536 ? 1 : warm_records) : 0;
    for (int j = -warm; j < int(count); ++j) {
        unsigned index = j < 0 ? -j - 1 : j;
        u64 seed = (j < 0 ? warm_seed : first) + index;
        message(seed, k, msg);
        CHECK(verify(msg, k));
        if (input) {
            auto p = (j < 0 ? warmup : observations).data() + index * stride;
            CHECK(!std::memcmp(msg, p, length));
            std::memcpy(y, p + length, n);
        } else {
            CHECK(bobcat_encode(n, k, msg, code) == BOBCAT_OK);
            if (tidy)
                clean(n, code, y);
            else
                awgn(seed, db, n, code, y);
        }
        if (emit) {
            CHECK(std::fwrite(msg, 1, length, stdout) == length);
            CHECK(std::fwrite(y, 1, n, stdout) == n);
            continue;
        }
        Verifier v{k, audit ? history.data() : nullptr};
        o.verify_ctx = &v;
        bobcat_diag_t diag{};
        std::memset(out, 0xc3, length);
#ifdef __linux__
        if (timing && j == 0)
            CHECK(getrusage(RUSAGE_SELF, &begin) == 0);
#endif
        const auto start = Clock::now();
        const auto rc = bobcat_decode_soft(n, k, y, &o, arena + 64, sz, out, &diag);
        const auto stop = Clock::now();
        const bool ok = rc == BOBCAT_OK;
        CHECK(ok || rc == BOBCAT_ERR_REJECTED_UNVERIFIED || rc == BOBCAT_ERR_UNCORRECTABLE ||
              rc == BOBCAT_ERR_BUDGET_EXHAUSTED);
        CHECK((rc == BOBCAT_ERR_BUDGET_EXHAUSTED) == bool(diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT));
        CHECK((!isa || unsigned(diag.isa_used) == isa) && v.calls == diag.verify_calls &&
              v.calls <= o.max_verify_calls && v.opens == unsigned(ok));
        CHECK(ok == bool(diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED));
        CHECK(!(diag.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
        CHECK((mode == 4) == bool(diag.flags_out & BOBCAT_DIAG_FLAG_LOW_RAM_32K));
        if (ok) {
            CHECK(verify(out, k) && diag.effort_used <= o.effort);
            CHECK(!audit || !std::memcmp(out, history.data() + (v.calls - 1) * length, length));
        }
        for (unsigned i = 0; i < 64; ++i)
            CHECK(arena[i] == 0xa7 && arena[sz + 64 + i] == 0xa7);
        if (j < 0) {
            if (j == -1 && timing && Clock::now() < ready)
                j = -warm - 1;
            continue;
        }
        if (!ok)
            for (unsigned a = 0; a < length; ++a)
                if (out[a] != 0xc3) {
                    ++changed;
                    break;
                }
        duplicate += v.duplicates;
        ns[j] = std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count();
        const bool bad = ok && std::memcmp(out, msg, length);
        wrong += bad;
        errors[j] = byte(!ok || bad);
        loss += errors[j];
        checks += v.calls;
        maxcalls = std::max(maxcalls, v.calls);
        if (ok)
            ++used[diag.effort_used];
        trace[4 * j] = byte(-int(rc));
        trace[4 * j + 1] = byte(v.calls);
        trace[4 * j + 2] = byte(diag.effort_used);
        trace[4 * j + 3] = byte(diag.flags_out);
    }
    if (emit)
        return std::fflush(stdout) != 0;
#ifdef __linux__
    if (timing) {
        CHECK(getrusage(RUSAGE_SELF, &finish) == 0);
        interrupted = finish.ru_nivcsw - begin.ru_nivcsw;
    }
#endif
    save(argv[8], errors);
    save(std::getenv("BOBCAT_TRACE"), trace);
    save(timing, ns);
    std::printf("{\"audit\":%d,\"duplicates\":%u,\"changed_on_reject\":%u,\"n\":%u,\"k\":%u,"
                "\"mode\":%u,\"isa\":%u,\"first\":%u,\"count\":%u,\"db\":%.6f,\"clean\":%d,\"loss\":%u,"
                "\"wrong\":%u,\"false_open\":%u,\"checks\":%u,\"maxcalls\":%u,"
                "\"used\":[%u,%u,%u,%u],\"ram\":%zu,\"wire\":\"%016llx\",\"switches\":%ld}\n",
                int(audit), duplicate, changed, n, k, mode, isa, first, count, db, int(tidy), loss, wrong,
                wrong, checks, maxcalls, used[0], used[1], used[2], used[3], sz, wire, interrupted);
    return (wrong || changed || duplicate || (tidy && loss)) ? 4 : 0;
}
#endif
