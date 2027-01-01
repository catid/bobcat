// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {
void require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "short code check failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK(condition) require((condition), __LINE__)

alignas(64) uint8_t scratch[32768], plan[16384];

void layouts() {
    int count = 0;
    for (int n = 3; n <= 96; ++n)
        for (int k = 2; k < n; ++k) {
            CHECK(bobcat_fec_plan_init(n,k,plan,sizeof plan) == BOBCAT_OK);
            uint8_t m[12]{}, a[12], b[12], out[12];
            auto opts = bobcat_decode_opts_default();
            opts.flags = BOBCAT_FLAG_GREEDY_ONLY | BOBCAT_FLAG_ALLOW_UNVERIFIED;
            for (int i = 0; i < k; ++i) {
                m[i/8] = uint8_t(1u << (i%8));
                CHECK(bobcat_encode(n,k,m,a) == BOBCAT_OK);
                CHECK(bobcat_encode_with_plan(plan,m,b) == BOBCAT_OK);
                CHECK(!std::memcmp(a,b,(n+7)/8));
                int weight = 0;
                for (int j=0;j<n;++j) weight += (a[j/8] >> (j%8)) & 1;
                CHECK(weight >= 2);
                CHECK(bobcat_decode_hard(n,k,a,&opts,scratch,sizeof scratch,out,nullptr) == BOBCAT_OK);
                CHECK(!std::memcmp(m,out,(k+7)/8));
                m[i/8] = 0;
            }
            ++count;
        }
    CHECK(count == 4465);
}

struct Offers {
    int calls = 0;
    uint8_t words[64][12];
    static bool reject(const uint8_t *m, uint32_t k, void *p) {
        auto &a = *static_cast<Offers *>(p);
        size_t bytes = bobcat_packed_bytes(k);
        CHECK(a.calls < 64 && bytes <= 12);
        if (k % 8)
            CHECK((m[bytes - 1] >> (k % 8)) == 0);
        for (int i = 0; i < a.calls; ++i)
            CHECK(std::memcmp(m, a.words[i], bytes));
        std::memcpy(a.words[a.calls++], m, bytes);
        return false;
    }
};

bool exact(const uint8_t *m, uint32_t k, void *ref) {
    return !std::memcmp(m, ref, bobcat_packed_bytes(k));
}

void locate(int n, int k) {
    uint8_t msg[12], coded[12], out[12];
    const int bytes = (k + 7) / 8;
    for (int j = 0; j < bytes; ++j)
        msg[j] = uint8_t(19 + j * 71);
    msg[bytes - 1] &= (1u << (k % 8)) - 1;
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, coded) == BOBCAT_OK);
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = exact;
    opts.verify_ctx = msg;
    opts.max_verify_calls = 1;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    int8_t y[96];
    bobcat_diag_t d{};
    // A negative first position means zero or one discrepancy.
    for (int i = -1; i < n; ++i)
        for (int j = i < 0 ? -1 : i + 1; j < n; ++j) {
            for (int t = 0; t < n; ++t) {
                bool bit = (coded[t >> 3] >> (t & 7)) & 1;
                y[t] = t == i || t == j ? (bit ? 4 : -4) : (bit ? -128 : 127);
            }
            CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) == BOBCAT_OK);
            CHECK(d.verify_calls == 1 && !std::memcmp(msg, out, bytes));
        }
    opts.max_verify_calls = 64;
    Offers a{};
    opts.verify_cb = Offers::reject;
    opts.verify_ctx = &a;
    std::memset(out, 0x35, sizeof out);
    CHECK(bobcat_decode_soft(n, k, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(d.verify_calls == unsigned(a.calls) && a.calls >= 2 && !std::memcmp(a.words[0], msg, bytes));
    for (uint8_t b : out)
        CHECK(b == 0x35);
    uint8_t mask[12]{}, pins[12]{};
    mask[bytes - 1] = 1;
    pins[bytes - 1] = msg[bytes - 1] ^ 1;
    opts.known_mask = mask;
    opts.known_bits = pins;
    a.calls = 0;
    CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(a.calls > 0);
    for (int j = 0; j < a.calls; ++j)
        CHECK(!((a.words[j][bytes - 1] ^ pins[bytes - 1]) & 1));
}

// Compare the single-call path with a complete search over 14 free
// information bits. Exercise both a full basis and a shortened coset.
void single(int n, int k) {
    uint8_t mask[6]{}, m[6]{}, code[12], out[6];
    for (int i = 14; i < k; ++i) {
        mask[i / 8] |= 1u << (i % 8);
        if (i % 3)
            m[i / 8] |= 1u << (i % 8);
    }
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    auto opts = bobcat_decode_opts_default();
    opts.max_verify_calls = 1;
    if (k > 14) {
        opts.known_mask = mask;
        opts.known_bits = m;
    }
    uint32_t state = 731;
    for (int trial = 0; trial < 5; ++trial) {
        int8_t y[96];
        m[0] = 43;
        m[1] = (m[1] & 192) | 19;
        CHECK(bobcat_encode_with_plan(plan, m, code) == BOBCAT_OK);
        for (int i = 0; i < n; ++i) {
            state = state * 1664525 + 1013904223;
            int v = trial == 0 ? 0 : int(state >> 25) - 7 * trial;
            y[i] = (code[i / 8] >> (i % 8)) & 1 ? -v : v;
        }
        auto metric = [&](const uint8_t *msg) {
            CHECK(bobcat_encode_with_plan(plan, msg, code) == BOBCAT_OK);
            int cost = 0;
            for (int i = 0; i < n; ++i)
                if (((code[i / 8] >> (i % 8)) & 1) != (y[i] < 0))
                    cost += std::abs(int(y[i]));
            return cost;
        };
        int best = 20000;
        for (int i = 0; i < (1 << 14); ++i) {
            m[0] = uint8_t(i);
            m[1] = (m[1] & 192) | (i >> 8);
            best = std::min(best, metric(m));
        }
        opts.verify_cb = nullptr;
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, nullptr) == BOBCAT_OK);
        CHECK(metric(out) == best);
        Offers trace{};
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_ctx = &trace;
        opts.verify_cb = Offers::reject;
        std::memset(out, 0x57, sizeof out);
        CHECK(bobcat_decode_soft(n, k, y, &opts, scratch, sizeof scratch, out, nullptr) != BOBCAT_OK);
        CHECK(trace.calls == 1 && metric(trace.words[0]) == best);
        for (auto b : out)
            CHECK(b == 0x57);
    }
}

