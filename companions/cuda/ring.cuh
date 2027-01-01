// Four wrap-around laps. Carry start state and the extra trellis-check
// syndrome on lap four. Each runner-up records its ancestry and metric cost.
// The list is restricted to the paths enumerated below, not global ML.
struct Option {
    int cost=0x3fffffff;
    unsigned path=~0u;
};
__device__ void offer(Option &a,Option &b,int cost,int end,int first=-1,int second=-1){
    Option x{cost,unsigned(end)|(unsigned(first+1)<<12)|(unsigned(second+1)<<22)};
    if(cost<a.cost){b=a;a=x;}
    else if(cost<b.cost) b=x;
}
// Block-wide argmin, ties by lower thread index. All participants return
// before the caller reuses the shared reduction buffer.
__device__ int winner(int cost,int *tmp){
    int t=threadIdx.x,l=t&31;
    int low=__reduce_min_sync(~0u,cost);
    unsigned mask=__ballot_sync(~0u,low==cost);
    if(!l){tmp[t/32]=low;tmp[32+t/32]=t+__ffs(mask)-1;}
    __syncthreads();
    int v=l<blockDim.x/32?tmp[l]:0x7fffffff;
    int best=__reduce_min_sync(~0u,v);
    int id=tmp[32+__ffs(__ballot_sync(~0u,best==v))-1];
    __syncthreads();
    return id;
}
template<int legs>
__global__ void ring(Device p,const Llr *in,Byte *out,Byte *ok,bobcat_cuda_keys keys,unsigned *trace,
                     Byte *sizes,int cut) {
    extern __shared__ Byte mem[];
    int t=threadIdx.x,f=blockIdx.x,states=1<<p.v,stride=blockDim.x;
    if(cut && ok[f]) return;
    int *prev=(int*)mem,*curr=prev+states,*obs=curr+states;
    unsigned *from=(unsigned*)(obs+p.ticks*p.m),*next=from+states;
    int *enter=(int*)(next+states);
    uint2 *history=(uint2*)trace+size_t(f)*p.ticks*states;
    const int *col=p.labels+states/2;
    for(int i=t;i<p.ticks*p.m;i+=stride) obs[i]=0;
    for(int i=t;i<states;i+=stride) prev[i]=0;
    __syncthreads();
    for(int i=t;i<p.n;i+=stride) atomicAdd(obs+p.obs[i],max(-127,int(in[f*p.n+i])));
    __syncthreads();
    for(int pass=0;pass<4;pass++) for(int i=0;i<p.ticks;i++){
        for(int dst=t;dst<states;dst+=stride){
            int a=dst>>1,b=a+states/2,label=p.labels[a]^-(dst&1);
            int score=0;
            #pragma unroll
            for(int leg=0;leg<legs;leg++){
                int q=obs[((i+cut)%p.ticks)*legs+leg];
                score+=((label>>leg)&1)?-q:q;
            }
            int x=prev[a]+score,y=prev[b]-score;
            curr[dst]=max(x,y);
            if(pass==3){
                if(!i) enter[dst]=prev[dst];
                unsigned syn=(dst&1)?unsigned(col[(i+cut)%p.ticks])<<12:0;
                unsigned lo=(i?from[a]:a)^syn,hi=(i?from[b]:b)^syn;
                next[dst]=y>x?hi:lo;
                history[i*states+dst]=make_uint2(((y>x?lo:hi)<<1)|(y>x),abs(y-x));
            }
        }
        __syncthreads();
        int *tmp=prev;prev=curr;curr=tmp;
        unsigned *old=from;from=next;next=old;
    }
    __shared__ int tmp[64],ends[32],wcost[32];
    __shared__ unsigned ranked[32];
    constexpr int inf=0x3fffffff;
    for(int i=t;i<states;i+=stride) curr[i]=-prev[i];
    __syncthreads();
    // Select promising final states without requiring their cheapest
    // predecessor chains to close. Subtract entering metrics when comparing
    // completed rings so a lap is scored exactly once.
    for(int j=0;j<32;j++){
        int best=t;
        for(int i=t+stride;i<states;i+=stride) if(curr[i]<curr[best]) best=i;
        int win=winner(curr[best],tmp);
        if(t==win){ends[j]=best;curr[best]=inf;}
        __syncthreads();
    }
    int end=ends[t%32],base=enter[end]-prev[end],s=end;
    Option a,b;
    if(t<32 && from[end]==unsigned(end)) offer(a,b,base,end);
    // Partition first deviations by tick. Retain the cheapest in each
    // partition to expand one level further, including nonclosing prefixes.
    int extra=inf,at=-1,alt=0;
    unsigned suffix=0,saved=0;
    for(int i=p.ticks-1;i>=0;i--){
        uint2 w=history[i*states+s];
        if(i%(stride/32)==t/32){
            if(((w.x>>1)^suffix)==unsigned(end)) offer(a,b,base+int(w.y),end,i);
            if(int(w.y)<extra){
                extra=w.y;at=i;alt=(s>>1)|(((w.x^1)&1)<<(p.v-1));
                saved=suffix^((s&1)?unsigned(col[(i+cut)%p.ticks])<<12:0u);
            }
        }
        if(s&1) suffix^=unsigned(col[(i+cut)%p.ticks])<<12;
        s=(s>>1)|((w.x&1)<<(p.v-1));
    }
    for(int j=at-1;j>=0;j--){
        uint2 w=history[j*states+alt];
        if(((w.x>>1)^saved)==unsigned(end)) offer(a,b,base+extra+int(w.y),end,at,j);
        if(alt&1) saved^=unsigned(col[(j+cut)%p.ticks])<<12;
        alt=(alt>>1)|((w.x&1)<<(p.v-1));
    }
    int count=0;
    for(;count<32;count++){
        int win=winner(a.cost,tmp);
        if(t==win){
            ranked[count]=a.path;wcost[count]=a.cost;
            a=b;b=Option{};
        }
        __syncthreads();
        if(wcost[count]==inf) break;
    }
    if(t>=32) return;
    if(!t) sizes[f]=count;
    Byte *raw=mem+t*p.kb;
    bool good=false;
    if(t<count){
        unsigned id=ranked[t];
        int state=id&4095,first=int(id>>12&1023)-1,second=int(id>>22)-1;
        int syn=0;
        for(int j=0;j<p.kb;j++) raw[j]=0;
        for(int i=p.ticks-1;i>=0;i--){
            int at=(i+cut)%p.ticks;
            if(at<p.k) raw[at/8]|=(state&1)<<(at&7);
            if(state&1) syn^=col[(i+cut)%p.ticks];
            int high=(history[i*states+state].x&1)^(first==i || second==i);
            state=(state>>1)|(high<<(p.v-1));
        }
        good=state==int(id&4095) && !syn && verify(raw,p.n,p.k,keys,f);
    }
    unsigned mask=__ballot_sync(~0u,good);
    __syncwarp();
    if(!t) ok[f]=mask!=0;
    if(mask) for(int i=t;i<p.kb;i+=32) out[f*p.kb+i]=mem[(__ffs(mask)-1)*p.kb+i];
}
