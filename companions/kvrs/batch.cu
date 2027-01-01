// RS(64,32), cost <= 64, so the minimal interpolant is at most
// linear in Y. One warp assigns each word on device.
#include <cuda_runtime.h>
#include "kv.hpp"
#include "mass.hpp"
#include <cstring>
#include <bobcat/bobcat_kvrs_cuda.h>

namespace bobcat_soft_rs {
using B=unsigned char;
using U=unsigned;
struct Job { uchar4 h[64]; int invalid; };
struct Answer {B ok,word[32];};
struct Tables {
    B mul[65536],power[64][64],inv[256],scale[64];
};
__device__ U prod(const Tables *t,U a,U b){return t->mul[256*a+b];}
// Compare p/(m+1) exactly as RS::assign does, including rounded double
// products and the stable row-major tie break. Low ten bits index a cell.
struct Choice {
    double p;
    int key;
    __device__ int index() const { return key & 1023; }
    __device__ int mult() const { return key >> 10; }
    __device__ void consider(Choice b) {
        double x=p*(b.mult()+1), y=b.p*(mult()+1);
        if(y>x || (y==x && b.index()<index())) *this=b;
    }
    __device__ Choice best() const {
        Choice a=*this;
        #pragma unroll
        for(int d=16;d;d/=2)
            a.consider({__shfl_xor_sync(~0u,a.p,d),__shfl_xor_sync(~0u,a.key,d)});
        return a;
    }
};

// Multiplying by 1 or 2 is exact. Higher multiplicities can round two
// unequal priorities to the same product, making the row tie break
// dependent on comparison order. Mirror the reference binary heap for
// these rare words, still entirely in shared memory on the GPU.
struct Heap {
    const double *p;
    B *m;
    F *id;
    int size=0;

