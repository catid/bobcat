// SPDX-License-Identifier: BSD-3-Clause
#include "../ir_history.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%d/%d line %d: %s\n", n, k, __LINE__, #x); std::abort(); } } while (0)

static void rescue(int n, int k) {
    bobcat_ir_plan *plan = nullptr;
    if (k + 3*n > BOBCAT_MAX_BLOCK) {
        CHECK(bobcat_ir_create(&plan,n,k) == BOBCAT_ERR_INVALID_ARG && !plan);
        return;
    }
    CHECK(bobcat_ir_create(&plan,n,k) == BOBCAT_OK);
    std::vector<uint8_t> msg(k/8), out(k/8), wire(n/8);
    std::vector<int8_t> samples(4*n);
    for (int i = 0; i < k/8; ++i) msg[i] = uint8_t(13*i+7);
    auto verify = [](const uint8_t *candidate, uint32_t bits, void *ctx) {
        return !std::memcmp(candidate,ctx,bits/8);
    };
    // Force a real retransmission. A clean RV0 would bypass the mother.
    for (int rv = 0; rv < 4; ++rv) {
        CHECK(!bobcat_ir_encode(plan,rv,msg.data(),wire.data()));
        for (int j = 0; j < n; ++j) {
            if (rv == 0 && j%3) continue;
            samples[rv*n+j] = (wire[j/8] >> (j%8)) & 1 ? -96 : 96;
        }
        std::fill(out.begin(),out.end(),0x55);
        auto rc = bobcat_ir_decode(plan,rv+1,samples.data(),verify,msg.data(),out.data());
        if (rv == 0) CHECK(rc != BOBCAT_OK);
        if (rv == 3) CHECK(rc == BOBCAT_OK);
        if (rc == BOBCAT_OK) CHECK(out == msg);
        else CHECK(std::count(out.begin(),out.end(),0x55) == k/8);
    }
    bobcat_ir_destroy(plan);
}

static void history_bounds() {
    using bobcat::ir_detail::History;
    constexpr int n = 4096, k = 2048, bytes = k / 8;
    unsigned calls = 0;
    auto verify = [](const uint8_t *, uint32_t, void *ctx) {
        ++*static_cast<unsigned *>(ctx);
        return false;
    };
    uint8_t candidate[bytes]{};
    std::vector<uint8_t> buffer(History::limit * bytes + 2, 0xae);
    History history{verify, &calls, buffer.data() + 1, bytes};
    CHECK(!History::offer(candidate, k - 1, &history) && !history.used && !calls);
    for (unsigned i = 0; i < History::limit; ++i) {
        candidate[0] = uint8_t(i);
        CHECK(!History::offer(candidate, k, &history));
        CHECK(!History::offer(candidate, k, &history));
        CHECK(history.used == i + 1 && calls == i + 1);
    }
    candidate[1] = 1;
    CHECK(!History::offer(candidate, k, &history));
    CHECK(history.used == History::limit && calls == History::limit);
    CHECK(buffer.front() == 0xae && buffer.back() == 0xae);
}

int main() {
    history_bounds();
    rescue(4096,2048);
    rescue(6144,5952);
}
