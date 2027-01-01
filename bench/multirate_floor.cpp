// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Independent BPSK/AWGN panel. The callback knows only the framing keys
// and the frame identifier. Compare the payload separately after admission.
#include <bobcat/bobcat.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
uint64_t draw(uint64_t &state) {
    uint64_t x = (state += 0x9e3779b97f4a7c15ULL);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

struct Receiver {
    uint32_t n, id;
    uint8_t mac[16], whiten[16], data[8192];
    static bool accept(const uint8_t *m, uint32_t bits, void *ctx) {
        auto &r = *static_cast<Receiver *>(ctx);
        return bobcat_sip40_open(r.n, bits, r.id, r.mac, r.whiten, m, r.data) == BOBCAT_OK;
    }
};

alignas(64) uint8_t storage[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 64], plan[16384];
uint8_t payload[8192], message[8192], code[8192], out[8192];
int8_t q[65536];
Receiver receiver;

void sample(int n, double sigma, uint64_t &state) {
    double scale = 16.0 / (sigma * sigma);
    for (int i = 0; i < n; i += 2) {
        double a = double((draw(state) >> 11) + 1) * 0x1p-53;
        double angle = 6.283185307179586 * double(draw(state) >> 11) * 0x1p-53;
        double r = sigma * std::sqrt(-2.0 * std::log(a));
        double noise[] = {r * std::cos(angle), r * std::sin(angle)};
        for (int j = i; j < std::min(n, i + 2); ++j) {
            int s = 1 - 2 * ((code[j / 8] >> (j % 8)) & 1);
            q[j] = int8_t(std::clamp(std::lround(scale * (s + noise[j - i])), -127L, 127L));
        }
    }
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 7) {
        std::fprintf(stderr, "usage multirate_floor n k dB frames seed low_ram\n");
        return 2;
    }
    int n = std::atoi(argv[1]), k = std::atoi(argv[2]), frames = std::atoi(argv[4]);
    double db = std::atof(argv[3]);
    uint64_t seed = std::strtoull(argv[5], nullptr, 10);
    bool low = std::atoi(argv[6]) != 0;
    if (k <= 40 || n > 65536 || k >= n || !bobcat_params_valid(n, k) || frames <= 0 ||
        seed < (uint64_t(1) << 32) || !std::isfinite(db) || std::abs(db) > 30)
        return 2;
    size_t pb = bobcat_packed_bytes(k - 40), kb = bobcat_packed_bytes(k);
    double sigma = std::sqrt(0.5 / std::pow(10.0, db / 10.0));
    size_t ps = bobcat_plan_bytes(n, k);
    if (!ps || ps > sizeof(plan) || bobcat_fec_plan_init(n, k, plan, ps) != BOBCAT_OK)
        return 2;
    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.verify_cb = Receiver::accept;
    opts.verify_ctx = &receiver;
    opts.max_verify_calls = 64;
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.flags = low ? BOBCAT_FLAG_LOW_RAM_32K : 0;
    size_t size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    if (!size || size > (low ? 32768u : 524288u))
        return 2;
    std::memset(storage + size, 0xab, 64);
    receiver.n = n;
    uint64_t state = seed;
    for (int i = 0; i < 16; ++i) {
        receiver.mac[i] = uint8_t(draw(state));
        receiver.whiten[i] = uint8_t(draw(state));
    }
    int losses = 0, wrong = 0;
    uint64_t calls = 0;
    for (int f = 0; f < frames; ++f) {
        state = (seed ^ uint64_t(f) * 0x5851f42d4c957f2dULL) | (uint64_t(1) << 63);
        receiver.id = uint32_t(draw(state));
        for (size_t j = 0; j < pb; ++j)
            payload[j] = uint8_t(draw(state));
        if (k % 8)
            payload[pb - 1] &= (1 << (k % 8)) - 1;
        if (bobcat_sip40_seal(n, k, receiver.id, receiver.mac, receiver.whiten, payload, message) != BOBCAT_OK ||
            bobcat_encode_with_plan(plan, message, code) != BOBCAT_OK)
            return 2;
        sample(n, sigma, state);
        std::memset(out, 0xa5, kb);
        bobcat_diag_t diag{};
        auto st = bobcat_decode_soft_with_plan(plan, q, &opts, storage, size, out, &diag);
        if (diag.verify_calls > 64)
            return 2;
        calls += diag.verify_calls;
        if (st != BOBCAT_OK) {
            if (st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_BUDGET_EXHAUSTED)
                return 2;
            for (size_t i = 0; i < kb; ++i)
                if (out[i] != 0xa5)
                    return 2;
            ++losses;
        } else if (!(diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) || std::memcmp(out, message, kb) ||
                   std::memcmp(receiver.data, payload, pb)) {
            ++wrong;
            ++losses;
        }
    }
    for (int j = 0; j < 64; ++j)
        if (storage[size + j] != 0xab)
            return 2;
    std::printf("%d,%d,%d,%.3f,%d,%d,%d,%llu,%llu,%016llx\n", n, k, int(low), db, frames, losses, wrong,
                static_cast<unsigned long long>(calls), static_cast<unsigned long long>(seed),
                static_cast<unsigned long long>(bobcat_wire_fingerprint(n, k)));
    return losses ? 1 : 0;
}
