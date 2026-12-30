namespace zt_impl {
// A short first search and a full search share one verification context.
// A rejected message need never be submitted to that context a second time.
struct WaveSeen {
    U64 w[16][4];
    int n;
    bool has(const U64* u)const noexcept{
        for(int i=0;i<n;++i)if(u[0]==w[i][0]&&!__builtin_memcmp(w[i],u,32))return true;
        return false;
    }
    void add(const U64* u)noexcept{copy_u64_n_novec(w[n++],u,4);}
};
// A list of near-survivors on a terminated trellis. A normal transition
// runs toward time zero. Each new deviation follows its survivor until a
// cached prefix is met. Cache misses spend a fixed pool of node credits.
// Each cached prefix also records its check, and one word of input history.
template<int V,int R,int Cap,int MaxK=384,int Cache=8192,int Form=V,int Look=8, int Faster=2,int Ways=4,int History=1,int Table=0,int Period=4,int NodeCost=0>
struct alignas(64) WavePrefix {
    static constexpr int S=1<<V,H=S/2,T=MaxK+R;
    static_assert(Form==V||Form==V-1);
    static_assert((Cache&(Cache-1))==0&&R<=8&&V<=12);
    static_assert(Cap<65535&&Cap>(MaxK+R+7)/8);
    Observations obs;
    Forward<V> a;
    WaveSeen seen[1];
    int max_first;
    int score;
    alignas(64) I8 diff[(T+7)/8*8][4];
    // A full word of path decisions for every state at a strip boundary.
    // Bits from low to high correspond to the most recent, second most
    // recent, ... competing predecessors.
    // The second pass needs a larger bank. Reuse its high bytes for
    // survivor histories during the prefix. They expire before resume.
    static constexpr int Tracks=Faster?(T+7)/8+1:1;
    static constexpr int Bank=T*H+Tracks*S;
    static inline U8* history_row(I8* bank,int row) noexcept {
        return reinterpret_cast<U8*>(bank+T*H+row*S);
    }
    Gen code;
    static_assert(V>=8 && V<=11 && Form==V-1);
#if BOBCAT_FEC_TU_ISA == 4
    __attribute__((noinline))
#endif
    void save(I8* delta,[[maybe_unused]] const PairCost& w,int i)noexcept{
        auto prev=history_row(delta,(i&1)?(T+7)/8:i/8);
        auto next=history_row(delta,(i&1)?i/8:(T+7)/8);
#if O14A_ZEN
        auto costs=_mm512_set1_epi32(__builtin_bit_cast(I32,w));
        auto tot=_mm512_set1_epi8(char(w.x[0]+w.x[3]));
        for(int j=0;j<H;j+=64){
            auto x=_mm512_load_si512(prev+j),y=_mm512_load_si512(prev+H+j);
            auto q=_mm512_shuffle_epi8(costs,_mm512_load_si512(a.pattern+j));
            auto z=_mm512_sub_epi8(tot,q);
            auto g=_mm512_load_si512(delta+i*H+j);
            auto m0=_mm512_cmplt_epi8_mask(g,_mm512_sub_epi8(q,z));
            auto m1=_mm512_cmplt_epi8_mask(g,_mm512_sub_epi8(z,q));
            x=_mm512_add_epi8(x,x);
            y=_mm512_sub_epi8(_mm512_add_epi8(y,y),_mm512_set1_epi8(-1));
            auto p=_mm512_mask_blend_epi8(m0,x,y),r=_mm512_mask_blend_epi8(m1,x,y);
            _mm512_store_si512(next+2*j,ziplo(p,r));
            _mm512_store_si512(next+2*j+64,ziphi(p,r));
        }
#elif O14A_V128
        using namespace v128;
        const auto costs = (B)(D{} + __builtin_bit_cast(U32, w));
        const auto tot   = splat(U8(w.x[0] + w.x[3]));
        const auto one   = splat(1);
        for (int j = 0; j < H; j += 16) {
            const auto x  = rd(prev + j);
            const auto y  = rd(prev + H + j);
            const auto q  = perm(costs, rd(a.pattern + j));
            const auto z  = tot - q;
            const auto g  = rd<v128::S>(delta + i * H + j);
            const auto s0 = (B)(g < ((v128::S)q - (v128::S)z));
            const auto s1 = (B)(g < ((v128::S)z - (v128::S)q));
            const auto x2 = x + x;
            const auto y2 = y + y + one;
            const auto p0 = (x2 & ~s0) | (y2 & s0);
            const auto p1 = (x2 & ~s1) | (y2 & s1);
            wr(next + 2 * j, v128::low(p0, p1));
            wr(next + 2 * j + 16, v128::high(p0, p1));
        }
#else
        for(int j=0;j<S;j++){
            int b=edge(delta,i,j)<0;
            next[j]=U8(2*prev[j/2+b*H]+b);
        }
#endif
    }
    inline U64 penalty(I8* delta,int block,unsigned hist)const noexcept{
#if O14A_ZEN
        if constexpr(Faster>=1){
            auto levels=_mm256_setr_epi32(7,6,5,4,3,2,1,0);
            auto st=_mm256_srlv_epi32(_mm256_set1_epi32(I32(hist)),levels);
            auto idx=_mm256_and_si256(_mm256_srli_epi32(st,1),_mm256_set1_epi32(H-1));
            auto off=_mm256_setr_epi32(0,H,2*H,3*H,4*H,5*H,6*H,7*H);
            auto coord=_mm256_add_epi32(idx,off);
            auto raw=_mm256_i32gather_epi32((const int*)(delta+8*block*H),_mm256_and_si256(coord,_mm256_set1_epi32(-4)),1);
            auto shift=_mm256_slli_epi32(_mm256_andnot_si256(coord,_mm256_set1_epi32(3)),3);
            auto both=_mm256_set1_epi32(1);
            auto par32=[&](__m256i q) noexcept -> __m256i {
                q=_mm256_xor_si256(q,_mm256_srli_epi32(q,16));
                q=_mm256_xor_si256(q,_mm256_srli_epi32(q,8));
                q=_mm256_xor_si256(q,_mm256_srli_epi32(q,4));
                q=_mm256_and_si256(q,_mm256_set1_epi32(15));
                return _mm256_and_si256(_mm256_srlv_epi32(_mm256_set1_epi32(0x6996),q),both);
            };
            auto a=par32(_mm256_and_si256(st,_mm256_set1_epi32(code.a&(S-1))));
            auto b=par32(_mm256_and_si256(st,_mm256_set1_epi32(code.b&(S-1))));
            auto p=_mm256_add_epi32(_mm256_and_si256(a,both),_mm256_slli_epi32(_mm256_and_si256(b,both),1));
            auto lut=_mm256_load_si256((const __m256i*)(diff+block*8));
            auto sh=_mm256_slli_epi32(_mm256_sub_epi32(_mm256_set1_epi32(3),p),3);
            auto v=_mm256_srai_epi32(_mm256_sllv_epi32(raw,shift),24);
            auto k=_mm256_srai_epi32(_mm256_sllv_epi32(lut,sh),24);
            auto z=_mm256_abs_epi32(_mm256_add_epi32(v,k));
            return U64(_mm_cvtsi128_si64(_mm256_cvtepi32_epi8(_mm256_min_epu32(z,_mm256_set1_epi32(127)))));
        }
#endif
        U64 cost=0;
#if defined(__clang__)
        #pragma unroll
#endif
        for(int j=0;j<8;++j){
            int s=(hist>>(7-j))&(S-1);
            cost|=U64(mn(127,mag(edge(delta,block*8+j,s))))<<(8*j);
        }
        return cost;
    }
    static constexpr int Words=(T+7)/8;
    U32 memo[Cache];
    static_assert(History>=0&&History<=2&&MaxK==256);
    // Choices with no new deviation along the survivor.
    U64 phrase[History==1?Cap+1:1];
    U16 earlier[History==1?Cap+1:1];
    alignas(32) U64 prefix[History==2?Cap+1:1][4];


    U8 checklut[Words][2][16];
    struct Word {
        U64 cost;
        U32 history;
        U16 next;
        U8 syn,bits;
    } data[Cap+1];
    static_assert(Cap<8191 && (Ways==2||Ways==4||Ways==8));
    U16 alt[Cap+1][Ways];
    // An entry has 13 bits of destination and three of bit position.
    // When a slot is reused the earlier deviation has already returned.
    // Every child is strictly earlier in time.
    int fetch(int id,int bit)const noexcept{
        unsigned e=alt[id][bit&(Ways-1)];
        if constexpr(Ways==8)return e;
        return (e>>13)==unsigned(bit) && e!=65535?int(e&8191):65535;
    }
    void write(int id,int bit,int child)noexcept{
        alt[id][bit&(Ways-1)]=U16(child+((Ways==8?0:bit)<<13));
    }
    // Jump to the first word containing a deviation costing at most the
    // rounded-up remaining allowance. The final byte test is exact.
    static_assert(Look==0||Look==8||Look==16);
    struct Group {
        U16 target[Look?Look:1];
    };
    Group jump[Look?Cap+1:1];
    static inline constexpr unsigned threshold(int i)noexcept{
        constexpr unsigned few[8]={0,1,3,5,8,12,17,26};
        constexpr unsigned many[16]={0,1,2,3,4,5,6,7,8,9,10,12,14,17,22,30};
        return Look==8?few[i]:many[i];
    }
    struct Rank {
        U8 rank[128];
        U16 level[Look?Look:1];
        consteval Rank():rank{},level{}{
            for(int i=0;i<Look;++i)level[i]=threshold(i);
            for(int k=0;k<128;++k){
                int j=0;while(j<Look&&k>level[j])++j;
                rank[k]=U8(j);
            }
        }
    };
    static inline constexpr Rank ix{};
    inline int move(int id,int remain)const noexcept{
        if constexpr(Look){
            int col=ix.rank[remain];
            if(col<Look)return jump[id].target[col];
        }
        return id;
    }
    inline void summarize(int j,int child,U64 cost)noexcept{
        if constexpr(Look){
#if O14A_ZEN
            auto bytes=_mm_cvtepu8_epi16(_mm_cvtsi64_si128(cost));
            auto low=_mm_minpos_epu16(bytes);
            if constexpr(Look==8){
                auto x=_mm_broadcastw_epi16(low);
                auto lvl=_mm_loadu_si128((const __m128i*)ix.level);
                auto cmp=_mm_cmpeq_epi16(_mm_min_epu16(x,lvl),x);
                auto a=_mm_loadu_si128((const __m128i*)&jump[child]);
                _mm_storeu_si128((__m128i*)&jump[j],_mm_blendv_epi8(a,_mm_set1_epi16(short(j)),cmp));
            }else{
                auto x=_mm256_broadcastw_epi16(low);
                auto m=_mm256_cmple_epu16_mask(x,_mm256_loadu_si256((const __m256i*)ix.level));
                auto a=_mm256_loadu_si256((const __m256i*)&jump[child]);
                _mm256_storeu_si256((__m256i*)&jump[j],_mm256_mask_set1_epi16(a,m,short(j)));
            }
#else
            int least=127;
            for(int i=0;i<8;++i)least=mn(least,U8(cost>>(8*i)));
            for(int i=0;i<Look;++i)jump[j].target[i]=least<=ix.level[i]?U16(j):jump[child].target[i];
#endif
        }
    }
    struct Step {U16 id;U8 syn,remain;U32 mask;};
    Step stack[T+1];
    struct Deviation {U16 id,child,time;};
    Deviation path[T+1];
    Counts stat;
    int limit,wanted,root;
    static_assert(V>=8&&V<=12&&Cap<16384);
    static constexpr int tick(U32 hist) noexcept{return int(hist>>20);}
    static constexpr U8 reverse(unsigned x)noexcept{
        x=((x&0x55u)<<1)|((x&0xaau)>>1);
        x=((x&0x33u)<<2)|((x&0xccu)>>2);
        return U8((x<<4)|(x>>4));
    }
    inline int checkword(int j,int bits)const noexcept {
        return checklut[j][0][bits&15]^checklut[j][1][bits>>4];
    }
#if O14A_ZEN
    template<int Phase> inline __attribute__((always_inline)) void together(I8* delta,const PairCost& w,int t,int fixed,int past)noexcept{
        const U8* src=a.metrics[t&1];
        U8* dst=a.metrics[(t&1)^1];
        int i=t-V;
        auto hist=history_row(delta,(i&1)?(T+7)/8:i/8);
        auto next=history_row(delta,(i&1)?i/8:(T+7)/8);
        auto base=_mm512_set1_epi8(char((Phase&1)?a.low:0));
        auto costs=_mm512_set1_epi32(__builtin_bit_cast(I32,w));
        auto tot=_mm512_set1_epi8(char(w.x[0]+w.x[3]));
        auto bias=_mm512_set1_epi8(-128),best=_mm512_set1_epi8(-1);
        const bool start=(i&7)==0;
        auto nozero=_mm512_set1_epi8(char(-(fixed==1))),noone=_mm512_set1_epi8(char(-(fixed==0)));
        auto nox=_mm512_set1_epi8(char(-(past==1))),noy=_mm512_set1_epi8(char(-(past==0)));
        for(int j=0;j<H;j+=64){
            auto x=_mm512_subs_epu8(_mm512_load_si512(src+j),base);
            auto y=_mm512_subs_epu8(_mm512_load_si512(src+H+j),base);
            x=_mm512_or_si512(x,nox);y=_mm512_or_si512(y,noy);
            auto q=_mm512_shuffle_epi8(costs,_mm512_load_si512(a.pattern+j));
            auto z=_mm512_sub_epi8(tot,q);
            auto g=_mm512_subs_epi8(_mm512_xor_si512(y,bias),_mm512_xor_si512(x,bias));
            if(past>=0)g=_mm512_set1_epi8(char(past?-127:127));
            _mm512_store_si512(delta+i*H+j,g);
            auto p0=_mm512_min_epu8(_mm512_adds_epu8(x,q),_mm512_adds_epu8(y,z));
            auto p1=_mm512_min_epu8(_mm512_adds_epu8(x,z),_mm512_adds_epu8(y,q));
            p0=_mm512_or_si512(p0,nozero);p1=_mm512_or_si512(p1,noone);
            if constexpr(Phase&2)best=_mm512_min_epu8(best,_mm512_min_epu8(p0,p1));
            _mm512_store_si512(dst+2*j,ziplo(p0,p1));
            _mm512_store_si512(dst+2*j+64,ziphi(p0,p1));
            auto m0=_mm512_cmplt_epi8_mask(g,_mm512_sub_epi8(q,z));
            auto m1=_mm512_cmplt_epi8_mask(g,_mm512_sub_epi8(z,q));
            auto a0=_mm512_setzero_si512(),a1=_mm512_set1_epi8(1);
            if(!start){
                auto l=_mm512_load_si512(hist+j),r=_mm512_load_si512(hist+H+j);
                a0=_mm512_add_epi8(l,l);
                a1=_mm512_add_epi8(_mm512_add_epi8(r,r),a1);
            }
            auto h0=_mm512_mask_blend_epi8(m0,a0,a1),h1=_mm512_mask_blend_epi8(m1,a0,a1);
            _mm512_store_si512(next+2*j,ziplo(h0,h1));
            _mm512_store_si512(next+2*j+64,ziphi(h0,h1));
        }
        if constexpr(Phase&2)a.low=minbyte(best);
    }
#endif
    // The branch table repeats every 64 entries, apart from an XOR
    // determined by the high bits of the state.
    BOBCAT_FEC_SCALAR_FN void start(const Format& c) noexcept {
        auto bits=[&](int j){return U8(__builtin_parity((2*j)&c.g.a)+2*__builtin_parity((2*j)&c.g.b));};
        for(int j=0;j<64;++j){
            a.pattern[j]=bits(j);
#if defined(__GNUC__) || defined(__clang__)
            __asm__ volatile("" : : "r"(a.pattern) : "memory");
#endif
        }
        for(int i=64;i<H;i+=64){
            U8 high=bits(i);
            for(int j=0;j<64;++j)a.pattern[i+j]=a.pattern[j]^high;
        }
        __builtin_memset(a.metrics[0],255,S);a.metrics[0][0]=0;a.low=0;
    }
    template<int Phase> inline __attribute__((always_inline)) void tick_row(I8* delta,const Format& c,int t)noexcept{
        auto& w=obs.weight[t];
        const int fixed=c.pin(t),past=c.pin(t-V);
        for(int g=0;g<4;++g)diff[t-V][g]=past<0?I8(int(w.x[g^3])-w.x[g]):0;
#if O14A_ZEN
        together<Phase>(delta,w,t,fixed,past);
#else
        U8 low=(Phase&1)?a.low:0;
        Forward<V>::template transition<2>(w,a.pattern,a.metrics[t&1],a.metrics[(t&1)^1],low,delta+(t-V)*H,fixed,past);
        if constexpr(Phase&2)a.low=low;
        save(delta,w,t-V);
#endif
    }
    void forward(I8* delta,const Format& c,const I8* rx,const Limits& l)noexcept{
        static_assert(Period==1||Period==2||Period==4||Period==8);
        obs.init(c,rx,l.scale);start(c);code=c.g;
#if !O14A_ZEN
        __builtin_memset(history_row(delta,0),0,(Tracks-1)*S);
#endif
        for(int j=0;j<(c.rows()+7)/8;++j)for(int side=0;side<2;++side){
            // Nibbles are the 16 subset sums of four consecutive columns.
            // The extra column in the last nibble belongs to the zero tail.
            auto p=checklut[j][side];
            int i=j*8+side*4;
            U8 a0=U8(obs.col[i]),a1=U8(obs.col[i+1]);
            U8 a2=U8(obs.col[i+2]),a3=U8(obs.col[i+3]);
            p[0]=0;p[1]=a0;p[2]=a1;p[3]=a0^a1;
            for(int k=0;k<4;++k){
                p[k+4]=p[k]^a2;
#if defined(__GNUC__) || defined(__clang__)
                __asm__ volatile("" : : "r"(p) : "memory");
#endif
            }
            for(int k=0;k<8;++k){
                p[k+8]=p[k]^a3;
#if defined(__GNUC__) || defined(__clang__)
                __asm__ volatile("" : : "r"(p) : "memory");
#endif
            }
        }
        int acc=0;
        for(int t=0;t<V;++t){
            acc+=a.low;
            a.template step<0,true>(obs.weight[t],t,nullptr,c);
        }
        int t=V;
        if constexpr(Period>1){
            for(;t+Period<=c.length();t+=Period){
                acc+=a.low;
                tick_row<1>(delta,c,t);
                for(int i=1;i<Period-1;++i)tick_row<0>(delta,c,t+i);
                tick_row<2>(delta,c,t+Period-1);
            }
        }
        for(;t<c.length();++t){
            acc+=a.low;tick_row<3>(delta,c,t);
        }
        int best=score=acc+a.metrics[c.length()&1][0];
        wanted=l.guided<=-128?l.radius:mn(l.radius,(guide(c.n,c.k-c.count/2,rx,(best*8+l.scale/2)/l.scale,127,l.guided)*l.scale+4)/8);
    }
    inline int edge(I8* delta,int i,int s)const noexcept{
        if constexpr(Form==V)return delta[i*S+(s>>1)+(s&1)*H];
        else{
            int p=a.pattern[s>>1]^((s&1)?3:0);
            return int(delta[i*H+(s>>1)])+diff[i][p];
        }
    }
    // Eight consecutive predecessor steps share one cache key. At most
    // eight byte penalties and one 20-bit shift-register history are stored.
    // Only full words use the cache. Since the multiplier is odd and the
    // number of time groups is below Cache, an exact state tag suffices.
    inline int take(I8* delta,int t,int& s)const noexcept{
        int d=edge(delta,t,s);
        s=(s>>1)+(d<0)*H;
        return mn(127,mag(d));
    }
    inline __attribute__((always_inline)) int follow(I8* __restrict__ delta,int i,int s)noexcept{
        int begin=stat.nodes,stop=begin,child=0;
        while(i>=0){
            int block=i/8,n=(i&7)+1;
            if(n==8){
                int h=(block*173+s)&(Cache-1);
                if constexpr(Table==1)h=(block*293+s*1619)&(Cache-1);
                U32 q=memo[h];
                if(U16(q)==s+1){child=int(q>>16);break;}

                memo[h]=U32(stop+1)<<16|U32(s+1);
            }
            if(stop==limit){stat.nodes=stop;return -1;}
            int before=s;
            U64 cost=0;
            if(Faster&&n==8){
                unsigned hist=unsigned(s)|(unsigned(history_row(delta,block)[s])<<V);
                cost=penalty(delta,block,hist);
                s=hist>>8;
            }else if(n==8){
#if defined(__clang__)
                #pragma unroll
#endif
                for(int k=7;k>=0;--k){
                    int d=take(delta,8*block+k,s);
                    cost|=U64(d)<<(8*k);
                }
            }else{
                cost=0x7f7f7f7f7f7f7f7full<<(8*n);
                for(int k=n-1;k>=0;--k)cost|=U64(take(delta,8*block+k,s))<<(8*k);
            }
            U32 history=U32(before|(s<<n));
            U8 bits=U8(reverse(history>>V)>>(8-n));
            int j=++stop;
            data[j]={cost,history|(U32(i)<<20),0,U8(checkword(block,bits)),bits};
            __builtin_memset(alt[j],255,sizeof(alt[j]));
            i=block*8-1;
        }
        stat.nodes=stop;
        for(int j=stop;j>begin;--j){
            auto& n=data[j];
            summarize(j,child,n.cost);
            n.next=U16(child);n.syn^=data[child].syn;
            int block=tick(n.history)>>3;
            if constexpr(History==1){
                int d=(block&7)*8;
                phrase[j]=(d?phrase[child]:0)|(U64(n.bits)<<d);
                earlier[j]=U16(d?earlier[child]:child);
            }
            if constexpr(History==2){
                __builtin_memcpy(prefix[j],prefix[child],32);
                if(block<32)reinterpret_cast<U8*>(prefix[j])[block]=n.bits;
            }
            child=j;
        }
        return child;
    }
    inline bool check(const Format& c,int depth,auto& ctx,U64* pay)noexcept{
        U64 u[6];
        zero_bytes_novec(u, sizeof(u));
        if constexpr(History==1){
            int id=root,k=0;
            while(id){
                int group=tick(data[id].history)>>6;
                U64 x=phrase[id];
                int next=earlier[id];
                while(k<depth&&path[k].time>=group*64){
                    auto p=path[k++];
                    int shift=int(p.time)&63;
                    x=(x&(~U64(0)<<shift))^bit(shift);
                    if(shift){x|=phrase[p.child];next=earlier[p.child];}
                    else next=p.child;
                }
                u[group]=x;
                id=next;
            }
        }else if constexpr(History==2){
            __builtin_memcpy(u,prefix[root],32);
            for(int j=0;j<depth;++j){
                auto p=path[j];if(p.time>=256){__builtin_memcpy(u,prefix[p.child],32);continue;}
                int group=p.time>>6;
                auto lo=prefix[p.child];
                if(group>=1)u[0]=lo[0];
                if(group>=2)u[1]=lo[1];
                if(group>=3)u[2]=lo[2];
                u[group]=((u[group]&(~U64(0)<<(p.time&63)))^bit(p.time))|lo[group];
            }
        }else{
            auto b=reinterpret_cast<U8*>(u);
            int id=root,k=0;
            while(id){
                auto n=data[id];
                int j=tick(n.history)>>3,bits=n.bits;
                if(k<depth&&path[k].id==id){
                    int pos=path[k++].time&7;
                    bits=(bits&(255<<pos))^(1<<pos);
                    id=fetch(id,pos);
                }else id=n.next;
                if(j<48)b[j]|=U8(bits);
            }
        }
        u[(c.k-1)/64]&=low(c.k);
        for(int j=(c.k+63)/64;j<6;++j)u[j]=0;
        if(seen->has(u))return false;
        seen->add(u);
        ++stat.kept;return ctx.verify_candidate(u,pay);
    }
    inline U32 ready(int id,int remain)const noexcept{
        U64 cap=0x0101010101010101ull*U64(128+remain);
        U64 flags=(cap-data[id].cost)&0x8080808080808080ull;
        return unsigned((flags*0x0002040810204081ull)>>56);
    }
    bool decode(I8* delta,const Format& c,const I8* rx,const Limits& l,auto& ctx,U64* pay)noexcept{
        if(!ctx.remaining()||ctx.checks_used>=64||seen->n>=max_first)return false;
        forward(delta,c,rx,l);wanted=mn(wanted,126);
        __builtin_memset(memo,0,sizeof(memo));data[0]={};jump[0]={};
        phrase[0]=0;earlier[0]=0;
        if constexpr(History==2)__builtin_memset(prefix,0,32);
        stat={};limit=mn(Cap,l.max_nodes);
        root=follow(delta,c.rows()-1,0);
        if(root<=0)return false;
        int syn=data[root].syn;++stat.paths;
        if(!syn){
            if(check(c,0,ctx,pay))return true;
            if(!ctx.remaining()||ctx.checks_used>=64||seen->n>=max_first)return false;
        }
        for(int low=0;low<=wanted;low+=l.band){
            int high=mn(wanted,low+l.band-1);
            stat.radius=high;++stat.rounds;
            int sp=0;
            int start=move(root,high);if(!start)continue;
            stack[0]={U16(start),U8(syn),U8(high),ready(start,high)};
            // Each visit charges one credit. Charge NodeCost additional
            // credits per cached word when deciding to start the next visit.
            while(sp>=0&&stat.steps+NodeCost*stat.nodes<l.max_steps){
                auto& fr=stack[sp];int id=fr.id;
                ++stat.steps;
                auto n=data[id];
                if(!fr.mask){
                    int z=move(n.next,fr.remain);
                    if(!z){--sp;continue;}
                    fr.id=U16(z);fr.mask=ready(z,fr.remain);
                    continue;
                }
                int pos=31-__builtin_clz(fr.mask);
                fr.mask^=1u<<pos;
                int t=tick(n.history),group=t/8;
                int child=fetch(id,pos);
                if(child==65535){
                    int s=int(n.history>>((t&7)+1-pos))&(S-1);
                    child=follow(delta,group*8+pos-1,s^H);
                    if(child<0)return false;
                    write(id,pos,child);
                }
                int res=fr.remain-int((n.cost>>(pos*8))&255);
                int highbits=(int(n.bits)&(255<<pos))^(1<<pos);
                int s=fr.syn^n.syn^data[child].syn^checkword(group,highbits);
                path[sp]={U16(id),U16(child),U16((t&~7)+pos)};
                if(high-res>=low){
                    ++stat.paths;
                    if(!s){
                        if(check(c,sp+1,ctx,pay))return true;
                        if(!ctx.remaining()||ctx.checks_used>=64||seen->n>=max_first)return false;
                    }
                }
                child=move(child,res);
                if(child)stack[++sp]={U16(child),U8(s),U8(res),ready(child,res)};
            }
            if(stat.steps+NodeCost*stat.nodes>=l.max_steps)break;
        }
        return false;
    }
};
// Each pair of competing predecessors shares a signed metric difference.
// Restore both branch slacks from the difference and the observed symbols.
// The backward pass overwrites consumed rows with survivor bits. The same
// bank then holds the suffix costs used in the bounded cyclic-check search.
template<int V,int R,int MaxK,int Cap,int Bound=0,int Phase=1>
struct alignas(64) WaveDense {
    static constexpr int S=1<<V,H=S/2,Steps=MaxK+R,T=Steps+V;
    static_assert(V>=7&&V<=14&&R>=4&&R<=16&&MaxK<=384&&Cap<65535);
    static constexpr bool Pack=R<=8 && Cap<(1<<(16-R));
    enum : unsigned { B=Pack?16-R:16, M=(1u<<B)-1u };
    using Link=typename LinkType<Pack>::type;
    static_assert(Bound>=0&&Bound<=R&&Bound<=10);
    static constexpr int Q=1<<Bound;
    static constexpr int Tail=MaxK*S/8;
    static constexpr int Bank=((mx(Steps*H,(Bound?(Cap+1)*Q:0)+Tail)+63)/64)*64;
    struct alignas(64) Matrix {
        Forward<V> forward;
        alignas(64) U8 slack[2][S];
        alignas(64) Link link[2][S];
    } m;
    Observations obs;
    WaveSeen seen[1];
    I8* gap(U64* store,int i) noexcept {return reinterpret_cast<I8*>(store)+i*H;}
    U8* scores(U64* store,int i) noexcept {return reinterpret_cast<U8*>(store)+i*Q;}
    const U8* scores(U64* store,int i)const noexcept {return reinterpret_cast<const U8*>(store)+i*Q;}
    U64* decision(U64* store,int t) noexcept {return store+(Bank-Tail)/8+t*S/64;}
    Event ev[Cap+1];
    U16 remap[Cap+1];
    alignas(64) U8 room[S];
    alignas(64) U64 forks[(S/64+7)/8*8];
    U64 extra[S/64];
    U16 path[T+1];
    struct Frame {U16 eid,syn,remain;};
    Frame stack[T+1];
    Counts stat;
    U32 root;
    int limit,cut,radius,wanted;
    inline __attribute__((always_inline)) void patch(int t,int state,int lose,int d,int room) noexcept {
        auto in=m.link[(t+1)&1];
        U32 x=in[2*(state%H)],y=in[2*(state%H)+1]^(U32(obs.col[t])<<B);
        U16 win=U16((lose?x:y)&M),alt=U16((lose?y:x)&M);
        int j=++stat.nodes;
        int score=radius+1-room;
        ev[j]={win,alt,win,U16((x^y)>>B),U16(t|(score<<9)),U16(d)};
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
        _mm512_store_si512(room+state,lesser);
        decisions[state/64]=win;
        forks[index]=_mm512_cmpge_epu8_mask(lesser,threshold);
        return win;
    }
    inline void update(int t,const U64* win,int id) noexcept {
        int state=(id/2)*64+(id&1)*H;
        U64 mask=forks[id],choice=win[state/64];
        while(mask&&stat.nodes<limit) {
            int i=ctz64_nb(mask),j=state+i;
            patch(t,j,!((choice>>i)&1),int(m.slack[t&1][j])-room[j],room[j]);
            mask&=mask-1;
        }
    }
#elif O14A_V128
    inline __attribute__((always_inline)) void attach16(U64* store,int t,int state,v128::B l,v128::B r) noexcept {
        using namespace v128;
        auto win=(v128::S)(r>l);
        unsigned mask=bits(win);
        if(t<MaxK){
            auto& d=decision(store,t)[state/64];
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
    void row(U64* store,const Format& c,int t,const I8* delta) noexcept {
        c.prune_slack(m.slack[(t&1)^1],t);
        const auto w=c.pin(t-V)<0?obs.weight[t]:PairCost{};
        const auto* pattern=m.forward.pattern;
        const U8* s=m.slack[(t&1)^1];
#if O14A_ZEN
        U64* dest=t<MaxK?decision(store,t):extra;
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
                if constexpr(Phase>=1){
                    U64 nz=_mm512_cmpneq_epi8_mask(_mm512_or_si512(p,q),zero);
                    __asm__("" : "+r"(nz));
                    if(!nz){
                        _mm512_store_si512(next+j,zero);_mm512_store_si512(next+j+H,zero);
                        dest[j/64]=dest[(j+H)/64]=forks[j/32]=forks[j/32+1]=0;
                        continue;
                    }
                }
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

                zip_links<true>(from+2*j,link+j,lo,hi,col);
            }
        }else{
            for(int j=0;j<H;j+=64){
                auto p=_mm512_load_si512(s+2*j),q=_mm512_load_si512(s+2*j+64);
                auto lo=mark(dest,next,j,j/32,even(p,q),odd(p,q),threshold);
                zip_links<false>(from+2*j,link+j,lo,0,col);
                _mm512_store_si512(next+H+j,zero);
                forks[j/32+1]=0;
            }
        }
        for(int i=0;i<S/64&&stat.nodes<limit;i+=8){
            unsigned mask=_mm512_cmpneq_epi64_mask(_mm512_load_si512(forks+i),zero);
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
                    attach16(store,t,j+half*H,l,r);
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
                if(!(j&63))decision(store,t)[j>>6]=0;
                decision(store,t)[j>>6]|=U64(win)<<(j&63);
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
        remap[0]=0;
        for(int i=1;i<=stat.nodes;++i){
            Event e=ev[i];
            bool retain=(e.t>>9)<th;
            e.win=remap[e.win];e.lose=remap[e.lose];
            ev[n+1]=e;
            n+=retain;
            remap[i]=retain?U16(n):e.win;
        }
        for(auto& z:m.link[t&1])z=Link((z&~M)|remap[z&M]);
        stat.nodes=n;
        cut=radius+2-th;
        ++stat.skips;
    }
    void backward(U64* store,const Format& c,const Limits& l) noexcept {
        int end=c.length();
        __builtin_memset(m.slack[end&1],0,S);
        __builtin_memset(m.link,0,sizeof(m.link));
        m.slack[end&1][0]=U8(wanted+1);
        stat={};limit=mn(l.max_nodes,Cap);cut=1;radius=wanted;
        ev[0]={0,0,0,0,0,65535};
        for(int t=end-1;t>=V;--t){
            row(store,c,t,gap(store,t-V));
            // As the table fills, omit progressively more distant competitors.
            if(l.adaptive<0){
                if(stat.nodes*16>=15*limit&&stat.skips<10)fold(t,-l.adaptive);
            }else if(stat.nodes*2>=limit&&l.adaptive){
                int f=mx(1,limit-stat.nodes);
                cut=mn(254,1+l.adaptive*(__builtin_clz(unsigned(f))-__builtin_clz(unsigned(limit))));
            }
        }
        for(int t=V-1;t>=0;--t){
            __builtin_memset(decision(store,t)+H/64,0,H/8);
            row(store,c,t,nullptr);
        }
        root=m.link[0][0];
        stat.radius=mx(0,wanted+1-cut);
        if constexpr(Bound)bounds(store);
        // A shortcut can skip a bounded number of losing decisions in a row.
        for(int i=1;i<=stat.nodes;++i){
            ev[i].t&=511;
            int z=ev[i].win;
            for(int j=0;j<4&&z&&ev[z].delta>=ev[i].delta;++j)z=ev[z].next;
            ev[i].next=U16(z);
        }
    }
    // For partial CRC equal to s, the least detour penalty of a suffix
    // leaving event i. Ignoring any high check bits is admissible.
    void bounds(U64* store) noexcept {
        __builtin_memset(scores(store,0),255,Q);
        for(int i=1;i<=stat.nodes;++i){
            auto e=ev[i];
            const U8* a=scores(store,e.win);
            const U8* b=scores(store,e.lose);
            U8* z=scores(store,i);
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
    bool feasible(U64* store,int id,int syn,int budget) const noexcept {
        if constexpr(!Bound)return true;
        return scores(store,id)[syn&(Q-1)]<=budget;
    }
    bool validate(U64* store,const Format& c,int depth,auto& ctx,U64* out) noexcept {
        if(ctx.checks_used>=64||!ctx.remaining())return false;
        U64 u[6];
        zero_bytes_novec(u, sizeof(u));
        int st=0,j=0;path[depth]=65535;
        for(int t=0;t<c.k;++t){
            unsigned d=test(decision(store,t),st);
            if(path[j]==t){d^=1;++j;}
            u[t>>6]|=U64(d)<<(t&63);
            st=((st<<1)+int(d))&(S-1);
        }
        if(seen->has(u))return false;
        ++stat.kept;
        return ctx.verify_candidate(u,out);
    }
    U16 toggle[T];
    int batch;
    bool flush(U64* store,const Format& c,auto& ctx,U64* out) noexcept {
        if(!batch)return false;
#if O14A_ZEN && defined(__GFNI__)
        alignas(64) U32 packed[(MaxK+31)/32][16];
        auto st=_mm512_setzero_si512(),s32=st;
        auto one=_mm512_set1_epi32(1),mask=_mm512_set1_epi32(S-1);
        for(int i=0;i<c.k;i+=32){
            int stop=mn(32,c.k-i);
            for(int j=0;j<stop;++j){
                auto off=_mm512_srli_epi32(st,5);
                const U64* base=decision(store,i+j);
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
            if(seen->has(u))continue;
            ++stat.kept;
            if(ctx.verify_candidate(u,out))return true;
        }
#else
        for(int b=0;b<batch&&ctx.remaining()&&ctx.checks_used<64;++b){
            U64 u[6];
            zero_bytes_novec(u, sizeof(u));
            int st=0;
            for(int t=0;t<c.k;++t){
                unsigned d=test(decision(store,t),st)^((toggle[t]>>b)&1);
                u[t>>6]|=U64(d)<<(t&63);
                st=((st<<1)+int(d))&(S-1);
            }
            if(seen->has(u))continue;
            ++stat.kept;
            if(ctx.verify_candidate(u,out))return true;
        }
#endif
        batch=0;__builtin_memset(toggle,0,sizeof(toggle));
        return false;
    }
    bool collect(U64* store,const Format& c,int depth,auto& ctx,U64* out) noexcept {
        if(stat.kept==0&&batch==0)return validate(store,c,depth,ctx,out);
        for(int i=0;i<depth;++i)toggle[path[i]]|=U16(1u<<batch);
        ++batch;
        if(batch==16 || int(ctx.checks_used)+batch>=64 || int(ctx.checks_used)+batch>=ctx.budget)return flush(store,c,ctx,out);
        return false;
    }
    bool search(U64* store,const Format& c,const Limits& l,auto& ctx,U64* out) noexcept {
        batch=0;__builtin_memset(toggle,0,sizeof(toggle));
        int syn=root>>B;
        ++stat.paths;
        if(!syn&&validate(store,c,0,ctx,out))return true;
        if(!U16(root&M))return false;
        for(int low=0;low<=wanted;low+=l.band){
            int high=mn(wanted,low+l.band-1);
            if(!feasible(store,root&M,syn,high))continue;
            stack[0]={U16(root&M),U16(syn),U16(high)};
            ++stat.rounds;
            int sp=0;
            while(sp>=0&&stat.steps<l.max_steps){
                auto& fr=stack[sp];
                if(!fr.eid){--sp;continue;}
                ++stat.steps;
                if(!feasible(store,fr.eid,fr.syn,fr.remain)){--sp;continue;}
                auto e=ev[fr.eid];
                if(fr.remain<e.delta){fr.eid=e.next;continue;}
                fr.eid=e.win;
                int res=fr.remain-e.delta,s=fr.syn^e.diff;
                path[sp]=e.t;
                if(high-res>=low){
                    ++stat.paths;
                    if(!s){
                        if(collect(store,c,sp+1,ctx,out))return true;
                        if(!ctx.remaining()||ctx.checks_used>=64)return false;
                    }
                }
                if(e.lose&&feasible(store,e.lose,s,res))stack[++sp]={e.lose,U16(s),U16(res)};
            }
            if(stat.steps>=l.max_steps)break;
        }
        return flush(store,c,ctx,out);
    }
};
}
