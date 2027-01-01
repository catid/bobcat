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
#include "detail/fec_tbcc_wire.hpp"
#include "detail/fec_tbcc_long_wire.hpp"
#include "detail/fec_ldpc_wire.hpp"
#include "detail/fec_block_wire.hpp"
}
}
#undef assert

Wire::Wire(int n, int k) : n(n), k(k), next(n,-1), info(k) {
    using namespace bobcat::fec_detail;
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
    auto solve = [&](int a,int b,int c,int d,auto inv) {
        K=a; P=b; H=c; extra=d;
        for(int i=0;i<z;i++) if((inv[i/64]>>(i%64))&1) inverse.push_back(i);
    };
    auto systematic = [&] {
        init(1,n,n-k);
        std::iota(input.begin(),input.end(),0);
    };
    auto graph = [&](auto &g, int offset, int start, auto rotation) {
        for(int r=0;r<g.rows();r++)
            for(int e=g.start[r];e<g.start[r+1];e++)
                rows[start+r].push_back({offset+g.edge[e].col*z,rotation(e)});
    };
    if (k==1 || k==n) {
        init(1,k,0);
        for(int i=0;i<n;i++) put(i%k,i);
    } else if (k+1==n) {
        systematic();
        int stride=bobcat::fec::short_wire::formula::stride(n);
        for(int i=0;i<n;i++) {
            input[i]=int(int64_t(i)*stride%n);
            rows[0].push_back({i,0});
        }
    } else if (n<=640 || extended_trellis(n,k)) {
        auto setup=[&](auto &p) {
            v=p.v; ticks=p.t; m=p.m;
            labels.resize(p.s/2);
            for(int i=0;i<p.s/2;i++)
                for(int j=0;j<m;j++)
                    labels[i]|=__builtin_parity((2*i)&p.g[j])<<j;
            for(int i=0;i<ticks;i++) labels.push_back(p.col[i]);
        };
        // One entry per received bit, including every repeated observation.
        obs.resize(n);
        std::vector<int> order;
        if(n<=640) {
            tbcc::Compact p{};
            p.init(n,k);
            setup(p);
            for(int i=0;i<ticks;i++)
                for(int f=p.location[i]&15;f;f&=f-1)
                    order.push_back(i*m+__builtin_ctz(f));
            for(int i=0;i<n;i++) obs[i*p.stride%n]=order[i%p.period];
            // For heavily punctured rings, keep the exact entering-state
            // map and the first transmitted leg of each information tick.
            if(2*k>n) {
                obs.insert(obs.end(),p.seam,p.seam+n);
                for(int i=0;i<k;i++) {
                    obs.push_back(p.location[i]>>4);
                    obs.push_back(p.g[__builtin_ctz(p.location[i]&15)]);
                }
            }
        } else {
            tbcc::extended::Plan p{};
            if(!p.configure(n,k)) throw std::logic_error("trellis");
            setup(p);
            for(int i=0;i<ticks;i++)
                for(int a=p.base[i];a<p.base[i+1];a++)
                    order.push_back(i*m+p.leg(i,a-p.base[i]));
            for(int i=0;i<n;i++) obs[p.position(i)]=order[i%p.period];
        }
        return;
    } else if(auto family=block::select(n,k);family==block::Family::short_parity) {
        int index=block::parity_index(n,k);
        auto &s=block::dense::shapes[index];
        block::dense::Wire w{block::strides[index]};
        if(s.z) {
            init(s.z,n/s.z,s.p/s.z);
            const auto *a=s.graph;
            for(int b=0;b<n;b+=z)
                for(int d=*a++;d--;a++)
                    rows[*a/z].push_back({b,(z-*a%z)%z});
        } else {
            systematic();
            block::dense::Code<1>{s,false,nullptr}.columns([&](int i,auto col) {
                col.each([&](int j){rows[j].push_back({i,0});});
            });
        }
        for(int i=0;i<n;i++) input[w.index(i,n)]=i;
    } else if(family==block::Family::half_rate) {
        block::half_core::Plan p{};
        block::make_half(p,n,k);
        init(p.g.z,34,18);
        solve(16,16,2,0,&p.inv);
        std::fill_n(input.begin(),16*z,-2);
        for(int i=0;i<n;i++) put(pos(p,block::permute(i,n,p.stride)),i);
        for(int i=0;i<18;i++)
            for(auto e:p.g.row[i]) rows[i].push_back({e.c*z,e.s});
    } else if(family==block::Family::high_rate) {
        block::rate_core::Plan p{};
        block::make_rate(p,n,k);
        init(p.z,p.nc(),p.nr());
        std::fill_n(input.begin(),p.K*z,-2);
        int stride=block::rate::byte_stride(p);
        for(int i=0;i<n;i++) put(i<k?block::permute(i,k,stride):p.at(i),i);
        for(int r=0;r<p.nr();r++)
            for(int j=p.row[r];j<p.row[r+1];j++)
                rows[r].push_back({p.e[j].c*z,p.e[j].s});
    } else if(family==block::Family::sparse_graph) {
        block::sparse::Plan p{};
        if(!block::sparse::graph(p,n,k)) throw std::logic_error("sparse");
        init(p.z,p.N,p.R);
        std::fill_n(input.begin(),p.K*z,-2);
        for(int i=0;i<n;i++) {
            int j=block::permute(i,n,block::sparse_stride(n));
            put(j<k?j:p.base()*z+j-k,i);
        }
        for(int r=0;r<p.R;r++)
            for(int j=p.off[r];j<p.off[r+1];j++)
                rows[r].push_back({p.edge[j].c*z,p.edge[j].s});
    } else if(auto p=native_ldpc::find(n,k)) {
        auto &g=p->graph;
        init(g.Z,g.cols(),g.rows());
        solve(g.K,g.P,g.H,g.extra,g.inverse);
        std::iota(input.begin(),input.begin()+n,0);
        graph(g,0,0,[&](int e){return g.edge[e].shift;});
    } else if(ldpc::rates::Folded::use(n,k)) {
        // The short payload is punctured. Each transmitted bit of one
        // period is a linear check on it. Link copies to the same variable.
        ldpc::rates::Folded code(k);
        int period = code.length;
        init(1,k+period,period);
        for(int j=0;j<period;j++) {
            rows[j].push_back({k+j,0});
            put(k+j,j);
            if(code.partial(n)) {
                int copy=code.copy_position(j);
                if(copy<n) put(k+j,copy);
            } else {
                for(int i=j+period;i<n;i+=period) put(k+j,i);
            }
        }
        std::vector<uint8_t> basis((k+7)/8), word((n+7)/8);
        for(int i=0;i<k;i++) {
            basis[i/8]=1<<(i%8);
            code.encode(n,basis.data(),word.data());
            for(int j=0;j<period;j++)
                if((word[j/8]>>(j%8))&1) rows[j].push_back({i,0});
            basis[i/8]=0;
        }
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
    } else if(ldpc::tight(n,k)) {
        systematic();
        if(ldpc::high::algebraic(n,k)) {
            ldpc::high::BCH(n,k).data(k,[&](int i,auto bits){
                for(int j=0;j<n-k;j++) if(bits.test(j)) rows[j].push_back({i,0});
            });
            for(int j=0;j<n-k;j++) rows[j].push_back({k+j,0});
        } else {
            ldpc::high::Matrix g(n,k);
            for(int i=0;i<n;i++) g.column(i,[&](int j){rows[j].push_back({i,0});});
        }
    } else {
        bool special=n==2048 && k==1024;
        bool split=ldpc::profile_index(n,k)<0;
        auto &g=special?graphs::half_z64_graph:split?graphs::bank[4]:ldpc::matched_graph(n,k);
        ldpc::Partition parts(n,k);
        int count=split?parts.count:1;
        init(g.Z,count*g.ncol(),count*g.rows());
        for(int a=0;a<count;a++) {
            auto s=split?parts.span(k,a):ldpc::Partition::Span{0,k,k,n-k};
            int off=a*g.ncol()*z;
            graph(g,off,a*g.rows(),[&](int e){return g.edge[e].shift;});
            std::fill_n(input.begin()+off,g.K*z,-2);
            for(int i=0;i<s.length;i++) {
                int pos=off+(special?i:g.pos(i,s.length));
                info[s.first+i]=pos;
                put(pos,s.first+i);
            }
            for(int i=0;i<s.checks;i++) put(off+g.K*z+i*(g.P*z)/s.checks,s.parity+i);
        }
        if(special) for(int &i:input) if(i>=0) i=block::permute(i,n,171); // inverse of 3 mod 256
        if(!split) solve(g.K,g.P,g.H,0,g.inverse);
        if(split && parts.period<n) {
            std::vector<int> original(parts.period);
            for(int i=0;i<int(input.size());i++) if(input[i]>=0) original[input[i]]=i;
            for(int i=parts.period;i<n;i++) put(original[i%parts.period],i);
        }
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