    __device__ bool higher(int a,int b) const {
        double x=p[a]*(m[b]+1), y=p[b]*(m[a]+1);
        return x!=y ? x>y : a<b;
    }
    __device__ void up(int pos,int cell) {
        while(pos && higher(cell,id[(pos-1)/2])) {
            id[pos]=id[(pos-1)/2];
            pos=(pos-1)/2;
        }
        id[pos]=cell;
    }
    __device__ int pop() {
        int result=id[0], last=id[--size], pos=0;
        while(2*pos+1<size) {
            int child=2*pos+1;
            if(child+1<size && higher(id[child+1],id[child])) ++child;
            id[pos]=id[child];
            pos=child;
        }
        if(size) up(pos,last);
        return result;
    }
    __device__ void assign(const Tables *t,const F *symbols,int width,Job &job) {
        for(int j=0;j<64*width;j++) {
            m[j]=0;
            if(p[j]>0) up(size++,j);
        }
        int cost=0,at=0;
        while(cost+m[id[0]]+1<=64) {
            int j=pop();
            cost+=++m[j];
            up(size++,j);
        }
        while(at<cost) {
            int j=pop(), row=j/width;
            if(!m[j]) continue;
            U y=prod(t,symbols[j],t->inv[t->scale[row]]);
            for(int d=0;d<m[j];d++)
                for(int h=0;h<=d;h++) job.h[at++]=make_uchar4(row,y,h,d-h);
        }
        if(at<64) job.h[at].x=255;
    }
};

__global__ void assign64(const Tables *t,const F *symbols,const double *prob,int width,Job *jobs) {
    int lane=threadIdx.x, f=blockIdx.x;
    symbols+=f*64*width;
    prob+=f*64*width;
    auto &job=jobs[f];
    extern __shared__ double values[];
    B *multiplicity=reinterpret_cast<B*>(values+64*width);
    bool invalid=false;
    // Two complete rows per lane. The same owner handles every update.
    for(int i=lane;i<64;i+=32) {
        int begin=i*width;
        for(int j=begin;j<begin+width;j++) {
            double p=prob[j];
            invalid|=symbols[j]>=256 || !(p>=0 && p<=1) || p>prob[begin];
            for(int a=begin;a<j;a++) invalid|=symbols[a]==symbols[j];
            if(width<=2) values[j]=p;
            multiplicity[j]=0;
        }
        // Reuse the owning lane's shared row for wider exact sums.
        invalid|=!valid_mass(prob+begin,width,values+begin);
        if(width>2)
            for(int j=begin;j<begin+width;j++) values[j]=prob[j];
    }
    invalid=__any_sync(~0u,invalid);
    if(!lane) job.invalid=invalid;
    if(invalid) return;

    int cost=0,at=0;
    // First spend the triangular budget. Then pop only nonzero entries
    // in final priority order, expanding their Hasse derivatives.
    for(int emit=0;emit<2;emit++) {
        bool changed=true;
        Choice local{};
        while(emit ? at<cost : cost<64) {
            if(changed) {
                local={0,0};
                for(int i=lane;i<64;i+=32)
                    for(int j=i*width;j<(i+1)*width;j++) {
                        int m=multiplicity[j];
                        if(!emit || m) local.consider({values[j],j|(m<<10)});
                    }
            }
            Choice top=local.best();
            int j=top.index(), m=top.mult(), row=j/width;
            changed=(row%32)==lane;
            if(!emit) {
                if(cost+m+1>64) break;
                cost+=m+1;
                if(m>=1) {
                    // Check the new denominator against current priorities
                    // and both possible exact denominators of future cells.
                    bool tie=false;
                    for(int i=lane;i<64;i+=32)
                        for(int a=i*width;a<(i+1)*width;a++) {
                            double q=values[a]*(m+2);
                            int other=multiplicity[a]+1;
                            tie|=q==top.p || q==2*top.p ||
                                 (q==top.p*other && (other!=m+2 || values[a]!=top.p));
                        }
                    if(__any_sync(~0u,tie)) {
                        __syncwarp();
                        if(!lane) {
                            auto ids=reinterpret_cast<F*>(multiplicity+64*width);
                            Heap{values,multiplicity,ids}.assign(t,symbols,width,job);
                        }
                        return;
                    }
                }
                if(changed) multiplicity[j]=m+1;
            } else {
                if(changed) {
                    multiplicity[j]=0;
                    U y=prod(t,symbols[j],t->inv[t->scale[row]]);
                    int pos=at;
                    for(int d=0;d<m;d++)
                        for(int h=0;h<=d;h++) job.h[pos++]=make_uchar4(row,y,h,d-h);
                }
                at+=m*(m+1)/2;
            }
        }
    }
    if(!lane && at<64) job.h[at].x=255;
}

// Two Y coefficients of both Kötter basis polynomials, packed by byte.
__device__ U times4(const Tables *t,U a,U x){
    U ans=0;
    #pragma unroll
    for(int k=0;k<32;k+=8) ans|=prod(t,a,(x>>k)&255)<<k;
    return ans;
}
__global__ void batch64(const Tables *t,const Job *jobs,Answer *out){
    int lane=threadIdx.x,f=blockIdx.x;
    if(jobs[f].invalid) { if(!lane) out[f].ok=2; return; }
    U lo=lane?0:0x01000001u,hi=0;
    U rank0=0,rank1=63;
    for(int i=0;i<64;i++){
        uchar4 p=jobs[f].h[i];
        if(p.x==255) break;
        int dx=p.z,dy=p.w;
        if(dy>1) continue;
        U a=(lane&dx)==dx?t->power[p.x][lane-dx]:0;
        U b=((lane+32)&dx)==dx?t->power[p.x][lane+32-dx]:0;
        U z=__reduce_xor_sync(~0u,times4(t,a,lo)^times4(t,b,hi));
        U d0=(z>>8)&255,d1=z>>24;
        if(!dy){d0=prod(t,p.y,d0)^(z&255);d1=prod(t,p.y,d1)^((z>>16)&255);}
        if(!(d0|d1)) continue;
        bool first=d0 && (!d1 || rank0<rank1);
        U ratio=first?prod(t,d1,t->inv[d0]):prod(t,d0,t->inv[d1]);
        U x=t->power[p.x][1];
        U left=__shfl_up_sync(~0u,lo,1),right=__shfl_up_sync(~0u,hi,1);
        U carry=__shfl_sync(~0u,lo,31);
        if(!lane){left=0;right=carry;}
        auto update=[&](U v,U prev){
            U shift=prev^times4(t,x,v);
            U other=v^times4(t,ratio,first?v<<16:v>>16);
            return first?(shift&65535)|(other&0xffff0000u):(other&65535)|(shift&0xffff0000u);
        };
        lo=update(lo,left);hi=update(hi,right);
        if(first) rank0+=2;else rank1+=2;
    }
    // Degree 64 can only occur in the final update of the losing row.
    // Divide A by B in A(X)+B(X)Y from high degree down. Full residual
    // validation rejects rational functions and quotients of degree >=32.
    if(rank1<rank0){lo>>=16;hi>>=16;}
    __shared__ B a[64],b[64],q[32],data[32];
    a[lane]=lo&255;a[lane+32]=hi&255;
    b[lane]=(lo>>8)&255;b[lane+32]=(hi>>8)&255;
    int deg=__reduce_max_sync(~0u,b[lane+32]?lane+32:b[lane]?lane:-1);
    if(!lane) out[f].ok=0;
    __syncwarp();
    if(deg<0 || deg>16) return;
    U inv=t->inv[b[deg]];
    for(int j=31;j>=0;j--){
        U c=prod(t,inv,a[deg+j]);
        __syncwarp();
        if(!lane) q[j]=c;
        if(lane<=deg) a[lane+j]^=prod(t,c,b[lane]);
        __syncwarp();
    }
    if(__any_sync(~0u,a[lane]|a[lane+32])) return;
    U val=0;
    for(int i=0;i<32;i++) val^=prod(t,q[i],t->power[lane][i]);
    data[lane]=prod(t,val,t->scale[lane]);
    __syncwarp();
    if(!lane){
        U crc=~0u;
        for(int i=0;i<28;i++){
            crc^=data[i];
            for(int j=0;j<8;j++) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
        }
        U rx=0;
        for(int i=0;i<4;i++) rx|=U(data[i+28])<<(8*i);
        out[f].ok=rx==~crc;
    }
    out[f].word[lane]=data[lane];
}
static void cu(cudaError_t rc){require(rc==cudaSuccess,cudaGetErrorString(rc));}
}
#include <memory>
using namespace bobcat_soft_rs;
struct bobcat_kvrs_cuda_plan {
    F *symbols=nullptr;
    double *prob=nullptr;
    Tables *device = nullptr;
    Job *input = nullptr;
    Answer *output = nullptr;

