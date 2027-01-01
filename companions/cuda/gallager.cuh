// Q4 uses 8 ticks/nat. Compress inverse arguments in logarithmic segments.
// A finite sentinel for phi(0) must dominate all nonzero inverse bins.
#include <cooperative_groups.h>
namespace cg = cooperative_groups;
#include <cmath>
using Half = unsigned short;
static std::vector<Half> make_tables(){
    std::vector<Half> a(512);
    for(int i=0;i<256;i++){
        a[i]=i?std::lround(-4096*std::log(std::tanh(i/16.0))):65535;
        int shift=std::max(0,i/16-1);
        double x=i<32?i:((16+(i&15))+.5)*(1<<shift)-.5;
        a[i+256]=i?std::lround(-8*std::log(std::tanh(x/8192))):127;
    }
    return a;
}
#include "phi.cuh"
__global__ void expand_batch(const Byte *src,Llr *dst,int n){
    int j=4*(blockIdx.x*blockDim.x+threadIdx.x);
    if(j>=n) return;
    int stride=(n+1)/2;
    src+=blockIdx.y*stride+j/2;
    dst+=blockIdx.y*n+j;
    unsigned a=src[0], b=j+2<n?src[1]:0;
    if(!(n&3)){
        *reinterpret_cast<char4*>(dst)=make_char4(expand4(a),expand4(a>>4),expand4(b),expand4(b>>4));
    }else{
        for(int i=0;i<4 && j+i<n;i++) dst[i]=expand4((a|(b<<8))>>(4*i));
    }
}
template<bool pair> struct Layer {
    short *lo, *hi;
    int half;
    __device__ short& at(int i) const {
        if constexpr(pair) if(i>=half) return hi[i-half];
        return lo[i];
    }
    __device__ void sync() const {
#if !defined(__CUDA_ARCH__) || __CUDA_ARCH__ >= 900
        if constexpr(pair) cg::this_cluster().sync();
        else
#endif
        barrier();
    }
};
// Each lifted row has at most one edge in each variable column (wire.cpp).
// No other worker can write a posterior between its read and write here.
template<bool pair,bool six=false>
__device__ __forceinline__ void bp(Device p,const Llr *src,Byte *out,Byte *ok,bobcat_cuda_keys keys,
                                   int iters,Llr *scratch,const Half *lut,Byte *mem,bool local,int trial) {
    int rank=0;
#if !defined(__CUDA_ARCH__) || __CUDA_ARCH__ >= 900
    if constexpr(pair) rank=cg::this_cluster().block_rank();
#endif
    int f=blockIdx.x/(pair?2:1), half=pair?(p.vars+1)/2:p.vars;
    int t=threadIdx.x, lane=t+rank*blockDim.x, step=blockDim.x*(pair?2:1);
    if(trial && ok[f]) return;
    if constexpr(six) {
        auto links=reinterpret_cast<Edge*>(mem);
        for(int e=t;e<p.edges;e+=blockDim.x) links[e]=p.edge[e];
        p.edge=links;
        mem+=sizeof(Edge)*p.edges;
    }
    auto table=reinterpret_cast<Half*>(mem);
    auto post=reinterpret_cast<short*>(table+512);
    auto raw=reinterpret_cast<Byte*>(post+half);
    auto msg=local?(Llr*)(raw+p.kb):scratch+size_t(f)*p.edges*p.z;
    for(int i=t;i<512;i+=blockDim.x) table[i]=lut[i];
    Layer<pair> a{post,nullptr,half};
#if !defined(__CUDA_ARCH__) || __CUDA_ARCH__ >= 900
    if constexpr(pair) {
        auto cluster=cg::this_cluster();
        a.lo=cluster.map_shared_rank(post,0);
        a.hi=cluster.map_shared_rank(post,1);
        raw=cluster.map_shared_rank(raw,0);
    }
#endif
    src+=f*p.n;
    for(int i=t;i<half && i+rank*half<p.vars;i+=blockDim.x){
        int j=p.input[i+rank*half], q=j==-2?32767:0;
        while(j>=0){q+=max(-127,int(src[j])); j=p.next[j];}
        post[i]=p.input[i+rank*half]==-2?32767:max(-32766,min(32766,q));
    }
    for(int i=lane;i<p.edges*p.z;i+=step) msg[i]=0;
    a.sync();
    for(int pass=0;pass<iters;pass++){
        for(int row=0;row<p.rows;row++){
            int r=trial?((trial&1?p.rows-1-row:row)+(trial/2)*5)%p.rows:row;
            if constexpr(six) {
                // One thread per lifted check. Cache both the old message
                // and the extrinsic so the update never rereads the row.
                int x[6],prev[6],q[6],cost[6],sign=0;
                unsigned sum=0;
                #pragma unroll
                for(int j=0;j<6;j++) {
                    int e=6*r+j;
                    Edge link=p.edge[e];
                    x[j]=link.base+((t+link.shift)&(p.z-1));
                    prev[j]=msg[p.z*e+t];
                    q[j]=post[x[j]]-prev[j];
                    cost[j]=table[min(255,abs(q[j]))];
                    sum+=cost[j];
                    sign^=q[j];
                }
                #pragma unroll
                for(int j=0;j<6;j++) {
                    int s=sign^q[j], mag=table[256+phi_index(sum-cost[j])];
                    if(prev[j] && ((prev[j]^s)<0)) mag-=mag>>1;
                    int m=s<0?-mag:mag;
                    msg[p.z*(6*r+j)+t]=m;
                    if(q[j]+prev[j]!=32767) post[x[j]]=max(-32766,min(32766,q[j]+m));
                }
                a.sync();
                continue;
            }
            int start=p.row[r],end=p.row[r+1];
            // Four consecutive check lanes share the same edge metadata.
            // The message vector is aligned. Unaligned rotations of the
            // variable lane vector gather across the wrap explicitly.
            if(!pair && p.z>=128 && !(p.z%4) && !(p.kb%4)){
                for(int i=4*lane;i<p.z;i+=4*step){
                    unsigned sums[4]={}; int signs[4]={};
                    #pragma unroll
                    for(int round=0;round<2;round++){
                        for(int e=start;e<end;e++){
                            Edge edge=p.edge[e];
                            auto mptr=(char4*)(msg+e*p.z+i);
                            char4 m=*mptr;
                            int prev[]={m.x,m.y,m.z,m.w};
                            short2 first,second;
                            int x=index_of(edge,i,p.z);
                            if(!(x&1)){
                                first=*(short2*)(post+x);
                                second=*(short2*)(post+index_of(edge,i+2,p.z));
                            }else{
                                first=make_short2(post[x],post[index_of(edge,i+1,p.z)]);
                                second=make_short2(post[index_of(edge,i+2,p.z)],post[index_of(edge,i+3,p.z)]);
                            }
                            int v[]={first.x,first.y,second.x,second.y};
                            #pragma unroll
                            for(int j=0;j<4;j++){
                                int q=v[j]-prev[j],cost=table[min(255,abs(q))];
                                if(!round){ sums[j]+=cost; signs[j]^=q; }
                                else{
                                    int mag=table[256+phi_index(sums[j]-cost)];
                                    if(prev[j] && ((prev[j]^(signs[j]^q))<0)) mag-=mag>>1;
                                    prev[j]=(signs[j]^q)<0?-mag:mag;
                                    if(v[j]!=32767) post[index_of(edge,i+j,p.z)]=max(-32766,min(32766,q+prev[j]));
                                }
                            }
                            if(round) *mptr=make_char4(prev[0],prev[1],prev[2],prev[3]);
                        }
                    }
                }
            }else
            for(int i=lane;i<p.z;i+=step){
                unsigned sum=0; int sign=0;
                for(int e=start;e<end;e++){
                    int x=index_of(p.edge[e],i,p.z);
                    int q=a.at(x)-msg[e*p.z+i];
                    sum+=table[min(255,abs(q))];
                    sign^=q;
                }
                for(int e=start;e<end;e++){
                    int x=index_of(p.edge[e],i,p.z), y=e*p.z+i;
                    short &v=a.at(x);
                    int q=v-msg[y];
                    int mag=table[256+phi_index(sum-table[min(255,abs(q))])];
                    if(msg[y] && ((msg[y]^(sign^q))<0)) mag-=mag>>1;
                    int m=(sign^q)<0?-mag:mag;
                    msg[y]=m;
                    if(v!=32767) v=max(-32766,min(32766,q+m));
                }
            }
            a.sync();
        }
        // Both ranks see the same syndrome decision. The final barrier
        // protects lagging peer reads before the next iteration overwrites.
        int bad=0;
        if constexpr(six) {
            for(int r=0;r<p.rows;r++){
                int s=0;
                #pragma unroll
                for(int j=0;j<6;j++) {
                    Edge link=p.edge[6*r+j];
                    s^=post[link.base+((t+link.shift)&(p.z-1))];
                }
                if(s<0) { bad=-1; break; }
            }
        } else for(int j=lane;j<p.rows*p.z;j+=step){
            int r=j/p.z,s=0;
            for(int e=p.row[r];e<p.row[r+1];e++) s^=a.at(index_of(p.edge[e],j%p.z,p.z));
            bad|=s;
        }
        int fail=__syncthreads_or(bad<0);
        if constexpr(pair) {
            __shared__ int dirty;
            if(!t) dirty=fail;
            a.sync();
#if !defined(__CUDA_ARCH__) || __CUDA_ARCH__ >= 900
            fail|=*cg::this_cluster().map_shared_rank(&dirty,1-rank);
#endif
            a.sync();
        }
        if(!fail) break;
    }
    for(int j=lane;j<p.kb;j+=step){
        int b=0;
        for(int i=0;i<8 && 8*j+i<p.k;i++) b|=(a.at(p.info[8*j+i])<0)<<i;
        raw[j]=b;
    }
    a.sync();
    if constexpr(six) {
        for(int j=t;j<p.kb;j+=blockDim.x) out[f*p.kb+j]=raw[j];
    } else if(!rank) {
        __shared__ int good;
        if(!t) ok[f]=good=verify(raw,p.n,p.k,keys,f);
        __syncthreads();
        if(good) for(int j=t;j<p.kb;j+=blockDim.x) out[f*p.kb+j]=raw[j];
    }
    a.sync();
}
#define BP_ARGS Device p,const Llr *src,Byte *out,Byte *ok,bobcat_cuda_keys keys,int iters,Llr *scratch,const Half *lut,int trial
__global__ void gallager_six(BP_ARGS,bool local) {
    extern __shared__ Byte mem[];
    bp<false,true>(p,src,out,ok,keys,iters,scratch,lut,mem,local,trial);
}
__global__ void gallager(BP_ARGS,bool local) {
    extern __shared__ Byte mem[];
    bp<false>(p,src,out,ok,keys,iters,scratch,lut,mem,local,trial);
}
#if !defined(__CUDA_ARCH__) || __CUDA_ARCH__ >= 900
__global__ void __cluster_dims__(2,1,1) gallager2(BP_ARGS) {
    extern __shared__ Byte mem[];
    bp<true>(p,src,out,ok,keys,iters,scratch,lut,mem,false,trial);
}
#else
__global__ void gallager2(BP_ARGS) { __trap(); }
#endif
#undef BP_ARGS
