// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat_cuda.h>
#include "../wire.hpp"
#include <bobcat/bobcat.h>
#include <cuda_runtime.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include "sip.cuh"

struct Device {
    int n,k,nb,kb,z,vars,edges,rows,v,ticks,m,K,P,H,extra,terms;
    int *input,*next,*info,*row,*obs,*labels,*inverse,*tx;
    Edge *edge;
    unsigned *generator;
};
using Byte=uint8_t;
using Llr=int8_t;
__device__ int index_of(Edge e,int i,int z) {
    int x=i+e.shift;
    return e.base+(x>=z?x-z:x);
}
__device__ int bit(const Byte *p,int i) { return (p[i>>3]>>(i&7))&1; }
__device__ void solve_row(Device p,Byte *x,int r,int col,Byte *out) {
    for(int i=threadIdx.x;i<p.z;i+=blockDim.x) {
        int b=0;
        for(int e=p.row[r];e<p.row[r+1];e++) {
            Edge link=p.edge[e];
            if(link.base!=col*p.z) b^=x[index_of(link,i,p.z)];
        }
        out[i]=b;
    }
    __syncthreads();
}
// The open accumulator is solved twice, with the closure column first zero,
// then determined by the precomputed inverse in the binary cyclic ring.
__global__ void encode_qc(Device p,const Byte *src,Byte *dst) {
    extern __shared__ Byte x[];
    src+=blockIdx.x*p.kb;
    dst+=blockIdx.x*p.nb;
    int t=threadIdx.x, step=blockDim.x, root=p.K+p.P, end=p.P-p.extra;
    for(int i=t;i<p.vars;i+=step) x[i]=0;
    __syncthreads();
    for(int i=t;i<p.k;i+=step) x[p.info[i]]=bit(src,i);
    __syncthreads();
    for(int i=1;i<p.H;i++) solve_row(p,x,end+i,root+i,x+(root+i)*p.z);
    for(int r=0;r<end;r++) solve_row(p,x,r,p.K+r,x+(p.K+r)*p.z);
    Byte *rhs=x+p.vars;
    solve_row(p,x,end,root,rhs);
    for(int i=t;i<p.z;i+=step) {
        int b=0;
        for(int j=0;j<p.terms;j++) b^=rhs[index_of({0,p.inverse[j]},i,p.z)];
        x[root*p.z+i]=b;
    }
    __syncthreads();
    for(int r=0;r<p.P;r++) solve_row(p,x,r+(r>=end?p.H:0),p.K+r,x+(p.K+r)*p.z);
    for(int i=t;i<p.nb;i+=step) {
        int b=0;
        #pragma unroll
        for(int j=0;j<8;j++) if(8*i+j<p.n) b|=x[p.tx[8*i+j]]<<j;
        dst[i]=b;
    }
}
__global__ void encode_matrix(Device p,const Byte *src,Byte *dst) {
    int f=blockIdx.y, w=blockIdx.x*blockDim.x+threadIdx.x, stride=(p.nb+3)/4;
    if(w>=stride) return;
    if(!p.v && !p.rows) {
        for(int i=4*w;i<4*w+4 && i<p.nb;i++) {
            int v=p.k==1?-(src[f]&1):src[f*p.kb+i];
            if(i==p.nb-1 && (p.n&7)) v&=(1<<(p.n&7))-1;
            dst[f*p.nb+i]=v;
        }
        return;
    }
    unsigned b=0;
    for(int j=0;j<p.k;j++)
        b^=p.generator[j*stride+w]&-unsigned(bit(src+f*p.kb,j));
    for(int i=0;i<4 && 4*w+i<p.nb;i++) dst[f*p.nb+4*w+i]=b>>(8*i);
}
__device__ int clip(int x) {return max(-127,min(127,x));}
// The channel never uses -128 internally. Reserve it for a shortened zero.
__device__ int known(int x) {return x==-128?127:x;}
__device__ int extrinsic(int x,int m) {return x==-128?127:clip(x-m);}
__device__ void update(Llr &x,int value) {if(x!=-128) x=clip(value);}
__device__ constexpr int expand4(unsigned x) {
    constexpr unsigned long long levels=0x34241a130d080401ull;
    int a=(levels>>(8*(x&7)))&255;
    return x&8?-a:a;
}
template<bool packed=false>
__device__ int initial(Device p,const Llr *in,int i) {
    int j=p.input[i];
    if(j<0) return j==-2?-128:0;
    int sum=0;
    do {
        if constexpr(packed) sum+=expand4(Byte(in[j>>1])>>((j&1)*4));
        else sum+=max(-127,int(in[j]));
        j=p.next[j];
    } while(j>=0);
    return clip((sum+(sum>0)-(sum<0))/2);
}
__device__ unsigned mix(unsigned x) {
    x^=x>>16; x*=0x7feb352dU; x^=x>>15; x*=0x846ca68bU;
    return x^(x>>16);
}
// Perturb weak channel priors only. Branch zero is the unmodified trajectory.
__device__ int prior(int x,int j,int branch) {
    if(!branch || !x || abs(x)>32) return x;
    unsigned h=mix(unsigned(j)^mix(branch));
    if((branch&4) && (h&255)<unsigned(1+(branch%5))) return (h&256)?80:-80;
    int amplitude=1+(branch%4);
    return clip(x+int((h>>10)%(2*amplitude+1))-amplitude);
}
struct Minima {
    int lo=128, hi=128, sign=0;
    __device__ void add(int q) {
        int a=abs(q);
        hi=min(hi,max(lo,a)); lo=min(lo,a); sign^=q;
    }
    __device__ int send(int q,int scale) const {
        int value=((abs(q)==lo?hi:lo)*scale+4)>>3;
        value=min(31,value);
        return (sign^q)<0?-value:value;
    }
};
__device__ Byte pack(Device p,const Llr *post,int byte,int stride=1) {
    int b=0;
    #pragma unroll
    for(int j=0;j<8;j++)
        if(8*byte+j<p.k) b|=(post[p.info[8*byte+j]*stride]<0)<<j;
    return b;
}
template<bool packed>
__global__ void clean_slice(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys) {
    extern __shared__ Byte raw[];
    int f=blockIdx.x;
    in+=f*(packed?(p.n+1)/2:p.n);
    for(int i=threadIdx.x;i<p.kb;i+=blockDim.x) {
        int b=0;
        for(int j=0;j<8 && 8*i+j<p.k;j++) b|=(initial<packed>(p,in,p.info[8*i+j])<0)<<j;
        raw[i]=b;
    }
    __syncthreads();
    __shared__ int good;
    if(!threadIdx.x) ok[f]=good=p.k<=40 || verify(raw,p.n,p.k,keys,f);
    __syncthreads();
    if(good) for(int i=threadIdx.x;i<p.kb;i+=blockDim.x) out[f*p.kb+i]=raw[i];
}
// For long frames, verify many candidates per warp instead of holding
// an entire block's scratch live while a single lane checks the tag.
__global__ void check_batch(Device p,const Byte *raw,Byte *ok,bobcat_cuda_keys keys,int count) {
    int f=blockIdx.x*blockDim.x+threadIdx.x;
    if(f<count) ok[f]=verify(raw+f*p.kb,p.n,p.k,keys,f);
}
__global__ void commit_batch(Device p,const Byte *raw,Byte *out,const Byte *ok) {
    int f=blockIdx.x;
    if(ok[f]) for(int j=threadIdx.x;j<p.kb;j+=blockDim.x) out[f*p.kb+j]=raw[f*p.kb+j];
}
__device__ bool any_bad(int x) {
    if(blockDim.x==32) {bool bad=__any_sync(~0u,x); __syncwarp(); return bad;}
    return __syncthreads_or(x);
}
__device__ void barrier() {
    if(blockDim.x==32) __syncwarp(); else __syncthreads();
}
// Keep six extrinsics in registers across the check update.
__device__ __forceinline__ void six(const Edge *links,Llr *post,Llr *msg,int r,int t,int z,int scale) {
    int q[6], x[6];
    Minima pair;
    #pragma unroll
    for(int j=0;j<6;j++) {
        int e=r*6+j;
        x[j]=index_of(links[e],t,z);
        q[j]=extrinsic(post[x[j]],msg[e*z+t]);
        pair.add(q[j]);
    }
    #pragma unroll
    for(int j=0;j<6;j++) {
        int m=pair.send(q[j],scale);
        msg[(r*6+j)*z+t]=m;
        update(post[x[j]],q[j]+m);
    }
}
// For the 16-lane high-rate profile each check has 71 or 72 inputs.
// Eight adjacent lanes share a check and reduce both minima together.
__device__ __forceinline__ void wide(const Edge *links,Llr *post,Llr *msg,int begin,int end,int t,int scale) {
    int i=t/8, lane=t&7;
    int q[9], x[9];
    Minima pair;
    #pragma unroll
    for(int j=0;j<9;j++) {
        int e=begin+lane+j*8;
        if(e<end) {
            x[j]=index_of(links[e],i,16);
            q[j]=clip(post[x[j]]-msg[e*16+i]);
            pair.add(q[j]);
        }
    }
    #pragma unroll
    for(int delta=4;delta;delta/=2) {
        int a=__shfl_xor_sync(~0u,pair.lo,delta);
        int b=__shfl_xor_sync(~0u,pair.hi,delta);
        pair.sign^=__shfl_xor_sync(~0u,pair.sign,delta);
        pair.hi=min(min(pair.hi,b),max(a,pair.lo));
        pair.lo=min(a,pair.lo);
    }
    #pragma unroll
    for(int j=0;j<9;j++) {
        int e=begin+lane+j*8;
        if(e<end) {
            int m=pair.send(q[j],scale);
            msg[e*16+i]=m;
            post[x[j]]=clip(q[j]+m);
        }
    }
}
template<int kind,bool packed=false>
__global__ void layered(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys,
                        int count,int iters,Llr *scratch,bool sparse,bool fast,bool deep) {
    extern __shared__ Byte mem[];
    Edge *links=p.z==1?p.edge:(Edge*)mem;
    int *start=p.z==1?p.row:(int*)(links+p.edges);
    Llr *post=p.z==1?(Llr*)mem:(Llr*)(start+p.rows+1);
    Byte *raw=(Byte*)(post+p.vars);
    int t=threadIdx.x, width=blockDim.x;
    if(p.z!=1) for(int e=t;e<p.edges;e+=width) links[e]=p.edge[e];
    if(p.z!=1) for(int r=t;r<=p.rows;r+=width) start[r]=p.row[r];
    __shared__ int good;
    barrier();
    for(int f=blockIdx.x;f<count;f+=gridDim.x) {
        if(fast && ok[f]) continue;
        int branch=deep?f:0;
        const Llr *channel=in+(deep?0:f*(packed?(p.n+1)/2:p.n));
        Llr *msg=sparse?scratch+size_t(f)*p.edges*p.z:(Llr*)(raw+p.kb);
        for(int i=t;i<p.vars;i+=width) post[i]=prior(initial<packed>(p,channel,i),i,branch);
        for(int i=t;i<p.edges*p.z;i+=width) msg[i]=0;
        barrier();
        int scale=branch?6+(branch%3):6;
        for(int pass=0;pass<iters;pass++) {
            for(int l=0;l<p.rows;l++) {
                int r=branch?(l+branch%p.rows)%p.rows:l;
                if((pass&1)^(branch&1)) r=p.rows-1-r;
                int begin=start[r], end=start[r+1];
                if constexpr(kind==6) six(links,post,msg,r,t,p.z,scale);
                else if constexpr(kind==72) wide(links,post,msg,begin,end,t,scale);
                else for(int i=t;i<p.z;i+=width) {
                    Minima pair;
                    for(int e=begin;e<end;e++) {
                        int j=index_of(links[e],i,p.z);
                        pair.add(extrinsic(post[j],msg[e*p.z+i]));
                    }
                    for(int e=begin;e<end;e++) {
                        int j=index_of(links[e],i,p.z), a=e*p.z+i;
                        int q=extrinsic(post[j],msg[a]), m=pair.send(q,scale);
                        msg[a]=clip(m); update(post[j],q+m);
                    }
                }
                barrier();
            }
            // Each row is a disjoint union of lifted checks. Test the
            // complete hard syndrome at the end of each sweep.
            int bad=0;
            if constexpr(kind==6) {
                for(int r=0;r<p.rows;r++) {
                    int s=0;
                    #pragma unroll
                    for(int j=0;j<6;j++) s^=known(post[index_of(links[6*r+j],t,p.z)]);
                    bad|=s;
                }
            } else if constexpr(kind==72) {
                for(int check=t;check<256;check+=width) {
                    int r=check/16,s=0;
                    for(int e=start[r];e<start[r+1];e++) s^=post[index_of(links[e],check&15,16)];
                    bad|=s;
                }
            } else
            for(int i=t;i<p.z;i+=width) {
                for(int r=0;r<p.rows;r++) {
                    int s=0;
                    for(int e=start[r];e<start[r+1];e++) s^=known(post[index_of(links[e],i,p.z)]);
                    bad|=s;
                    if(bad<0) break;
                }
            }
            if(!any_bad(bad<0)) break;
        }
        for(int i=t;i<p.kb;i+=width) raw[i]=pack(p,post,i);
        barrier();
        if constexpr(packed && kind==6) {
            if(p.z==128) {
                for(int i=t;i<p.kb;i+=width) out[f*p.kb+i]=raw[i];
                barrier();
                continue;
            }
        }
        if(t==0) ok[f]=good=p.k<=40 || verify(raw,p.n,p.k,keys,deep?0:f);
        barrier();
        if(good) for(int i=t;i<p.kb;i+=width) out[f*p.kb+i]=raw[i];
        barrier();
    }
}
__global__ void choose(Device p,const Byte *candidates,const Byte *flags,int count,Byte *out,Byte *ok) {
    __shared__ int winner;
    if(threadIdx.x==0) winner=count;
    __syncthreads();
    for(int i=threadIdx.x;i<count;i+=blockDim.x) if(flags[i]) atomicMin(&winner,i);
    __syncthreads();
    if(threadIdx.x==0) *ok=winner<count;
    if(winner<count) for(int i=threadIdx.x;i<p.kb;i+=blockDim.x) out[i]=candidates[winner*p.kb+i];
}
// A warp owns 32 independent frames. The hot arrays have frame as
// the fastest varying index, including under every circulant rotation.
__global__ void vertical(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys,
                         int count,int iters,Llr *scratch,Byte *candidates) {
    int f=blockIdx.x*32+threadIdx.x;
    if(f>=count) return;
    Llr *post=scratch+size_t(blockIdx.x)*32*(p.vars+p.edges*p.z)+threadIdx.x;
    Llr *msg=post+32*p.vars;
    for(int j=0;j<p.vars;j++) post[32*j]=initial(p,in+f*p.n,j);
    for(int j=0;j<p.edges*p.z;j++) msg[32*j]=0;
    for(int pass=0;pass<iters;pass++) {
        for(int l=0;l<p.rows;l++) {
            int r=(pass&1)?p.rows-1-l:l;
            for(int i=0;i<p.z;i++) {
                Minima pair;
                for(int e=p.row[r];e<p.row[r+1];e++)
                    pair.add(extrinsic(post[32*index_of(p.edge[e],i,p.z)],msg[32*(e*p.z+i)]));
                for(int e=p.row[r];e<p.row[r+1];e++) {
                    int j=32*index_of(p.edge[e],i,p.z), a=32*(e*p.z+i);
                    int q=extrinsic(post[j],msg[a]), m=pair.send(q,6);
                    msg[a]=m; update(post[j],q+m);
                }
            }
        }
        bool bad=false;
        for(int r=0;r<p.rows && !bad;r++)
            for(int i=0;i<p.z && !bad;i++) {
                int s=0;
                for(int e=p.row[r];e<p.row[r+1];e++) s^=known(post[32*index_of(p.edge[e],i,p.z)]);
                bad=s<0;
            }
        if(!bad) break;
    }
    Byte *raw=candidates+f*p.kb;
    for(int i=0;i<p.kb;i++) raw[i]=pack(p,post,i,32);
    ok[f]=p.k<=40 || verify(raw,p.n,p.k,keys,f);
    if(ok[f]) for(int i=0;i<p.kb;i++) out[f*p.kb+i]=raw[i];
}
// One warp computes 64 output states. Paired lanes fetch complementary
// predecessors. The encoder masks all have both endpoint taps set.
template<int legs>
__global__ void trellis(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys,unsigned *trace) {
    extern __shared__ Byte mem[];
    int t=threadIdx.x, f=blockIdx.x, states=1<<p.v, stride=blockDim.x;
    int *prev=(int*)mem, *curr=prev+states, *obs=curr+states;
    unsigned *history=trace+size_t(f)*p.ticks*(states/32);
    for(int i=t;i<p.ticks*p.m;i+=stride) obs[i]=0;
    for(int i=t;i<states;i+=stride) prev[i]=0;
    __syncthreads();
    for(int i=t;i<p.n;i+=stride) atomicAdd(obs+p.obs[i],max(-127,int(in[f*p.n+i])));
    __syncthreads();
    for(int pass=0;pass<2;pass++) for(int i=0;i<p.ticks;i++) {
        for(int base=(t/32)*64;base<states;base+=2*stride) {
            #pragma unroll
            for(int j=0;j<2;j++) {
                int dst=base+32*j+(t&31);
                int a=dst>>1, label=p.labels[a];
                int x=prev[a+(t&1)*(states/2)];
                int y=__shfl_xor_sync(~0u,x,1);
                int score=0;
                #pragma unroll
                for(int leg=0;leg<legs;leg++) {
                    int q=obs[i*legs+leg];
                    score+=((label>>leg)&1)?-q:q;
                }
                int lo=(t&1)?y-score:x+score;
                int hi=(t&1)?x+score:y-score;
                curr[dst]=max(lo,hi);
                if(pass) {
                    unsigned b=__ballot_sync(~0u,hi>lo);
                    if(!(t&31)) history[(i*states+dst)/32]=b;
                }
            }
        }
        __syncthreads();
        int *tmp=prev; prev=curr; curr=tmp;
    }
    // Reduce the final metric in parallel. Lower state wins ties.
    int best=t;
    for(int i=t+stride;i<states;i+=stride) if(prev[i]>prev[best]) best=i;
    curr[t]=best;
    __syncthreads();
    for(int half=stride/2;half;half/=2) {
        if(t<half) {
            int a=curr[t], b=curr[t+half];
            if(prev[b]>prev[a] || (prev[b]==prev[a] && b<a)) curr[t]=b;
        }
        __syncthreads();
    }
    if(!t) {
        int state=curr[0];
        Byte *raw=(Byte*)curr;
        for(int j=0;j<p.kb;j++) raw[j]=0;
        for(int i=p.ticks-1;i>=0;i--) {
            if(i<p.k) raw[i/8]|=(state&1)<<(i&7);
            int b=(history[(i*states+state)/32]>>(state&31))&1;
            state=(state>>1)|(b<<(p.v-1));
        }
        ok[f]=p.k<=40 || verify(raw,p.n,p.k,keys,f);
        if(ok[f]) for(int j=0;j<p.kb;j++) out[f*p.kb+j]=raw[j];
    }
}
// A high-rate punctured trellis can tie on a clean frame when starting
// with equal metrics. Reconstruct its entering state by the wire seam
// and invert the first leg, then apply the same admission gate.
__global__ void invert_ring(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys,int count) {
    int f=blockIdx.x*blockDim.x+threadIdx.x;
    // One block per 32 frames, padded launch guarded by the caller count.
    if(f>=count || ok[f]) return;
    in+=f*p.n;
    const int *seam=p.obs+p.n, *ticks=seam+p.n;
    int state=0;
    for(int i=0;i<p.n;i++) if(in[i]<0) state^=seam[i];
    __shared__ Byte stage[32][80];
    Byte *raw=stage[threadIdx.x];
    for(int j=0;j<p.kb;j++) raw[j]=0;
    for(int i=0;i<p.k;i++) {
        state=(state&((1<<p.v)-1))<<1;
        int u=(in[ticks[2*i]]<0)^(__popc(state&ticks[2*i+1])&1);
        state|=u;
        raw[i/8]|=u<<(i&7);
    }
    if(verify(raw,p.n,p.k,keys,f)) {
        for(int i=0;i<p.kb;i++) out[f*p.kb+i]=raw[i];
        ok[f]=1;
    }
}