    std::vector<Answer> answers;
    ~bobcat_kvrs_cuda_plan() {
        cudaFree(symbols);
        cudaFree(prob);
        cudaFree(output);
        cudaFree(input);
        cudaFree(device);
    }
};

int bobcat_kvrs_cuda_create(bobcat_kvrs_cuda_plan **out, int capacity) try {
    if (!out || capacity < 1 || capacity > 8192) return -1;
    auto plan = std::make_unique<bobcat_kvrs_cuda_plan>();
    RS rs{64,32};
    Tables table{};
    for (int i = 0; i < 256; ++i) {
        if (i) table.inv[i] = rs.div(1,i);
        for (int j = 0; j < 256; ++j) table.mul[256*i+j] = rs.mul(i,j);
    }
    for (int i = 0; i < 64; ++i) {
        table.scale[i] = rs.v[i];
        F x = 1;
        for (int j = 0; j < 64; ++j) {
            table.power[i][j] = x;
            x = rs.mul(x,rs.x[i]);
        }
    }
    cu(cudaMalloc(&plan->symbols,capacity*64*16*sizeof(F)));
    cu(cudaMalloc(&plan->prob,capacity*64*16*sizeof(double)));
    plan->answers.resize(capacity);
    cu(cudaMalloc(&plan->device,sizeof(table)));
    cu(cudaMemcpy(plan->device,&table,sizeof(table),cudaMemcpyHostToDevice));
    cu(cudaMalloc(&plan->input,capacity*sizeof(Job)));
    cu(cudaMalloc(&plan->output,capacity*sizeof(Answer)));
    *out = plan.release();
    return 0;
} catch (...) { return -2; }

void bobcat_kvrs_cuda_destroy(bobcat_kvrs_cuda_plan *plan) { delete plan; }

int bobcat_kvrs_cuda_decode(bobcat_kvrs_cuda_plan *plan, int batch, const F *s,
    const double *p, int width, B *messages, B *accepted) try {
    if (!plan || !s || !p || !messages || !accepted || width < 1 || width > 16 ||
        batch < 1 || batch > int(plan->answers.size())) return -1;
    size_t cells=size_t(batch)*64*width;
    cu(cudaMemcpy(plan->symbols,s,cells*sizeof(F),cudaMemcpyHostToDevice));
    cu(cudaMemcpy(plan->prob,p,cells*sizeof(double),cudaMemcpyHostToDevice));
    assign64<<<batch,32,64*width*(sizeof(double)+sizeof(B)+sizeof(F))>>>(
        plan->device,plan->symbols,plan->prob,width,plan->input);
    cu(cudaGetLastError());
    batch64<<<batch,32>>>(plan->device,plan->input,plan->output);
    cu(cudaGetLastError());
    cu(cudaMemcpy(plan->answers.data(),plan->output,sizeof(Answer)*batch,cudaMemcpyDeviceToHost));
    // Invalid input anywhere rejects the entire call before publication.
    for (int f = 0; f < batch; ++f) if (plan->answers[f].ok==2) return -1;
    for (int f = 0; f < batch; ++f) {
        accepted[f] = plan->answers[f].ok;
        if (accepted[f]) std::memcpy(messages+32*f,plan->answers[f].word,32);
    }
    return 0;
} catch (const std::invalid_argument &) { return -1; }
  catch (...) { return -2; }
