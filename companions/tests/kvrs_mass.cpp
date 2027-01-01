// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat_kvrs.h>
#include <algorithm>
#include <cstdio>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    bobcat_kvrs_plan *plan = nullptr;
    CHECK(!bobcat_kvrs_create(&plan,64,32));
    auto accept = [](const uint16_t *, int, void *ctx) {
        ++*static_cast<int *>(ctx);
        return 1;
    };
    for (int w = 2; w <= 16; ++w) {
        uint16_t symbols[64*16], out[64];
        double p[64*16] = {};
        for (int i = 0; i < 64*w; ++i) {
            symbols[i] = i % w;
            if (i % w == 0) p[i] = 1;
        }
        int calls = 0;
        auto decode = [&] { return bobcat_kvrs_decode(plan,symbols,p,w,64,accept,&calls,out); };
        CHECK(!decode() && calls == 1);
        std::fill_n(out,64,0x5555);
        for (double excess : {0x1p-40, 0x1p-54, std::numeric_limits<double>::denorm_min()}) {
            p[64*w-1] = excess;
            CHECK(decode() == -1 && calls == 1);
            CHECK(std::count(out,out+64,0x5555) == 64);
        }
        p[63*w] = 0.5;
        p[64*w-1] = 0.5;
        CHECK(!decode());
        p[64*w-1] = std::numeric_limits<double>::denorm_min();
        CHECK(!decode());
        p[63*w] = 0.75;
        p[64*w-1] = 0.25;
        CHECK(!decode());
        if (w >= 3) {
            p[63*w+1] = 0x1p-55;
            CHECK(decode() == -1);
            p[64*w-1] = 0.25 - 0x1p-55;
            CHECK(!decode());
        }
    }
    bobcat_kvrs_destroy(plan);
}
