#ifdef NDEBUG
#error "Assertions required"
#endif
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#ifndef BOBCAT_MAX_BLOCK
#define BOBCAT_MAX_BLOCK 65536
#endif
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include "../../src/fec/detail/fec_v2_short_wire.inl"
using namespace bobcat::fec_detail;
using namespace bobcat::fec_detail::v2short;
#include <cstdio>
int main(int argc, char **argv) {
    assert(argc == 3);
    unsigned pairs = 0, anchors = 0, falls = 0, shorts = 0, reps = 0, units = 0;
    auto check_order = [](int g, int period) {
        int a = 1;
        for (int j = 1; j <= period; j++) {
            a = (a << 1) ^ ((a >> 11) * g);
            assert((a == 1) == (j == period));
        }
    };
    check_order(010173, 4095);
    check_order(012417, 4095);
    check_order(013617, 39);
    u64 h = 14695981039346656037ull;
    const long lo = std::strtol(argv[1], nullptr, 10);
    const long hi = std::strtol(argv[2], nullptr, 10);
    if (lo < 1 || hi < lo || hi > 896 || hi > BOBCAT_MAX_BLOCK) return 2;
    for (int n = int(lo); n <= hi; n++)
        for (int k = 2; k <= n - 2; k++) {
            if (v2::classify(n,k) != v2::Engine::Trellis) continue;
            TrellisPlan c{};
            build_trellis_plan(n,k,c);
            assert(c.t <= kMaxT && c.base[c.t] == c.period);
            assert(c.terminated == (k < 80 && n > 256));
            assert(c.v == (k < 80 ? 10 : 12));
            if (c.m == 2)
                for (int i = 0; i < c.t; ++i) assert(c.legs[i] & 1);
            pairs++;
            anchors += c.g[0] == 010173;
            falls += c.g[0] == 010173 && c.r;
            shorts += c.t < 12;
            reps += c.period < c.n;
            u64 bas[896][14] = {};
            int rank = 0;
            u8 all[112] = {}, hard[896], out[112];
            for (int i = 0; i <= k; i++) {
                u8 msg[112] = {}, buf[112] = {};
                if (i == k)
                    memset(msg, 255, k / 8), msg[k / 8] = (1u << (k % 8)) - 1;
                else
                    flip_bit(msg, i);
                trellis_encode(c,msg,buf);
                for (int j = 0; j < n; j++)
                    hard[j] = bit_bytes(buf, j);
                assert(trellis_inverse(c,hard,out) && !memcmp(msg, out, (k + 7) / 8));
                if (i == k) {
                    assert(!memcmp(buf, all, 112));
                    continue;
                }
                units++;
                for (int j = 0; j < (n + 7) / 8; j++) {
                    all[j] ^= buf[j];
                    h = (h ^ buf[j]) * 1099511628211ull;
                }
                u64 row[14];
                memcpy(row, buf, 112);
                for (int j = 0; j < (n + 63) / 64; j++)
                    while (row[j]) {
                        auto p = bas[j * 64 + __builtin_ctzll(row[j])];
                        if (!p[j]) {
                            memcpy(p, row, 112);
                            rank++;
                            goto done;
                        }
                        for (int b = j; b < 14; b++)
                            row[b] ^= p[b];
                    }
            done:;
            }
            assert(rank == k);
            if (k == n - 2 && n % 16 == 0)
                fprintf(stderr, "n=%d pairs=%u\n", n, pairs);
        }
    printf("pairs=%u full_rank=%u anchor=%u fallback=%u T_lt_12=%u repetition=%u units=%u "
           "unit_and_allones_roundtrips=%u hash=%016llx plan=%zu\n",
           pairs, pairs, anchors, falls, shorts, reps, units, units + pairs, (unsigned long long)h,
           sizeof(TrellisPlan));
}