void walsh() {
    CHECK(bobcat_fec_plan_init(96, 11, plan, sizeof plan) == BOBCAT_OK);
    static uint8_t words[2048][12];
    for (int u = 0; u < 2048; ++u) {
        const uint8_t msg[] = {uint8_t(u), uint8_t(u >> 8)};
        CHECK(bobcat_encode_with_plan(plan, msg, words[u]) == BOBCAT_OK);
    }
    auto opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
    uint32_t state = 91003171;
    for (int sample = 0; sample < 80; ++sample) {
        int8_t y[96];
        for (auto &q : y) {
            state = state * 1664525 + 1013904223;
            q = sample == 0 ? 0 : sample < 20 ? int(state >> 30) - 2 : int(state >> 24) - 128;
        }
        int best = -20000, winner = -1;
        for (int i = 0; i < 2048; ++i) {
            const int u = i; // FWHT bins break equal-score ties by message index.
            int score = 0;
            for (int j = 0; j < 96; ++j) {
                int q = std::max(int(y[j]), -127);
                score += (words[u][j >> 3] >> (j & 7)) & 1 ? -q : q;
            }
            if (score > best) {
                best = score;
                winner = u;
            }
        }
        uint8_t out[2];
        CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, nullptr) == BOBCAT_OK);
        CHECK(out[0] + 256 * out[1] == winner);
    }
}
// Enumerate every mask on the ten cheapest wire coordinates. All
// remaining coordinates cost 127, more than all ten combined. Thus
// no omitted mask can occur in the global first 64.
void spc_list(int n) {
    const int k = n - 1;
    static int8_t q[65536];
    static uint8_t out[8192], want[64][8192], cw[8192];
    const int active = std::min(n,10);
    std::fill_n(q,n,int8_t(127));
    for (int j = 0; j < active; ++j)
        q[j] = int8_t(j == 2 ? -1 : j / 2);
    using Key = std::pair<int, unsigned>;
    Key keys[1024];
    int used = 0;
    for (unsigned mask = 0; mask < (1u << active); ++mask) {
        if (__builtin_parity(mask) != 1) continue;
        int cost = 0;
        for (int j = 0; j < active; ++j)
            if ((mask >> j) & 1) cost += std::abs(int(q[j]));
        keys[used++] = {cost,mask};
    }
    std::sort(keys,keys+used);
    const int count = std::min(64,used);
    for (int i = 0; i < count; ++i) {
        std::memset(want[i],0,(n+7)/8);
        unsigned bits = keys[i].second ^ 4u;
        want[i][0] = uint8_t(bits);
        if (n > 8) want[i][1] = uint8_t(bits >> 8);
    }
    struct Trace { int n, count, seen; };
    for (int cap : {1,2,7,17,64}) {
        Trace trace{n, std::min(cap,count), 0};
        auto opts = bobcat_decode_opts_default();
        opts.max_verify_calls = cap;
        opts.verify_ctx = &trace;
        opts.verify_cb = [](const uint8_t *m, uint32_t k, void *ctx) {
            auto &t = *static_cast<Trace *>(ctx);
            CHECK(int(k) == t.n-1 && t.seen < t.count);
            CHECK(bobcat_encode(t.n,k,m,cw) == BOBCAT_OK);
            CHECK(!std::memcmp(cw,want[t.seen],(t.n+7)/8));
            return ++t.seen == t.count;
        };
        CHECK(bobcat_decode_soft(n,k,q,&opts,scratch,sizeof scratch,out,nullptr) == BOBCAT_OK);
        CHECK(trace.seen == trace.count);
    }
}

// A valid closed survivor costs 261. Exhaustively checking all 1024
// starting states gives minimum Hamming distance nine. The all-zero
// message ties with the first survivor of the circular search.
void terminal_metric() {
    int8_t q[128];
    std::fill_n(q, 128, int8_t(29));
    for (int i : {111,115,116,118,119,121,122,124,126}) q[i] = -29;
    alignas(64) static uint8_t wide[524288];
    uint8_t answer[8]{0,0,0,0,0,0xe0,0x37,0}, out[8];
    for (int low = 0; low < 2; ++low) {
        for (int verified = 0; verified < 2; ++verified) {
            auto opts = bobcat_decode_opts_default();
            opts.flags = low ? BOBCAT_FLAG_LOW_RAM_32K : 0;
            if (verified) {
                opts.verify_cb = exact;
                opts.verify_ctx = answer;
            } else opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
            CHECK(bobcat_decode_soft(128,64,q,&opts,low ? scratch : wide,
                                     low ? sizeof scratch : sizeof wide,out,nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(answer,out,sizeof answer));
        }
    }
}
} // namespace

int main() {
    for (int n : {3,4,7,8,9,10,17,33,64,65,96,256,512,1024,2048,4096,65535,65536})
        spc_list(n);
    terminal_metric();
    layouts();
    locate(64, 51);
    locate(96, 81);
    single(47, 14);
    single(64, 32);
    single(96, 48);
    walsh();
}
