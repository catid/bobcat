namespace zt_impl::multirate {
// Each event has two links to later ticks. The normal link costs zero.
// The alternate link adds delta and XORs the path's check by diff.
// The high six bits of when temporarily hold a retention score.
struct Event {
    U16 win,lose,when;
    U8 delta,diff;
    int tick() const noexcept {return when&1023;}
    int score() const noexcept {return when>>10;}
};
static_assert(sizeof(Event)==8);
struct Visit {
    U16 id;
    U8 syndrome,left;
};
struct Mark {
    static constexpr int kVisKind = 1;
    U64* bits;
    template<class Ops>
#if defined(__clang__)
    __attribute__((always_inline)) inline
#endif
    void put(int j,typename Ops::W z,typename Ops::W o) const noexcept {
        if(!(j&63))bits[j>>6]=0;
        bits[j>>6]|=Ops::win(z,o)<<(j&63);
    }
};
template<class Link,int Bits>
struct Collector {
    static constexpr int kVisKind = 2;
    const U8* alpha;
    Link* here;
    const Link* later;
    U64* decisions;
    Event* e;
    int &n;
    int cap,tick,half,gate,origin;
    Link column;
    U8* tmp_delta;
    U8* tmp_score;
    static constexpr unsigned mask=(1u<<Bits)-1;
#if defined(__clang__)
    __attribute__((always_inline)) inline
#else
    __attribute__((noinline))
#endif
    void record_forks(int j,const Link* p,U64 winners,U64 active) noexcept {
        while(active&&n<cap){
            const int i=ctz64_nb(active);active&=active-1;
            const bool pick1=(winners>>i)&1u;
            const unsigned a=p[2*i],b=p[2*i+1]^column;
            const unsigned normal=pick1?b:a,alt=pick1?a:b;
            const int d=int(tmp_score[i])-origin;
            const int s=(d<=0)?0:((d>=126)?63:(d>>1));
            e[++n]={U16(normal&mask),U16(alt&mask),U16(tick|(s<<10)),tmp_delta[i],U8((normal^alt)>>Bits)};
            here[j+i]=Link((normal&~mask)|unsigned(n));
        }
    }
    template<class Ops>
#if defined(__clang__)
    __attribute__((always_inline)) inline
#endif
    void put(int j,typename Ops::W z,typename Ops::W o) noexcept {
        const auto winners=Ops::win(z,o);
        if(decisions){
            if constexpr(Ops::width==64)decisions[j>>6]=winners;
            else {
                if(!(j&63))decisions[j>>6]=0;
                decisions[j>>6]|=winners<<(j&63);
            }
        }
        const Link* p=later+2*(j&(half-1));
        Ops::link(here+j,p,winners,column);
        if(gate<0||n>=cap)return;
        auto other=Ops::most(z,o);
        auto joint=Ops::add(Ops::load(alpha+j),other);
        U64 active=Ops::forks(joint,gate);
        if(!active)return;
        Ops::store(tmp_delta,Ops::minus(other,Ops::least(z,o)));
        Ops::store(tmp_score,joint);
        record_forks(j,p,winners,active);
    }
};
template<class Link,int Bits,int Cap>
struct alignas(64) Suffix {
    alignas(64) U8 beta[2][S];
    alignas(64) Link paths[2][S];
    alignas(64) U8 tmp_delta[64];
    alignas(64) U8 tmp_score[64];
    U16 remap[Cap+1];
    Level cost;
    int optimum,n,cap,limit,folds;
    template<class Ops>
    void begin(const Input& in,const Limits& l) noexcept {
        const int end=in.c.length(),rows=in.c.rows(),s=in.states();
        __builtin_memset(beta[end&1],0,s);
        __builtin_memset(paths[rows&1],0,s*sizeof(Link));
        cost={};n=folds=0;cap=mn(Cap,l.max_nodes);limit=l.radius;
        Ignore unused;
        for(int t=end-1;t>=rows;--t)
            cost=backward<Ops>(in,in.metric(t),beta[(t+1)&1],beta[t&1],cost,unused);
    }
    // Reclaim the highest-cost alternatives. Each reference points to a
    // smaller event number, so the remap is complete before it is used.
    void compact(Event* e,int t,int states) noexcept {
        int hist[64];
        zero_bytes_novec(hist, sizeof(hist));
        for(int i=1;i<=n;++i)++hist[e[i].score()];
        int left=cap/2,threshold=0;
        while(threshold<64&&hist[threshold]<=left)left-=hist[threshold++];
        int write=0;
        remap[0]=0;
        for(int i=1;i<=n;++i){
            Event a=e[i];a.win=remap[a.win];a.lose=remap[a.lose];
            // Until this iteration finishes, write+1 <= i. A discarded
            // row may be overwritten. A surviving row keeps its order.
            const bool keep=a.score()<threshold;
            e[write+1]=a;
            write+=int(keep);
            remap[i]=keep?U16(write):a.win;
        }
        constexpr unsigned mask=(1u<<Bits)-1;
        for(int i=0;i<states;++i){
            const unsigned p=paths[t&1][i];
            paths[t&1][i]=Link((p&~mask)|remap[p&mask]);
        }
        n=write;limit=mn(limit,2*threshold-1);++folds;
    }
    template<class Ops>
    void row(const Input& in,int t,const U8* a,Level prefix,Event* e,U64* bits) noexcept {
        const int s=in.states();
        const auto m=in.metric(t);
        if(t+1==in.c.rows()){
            const int next=(t+1)&1;
            Ignore unused;
            Level l=backward<Ops>(in,m,beta[next],beta[t&1],cost,unused);
            int best=512;
            for(int j=0;j<s;++j)best=mn(best,int(a[j])+beta[t&1][j]);
            optimum=best+prefix.offset+l.offset;
        }
        int base=optimum-prefix.offset-cost.offset-cost.least;
        // 254 is the saturation value. Never create a fork out of a
        // saturated metric, a pinned input or an unreachable prefix.
        int gate=(m.pin<0&&limit>=0)?mn(253,base+limit):-1;
        Collector<Link,Bits> emit{a,paths[t&1],paths[(t+1)&1],bits,e,n,
            cap,t,s/2,gate,base,Link(unsigned(in.map.at[t].col)<<Bits),tmp_delta,tmp_score};
        cost=backward<Ops>(in,m,beta[(t+1)&1],beta[t&1],cost,emit);
        if(n*16>=15*cap && folds<9 && t>0)compact(e,t,s);
    }
};
template<int Cap>
struct Graph {
    Event e[Cap+1];
    int n,root,syndrome;
    template<class Link,int Bits>
    void finish(const Suffix<Link,Bits,Cap>& b) noexcept {
        n=b.n;
        root=b.paths[0][0]&((1u<<Bits)-1);
        syndrome=b.paths[0][0]>>Bits;
    }
};
template<int Cap>
struct alignas(64) Search {
    alignas(64) U8 lower[Cap+1][16];
    U16 skip[Cap+1];
    Visit stack[T+1];
    U16 path[T+1];
    // Min-plus recurrence on a four-bit projection of the full check.
    // A completion here must include at least one more deviation.
    void prepare(const Graph<Cap>& g) noexcept {
        __builtin_memset(lower[0],255,16);skip[0]=0;
        for(int i=1;i<=g.n;++i){
            auto a=g.e[i];
            int x=a.diff&15;
            const U8 *l=lower[a.win],*r=lower[a.lose];
            auto v=lower[i];
#if O14A_ZEN
            auto ix=_mm_xor_si128(_mm_load_si128((const __m128i*)slot.p),_mm_set1_epi8(char(x)));
            auto u=_mm_shuffle_epi8(_mm_load_si128((const __m128i*)r),ix);
            _mm_store_si128((__m128i*)v,_mm_min_epu8(_mm_load_si128((const __m128i*)l),
                _mm_adds_epu8(u,_mm_set1_epi8(char(a.delta)))));
#elif O14A_V128
            auto ix=v128::rd(slot.p)^v128::splat(U8(x));
            auto u=v128::perm(v128::rd(r),ix);
            v128::wr(v,v128::min(v128::rd(l),v128::adds(u,v128::splat(a.delta))));
#else
            for(int j=0;j<16;++j)v[j]=U8(mn(l[j],r[j^x]+a.delta));
#endif
            v[x]=U8(mn(v[x],a.delta));
            int z=a.win;
            for(int j=0;j<4&&z&&g.e[z].delta>=a.delta;++j)z=skip[z];
            skip[i]=U16(z);
        }
    }
    template<class Emit> bool walk(const Graph<Cap>& g,const Limits& l,Emit emit) noexcept {
        if(!g.syndrome&&emit(path,0))return true;
        if(!g.root)return false;
        prepare(g);
        int visits=0;
        for(int lo=0;lo<=l.radius;lo+=l.band){
            int hi=mn(l.radius,lo+l.band-1);
            if(lower[g.root][g.syndrome&15]>hi)continue;
            int top=0;
            stack[0]={U16(g.root),U8(g.syndrome),U8(hi)};
            while(top>=0){
                auto& f=stack[top];
                if(!f.id||lower[f.id][f.syndrome&15]>f.left){--top;continue;}
                if(++visits>l.max_steps)return false;
                auto a=g.e[f.id];
                if(f.left<a.delta){f.id=skip[f.id];continue;}
                f.id=a.win;path[top]=U16(a.tick());
                int rem=f.left-a.delta,s=f.syndrome^a.diff;
                if(!s && hi-rem>=lo && emit(path,top+1))return true;
                if(a.lose && lower[a.lose][s&15]<=rem)
                    stack[++top]={a.lose,U8(s),U8(rem)};
            }
        }
        return false;
    }
};
} // namespace zt_impl::multirate
