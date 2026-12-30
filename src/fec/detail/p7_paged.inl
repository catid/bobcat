namespace zt_impl {
// A row of 8-bit forward metrics occupies exactly the same space as
// eight rows of one-bit decisions. Recompute a strip of eight paired gaps
// at a time, then write the decisions into the spent snapshot space.
struct PageEvent {
    U16 win,lose,t;
    U8 diff,delta;
};
template<int V,int R,int MaxK,int Cap,int Bound=4,bool Early=false,bool Sparse=false>
struct alignas(64) Paged {
    static constexpr int S=1<<V,H=S/2,Steps=MaxK+R,T=Steps+V;
    static_assert(V>=7&&V<=14&&R>=4&&R<=8&&MaxK<=384&&Cap<65535);
    static constexpr bool Pack=Cap<(1<<(16-R));
    enum : unsigned { B=Pack?16-R:16, M=(1u<<B)-1u };
    using Link=typename LinkType<Pack>::type;
    static_assert(Bound>=0&&Bound<=R&&Bound<=8);
    static constexpr int Q=1<<Bound,Window=8,Slots=(Steps+7)/8;
    struct alignas(64) Matrix {
        Forward<V> forward;
        alignas(64) I8 delta[Window][H];
        alignas(64) U8 slack[2][S];
        alignas(64) Link link[2][S];
        alignas(64) U8 room[S];
        alignas(64) U64 forks[(S/64+7)/8*8];
        U64 extra[S/64];
        U16 remap[Cap+1];
    };
    struct alignas(64) Lower {
        U8 d[Bound?Cap+1:1][Q];
        U16 next[Cap+1];
    };
    union { Matrix m;Lower lb; };
    Paged()noexcept{}
    Observations obs;
    U8 small[Slots];
    alignas(64) U64 store[Slots*S/8];
    U8* anchor(int j)noexcept{return reinterpret_cast<U8*>(store)+j*S;}
    U8* scores(int i) noexcept {return lb.d[i];}
    const U8* scores(int i)const noexcept {return lb.d[i];}
    U64* decision(int t) noexcept {return store+t*S/64;}
    PageEvent ev[Cap+1];
    U16 path[T+1];
    struct Frame {U16 eid,syn,remain;};
    Frame stack[T+1];
    Counts stat;
    U32 root;
    U64 first[6];
    // Forward and backward tracebacks can break metric ties differently.
    // Skip the first word in scalar and batched submission alike.
    bool attempted;
    int limit,cut,radius,wanted;
    void forward(const Format& c,const I8* rx,const Limits& l)noexcept{
        use(m);
        auto& a=m.forward;
        obs.init(c,rx,l.scale);a.start(c);
        int acc=0;
        for(int t=0;t<V;++t){
            acc+=a.low;
            a.template step<0,true>(obs.weight[t],t,nullptr,c);
        }
        for(int t=V;t<c.length();++t){
            acc+=a.low;
            if(!((t-V)&7)){
                int j=(t-V)/8;
                __builtin_memcpy(anchor(j),a.metrics[t&1],S);small[j]=a.low;
            }
            a.template step<0>(obs.weight[t],t,nullptr,c);
        }
        int best=acc+a.metrics[c.length()&1][0];
        int g=guide(c.n,c.k-c.count/2,rx,(best*8+l.scale/2)/l.scale,127,l.guided);
        wanted=l.guided<=-128?l.radius:mn(l.radius,(g*l.scale+4)/8);
    }
    // One extra prefix pass, starting from the exact saved metric at j.
    void strip(const Format& c,int j,int count)noexcept{
        auto& a=m.forward;
        int lo=V+8*j;
        a.low=small[j];
        __builtin_memcpy(a.metrics[lo&1],anchor(j),S);
        for(int i=0;i<count;++i)a.template step<2>(obs.weight[lo+i],lo+i,m.delta[i],c);
    }
    bool trace(const Format& c,auto& ctx,U64* out)noexcept{
        int st=0,sy=0;
        __builtin_memset(first,0,sizeof(first));
        for(int j=(c.rows()-1)/8;j>=0;--j){
            int count=mn(8,c.rows()-8*j);
            strip(c,j,count);
            for(int k=count-1;k>=0;--k){
                int i=8*j+k;
                int a=m.forward.pattern[st>>1]^((st&1)?3:0);
                const auto& w=obs.weight[i+V];
                unsigned z=m.delta[k][st>>1]+int(w.x[a^3])<w.x[a];
                st=(st>>1)+z*H;
                sy^=z?obs.col[i]:0;
                if(i<c.k)first[i>>6]|=U64(z)<<(i&63);
            }
        }
        if(sy)return false;
        attempted=true;stat={};return ctx.verify_candidate(first,out);
    }
    inline __attribute__((always_inline)) void patch(int t,int state,int lose,int d,int spare) noexcept {
        auto in=m.link[(t+1)&1];
        U32 x=in[2*(state%H)],y=in[2*(state%H)+1]^(U32(obs.col[t])<<B);
        U16 win=U16((lose?x:y)&M),alt=U16((lose?y:x)&M);
        int j=++stat.nodes;
        int score=radius+1-spare;
        ev[j]={win,alt,U16(t|(score<<9)),U8((x^y)>>B),U8(d)};
        m.link[t&1][state]=((lose?x:y)&~M)|U32(j);
    }
#if O14A_ZEN
    template<bool Both> static inline __attribute__((always_inline))
    void zip_links(const Link* from,Link* to,U64 win,U64 upper,Link col) noexcept {
        constexpr int Z=64/sizeof(Link);
        __m512i a,b,c;
        if constexpr(Pack) {
            a=_mm512_load_si512(pick.word[0]);b=_mm512_load_si512(pick.word[1]);
            c=_mm512_set1_epi16(short(col));
        }else{
            a=_mm512_load_si512(pick.dword[0]);b=_mm512_load_si512(pick.dword[1]);
            c=_mm512_set1_epi32(I32(col));
        }
#if defined(__clang__)
        #pragma unroll
#endif
        for(int j=0;j<64;j+=Z){
            auto x=_mm512_load_si512(from+2*j);
            auto y=_mm512_load_si512(from+2*j+Z);
#if defined(__clang__)
            #pragma unroll
#endif
            for(int k=0;k<(Both?2:1);++k){
                auto select=(k?upper:win)>>j;
                if constexpr(Pack){
                    auto idx=_mm512_mask_blend_epi16(__mmask32(select),a,b);
                    auto v=_mm512_permutex2var_epi16(x,idx,y);
                    _mm512_store_si512(to+j+k*H,_mm512_xor_si512(v,_mm512_maskz_mov_epi16(__mmask32(select),c)));
                }else{
                    auto idx=_mm512_mask_blend_epi32(__mmask16(select),a,b);
                    auto v=_mm512_permutex2var_epi32(x,idx,y);
                    _mm512_store_si512(to+j+k*H,_mm512_mask_xor_epi32(v,__mmask16(select),v,c));
                }
            }
        }
    }
    inline __attribute__((always_inline)) U64 mark(U64* __restrict decisions,U8* __restrict next,int state,int index,
                                            __m512i l,__m512i r,__m512i threshold) noexcept {
        auto lesser=_mm512_min_epu8(l,r);
        U64 win=_mm512_cmpgt_epu8_mask(r,l);
        _mm512_store_si512(next+state,_mm512_max_epu8(l,r));
        _mm512_store_si512(m.room+state,lesser);
        decisions[state/64]=win;
        m.forks[index]=_mm512_cmpge_epu8_mask(lesser,threshold);
        return win;
    }
    inline void update(int t,const U64* win,int id) noexcept {
        int state=(id/2)*64+(id&1)*H;
        U64 mask=m.forks[id],choice=win[state/64];
        while(mask&&stat.nodes<limit) {
            int i=ctz64_nb(mask),j=state+i;
            patch(t,j,!((choice>>i)&1),int(m.slack[t&1][j])-m.room[j],m.room[j]);
            mask&=mask-1;
        }
    }
#elif O14A_V128
    inline __attribute__((always_inline)) void attach16(int t,int state,v128::B l,v128::B r) noexcept {
        using namespace v128;
        auto win=(v128::S)(r>l);
        unsigned mask=bits(win);
        if(t<MaxK){
            auto& d=decision(t)[state/64];
            if(!(state&63))d=0;
            d|=U64(mask)<<(state&63);
        }
        wr(m.slack[t&1]+state,max(l,r));
        Link* dst=m.link[t&1]+state;
        const Link* src=m.link[(t&1)^1]+2*(state%H);
        Link col=Link(U32(obs.col[t])<<B);
        select<0>(dst,src,win,col);select<8>(dst,src,win,col);
        if constexpr(!Pack){select<4>(dst,src,win,col);select<12>(dst,src,win,col);}
        unsigned forks=bits((v128::S)(min(l,r)>=splat(U8(cut))));
        if(forks){
            U8 delta[16],room_b[16];
            U8 *rp = room_b, *dp = delta;
#if defined(__GNUC__) || defined(__clang__)
            __asm__("" : "+r"(rp), "+r"(dp));
#endif
            wr(rp,min(l,r));
            wr(dp,max(l,r)-min(l,r));
            while(forks&&stat.nodes<limit){
                int j=ctz32_nb(static_cast<uint32_t>(forks));
                patch(t,state+j,!((mask>>j)&1),dp[j],rp[j]);
                forks&=forks-1;
            }
        }
    }
#endif
    void row(const Format& c,int t,const I8* delta) noexcept {
        c.prune_slack(m.slack[(t&1)^1],t);
        const auto w=c.pin(t-V)<0?obs.weight[t]:PairCost{};
        const auto* pattern=m.forward.pattern;
        const U8* s=m.slack[(t&1)^1];
#if O14A_ZEN
        U64* dest=t<MaxK?decision(t):m.extra;
        U8* next=m.slack[t&1];
        Link* link=m.link[t&1];
        const Link* from=m.link[(t&1)^1];
        Link col=Link(U32(obs.col[t])<<B);
        auto threshold=_mm512_set1_epi8(char(mn(cut,255)));
        auto zero=_mm512_setzero_si512();
        // The dense pass is independent of the event count. Collect candidate
        // masks in fixed order, then handle only the surviving pairs.
        if(delta){
            for(int j=0;j<H;j+=64){
                auto p=_mm512_load_si512(s+2*j),q=_mm512_load_si512(s+2*j+64);
                auto l=even(p,q),r=odd(p,q);
                auto cost=_mm512_shuffle_epi8(_mm512_set1_epi32(__builtin_bit_cast(I32,w)),_mm512_load_si512(pattern+j));
                auto dif=_mm512_sub_epi8(_mm512_set1_epi8(char(w.x[0]+w.x[3])),_mm512_add_epi8(cost,cost));
                auto g=_mm512_load_si512(delta+j);
                auto u=_mm512_adds_epi8(g,dif),v=_mm512_subs_epi8(g,dif);
                auto a=_mm512_subs_epu8(l,_mm512_max_epi8(u,zero));
                auto b=_mm512_subs_epu8(r,_mm512_max_epi8(v,zero));
                auto x=_mm512_subs_epu8(l,_mm512_sub_epi8(zero,_mm512_min_epi8(u,zero)));
                auto y=_mm512_subs_epu8(r,_mm512_sub_epi8(zero,_mm512_min_epi8(v,zero)));
                auto lo=mark(dest,next,j,j/32,x,y,threshold);
                auto hi=mark(dest,next,j+H,j/32+1,a,b,threshold);
                if constexpr(Sparse){
                    U64 nz=_mm512_cmpneq_epi8_mask(_mm512_or_si512(p,q),zero);
                    __asm__("" : "+r"(nz));
                    if(!nz)continue;
                }
                zip_links<true>(from+2*j,link+j,lo,hi,col);
            }
        }else{
            for(int j=0;j<H;j+=64){
                auto p=_mm512_load_si512(s+2*j),q=_mm512_load_si512(s+2*j+64);
                auto lo=mark(dest,next,j,j/32,even(p,q),odd(p,q),threshold);
                zip_links<false>(from+2*j,link+j,lo,0,col);
                _mm512_store_si512(next+H+j,zero);
                m.forks[j/32+1]=0;
            }
        }
        for(int i=0;i<S/64&&stat.nodes<limit;i+=8){
            unsigned mask=_mm512_cmpneq_epi64_mask(_mm512_load_si512(m.forks+i),zero);
            __asm__("" : "+r"(mask));
            if constexpr(S<512)mask&=(1u<<(S/64))-1u;
            while(mask){
                update(t,dest,i+ctz32_nb(static_cast<uint32_t>(mask)));
                mask&=mask-1;
            }
        }
#elif O14A_V128
        using namespace v128;
        for(int base=0;base<H;base+=64){
            for(int half=0;half<(delta?2:1);++half){
                for(int j=base;j<base+64;j+=16){
                    auto p=rd(s+2*j),q=rd(s+2*j+16);
                    auto l=left(p,q),r=right(p,q);
                    if(delta){
                        auto q=perm((v128::B)(D{}+__builtin_bit_cast(U32,w)),rd(pattern+j));
                        auto d=splat(U8(w.x[0]+w.x[3]))-q-q;
                        auto x=diff(rd<v128::S>(delta+j),(v128::S)(v128::B{}-d));
                        auto y=diff(rd<v128::S>(delta+j),(v128::S)d);
                        if(half){
                            l=subs(l,(v128::B)positive(x));r=subs(r,(v128::B)positive(y));
                        }else{
                            l=subs(l,v128::B{}-(v128::B)negative(x));
                            r=subs(r,v128::B{}-(v128::B)negative(y));
                        }
                    }
                    attach16(t,j+half*H,l,r);
                }
            }
        }
        if(!delta)__builtin_memset(m.slack[t&1]+H,0,H);
#else
        for(int base=0;base<H;base+=64)for(int upper=0;upper<(delta?2:1);++upper)for(int p=base;p<base+64;++p){
            int j=p+upper*H;
            int d=int(w.x[pattern[p]^3])-w.x[pattern[p]];
            int a=delta?mn(127,mx(-128,delta[p]+d)):0,b=delta?mn(127,mx(-128,delta[p]-d)):0;
            int x=mx(0,s[2*p]-mx(0,j<H?-a:a)),y=mx(0,s[2*p+1]-mx(0,j<H?-b:b));
            int win=y>x;
            if(t<MaxK){
                if(!(j&63))decision(t)[j>>6]=0;
                decision(t)[j>>6]|=U64(win)<<(j&63);
            }
            m.slack[t&1][j]=U8(mx(x,y));
            m.link[t&1][j]=m.link[(t&1)^1][2*p+win]^(U32(win?obs.col[t]:0)<<B);
            if(mn(x,y)>=cut&&stat.nodes<limit)patch(t,j,win^1,mag(x-y),mn(x,y));
        }
        if(!delta)__builtin_memset(m.slack[t&1]+H,0,H);
#endif
    }
    // The event map is disjoint from the compacted records.
    // Suppressing an expensive fork redirects its callers to its normal arc.
    void fold(int t,int fraction) noexcept {
        U16 count[128];
        zero_bytes_novec(count, sizeof(count));
        for(int i=1;i<=stat.nodes;++i)++count[ev[i].t>>9];
        int keep=limit*fraction/16,th=0;
        while(th<128&&count[th]<=keep)keep-=count[th++];
        int n=0;
        m.remap[0]=0;
        for(int i=1;i<=stat.nodes;++i){
            PageEvent e=ev[i];
            bool retain=(e.t>>9)<th;
            e.win=m.remap[e.win];e.lose=m.remap[e.lose];
            ev[n+1]=e;
            n+=retain;
            m.remap[i]=retain?U16(n):e.win;
        }
        for(auto& z:m.link[t&1])z=Link((z&~M)|m.remap[z&M]);
        stat.nodes=n;
        cut=radius+2-th;
        ++stat.skips;
    }
    void backward(const Format& c,const Limits& l) noexcept {
        int end=c.length();
        __builtin_memset(m.slack[end&1],0,S);
        __builtin_memset(m.link,0,sizeof(m.link));
        m.slack[end&1][0]=U8(wanted+1);
        stat={};limit=mn(l.max_nodes,Cap);cut=1;radius=wanted;
        ev[0]={0,0,0,0,255};
        for(int t=end-1;t>=V;--t){
            if(t==end-1||!((t+1-V)&7))strip(c,(t-V)/8,((t-V)&7)+1);
            row(c,t,m.delta[(t-V)&7]);
            // As the table fills, omit progressively more distant competitors.
            if(l.adaptive<0){
                if(stat.nodes*16>=15*limit&&stat.skips<10)fold(t,-l.adaptive);
            }else if(stat.nodes*2>=limit&&l.adaptive){
                int f=mx(1,limit-stat.nodes);
                cut=mn(254,1+l.adaptive*(__builtin_clz(unsigned(f))-__builtin_clz(unsigned(limit))));
            }
        }
        for(int t=V-1;t>=0;--t){
            __builtin_memset(decision(t)+H/64,0,H/8);
            row(c,t,nullptr);
        }
        root=m.link[0][0];
        stat.radius=mx(0,wanted+1-cut);
        use(lb);lb.next[0]=0;
        if constexpr(Bound)bounds();
        // A shortcut can skip a bounded number of losing decisions in a row.
        for(int i=1;i<=stat.nodes;++i){
            ev[i].t&=511;
            int z=ev[i].win;
            for(int j=0;j<4&&z&&ev[z].delta>=ev[i].delta;++j)z=lb.next[z];
            lb.next[i]=U16(z);
        }
    }
    // For partial CRC equal to s, the least detour penalty of a suffix
    // leaving event i. Ignoring any high check bits is admissible.
    void bounds() noexcept {
        __builtin_memset(scores(0),255,Q);
        for(int i=1;i<=stat.nodes;++i){
            auto e=ev[i];
            const U8* a=scores(e.win);
            const U8* b=scores(e.lose);
            U8* z=scores(i);
            int x=e.diff&(Q-1);
#if O14A_ZEN
            if constexpr(Bound>=6){
                auto v=_mm512_set1_epi8(char(e.delta));
                for(int j=0;j<Q;j+=64){
                    auto other=xor_permute_512(_mm512_load_si512(b+(j^(x&~63))),x&63);
                    _mm512_store_si512(z+j,_mm512_min_epu8(_mm512_load_si512(a+j),_mm512_adds_epu8(other,v)));
                }
                z[x]=mn(z[x],e.delta);
                continue;
            }
            if constexpr(Bound==5){
                auto other=xor_permute_256(_mm256_load_si256((const __m256i*)b),x&31);
                _mm256_store_si256((__m256i*)z,_mm256_min_epu8(_mm256_load_si256((const __m256i*)a),_mm256_adds_epu8(other,_mm256_set1_epi8(char(e.delta)))));
                z[x]=mn(z[x],e.delta);
                continue;
            }
            if constexpr(Bound==4){
                auto idx=_mm_xor_si128(_mm_load_si128((const __m128i*)slot.p),_mm_set1_epi8(char(x)));
                auto other=_mm_shuffle_epi8(_mm_load_si128((const __m128i*)b),idx);
                _mm_store_si128((__m128i*)z,_mm_min_epu8(_mm_load_si128((const __m128i*)a),_mm_adds_epu8(other,_mm_set1_epi8(char(e.delta)))));
                z[x]=mn(z[x],e.delta);
                continue;
            }
#elif O14A_V128
            if constexpr(Bound>=4){
                auto idx=v128::rd(slot.p)^v128::splat(x&15);
                for(int j=0;j<Q;j+=16){
                    auto alt=v128::perm(v128::rd(b+(j^(x&~15))),idx);
                    v128::wr(z+j,v128::min(v128::rd(a+j),v128::adds(alt,v128::splat(U8(e.delta)))));
                }
                z[x]=mn(z[x],e.delta);
                continue;
            }
#endif
            for(int j=0;j<Q;++j)z[j]=U8(mn(a[j],b[j^x]+e.delta));
            z[x]=mn(z[x],e.delta);
        }
    }
    bool feasible(int id,int syn,int budget) const noexcept {
        if constexpr(!Bound)return true;
        return scores(id)[syn&(Q-1)]<=budget;
    }
    bool validate(const Format& c,int depth,auto& ctx,U64* out) noexcept {
        if(ctx.checks_used>=64||!ctx.remaining())return false;
        U64 u[6];
        zero_bytes_novec(u, sizeof(u));
        int st=0,j=0;path[depth]=65535;
        for(int t=0;t<c.k;++t){
            unsigned d=test(decision(t),st);
            if(path[j]==t){d^=1;++j;}
            u[t>>6]|=U64(d)<<(t&63);
            st=((st<<1)+int(d))&(S-1);
        }
        if(attempted&&!__builtin_memcmp(first,u,sizeof(first)))return false;
        ++stat.kept;
        return ctx.verify_candidate(u,out);
    }
    U16 toggle[T];
    int batch;
    bool flush(const Format& c,auto& ctx,U64* out) noexcept {
        if(!batch)return false;
#if O14A_ZEN && defined(__GFNI__)
        alignas(64) U32 packed[(MaxK+31)/32][16];
        auto st=_mm512_setzero_si512(),s32=st;
        auto one=_mm512_set1_epi32(1),mask=_mm512_set1_epi32(S-1);
        for(int i=0;i<c.k;i+=32){
            int stop=mn(32,c.k-i);
            for(int j=0;j<stop;++j){
                auto off=_mm512_srli_epi32(st,5);
                const U64* base=decision(i+j);
                __m512i v=_mm512_setzero_si512();
                if constexpr(V==9)v=_mm512_permutexvar_epi32(off,_mm512_load_si512(base));
                else if constexpr(V>=10&&V<=13){
#if defined(__clang__)
                    #pragma unroll
#endif
                    for(int o=0;o<S/64;o+=16){
                        auto a=_mm512_load_si512(base+o);
                        auto b=_mm512_load_si512(base+o+8);
                        auto w=_mm512_permutex2var_epi32(a,off,b);
                        auto m=_mm512_cmpge_epi32_mask(off,_mm512_set1_epi32(2*o));
                        v=_mm512_mask_mov_epi32(v,m,w);
                    }
                }else v=_mm512_i32gather_epi32(off,base,4);
                auto y=_mm512_srlv_epi32(v,_mm512_and_si512(st,_mm512_set1_epi32(31)));
                auto d=_mm512_ternarylogic_epi32(y,_mm512_maskz_mov_epi32(toggle[i+j],one),one,0x28); // (A xor B) & C
                s32=_mm512_or_si512(_mm512_slli_epi32(s32,1),d);
                st=_mm512_and_si512(s32,mask);
            }
            s32=_mm512_sllv_epi32(s32,_mm512_set1_epi32(32-stop));
            auto rev=_mm512_gf2p8affine_epi64_epi8(s32,_mm512_set1_epi64(0x8040201008040201LL),0);
            _mm512_store_si512(packed[i/32],rev);
        }
        for(int b=0;b<batch&&ctx.remaining()&&ctx.checks_used<64;++b){
            U64 u[6];
            zero_bytes_novec(u, sizeof(u));
            for(int i=0;i<(c.k+31)/32;++i)u[i/2]|=U64(__builtin_bswap32(packed[i][b]))<<((i%2)*32);
            if(attempted&&!__builtin_memcmp(first,u,sizeof(first)))continue;
            ++stat.kept;
            if(ctx.verify_candidate(u,out))return true;
        }
#else
        for(int b=0;b<batch&&ctx.remaining()&&ctx.checks_used<64;++b){
            U64 u[6];
            zero_bytes_novec(u, sizeof(u));
            int st=0;
            for(int t=0;t<c.k;++t){
                unsigned d=test(decision(t),st)^((toggle[t]>>b)&1);
                u[t>>6]|=U64(d)<<(t&63);
                st=((st<<1)+int(d))&(S-1);
            }
            if(attempted&&!__builtin_memcmp(first,u,sizeof(first)))continue;
            ++stat.kept;
            if(ctx.verify_candidate(u,out))return true;
        }
#endif
        batch=0;__builtin_memset(toggle,0,sizeof(toggle));
        return false;
    }
    bool collect(const Format& c,int depth,auto& ctx,U64* out) noexcept {
        if(stat.kept==0&&batch==0)return validate(c,depth,ctx,out);
        for(int i=0;i<depth;++i)toggle[path[i]]|=U16(1u<<batch);
        ++batch;
        if(batch==16 || int(ctx.checks_used)+batch>=64 || int(ctx.checks_used)+batch>=ctx.budget)return flush(c,ctx,out);
        return false;
    }
    bool search(const Format& c,const Limits& l,auto& ctx,U64* out) noexcept {
        batch=0;__builtin_memset(toggle,0,sizeof(toggle));
        int syn=root>>B;
        ++stat.paths;
        if(!syn&&validate(c,0,ctx,out))return true;
        if(!U16(root&M))return false;
        for(int low=0;low<=wanted;low+=l.band){
            int high=mn(wanted,low+l.band-1);
            if(!feasible(root&M,syn,high))continue;
            stack[0]={U16(root&M),U16(syn),U16(high)};
            ++stat.rounds;
            int sp=0;
            while(sp>=0&&stat.steps<l.max_steps){
                auto& fr=stack[sp];
                if(!fr.eid){--sp;continue;}
                ++stat.steps;
                if(!feasible(fr.eid,fr.syn,fr.remain)){--sp;continue;}
                auto e=ev[fr.eid];
                if(fr.remain<e.delta){fr.eid=lb.next[fr.eid];continue;}
                fr.eid=e.win;
                int res=fr.remain-e.delta,s=fr.syn^e.diff;
                path[sp]=e.t;
                if(high-res>=low){
                    ++stat.paths;
                    if(!s){
                        if(collect(c,sp+1,ctx,out))return true;
                        if(!ctx.remaining()||ctx.checks_used>=64)return false;
                    }
                }
                if(e.lose&&feasible(e.lose,s,res))stack[++sp]={e.lose,U16(s),U16(res)};
            }
            if(stat.steps>=l.max_steps)break;
        }
        return flush(c,ctx,out);
    }
    bool decode(const Format& c,const I8* rx,const Limits& l,auto& ctx,U64* out) noexcept {
        if(ctx.checks_used>=64||!ctx.remaining())return false;
        forward(c,rx,l);attempted=false;
        if constexpr(Early){
            if(trace(c,ctx,out))return true;
            if(ctx.checks_used>=64||!ctx.remaining())return false;
        }
        backward(c,l);return search(c,l,ctx,out);
    }
};
}