#include "gallager.cuh"
#include "ring.cuh"
static void check(cudaError_t err) {
    if(err!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(err));
}
using Clock=std::chrono::steady_clock;
static double elapsed(Clock::time_point t) {
    return std::chrono::duration<double,std::micro>(Clock::now()-t).count();
}
struct bobcat_cuda_plan {
    Device p{};
    int capacity=0, sms=0, sh=0, threads=0;
    bool sparse=false;
    int kind=0;
    std::vector<void*> alloc;
    cudaStream_t streams[3]{};
    cudaEvent_t start[3]{}, stop[3]{};
    Byte *stage{};
    std::vector<Byte> retry;
    int wave=0;
    Byte *packed{},*input{},*output{},*status{},*tmp{},*flags{};
    Llr *scratch{};
    unsigned *trace{},*history{};
    Half *lut{};
    int phi_sh=0,ring_sh=0,last_ring=0;
    bool pair=false,local=false,six_phi=false;
    struct DrainOnError {
        bobcat_cuda_plan *plan;
        ~DrainOnError() {
            if(std::uncaught_exceptions()) for(auto s:plan->streams) cudaStreamSynchronize(s);
        }
    };
    ~bobcat_cuda_plan() {
        for(auto s:streams) if(s) cudaStreamDestroy(s);
        for(auto e:start) if(e) cudaEventDestroy(e);
        for(auto e:stop) if(e) cudaEventDestroy(e);
        if(stage) cudaFreeHost(stage);
        for(auto ptr:alloc) cudaFree(ptr);
    }
    template<class T> T *reserve(size_t count) {
        if(!count) return nullptr;
        T *d=nullptr;
        check(cudaMalloc(&d,count*sizeof(T)));
        alloc.push_back(d);
        return d;
    }
    template<class T> T *upload(const std::vector<T> &a) {
        T *d=reserve<T>(a.size());
        if(d) check(cudaMemcpy(d,a.data(),a.size()*sizeof(T),cudaMemcpyHostToDevice));
        return d;
    }
    void init(int n,int k,int cap) {
        alloc.reserve(24);
        Wire w(n,k);
        capacity=cap;
        p={n,k,(n+7)/8,(k+7)/8,w.z,int(w.input.size()),int(w.edge.size()),int(w.row.size()-1),
           w.v,w.ticks,w.m,w.K,w.P,w.H,w.extra,int(w.inverse.size()),
           upload(w.input),upload(w.next),upload(w.info),upload(w.row),upload(w.obs),
           upload(w.labels),upload(w.inverse),upload(w.tx),upload(w.edge),nullptr};
        int device, limit;
        check(cudaGetDevice(&device));
        check(cudaDeviceGetAttribute(&limit,cudaDevAttrMaxSharedMemoryPerBlockOptin,device));
        check(cudaDeviceGetAttribute(&sms,cudaDevAttrMultiProcessorCount,device));
        limit-=1024;
        for(auto &s:streams) check(cudaStreamCreateWithFlags(&s,cudaStreamNonBlocking));
        for(auto &e:start) check(cudaEventCreate(&e));
        for(auto &e:stop) check(cudaEventCreate(&e));
        check(cudaMallocHost(&stage,size_t(cap)*p.kb));
        if(k>40) retry.resize(63+bobcat_scratch_bytes(n,k,BOBCAT_EFFORT_DEEP,0));
        input=reserve<Byte>(size_t(cap)*n);
        packed=reserve<Byte>(size_t(cap)*((n+1)/2));
        output=reserve<Byte>(size_t(cap)*p.nb);
        status=reserve<Byte>(cap);
        if(p.K) {
            if(p.vars+p.z>limit) throw std::runtime_error("encoder shared memory");
            check(cudaFuncSetAttribute(encode_qc,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        } else if(p.rows || p.v) {
            int stride=(p.nb+3)/4;
            std::vector<unsigned> generator(size_t(stride)*k);
            std::vector<Byte> unit(p.kb);
            for(int i=0;i<k;i++) {
                unit[i/8]=1<<(i&7);
                if(bobcat_encode(n,k,unit.data(),(Byte*)(generator.data()+i*stride))!=BOBCAT_OK)
                    throw std::runtime_error("basis");
                unit[i/8]=0;
            }
            p.generator=upload(generator);
        }
        if(p.v) {
            ring_sh=std::max(32*p.kb,20*(1<<p.v)+4*p.ticks*p.m);
            if(ring_sh>limit) throw std::runtime_error("ring capacity");
            check(cudaFuncSetAttribute(ring<2>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
            check(cudaFuncSetAttribute(ring<3>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
            check(cudaFuncSetAttribute(ring<4>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
            check(cudaFuncSetAttribute(ring<8>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
            // Each active block needs a full lap of uint2 traceback. Limit
            // the extra memory on long trellises, independent of batch size.
            size_t per=size_t(p.ticks)*(1<<p.v)*sizeof(uint2);
            wave=std::min(cap,std::min(4*sms,std::max(128,int((1ull<<30)/per))));
            flags=reserve<Byte>(cap);
            sh=4*((2<<p.v)+p.ticks*p.m);
            trace=reserve<unsigned>(size_t(cap)*p.ticks*((1<<p.v)/32));
            return;
        }
        lut=upload(make_tables());
        pair=2*p.vars+1024+p.kb>limit || (p.vars>48000 && std::getenv("BOBCAT_CLUSTER"));
        phi_sh=2*(pair?(p.vars+1)/2:p.vars)+1024+p.kb;
        local=!pair && phi_sh+p.edges*p.z<=limit;
        if(local) phi_sh+=p.edges*p.z;
        check(cudaFuncSetAttribute(gallager,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(gallager_six,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        if(pair) {
            cudaFuncAttributes attr{};
            check(cudaFuncGetAttributes(&attr,gallager2));
            int clusters = 0;
            check(cudaDeviceGetAttribute(&clusters,cudaDevAttrClusterLaunch,device));
            if(!clusters || attr.ptxVersion < 90 || phi_sh > limit)
                throw std::runtime_error("shape requires thread block clusters");
            check(cudaFuncSetAttribute(gallager2,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        }
        int meta=p.z==1?0:8*p.edges+4*(p.rows+1);
        sh=meta+p.vars+p.kb;
        if(sh>limit) throw std::runtime_error("posteriors exceed shared memory");
        sparse=sh+p.edges*p.z>limit;
        if(!sparse) sh+=p.edges*p.z;
        check(cudaFuncSetAttribute(layered<0>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(layered<6>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(layered<72>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(layered<0,true>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(layered<6,true>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        check(cudaFuncSetAttribute(layered<72,true>,cudaFuncAttributeMaxDynamicSharedMemorySize,limit));
        threads=std::min(512,((p.z+31)/32)*32);
        if(threads==p.z && p.rows>0) {
            kind=6;
            for(int r=0;r<p.rows;r++) if(w.row[r+1]-w.row[r]!=6) kind=0;
        }
        six_phi=kind==6 && !pair && (p.z==128 || p.z==512) &&
                phi_sh+int(sizeof(Edge))*p.edges<=limit;
        if(six_phi) phi_sh+=int(sizeof(Edge))*p.edges;
        if(n==4096 && k==3840) {kind=72; threads=128;}
        tmp=reserve<Byte>(size_t(std::max(cap,2048))*p.kb);
        flags=reserve<Byte>(2048);
        scratch=reserve<Llr>(size_t(std::max((cap+31)/32*32,sparse?2048:0))*(p.vars+p.edges*p.z));
    }
    double event_us(int chunks=1) {
        // All streams have completed. The longest start-to-stop interval
        // spans the actual split launch, counting concurrent work once.
        float span=0;
        for(int i=0;i<chunks;i++) for(int j=0;j<chunks;j++) {
            float ms;
            check(cudaEventElapsedTime(&ms,start[i],stop[j]));
            span=std::max(span,ms);
        }
        return span*1000.;
    }
    void launch(int offset,int count,const Llr *src,Byte *dst,Byte *ok,bobcat_cuda_keys keys,
                bobcat_cuda_opts opts,cudaStream_t stream) {
        int method=opts.method;
        keys.frame_id+=offset;
        src+=offset*(method==11?(p.n+1)/2:p.n); dst+=offset*p.kb; ok+=offset;
        if(p.v && method>=8){
            auto kernel=p.m==2?ring<2>:p.m==3?ring<3>:p.m==4?ring<4>:ring<8>;
            if(!history) history=reserve<unsigned>(2*size_t(wave)*p.ticks*(1<<p.v));
            for(int j=0;j<count;j+=wave){
                auto id=keys;
                id.frame_id+=j;
                int cuts=std::min(p.ticks,std::max(1,opts.branches));
                for(int q=0;q<cuts;q++)
                kernel<<<std::min(count-j,wave),std::min(512,1<<(p.v-1)),ring_sh,stream>>>(
                    p,src+j*p.n,dst+j*p.kb,ok+j,id,history,flags+offset+j,q*p.ticks/cuts);
            }
            if(2*p.k>p.n) invert_ring<<<(count+31)/32,32,0,stream>>>(p,src,dst,ok,keys,count);
        } else if(p.v) {
            auto kernel=p.m==2?trellis<2>:p.m==3?trellis<3>:p.m==4?trellis<4>:trellis<8>;
            kernel<<<count,std::min(512,1<<(p.v-1)),sh,stream>>>(p,src,dst,ok,keys,
                     trace+size_t(offset)*p.ticks*((1<<p.v)/32));
            if(2*p.k>p.n) invert_ring<<<(count+31)/32,32,0,stream>>>(p,src,dst,ok,keys,count);
        } else if(method==8 || method==9){
            auto msg=scratch+size_t(offset)*p.edges*p.z;
            for(int trial=0;trial<std::max(1,opts.branches);trial++) {
                if(pair) {
                    gallager2<<<2*count,threads,phi_sh,stream>>>(p,src,dst,ok,keys,opts.iterations,msg,lut,trial);
                } else if(six_phi) {
                    Byte *raw=tmp+offset*p.kb;
                    gallager_six<<<count,threads,phi_sh,stream>>>(p,src,raw,ok,keys,opts.iterations,msg,lut,trial,local);
                    check_batch<<<(count+31)/32,32,0,stream>>>(p,raw,ok,keys,count);
                    commit_batch<<<count,128,0,stream>>>(p,raw,dst,ok);
                } else {
                    int width=(p.z>=128 && !(p.z%4) && !(p.kb%4))?std::min(threads,((p.z+127)/128)*32):threads;
                    gallager<<<count,width,phi_sh,stream>>>(p,src,dst,ok,keys,opts.iterations,msg,lut,trial,local);
                }
            }
        } else if(method==BOBCAT_CUDA_H2) {
            vertical<<<(count+31)/32,32,0,stream>>>(p,src,dst,ok,keys,count,opts.iterations,scratch,tmp);
        } else {
            bool fast=method==BOBCAT_CUDA_FAST || method==11, deep=method==BOBCAT_CUDA_DEEP;
            bool separate=method==BOBCAT_CUDA_FAST4 && kind==6 && p.z==128;
            Byte *raw=separate?tmp+offset*p.kb:dst;
            if(method==11) clean_slice<true><<<count,128,p.kb,stream>>>(p,src,raw,ok,keys);
            else if(fast) clean_slice<false><<<count,128,p.kb,stream>>>(p,src,dst,ok,keys);
            int size=deep?opts.branches:count;
            int grid=(method==BOBCAT_CUDA_H3||method==BOBCAT_CUDA_MAPPED)?std::min(size,sms*4):size;
            auto kernel=kind==6?layered<6>:kind==72?layered<72>:layered<0>;
            if(method==11) kernel=kind==6?layered<6,true>:kind==72?layered<72,true>:layered<0,true>;
            kernel<<<grid,threads,sh,stream>>>(p,src,deep?tmp:raw,deep?flags:ok,keys,size,
                      opts.iterations,scratch+size_t(offset)*p.edges*p.z,sparse,fast,deep);
            if(separate) {
                check_batch<<<(count+31)/32,32,0,stream>>>(p,raw,ok,keys,count);
                commit_batch<<<count,128,0,stream>>>(p,raw,dst,ok);
            }
            if(deep) choose<<<1,128,0,stream>>>(p,tmp,flags,size,dst,ok);
        }
        check(cudaGetLastError());
    }
};
#define ON_ERROR catch(const std::exception &e) {std::fprintf(stderr,"bobcat_cuda: %s\n",e.what());return -2;}
int bobcat_cuda_create(bobcat_cuda_plan **out,int n,int k,int capacity) try {
    if(!out || n<97 || k<1 || !bobcat_params_valid(n,k) || capacity<1 || capacity>8192) return -1;
    *out=nullptr;
    auto h=std::make_unique<bobcat_cuda_plan>();
    h->init(n,k,capacity);
    *out=h.release(); return 0;
} ON_ERROR
void bobcat_cuda_destroy(bobcat_cuda_plan *h) {delete h;}
int bobcat_cuda_encode_batch(bobcat_cuda_plan *h,int batch,const Byte *src,Byte *dst,
                             bobcat_cuda_stats *stats) try {
    if(!h || !src || !dst || batch<1 || batch>h->capacity) return -1;
    bobcat_cuda_plan::DrainOnError guard{h};
    auto &p=h->p;
    auto s=h->streams[0];
    auto t=Clock::now();
    check(cudaMemcpyAsync(h->input,src,batch*p.kb,cudaMemcpyHostToDevice,s));
    if(stats) check(cudaEventRecord(h->start[0],s));
    if(p.K) encode_qc<<<batch,h->threads,p.vars+p.z,s>>>(p,h->input,h->output);
    else encode_matrix<<<dim3((p.nb+511)/512,batch),128,0,s>>>(p,h->input,h->output);
    check(cudaGetLastError());
    if(stats) check(cudaEventRecord(h->stop[0],s));
    check(cudaMemcpyAsync(dst,h->output,batch*p.nb,cudaMemcpyDeviceToHost,s));
    check(cudaStreamSynchronize(s));
    double wall=elapsed(t);
    if(stats) *stats={h->event_us(),wall,batch,0,p.K?p.vars+p.z:0,0};
    return 0;
} ON_ERROR
struct VerifyCtx { int n; bobcat_cuda_keys keys; };
static bool host_verify(const Byte *msg,uint32_t k,void *ctx) {
    auto &v=*static_cast<VerifyCtx*>(ctx);
    return bobcat_sip40_open(v.n,k,v.keys.frame_id,v.keys.mac,v.keys.whiten,msg,nullptr)==BOBCAT_OK;
}
template<class T> static T *mapped(T *host) {
    void *device;
    check(cudaHostGetDevicePointer(&device,const_cast<void*>(static_cast<const void*>(host)),0));
    return (T*)device;
}
int bobcat_cuda_decode_batch(bobcat_cuda_plan *h,int batch,const Llr *src,Byte *dst,Byte *ok,
                             const bobcat_cuda_keys *keys,const bobcat_cuda_opts *options,
                             bobcat_cuda_stats *stats) try {
    if(!h || !src || !dst || !ok || !keys || !options || h->p.k<=40 || batch<1 || batch>h->capacity)
        return -1;
    h->last_ring=0;
    auto opts=*options;
    bobcat_cuda_plan::DrainOnError guard{h};
    auto &p=h->p;
    if(opts.method<1 || opts.method>11 || ((opts.method==8 || opts.method==9 || (opts.method==10 && p.v)) && (opts.branches<0 || opts.branches>32)) || (opts.method==11 && p.v) || (opts.method>=9 && opts.cpu_retry) || opts.iterations<1 || opts.iterations>512 ||
       (opts.method==BOBCAT_CUDA_DEEP && (batch!=1 || p.v || opts.branches<512 || opts.branches>2048)) ||
       (p.v && opts.method==BOBCAT_CUDA_H2)) return -1;
    auto t=Clock::now();
    int chunks=(opts.method==BOBCAT_CUDA_H3 || (opts.method>=9 && !p.v))?std::min(batch,3):1;
    bool managed=opts.method==BOBCAT_CUDA_MANAGED;
    if(managed) {
        const void *buffers[]={src,dst,ok};
        for(auto ptr:buffers) {
            cudaPointerAttributes a{};
            check(cudaPointerGetAttributes(&a,ptr));
            if(a.type!=cudaMemoryTypeManaged) return -1;
        }
        opts.method=BOBCAT_CUDA_MAPPED;
    }
    bool direct=opts.method==BOBCAT_CUDA_MAPPED;
    const Llr *in=managed?src:direct?mapped(src):(Llr*)h->input;
    Byte *out=managed?dst:direct?mapped(dst):h->output, *flags=managed?ok:direct?mapped(ok):h->status;
    bool mapped_out=opts.method==11;
    if(mapped_out){out=mapped(dst);in=(Llr*)h->packed;}
    // A pinned caller can receive verified frames directly. For pageable
    // destinations copy back privately and commit only accepted slots.
    if(!direct && !mapped_out) {
        cudaPointerAttributes attr{};
        check(cudaPointerGetAttributes(&attr,dst));
        if(attr.type==cudaMemoryTypeHost && attr.devicePointer) {
            out=static_cast<Byte*>(attr.devicePointer);
            mapped_out=true;
        }
    }
    for(int a=0;a<chunks;a++) {
        int first=batch*a/chunks, count=batch*(a+1)/chunks-first;
        auto s=h->streams[a];
        if(!direct) {
            if(opts.method>=9){
                int stride=(p.n+1)/2;

                // Packed input needs its own region, since some profiles have fewer edges than bits.
                auto data=h->packed+size_t(first)*stride;
                check(cudaMemcpyAsync(data,src+size_t(first)*stride,count*stride,cudaMemcpyHostToDevice,s));
                if(opts.method!=BOBCAT_CUDA_FAST4) expand_batch<<<dim3((p.n+511)/512,count),128,0,s>>>(data,(Llr*)h->input+first*p.n,p.n);
            }else check(cudaMemcpyAsync(h->input+first*p.n,src+first*p.n,count*p.n,cudaMemcpyHostToDevice,s));
        }
        if(stats) check(cudaEventRecord(h->start[a],s));
        h->launch(first,count,in,out,flags,*keys,opts,s);
        if(stats) check(cudaEventRecord(h->stop[a],s));
        if(!direct) {
            if(!mapped_out) check(cudaMemcpyAsync(h->stage+first*p.kb,out+first*p.kb,count*p.kb,cudaMemcpyDeviceToHost,s));
            check(cudaMemcpyAsync(ok+first,flags+first,count,cudaMemcpyDeviceToHost,s));
        }
    }
    for(int a=0;a<chunks;a++) check(cudaStreamSynchronize(h->streams[a]));
    if(!direct && !mapped_out) {
        for(int i=0;i<batch;i++) if(ok[i])
            std::memcpy(dst+i*p.kb,h->stage+i*p.kb,p.kb);
    }
    int calls=0;
    if(opts.cpu_retry) {
        auto opt=bobcat_decode_opts_default();
        VerifyCtx ctx{p.n,*keys};
        opt.verify_cb=host_verify; opt.verify_ctx=&ctx;
        size_t bytes=bobcat_scratch_bytes(p.n,p.k,opt.effort,0);
        auto &scratch=h->retry;
        void *aligned=(void*)((uintptr_t(scratch.data())+63)&~uintptr_t(63));
        for(int i=0;i<batch;i++) if(!ok[i]) {
            ctx.keys.frame_id=keys->frame_id+i; calls++;
            if(bobcat_decode_soft(p.n,p.k,src+i*p.n,&opt,aligned,bytes,dst+i*p.kb,nullptr)==BOBCAT_OK)
                ok[i]=2;
        }
    }
    double wall=elapsed(t);
    if(stats) {
        int accepted=0;
        for(int i=0;i<batch;i++) accepted+=ok[i]!=0;
        *stats={h->event_us(chunks),wall,accepted,calls,opts.method==BOBCAT_CUDA_H2?0:opts.method>=8 && (p.v || opts.method<10)?(p.v?h->ring_sh:h->phi_sh):h->sh,0};
    }
    if(p.v && opts.method>=8) h->last_ring=batch;
    return 0;
} ON_ERROR


// Short dimensions have no room for the 40-bit tag. Stage a GPU
// proposal privately and require an application decision before copying.
int bobcat_cuda_decode_short_batch(bobcat_cuda_plan *h,int b,const Llr *src,Byte *dst,Byte *ok,
                                  bobcat_cuda_verify_fn fn,void *ctx) try {
    if(!h || !src || !dst || !ok || !fn || b<1 || b>h->capacity || h->p.k>40) return -1;
    auto &p=h->p;
    auto s=h->streams[0];
    bobcat_cuda_plan::DrainOnError guard{h};
    check(cudaMemcpyAsync(h->input,src,b*p.n,cudaMemcpyHostToDevice,s));
    h->launch(0,b,(Llr*)h->input,h->output,h->status,{}, {1,12,0,0},s);
    check(cudaMemcpyAsync(h->stage,h->output,b*p.kb,cudaMemcpyDeviceToHost,s));
    check(cudaStreamSynchronize(s));
    for(int i=0;i<b;i++) {
        auto candidate=h->stage+i*p.kb;
        ok[i]=fn(candidate,p.k,i,ctx)>0;
        if(ok[i]) std::memcpy(dst+i*p.kb,candidate,p.kb);
    }
    return 0;
} ON_ERROR

int bobcat_cuda_ring_sizes(bobcat_cuda_plan *h,int batch,Byte *dst) try {
    if(!h || !h->p.v || !dst || batch<1 || batch>h->last_ring || !h->history) return -1;
    check(cudaMemcpy(dst,h->flags,batch,cudaMemcpyDeviceToHost));
    return 0;
} ON_ERROR
