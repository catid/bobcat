// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat_ir_harq.h>
#include "wire.hpp"
#include "ir_history.hpp"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <memory>

struct bobcat_ir_plan {
    unsigned n, k;
    std::vector<int> systematic;
    std::vector<uint8_t> word, workspace;
    std::vector<int8_t> observations;
    Wire base;
    std::vector<int> channel, correction;
    std::vector<int8_t> prefix, hidden;
    std::vector<uint8_t> seen;
    // Fold magnitudes through the core Q4 rule once at plan creation.
    int8_t box[128][128];
    int8_t combine(int a, int b) const {
        int q=box[std::abs(a)][std::abs(b)];
        return (a^b)<0 ? -q : q;
    }

    bobcat_ir_plan(unsigned n, unsigned k) : n(n), k(k), base(n,k),
        channel(base.input.size()), correction(base.input.size()),
        prefix(base.edge.size()), hidden(base.edge.size()*base.z),
        seen(bobcat::ir_detail::History::limit * (k / 8)) {
        for (int a=0; a<128; ++a)
            for (int b=0; b<128; ++b) box[a][b]=bobcat_boxplus_q4_i8(a,b);
    }

    // Transfer only extrinsic evidence across the common information
    // variables. RV0 checks have no positional match in the mother code.
    bool add_parity(const int8_t *llr) {
        for (size_t i=0; i<channel.size(); ++i) {
            int sum = base.input[i] == -2 ? 127 : 0;
            for (int j=base.input[i]; j>=0; j=base.next[j])
                sum += std::max(-127,int(llr[j]));
            channel[i] = std::clamp(sum,-127,127);
        }
        // Some profiles have a puncture in every check. Bootstrap only
        // those hidden variables before passing evidence to information bits.
        for (int phase=0; phase<2; ++phase) {
            std::fill(correction.begin(),correction.end(),0);
            for (size_t r=1; r<base.row.size(); ++r) {
                int begin=base.row[r-1], end=base.row[r];
                for (int t=0; t<base.z; ++t) {
                    auto node = [&](int e) {
                        auto link=base.edge[e];
                        int pos=t+link.shift;
                        return link.base+(pos>=base.z ? pos-base.z : pos);
                    };
                    auto prior = [&](int e) {
                        int v=node(e);
                        if (!phase || base.input[v]!=-1) return channel[v];
                        // Remove this check's own message before returning
                        // evidence through a punctured variable.
                        return std::clamp(channel[v]-hidden[e*base.z+t],-127,127);
                    };
                    // Prefix and suffix products exclude the target's prior.
                    int8_t left=127, right=127;
                    for (int e=begin; e<end; ++e) {
                        prefix[e]=left;
                        left=combine(left,prior(e));
                    }
                    for (int e=end-1; e>=begin; --e) {
                        int v=node(e);
                        if (!phase && base.input[v]==-1) {
                            int8_t q=combine(prefix[e],right);
                            hidden[e*base.z+t]=q;
                            correction[v]+=q;
                        } else if (phase && base.input[v]>=0) {
                            correction[v]+=combine(prefix[e],right);
                        }
                        right=combine(right,prior(e));
                    }
                }
            }
            if (!phase)
                for (size_t v=0; v<channel.size(); ++v)
                    if (base.input[v]==-1) channel[v]=correction[v];
        }
        bool changed=false;
        for (unsigned j=0; j<k; ++j) {
            int v=base.info[j];
            int q=std::clamp(channel[v]+correction[v],-127,127);
            changed |= observations[j]!=q;
            observations[j]=int8_t(q);
        }
        return changed;
    }
};

bobcat_status_t bobcat_ir_create(bobcat_ir_plan **out, unsigned n, unsigned k) try {
    if (!out || n < 648 || n > 21840 || k <= 256 || k >= n-1 ||
        !bobcat_params_valid(k+3*n,k) || n%8 || k%8) return BOBCAT_ERR_INVALID_ARG;
    const unsigned full = k+3*n;
    Wire mother(full,k);
    auto p = std::make_unique<bobcat_ir_plan>(n,k);
    auto &base=p->base;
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
    // Both lengths are byte aligned. Each 24 parity bits contain eight
    // bits of each RV, interleaved LSB first. Compact pairs, then nibbles.
    const uint8_t *src = p->word.data() + p->k / 8;
    for (unsigned j = 0; j < p->n / 8; ++j, src += 3) {
        uint32_t bits = uint32_t(src[0]) | (uint32_t(src[1]) << 8) | (uint32_t(src[2]) << 16);
        bits = (bits >> (rv - 1)) & 0x249249u;
        bits = (bits | (bits >> 2)) & 0x0c30c3u;
        bits = (bits | (bits >> 4)) & 0x00f00fu;
        wire[j] = uint8_t(bits | (bits >> 8));
    }
    return BOBCAT_OK;
}

bobcat_status_t bobcat_ir_decode(bobcat_ir_plan *p, unsigned rounds,
    const int8_t *llr, bobcat_verify_fn verify, void *ctx, uint8_t *message) {
    if (!p || !llr || !verify || !message || !rounds || rounds > 4)
        return BOBCAT_ERR_INVALID_ARG;
    auto opts = bobcat_decode_opts_default();
    bobcat::ir_detail::History history{verify, ctx, p->seen.data(), p->k / 8};
    opts.verify_ctx = &history;
    opts.verify_cb = bobcat::ir_detail::History::offer;
    void *scratch = reinterpret_cast<void *>((uintptr_t(p->workspace.data())+63) & ~uintptr_t(63));
    auto decode=[&](unsigned n,const int8_t *input) {
        return bobcat_decode_soft(n,p->k,input,&opts,scratch,p->workspace.size()-63,message,nullptr);
    };
    // The base decoder can finish before the more expensive punctured
    // decode. Use its short pass when more transmissions are available.
    unsigned n=p->n;
    if (rounds==1) {
        opts.verify_cb=verify;
        opts.verify_ctx=ctx;
        return decode(n,llr);
    }
    opts.effort=BOBCAT_EFFORT_ULTRA_FAST;
    if (decode(n,llr)==BOBCAT_OK) return BOBCAT_OK;
    opts.effort=BOBCAT_EFFORT_DEEP;
    auto &y=p->observations;
    std::fill(y.begin(),y.end(),0);
    for (unsigned j=0; j<p->k; ++j) y[j]=llr[p->systematic[j]];
    for (unsigned rv=1; rv<rounds; ++rv)
        for (unsigned j=0; j<n; ++j) y[p->k+3*j+rv-1]=llr[rv*n+j];

    // Keep the original mother trajectory. On rejection, retry with
    // RV0 check messages added to the shared systematic observations.
    auto rc=decode(p->k+3*n,y.data());
    if (rc==BOBCAT_OK || !p->add_parity(llr)) return rc;
    return decode(p->k+3*n,y.data());
}
