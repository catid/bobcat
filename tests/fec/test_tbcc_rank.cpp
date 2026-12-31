#ifdef NDEBUG
#error "Assertions required"
#endif
#include "../../src/fec/detail/fec_platform.hpp"
#include "../../src/fec/detail/fec_tbcc_wire.hpp"
using namespace tbcc;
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
    for (int n = atoi(argv[1]); n <= atoi(argv[2]); n++)
        for (int k = 2; k <= n - 2; k++) {
            Compact c{};
            c.init(n, k);
            if (c.parity_list() && n <= 32 * (n - k) + 16) {
                u32 h[N];
                u8 imp[N];
                c.columns(h, imp);
                for (int j = 0; j < n; j++)
                    assert(h[j] != 0);
            }
            const int d = n - k;
            const bool fixed = d >= 25 && d <= 40 && 16 * (d - 2) < n && n < 21 * (d - 2);
            assert(c.sparse_pair() == fixed);
            if (fixed) {
                assert(!c.anchor && c.g[0] == 01131 && c.g[1] == 01537);
                for (int i = 0; i < c.t; ++i)
                    assert(c.location[i] & 1);
            }
            if (d >= 25 && d <= 40 && n >= 15 * (d - 2)) {
                // Every coordinate is checked. At exactly 15/16
                // even a pair of flipped bits must fail membership.
                u8 received[N]{}, decoded[N / 8];
                for (int j = 0; j < n; j++) {
                    received[j] = 1;
                    assert(!c.inverse<true>(received, decoded));
                    if (n == 16 * d)
                        for (int i = 0; i < j; i++) {
                            received[i] = 1;
                            assert(!c.inverse<true>(received, decoded));
                            received[i] = 0;
                        }
                    received[j] = 0;
                }
            }
            pairs++;
            anchors += c.anchor;
            falls += c.anchor && c.r;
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
                    flip(msg, i);
                c.encode(msg, buf);
                for (int j = 0; j < n; j++)
                    hard[j] = bit(buf, j);
                assert(c.inverse<true>(hard, out) && !memcmp(msg, out, (k + 7) / 8));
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
           sizeof(Compact));
}
