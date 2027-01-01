// SPDX-License-Identifier: BSD-3-Clause
// Only this host translation unit imports the private wire descriptors.
#include "wire.hpp"
#include <numeric>
#include <stdexcept>
#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS companion_plan
#include "fec_short_wire.hpp"
#include "detail/fec_platform.hpp"
namespace bobcat::fec_detail {
namespace {
#if BOBCAT_ENABLE_REGIME_LDPC
#include "detail/fec_ldpc_wire.hpp"
#endif
}
}
#undef assert

Wire::Wire(int n, int k) : n(n), k(k), next(n,-1), info(k) {
    using namespace bobcat::fec_detail;
    if (!bobcat_params_valid(n, k))
        throw std::logic_error("shape outside FEC profile");
    using v2::Engine;
    const auto engine = v2::classify(n, k);
    using Rows = std::vector<std::vector<Edge>>;
    Rows rows;
    std::iota(info.begin(), info.end(), 0);
    auto init = [&](int lift, int cols, int count) {
        z = lift;
        input.assign(cols*z,-1);
        rows.resize(count);
    };
    auto put = [&](int dst, int src) {
        if (input.at(dst)>=0) next.at(src)=input[dst];
        input[dst]=src;
    };
    auto systematic = [&] {
        init(1,n,n-k);
        std::iota(input.begin(),input.end(),0);
    };
#if BOBCAT_ENABLE_REGIME_LDPC
    auto graph = [&](auto &g, int offset, int start, auto rotation) {
        for(int r=0;r<g.rows();r++)
            for(int e=g.start[r];e<g.start[r+1];e++)
                rows[start+r].push_back({offset+g.edge[e].col*z,rotation(e)});
    };
#endif
    if (engine == Engine::Repetition || engine == Engine::Identity) {
        init(1,k,0);
        for(int i=0;i<n;i++) put(i%k,i);
    } else if (engine == Engine::Spc) {
        systematic();
        int stride=v2short::stride_n(n);
        for(int i=0;i<n;i++) {
            input[i]=int(int64_t(i)*stride%n);
            rows[0].push_back({i,0});
        }
    } else if (engine == Engine::Fwht) {
        v2short::FwhtPlan plan{};
        v2short::build_fwht_plan(n, k, plan);
        init(1, plan.period, plan.period - k);
        std::copy_n(plan.sys_pos, k, info.begin());
        for (int i = 0; i < n; ++i)
            put(i % plan.period, i);
        int r = 0;
        for (int i = 0; i < plan.period; ++i) {
            if (std::find(info.begin(), info.end(), i) != info.end())
                continue;
            for (int j = 0; j < k; ++j)
                if ((plan.col[i] >> j) & 1)
                    rows.at(r).push_back({info[j], 0});
            rows.at(r++).push_back({i, 0});
        }
    } else if (engine == Engine::Algebraic && v2::use_short(engine, n)) {
        v2short::AlgPlan plan{};
        v2short::build_alg_plan(n, k, plan);
        systematic();
        std::copy_n(plan.sys_perm, k, info.begin());
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n - k; ++j)
                if ((plan.column(i) >> j) & 1)
                    rows[j].push_back({i, 0});
    } else if (engine == Engine::Trellis) {
        v2short::TrellisPlan plan{};
        v2short::build_trellis_plan(n, k, plan);
        v = plan.v;
        ticks = plan.t;
        m = plan.m;
        for (int i = 0; i < plan.s / 2; ++i)
            labels.push_back(plan.symbol(2 * i));
        labels.insert(labels.end(), plan.col, plan.col + ticks);
        // Leg indices refer to channel order. A partial last lap visits
        // one leg at every tick before proceeding to the next leg.
        std::vector<int> order;
        for (int i = 0; i < ticks; ++i)
            for (int legs = plan.legs[i]; legs; legs &= legs - 1)
                order.push_back(i * m + __builtin_ctz(legs));
        for (int i = 0; i < n; ++i)
            obs.push_back(order.at(plan.mother_slot(i)));
        if (2 * k > n) {
            obs.insert(obs.end(), plan.seam, plan.seam + n);
            for (int i = 0; i < k; ++i) {
                obs.push_back(plan.base[i]);
                obs.push_back(plan.g[__builtin_ctz(plan.legs[i])]);
            }
        }
        return;
#if BOBCAT_ENABLE_REGIME_LDPC
    } else if(auto match=ldpc::rates::select(n,k); match.base) {
        auto &g=*match.base;
        ldpc::rates::Layout p{};
        prepare(match,p);
        init(match.z,g.cols(),g.rows());
        K=g.K; P=g.P; H=g.H; extra=g.E;
        std::vector<int> poly(z);
        poly[0]=1;
        for(int a=1;a<(z&-z);a*=2) {
            std::vector<int> product(z);
            for(int j=0;j<p.terms;j++)
                for(int i=0;i<z;i++) product[(i+p.term[j]*a)%z]^=poly[i];
            poly.swap(product);
        }
        for(int i=0;i<z;i++) if(poly[i]) inverse.push_back(i);
        graph(g,0,0,[&](int e){return p.rotation[e];});
        std::fill_n(input.begin(),g.K*z,-2);
        std::iota(info.begin(),info.end(),match.first(k)*z);
        int period=match.period(n,k);
        for(int i=0;i<n;i++) {
            int j=i%period;
            put(j<k?info[j]:match.parity(j-k,period-k),i);
        }
    } else if (engine == Engine::Algebraic || engine == Engine::High) {
        systematic();
        if (engine == Engine::Algebraic) {
            ldpc::high::BCH(n,k).data(k,[&](int i,auto bits){
                for(int j=0;j<n-k;j++) if(bits.test(j)) rows[j].push_back({i,0});
            });
            for(int j=0;j<n-k;j++) rows[j].push_back({k+j,0});
        } else {
            ldpc::high::Matrix g(n,k);
            for(int i=0;i<n;i++) g.column(i,[&](int j){rows[j].push_back({i,0});});
        }
#endif
    } else {
        throw std::logic_error("missing wire descriptor");
    }
    tx.assign(n,-1);
    for(int i=0;i<int(input.size());i++)
        for(int j=input[i];j>=0;j=next[j]) {
            if(tx.at(j)!=-1) throw std::logic_error("duplicate wire bit");
            tx[j]=i;
        }
    for(int a:tx) if(a<0) throw std::logic_error("missing wire bit");
    std::vector<size_t> seen(input.size());
    for(auto &r:rows) {
        for(auto e:r) {
            if(e.base<0 || e.base+z>int(input.size()) || e.shift<0 || e.shift>=z)
                throw std::logic_error("edge");
            if(seen[e.base]==row.size()) throw std::logic_error("duplicate column");
            seen[e.base]=row.size();
            edge.push_back(e);
        }
        row.push_back(int(edge.size()));
    }
}
