namespace zt_impl::multirate {
#if !defined(BOBCAT_SLIM_ZT)
// The large implementation checkpoints the prefix every 24 ticks. The
// small implementation spends additional prefix recomputation to retain
// only four checkpoints. The two use identical branch and check algebra.
struct alignas(64) Large {
    static constexpr int Cap=9800,Stripe=24,Blocks=(T+Stripe-1)/Stripe;
    struct alignas(64) Build {
        Suffix<U32,16,Cap> suffix;
        alignas(64) U8 saved[Blocks][S];
        Level saved_cost[Blocks];
        alignas(64) U8 stripe[Stripe+1][S];
        Level cost[Stripe+1];
    };
    // Layout is dead before the graph walk. Reuse those bytes for up
    // to 16 sets of deviations and their decoded words in search order.
    struct Batch {
        static constexpr int Lanes=16,Words=(K+63)/64;
        U16 change[K];
        U64 word[Lanes][Words];
        void reset(int k) noexcept {__builtin_memset(change,0,k*sizeof(U16));}
        void push(int k,const U16* path,int depth,int index) noexcept {
            for(int i=0;i<depth&&path[i]<k;++i)change[path[i]]|=U16(1u<<index);
        }
        void recover(const U64 (*choice)[S/64],int k,int mask,int count) noexcept {
            const int chunks=(k+63)/64;
            for(int j=0;j<count;++j)__builtin_memset(word[j],0,chunks*sizeof(U64));
#if O14A_ZEN
            if(count>1){
                const auto states=_mm512_set1_epi32(mask);
                const auto one=_mm512_set1_epi32(1);
                const auto low=_mm512_set1_epi32(31);
                auto state=_mm512_setzero_si512();
                for(int i=0;i<k;i+=32){
                    auto out=_mm512_setzero_si512();
                    const int n=mn(k-i,32);
                    for(int j=0;j<n;++j){
                        auto index=_mm512_srli_epi32(state,5);
                        auto shift=_mm512_and_si512(state,low);
                        auto w=_mm512_mask_i32gather_epi32(_mm512_setzero_si512(),0xffff,index,choice[i+j],4);
                        auto b=_mm512_srlv_epi32(w,shift);
                        auto d=_mm512_mask_xor_epi32(b,change[i+j],b,one);
                        auto next=_mm512_and_si512(d,one);
                        state=_mm512_and_si512(_mm512_add_epi32(_mm512_add_epi32(state,state),next),states);
                        out=_mm512_or_si512(out,_mm512_slli_epi32(next,j));
                    }
                    alignas(64) U32 words[Lanes];
                    U32 *wp = words;
#if defined(__GNUC__) || defined(__clang__)
                    __asm__("" : "+r"(wp));
#endif
                    _mm512_storeu_si512(wp,out);
                    for(int j=0;j<count;++j)word[j][i>>6]|=U64(wp[j])<<(i&63);
                }
                return;
            }
#endif
            for(int j=0;j<count;++j){
                int state=0;
                for(int i=0;i<k;++i){
                    int d=int(test(choice[i],state))^int((change[i]>>j)&1);
                    word[j][i>>6]|=U64(d)<<(i&63);
                    state=(2*state+d)&mask;
                }
            }
        }
    };
    static_assert(sizeof(Batch)<=sizeof(Layout));
    union {Layout map;Batch batch;};
    Graph<Cap> graph;
    alignas(64) U64 choice[K][S/64];
    union {Build build;Search<Cap> search;};
    Large() noexcept {}
    template<class Ops>
    void construct(const Input& in,const Limits& l) noexcept {
        const int s=in.states(),rows=in.c.rows(),last=(rows-1)/Stripe;
        auto& a=use(build);
        start(a.saved[0],s);a.saved_cost[0]={};
        for(int b=0;b<last;++b){
            auto level=a.saved_cost[b];
            const U8* prev=a.saved[b];
            for(int i=0;i<Stripe;++i){
                auto next=i==Stripe-1?a.saved[b+1]:a.stripe[i&1];
                level=advance<Ops>(in,b*Stripe+i,prev,next,level);
                prev=next;
            }
            a.saved_cost[b+1]=level;
        }
        auto& beta=a.suffix;
        beta.begin<Ops>(in,l);
        for(int b=last;b>=0;--b){
            const int p=b*Stripe,count=mn(Stripe,rows-p);
            __builtin_memcpy(a.stripe[0],a.saved[b],s);
            a.cost[0]=a.saved_cost[b];
            for(int i=0;i+1<count;++i)
                a.cost[i+1]=advance<Ops>(in,p+i,a.stripe[i],a.stripe[i+1],a.cost[i]);
            for(int i=count-1;i>=0;--i)
                beta.row<Ops>(in,p+i,a.stripe[i],a.cost[i],graph.e,p+i<in.c.k?choice[p+i]:nullptr);
        }
        graph.finish(beta);
    }
    void decode(const wire::Format& c,const I8* rx,const U64* mask,const U64* bits,
                const Limits& l,auto& judge) noexcept {
        use(map);
        map.set(c);
        Input in{c,rx,mask,bits,map,l.scale};
#if O14A_ZEN
        if(in.states()>=2*Wide::width&&c.m<=4)construct<OneNibble>(in,l);
        else
#endif
        if(in.states()>=2*Wide::width)construct<Wide>(in,l);
        else construct<Scalar>(in,l);
        const int mask_state=in.states()-1;
        auto& group=use(batch);
        int count=0;
        auto flush=[&]() noexcept {
            if(!count)return false;
            group.recover(choice,c.k,mask_state,count);
            for(int i=0;i<count;++i)
                if(judge.verify_candidate(group.word[i],nullptr)||!judge.remaining())return true;
            count=0;
            return false;
        };
        // Submit the first proposal immediately. Preserve verification
        // order for all later groups, including the final partial group.
        bool first=true;
        bool stop=use(search).walk(graph,l,[&](const U16* path,int depth){
            if(!count)group.reset(c.k);
            group.push(c.k,path,depth,count++);
            if(first||count==Batch::Lanes||count>=judge.budget-judge.checks_used){
                first=false;
                return flush();
            }
            return false;
        });
        if(!stop)flush();
    }
};
#endif // !defined(BOBCAT_SLIM_ZT)

struct alignas(64) Small {
    static constexpr int Cap=511,Depth=4,Lanes=32,Window=16,Anchors=3;
    struct alignas(64) Build {
        Suffix<U16,9,Cap> suffix;
        alignas(64) U8 alpha[2][S];
        alignas(64) U8 saved[Depth-1][S];
        struct Span {int lo,hi;Level value;};
        Span stack[Depth];
        template<class Ops>
        Level advance(const Input& in,int d,int hi) noexcept {
            const auto p=stack[d];
            if(!d)start(alpha[p.lo&1],in.states());
            else __builtin_memcpy(alpha[p.lo&1],saved[d-1],in.states());
            auto l=p.value;
            for(int t=p.lo;t<hi;++t)
                l=forward<Ops>(in,in.metric(t),alpha[t&1],alpha[(t+1)&1],l);
            return l;
        }
        template<class Ops>
        void construct(const Input& in,const Limits& l,Graph<Cap>& g) noexcept {
            suffix.begin<Ops>(in,l);
            stack[0]={0,in.c.rows(),{}};
            for(int d=0;d>=0;){
                auto& p=stack[d];
                if(p.lo+1<p.hi&&d+1<Depth){
                    int mid=p.lo+checkpoint_split(Depth-d,p.hi-p.lo);
                    auto f=advance<Ops>(in,d,mid);
                    __builtin_memcpy(saved[d],alpha[mid&1],in.states());
                    stack[d+1]={mid,p.hi,f};
                    p.hi=mid;++d;
                }else{
                    const int t=p.hi-1;
                    auto f=advance<Ops>(in,d,t);
                    suffix.row<Ops>(in,t,alpha[t&1],f,g.e,nullptr);
                    if(--p.hi==p.lo)--d;
                }
            }
            g.finish(suffix);
        }
    };
    struct alignas(64) Trace {
        U8 beta[2][S];
        U8 saved[Anchors][S];
        U64 choice[Window][S/64];
        U64 output[Lanes][(K+63)/64];
        Level cost[Anchors];
        U16 state[Lanes];
        template<class Ops>
        void recover(const Input& in,const U32* toggle,int count) noexcept {
            const int n=in.c.k,end=in.c.length(),s=in.states();
            const int blocks=(n+Window-1)/Window;
            const int span=((blocks+Anchors-1)/Anchors)*Window;
            const int groups=(n+span-1)/span;
            __builtin_memset(beta[end&1],0,s);
            __builtin_memset(state,0,sizeof state);
            __builtin_memset(output,0,count*sizeof(output[0]));
            Ignore unused;
            Level level{};
            int t=end;
            for(int g=groups-1;g>=0;--g) {
                const int hi=mn(n,(g+1)*span);
                while(t>hi){
                    --t;
                    level=backward<Ops>(in,in.metric(t),beta[(t+1)&1],beta[t&1],level,unused);
                }
                cost[g]=level;
                __builtin_memcpy(saved[g],beta[t&1],s);
            }
            for(int lo=0;lo<n;lo+=Window){
                const int b=lo/span, hi=mn(n,lo+Window),top=mn(n,(b+1)*span);
                level=cost[b]; __builtin_memcpy(beta[top&1],saved[b],s);
                for(int j=top-1;j>=hi;--j)
                    level=backward<Ops>(in,in.metric(j),beta[(j+1)&1],beta[j&1],level,unused);
                for(int j=hi-1;j>=lo;--j){
                    Mark mark{choice[j-lo]};
                    level=backward<Ops>(in,in.metric(j),beta[(j+1)&1],beta[j&1],level,mark);
                }
                for(int j=0;j<count;++j){
                    int st=state[j];
                    for(int i=lo;i<hi;++i){
                        int d=int(test(choice[i-lo],st))^int((toggle[i]>>j)&1u);
                        output[j][i>>6]|=U64(d)<<(i&63);
                        st=(st*2+d)&(s-1);
                    }
                    state[j]=U16(st);
                }
            }
        }
    };
    struct Candidates {
        U32 toggle[K];
        union {Search<Cap> search; Trace trace;};
    };
    Layout map;
    Graph<Cap> graph;
    union { Build build; Candidates candidates; };
    Small() noexcept {}
    void decode(const wire::Format& c,const I8* rx,const U64* mask,const U64* bits,
                const Limits& l,auto& judge) noexcept {
        map.set(c);
        Input in{c,rx,mask,bits,map,l.scale};
        auto& a=use(build);
        if(in.states()>=2*Wide::width)a.construct<Wide>(in,l,graph);
        else a.construct<Scalar>(in,l,graph);
        auto& p=use(candidates);
        __builtin_memset(p.toggle,0,c.k*sizeof(U32));
        int count=0,max_count=mn(Lanes,judge.budget-judge.checks_used);
        if(max_count<=0)return;
        use(p.search).walk(graph,l,[&](const U16* path,int depth){
            for(int i=0;i<depth&&path[i]<c.k;++i)p.toggle[path[i]]|=U32(1)<<count;
            return ++count>=max_count;
        });
        if(!count)return;
        auto& x=use(p.trace);
        if(in.states()>=2*Wide::width)x.recover<Wide>(in,p.toggle,count);
        else x.recover<Scalar>(in,p.toggle,count);
        for(int i=0;i<count&&judge.remaining();++i)
            if(judge.verify_candidate(x.output[i],nullptr))return;
    }
};
static_assert(sizeof(Small)<=32768);
#if !defined(BOBCAT_SLIM_ZT)
static_assert(sizeof(Large)<=524288);
#endif
} // namespace zt_impl::multirate
