// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include "../wire.hpp"
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%d/%d line %d: %s\n", n, k, __LINE__, #x); std::abort(); } } while (0)

static void check(int n, int k) {
    if (n > BOBCAT_MAX_BLOCK) return;
    using namespace bobcat::fec_detail::v2;
    Wire w(n,k);
    auto engine = classify(n,k);
    CHECK((w.K != 0) == (engine == Engine::Rates));
    CHECK((w.v != 0) == (engine == Engine::Trellis));
    if (w.v) {
        CHECK(w.obs.size() == size_t(n + (2*k > n ? n + 2*k : 0)));
        for (int i = 0; i < n; ++i) CHECK(w.obs[i] >= 0 && w.obs[i] < w.ticks*w.m);
        return;
    }
    std::vector<int> visits(n);
    for (int v = 0; v < int(w.input.size()); ++v) {
        for (int t = w.input[v]; t >= 0; t = w.next.at(t)) {
            CHECK(w.tx.at(t) == v && ++visits.at(t) == 1);
        }
    }
    CHECK(std::count(visits.begin(),visits.end(),1) == n);
    if (w.K) {
        CHECK(w.info.front() == (w.extra ? 0 : w.K - (k+w.z-1)/w.z)*w.z);
        for (int i = 0; i < w.K*w.z; ++i)
            CHECK((w.input[i] == -2) == (i < w.info.front() || i > w.info.back()));
        if (n == 65536 && k == 32769) CHECK(w.K == 66 && w.z == 512 && w.info.front() == 512);
    }
    std::vector<uint8_t> msg((k+7)/8), word((n+7)/8), x(w.input.size());
    auto bit = [](const auto &a, int i) { return (a.at(i/8) >> (i%8)) & 1; };
    for (unsigned pass = 0; pass < 3; ++pass) {
        unsigned state = 43 + pass;
        for (auto &b : msg) {
            state = 1664525u*state + 1013904223u;
            b = uint8_t(state >> 24);
        }
        if (k%8) msg.back() &= (1u<<(k%8))-1;
        CHECK(bobcat_encode(n,k,msg.data(),word.data()) == BOBCAT_OK);
        std::fill(x.begin(),x.end(),0);
        for (int j = 0; j < k; ++j) x.at(w.info.at(j)) = bit(msg,j);
        auto parity = [&](int r, int t, int skip = -1) {
            int value = 0;
            for (int i = w.row.at(r); i < w.row.at(r+1); ++i) {
                auto e = w.edge.at(i);
                if (e.base != skip) value ^= x.at(e.base + (t+e.shift)%w.z);
            }
            return value;
        };
        if (w.K) {
            // Reconstruct even punctured columns from the companion graph,
            // as the GPU encoder must, without the core's layout or encoder.
            int root = w.K+w.P, end = w.P-w.extra;
            auto solve = [&](int r, int c) {
                for (int t = 0; t < w.z; ++t)
                    x.at(c*w.z+t) = parity(r,t,c*w.z);
            };
            for (int i = 1; i < w.H; ++i) solve(end+i,root+i);
            for (int i = 0; i < end; ++i) solve(i,w.K+i);
            std::vector<int> rhs(w.z);
            for (int t = 0; t < w.z; ++t) rhs[t] = parity(end,t,root*w.z);
            for (int t = 0; t < w.z; ++t)
                for (int shift : w.inverse) x.at(root*w.z+t) ^= rhs.at((t+shift)%w.z);
            for (int i = 0; i < w.P; ++i) solve(i+(i>=end?w.H:0),w.K+i);
        } else {
            for (int j = 0; j < n; ++j) x.at(w.tx.at(j)) = bit(word,j);
        }
        for (int j = 0; j < k; ++j) CHECK(x.at(w.info.at(j)) == bit(msg,j));
        for (int j = 0; j < n; ++j) CHECK(x.at(w.tx.at(j)) == bit(word,j));
        for (int r = 0; r+1 < int(w.row.size()); ++r)
            for (int t = 0; t < w.z; ++t) CHECK(parity(r,t) == 0);
    }
    std::printf("%d/%d K=%d P=%d z=%d first=%d\n",n,k,w.K,w.P,w.z,w.info.front());
}

int main() {
    const std::pair<int,int> shapes[] = {
        {97,1},{97,97},{101,100},{127,7},{96,17},{96,31},{96,32},{96,33},{96,72},{128,64},{256,207},
        {641,511},{641,513},{648,540},{651,325},{768,613},{768,614},
        {1024,512},{1024,819},{1025,820},{1536,384},{2048,1024},{2048,1793},
        {2049,1800},{3584,3472},{4096,2048},{4096,3840},{5120,4928},
        {6144,5952},{8192,8000},{16384,16256},{65535,65343},{65536,32769},
        {65536,257},{65536,32768},{65536,61440},{65536,65425}
    };
    for (auto [n,k] : shapes) check(n,k);
    for (int n : {641,648,1024,1025,1535,2048,2049,3072,3073,8192,8193,9216,
                  16200,32768,32769,64800,65535,65536}) {
        for (int numerator : {1,3,6,8,9,11,12,13,14,15})
            check(n,std::max(257,n*numerator/16));
        int cutoff = n <= 1024 ? (n+4)/5 : n <= 2048 ? n/8-1 : (n+7)/16;
        for (int p : {cutoff,cutoff+1,int(bobcat::fec_detail::v2::p_alg(n))}) check(n,n-p);
    }
}
