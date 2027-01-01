// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat_ir_harq.h>
#include "wire.hpp"
#include <algorithm>
#include <memory>

struct bobcat_ir_plan {
    unsigned n, k;
    std::vector<int> systematic;
    std::vector<uint8_t> word, workspace;
    std::vector<int8_t> observations;
};

bobcat_status_t bobcat_ir_create(bobcat_ir_plan **out, unsigned n, unsigned k) try {
    if (!out || n < 648 || n > 21840 || k <= 256 || k >= n-1 ||
        k+3*n > 65536 || n%8 || k%8) return BOBCAT_ERR_INVALID_ARG;
    const unsigned full = k+3*n;
    Wire base(n,k), mother(full,k);
    auto p = std::make_unique<bobcat_ir_plan>();
    p->n = n;
    p->k = k;
    for (unsigned j = 0; j < k; ++j) {
        int bit = base.input.at(base.info.at(j));
        if (bit < 0 || mother.tx.at(j) != mother.info.at(j))
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        p->systematic.push_back(bit);
    }
    p->word.resize(full/8);
    p->observations.resize(full);
    p->workspace.resize(63 + std::max(bobcat_scratch_bytes(n,k,BOBCAT_EFFORT_DEEP,0),
                                      bobcat_scratch_bytes(full,k,BOBCAT_EFFORT_DEEP,0)));
    *out = p.release();
    return BOBCAT_OK;
} catch (...) { return BOBCAT_ERR_INTERNAL; }

void bobcat_ir_destroy(bobcat_ir_plan *p) { delete p; }

bobcat_status_t bobcat_ir_encode(bobcat_ir_plan *p, unsigned rv,
                                const uint8_t *message, uint8_t *wire) {
    if (!p || !message || !wire || rv > 3) return BOBCAT_ERR_INVALID_ARG;
    if (!rv) return bobcat_encode(p->n,p->k,message,wire);
    auto rc = bobcat_encode(p->k+3*p->n,p->k,message,p->word.data());
    if (rc != BOBCAT_OK) return rc;
    std::fill_n(wire,p->n/8,0);
    for (unsigned j = 0; j < p->n; ++j) {
        unsigned i = p->k + 3*j + rv-1;
        wire[j/8] |= ((p->word[i/8] >> (i%8)) & 1) << (j%8);
    }
    return BOBCAT_OK;
}

bobcat_status_t bobcat_ir_decode(bobcat_ir_plan *p, unsigned rounds,
    const int8_t *llr, bobcat_verify_fn verify, void *ctx, uint8_t *message) {
    if (!p || !llr || !verify || !message || !rounds || rounds > 4)
        return BOBCAT_ERR_INVALID_ARG;
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = verify;
    opts.verify_ctx = ctx;
    unsigned n = p->n;
    if (rounds > 1) {
        // The first code has its own parity. Only its systematic bits
        // correspond to the wider code. Leave missing columns at zero.
        auto &y = p->observations;
        std::fill(y.begin(),y.end(),0);
        for (unsigned j = 0; j < p->k; ++j) y[j] = llr[p->systematic[j]];
        for (unsigned rv = 1; rv < rounds; ++rv)
            for (unsigned j = 0; j < n; ++j) y[p->k+3*j+rv-1] = llr[rv*n+j];
        llr = y.data();
        n = p->k+3*n;
    }
    void *scratch = reinterpret_cast<void *>((uintptr_t(p->workspace.data())+63) & ~uintptr_t(63));
    return bobcat_decode_soft(n,p->k,llr,&opts,scratch,p->workspace.size()-63,message,nullptr);
}
