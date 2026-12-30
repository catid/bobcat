namespace zt_impl {
// Compute several Viterbi transitions on independent groups of states.
// Normalize at the input and take the minimum only on the final row.
// An N-stage group reads 2^N equally spaced vectors and writes those
// vectors contiguously. No intermediate full-sized rows are required.
namespace packet {
#if O14A_ZEN
using Word=__m512i;
inline Word fill(int x)noexcept{return _mm512_set1_epi8(char(x));}
inline Word read(const U8* p)noexcept{return _mm512_load_si512(p);}
inline void write(U8* p,Word x)noexcept{_mm512_store_si512(p,x);}
inline Word sub(Word a,Word b)noexcept{return _mm512_sub_epi8(a,b);}
inline Word add(Word a,Word b)noexcept{return _mm512_adds_epu8(a,b);}
inline Word lo(Word a,Word b)noexcept{return ziplo(a,b);}
inline Word hi(Word a,Word b)noexcept{return ziphi(a,b);}
inline Word pick(Word lut,Word i)noexcept{return _mm512_shuffle_epi8(lut,i);}
inline Word weights(PairCost w)noexcept{return _mm512_set1_epi32(__builtin_bit_cast(I32,w));}
inline Word least(Word a,Word b)noexcept{return _mm512_min_epu8(a,b);}
inline U8 reduce(Word a)noexcept{return minbyte(a);}
#elif O14A_V128
using Word=v128::B;
inline Word fill(int x)noexcept{return v128::splat(U8(x));}
inline Word read(const U8* p)noexcept{return v128::rd(p);}
inline void write(U8* p,Word x)noexcept{v128::wr(p,x);}
inline Word sub(Word a,Word b)noexcept{return a-b;}
inline Word add(Word a,Word b)noexcept{return v128::adds(a,b);}
inline Word lo(Word a,Word b)noexcept{return v128::low(a,b);}
inline Word hi(Word a,Word b)noexcept{return v128::high(a,b);}
inline Word pick(Word lut,Word i)noexcept{return v128::perm(lut,i);}
inline Word weights(PairCost w)noexcept{return (Word)(v128::D{}+__builtin_bit_cast(U32,w));}
inline Word least(Word a,Word b)noexcept{return v128::min(a,b);}
inline U8 reduce(Word a)noexcept{return v128::hmin(a);}
#else
using Word=U8;
inline Word fill(int x)noexcept{return U8(x);}
inline Word read(const U8* p)noexcept{return *p;}
inline void write(U8* p,Word x)noexcept{*p=x;}
inline Word sub(Word a,Word b)noexcept{return U8(a-b);}
inline Word add(Word a,Word b)noexcept{return U8(mn(255,a+b));}
inline Word lo(Word a,Word)noexcept{return a;}
inline Word hi(Word,Word b)noexcept{return b;}
inline Word pick(PairCost lut,Word i)noexcept{return lut.x[i];}
inline PairCost weights(PairCost w)noexcept{return w;}
inline Word least(Word a,Word b)noexcept{return U8(mn(a,b));}
inline U8 reduce(Word a)noexcept{return a;}
#endif
template<int V,int N,int Level> inline __attribute__((always_inline))
void evolve(const PairCost* t,const U8* pattern,Word* current,int j,const Format& c,int first)noexcept{
    constexpr int B=1<<N,W=sizeof(Word),Stride=1<<(V-N);
    const auto lut=weights(t[Level]);
    const auto tot=fill(t[Level].x[0]+t[Level].x[3]);
    Word other[B];
#if defined(__clang__)
    #pragma unroll
#elif defined(__GNUC__)
    #pragma GCC unroll 16
#endif
    for(int i=0;i<B/2;++i){
        int slot=(i>>Level)*(Stride<<Level)+(j<<Level)+(i&((1<<Level)-1))*W;
        Word x=current[i],y=current[i+B/2];
        const int past=c.pin(first+Level-V),fixed=c.pin(first+Level);
        x|=fill(-(past==1));y|=fill(-(past==0));
        auto q=pick(lut,read(pattern+slot)),r=sub(tot,q);
        auto a=least(add(x,q),add(y,r)),b=least(add(x,r),add(y,q));
        a|=fill(-(fixed==1));b|=fill(-(fixed==0));
        other[2*i]=lo(a,b);other[2*i+1]=hi(a,b);
    }
    if constexpr(Level+1<N)evolve<V,N,Level+1>(t,pattern,other,j,c,first);
#if defined(__clang__)
    #pragma unroll
#elif defined(__GNUC__)
    #pragma GCC unroll 16
#endif
    for(int i=0;i<B;++i)current[i]=other[i];
}
template<int V,int N>
#if BOBCAT_FEC_TU_ISA == 4
__attribute__((noinline))
#else
inline __attribute__((always_inline))
#endif
U8 step(const PairCost* t,const U8* pattern,const U8* src,U8* dst,U8 low,const Format& c,int first) noexcept{
    static_assert(N>=1&&N<=4&&V-N>=6);
    constexpr int B=1<<N,W=sizeof(Word),Stride=1<<(V-N);
    auto m=fill(255),base=fill(low);
    for(int j=0;j<Stride;j+=W){
        Word p[B];
#if defined(__clang__)
        #pragma unroll
#elif defined(__GNUC__)
        #pragma GCC unroll 16
#endif
        for(int i=0;i<B;++i)p[i]=sub(read(src+j+i*Stride),base);
        evolve<V,N,0>(t,pattern,p,j,c,first);
#if defined(__clang__)
        #pragma unroll
#elif defined(__GNUC__)
        #pragma GCC unroll 16
#endif
        for(int i=0;i<B;++i){
            m=least(m,p[i]);
            write(dst+j*B+i*W,p[i]);
        }
    }
    return reduce(m);
}
}
}
namespace zt_impl {
// The small-memory variant regenerates a prefix from checkpoints for each
// half interval. After the event list is complete we can release the metric
// planes. The last phase regenerates suffix decisions one stripe at a time.
struct CanalArc {
    U16 win,lose,time;
    U8 delta,diff;
};
struct CanalFrame {U16 id;U8 syn,slack;};
struct CanalStats {int nodes,steps,paths,candidates,alpha_rows,cut,folds,staged;};
constexpr size_t canal_round(size_t v){return (v+63)&~size_t(63);}
template<int V,int R,int Cap,int Bound=3,int MaxK=256,int Window=32,int Anc=3,int Group=2, Gen G=p7_gen,int Strategy=0,int Generator=0,int DepthCap=112,int Bits=6,int Scheme=0,bool SkipJump=false>
struct alignas(64) Canal {
    static constexpr int S=1<<V,H=S/2,Q=1<<Bound;
    static constexpr int T=MaxK+R+V,W=Window,SpanWidth=W*Group,Blocks=(MaxK+SpanWidth-1)/SpanWidth;
    static constexpr int B=Cap<2048?11:12,M=(1<<B)-1;
    static constexpr int KBits=10-R,Stride=1<<KBits,Slots=MaxK/Stride;

    static_assert(V==11 && R>=5 && R<=7 && Cap<=4095 );
    // Each 48-bit entry stores two 12-bit edges, seven-bit branch cost,
    // R bits of syndrome, seven-bit temporary score and 10-R bits of time.
    struct Arc {
        U16 lo,hi,tag;
        void set(CanalArc e)noexcept{
            lo=U16(e.win|(e.delta<<12));
            hi=U16(e.lose|((e.delta>>4)<<12)|((e.diff&1)<<15));
            tag=U16((e.time&(Stride-1))|((e.diff>>1)<<KBits)|(e.time&0xfe00u));
        }
        int score()const noexcept{return tag>>9;}
        void redirect(U16 x,U16 y)noexcept{lo=U16((lo&~M)|x);hi=U16((hi&~M)|y);}
        CanalArc get()const noexcept{
            return {U16(lo&M),U16(hi&M),U16(tag&(Stride-1)),U8((lo>>12)|(((hi>>12)&7)<<4)),U8((hi>>15)|(((tag&511)>>KBits)<<1))};
        }
    };
    static_assert(sizeof(Arc)==6);
    struct Constants {
        alignas(64) U8 pat[H];
        alignas(64) U8 start[S];
        consteval Constants():pat{},start{}{
            for(int i=1;i<S;++i)start[i]=255;
            for(int i=0;i<H;++i)pat[i]=U8(__builtin_parity((2*i)&G.a)+2*__builtin_parity((2*i)&G.b));
        }
    };
    inline static constexpr Constants fixed{};

    static constexpr int Depth=Anc,Shift=H+64;
    static_assert(Anc>=2&&Anc<=8);
    static_assert(V>=8&&V<=12&&R>=4&&R<=7&&Cap<=M&&Bound<=R&&Bound==3&&T<=416&&W%16==0);
    using Link=U16;
    struct Metric {U16 offset;U8 low,minimum;};
    template<bool Active=false> struct alignas(64) Beta {
        // The live link slab fits between the two cost planes.
        // During a fold the free link half and the adjacent old cost
        // plane hold one contiguous map of S 16-bit references.
        static constexpr int Slab=Active?S+Shift:0;
        static constexpr int Wing=0;
        alignas(64) U16 plane[S+Slab+2*Wing];
        U8* cost(int i)noexcept{return reinterpret_cast<U8*>(plane+Wing+i*(H+Slab));}
        Metric value;
        void start(int end) noexcept {
            // Terminal zeros make every pre-tail state legal. Forcing all
            // V final inputs to zero makes the final state exactly zero.
            __builtin_memset(cost(end&1),0,S);
            value={0,0,0};
        }
        template<int Mode,class Update>
#if (BOBCAT_FEC_TU_ISA == 3) || (BOBCAT_FEC_TU_ISA == 4)
        __attribute__((noinline))
#else
        inline
#endif
        void step(const U8* pattern,const PairCost& w,int t,int fixed,Update update) noexcept {
            auto p=cost((t+1)&1),z=cost(t&1);
            // The low metric one row ago is safe to subtract because all
            // branch costs are nonnegative. This shortens the loop dependency.
            U8 next=U8(value.minimum-value.low);
            value.offset+=value.low;
#if O14A_ZEN
            auto base=_mm512_set1_epi8(char(value.low));
            auto costs=_mm512_set1_epi32(__builtin_bit_cast(I32,w));
            auto tot=_mm512_set1_epi8(char(w.x[0]+w.x[3]));
            auto best=_mm512_set1_epi8(-1);
            bool reverse=Mode==1&&(t&1);
            for(int o=0;o<H;o+=64){
                int j=reverse?H-64-o:o;
                auto a=_mm512_subs_epu8(_mm512_load_si512(p+2*j),base);
                auto b=_mm512_subs_epu8(_mm512_load_si512(p+2*j+64),base);
                auto l=even(a,b),r=odd(a,b);
                auto q=_mm512_shuffle_epi8(costs,_mm512_load_si512(pattern+j));
                auto u=_mm512_sub_epi8(tot,q);
                auto x0=_mm512_adds_epu8(l,q),x1=_mm512_adds_epu8(r,u);
                auto y0=_mm512_adds_epu8(l,u),y1=_mm512_adds_epu8(r,q);
                // A forced arc wins even if its finite byte cost saturated.
                // 255 is forbidden, above every fork threshold.
                const auto top=_mm512_set1_epi8(char(-2)),inf=_mm512_set1_epi8(-1);
                if(fixed==0){
                    if(t<MaxK){x0=_mm512_min_epu8(x0,top);y0=_mm512_min_epu8(y0,top);}
                    x1=y1=inf;
                }
                if(fixed==1){
                    if(t<MaxK){x1=_mm512_min_epu8(x1,top);y1=_mm512_min_epu8(y1,top);}
                    x0=y0=inf;
                }
                auto x=_mm512_min_epu8(x0,x1),y=_mm512_min_epu8(y0,y1);
                best=_mm512_min_epu8(best,_mm512_min_epu8(x,y));
                if constexpr(Mode){
                    if constexpr(Mode==1)update.route_both(j,_mm512_cmpgt_epu8_mask(x0,x1),_mm512_cmpgt_epu8_mask(y0,y1));
                    if(reverse){update(j+H,y0,y1);update(j,x0,x1);}
                    else{update(j,x0,x1);update(j+H,y0,y1);}
                }
                _mm512_store_si512(z+j,x);_mm512_store_si512(z+H+j,y);
            }
            value.minimum=minbyte(best);
#elif O14A_V128
            using namespace v128;
            auto base=splat(value.low);
            auto costs=(v128::B)(D{}+__builtin_bit_cast(U32,w));
            auto tot=splat(U8(w.x[0]+w.x[3]));
            auto best=splat(255);
            bool reverse=Mode==1&&(t&1);
            for(int o=0;o<H;o+=64)for(int pass=0;pass<2;++pass){
                int block=reverse?H-64-o:o,half=pass^int(reverse);
                for(int j=block;j<block+64;j+=16){
                    auto x=subs(rd(p+2*j),base);
                    auto y=subs(rd(p+2*j+16),base);
                    auto q=perm(costs,rd(pattern+j));
                    if(half)q=tot-q;
                    auto v=adds(left(x,y),q);
                    auto u=adds(right(x,y),tot-q);
                    if(fixed==0){if(t<MaxK)v=min(v,splat(254));u=splat(255);}
                    if(fixed==1){if(t<MaxK)u=min(u,splat(254));v=splat(255);}
                    int i=j+half*H;
                    if constexpr(Mode)update(i,v,u);
                    auto tmp=min(v,u);
                    best=min(best,tmp);wr(z+i,tmp);
                }
            }
            value.minimum=hmin(best);
#else
            int d=255;
            bool reverse=Mode==1&&(t&1);
            for(int o=0;o<H;o+=64)for(int pass=0;pass<2;++pass){
                int block=reverse?H-64-o:o,half=pass^int(reverse);
                for(int j=block;j<block+64;++j){
                    int g=pattern[j]^(half?3:0);
                    int c0=mn(255,p[2*j]-int(value.low)+w.x[g]);
                    int c1=mn(255,p[2*j+1]-int(value.low)+w.x[g^3]);
                    if(fixed==0){if(t<MaxK)c0=mn(c0,254);c1=255;}
                    if(fixed==1){if(t<MaxK)c1=mn(c1,254);c0=255;}
                    int i=j+half*H;
                    if constexpr(Mode)update(i,c0,c1);
                    z[i]=U8(mn(c0,c1));d=mn(d,z[i]);
                }
            }
            value.minimum=U8(d);
#endif
            value.low=next;
        }
    };
    struct alignas(64) Build {
        struct Span { U16 lo,hi;Metric value; };

        Beta<true> b;
        U8 saved[Depth-1][Scheme==8?S:H];
        static constexpr int sh=Scheme==0?3:Scheme==1?2:3;
        static constexpr int shift=1<<sh;
        static constexpr int bias=Scheme==2?shift/2-1:Scheme==3?shift/2+1:shift/2;
        static constexpr int high=Scheme==1?110:Scheme==4?160:15*shift;
        static constexpr int expand(int x)noexcept{return x==15?high:x*shift;}
        static void write_row(U8* dst,const U8* src,U8 small)noexcept{
            if constexpr(Scheme==8){__builtin_memcpy(dst,src,S);return;}
#if O14A_ZEN
            const auto origin=_mm512_set1_epi8(char(small));
            auto pack=[&](__m512i x){
                x=_mm512_subs_epu8(x,origin);
                x=_mm512_adds_epu8(x,_mm512_set1_epi8(bias));
                x=_mm512_min_epu8(x,_mm512_set1_epi8(15*shift));
                return _mm512_and_si512(_mm512_srli_epi16(x,sh),_mm512_set1_epi8(15));
            };
            for(int i=0;i<H;i+=64){
                auto lo=pack(_mm512_load_si512(src+i)),hi=pack(_mm512_load_si512(src+i+H));
                _mm512_store_si512(dst+i,_mm512_or_si512(lo,_mm512_slli_epi16(hi,4)));
            }
#else
            for(int i=0;i<H;++i){
                int a=mn(15,(int(src[i])-int(small)+bias)>>sh);
                int b=mn(15,(int(src[i+H])-int(small)+bias)>>sh);
                dst[i]=U8(a+(b<<4));
            }
#endif
        }
        const U8* prefix(int row,U8* dst,U8 small)const noexcept{
            if(!row)return fixed.start;
            auto src=saved[row-1];
            if constexpr(Scheme==8)return src;
#if O14A_ZEN
            const auto origin=_mm512_set1_epi8(char(small)),mask=_mm512_set1_epi8(15);
            auto unpack=[&](__m512i x){
                x=_mm512_and_si512(x,mask);
                auto y=_mm512_slli_epi16(x,sh);
                if constexpr(high!=15*shift)y=_mm512_mask_set1_epi8(y,_mm512_cmpeq_epi8_mask(x,mask),char(high));
                return _mm512_adds_epu8(y,origin);
            };
            for(int i=0;i<H;i+=64){
                auto x=_mm512_load_si512(src+i);
                _mm512_store_si512(dst+i,unpack(x));
                _mm512_store_si512(dst+i+H,unpack(_mm512_srli_epi16(x,4)));
            }
#else
            for(int i=0;i<H;++i){
                dst[i]=U8(mn(255,int(small)+expand(src[i]&15)));
                dst[H+i]=U8(mn(255,int(small)+expand(src[i]>>4)));
            }
#endif
            return dst;
        }
        // Link and check planes share the same traversal direction.
        // The offset leaves one 64-state vector of clearance between
        // the last live source and the nearest destination word.
        static constexpr int Wing=0;
        alignas(64) U8 byte[S+Shift];
        U8* check(int t)noexcept{return byte+(t&1)*Shift;}
        static_assert(Cap<H+Shift+Shift/2);
        Link* slots() noexcept{return b.plane+Wing+H;}
        Link* link(int t) noexcept {return slots()+(t&1)*Shift;}
        U8* temp(int t) noexcept {return reinterpret_cast<U8*>(slots()+((t&1)?S:0));}
        Span tree[Depth];
    };
    static_assert(Bound==3&&DepthCap>0&&DepthCap<=T);
    struct alignas(64) Walk {
        static_assert(Bits>=4&&Bits<=8);
        static constexpr int Unit=Bits>=6?1:Bits==5?2:3;
        static constexpr unsigned mask=(1u<<Bits)-1;
        static constexpr U64 octets=0x0101010101010101ull*mask;
        U8 lb[(Cap+1)*Bits+4];
        U64 unpack(int j)const noexcept{
            U64 z=0;__builtin_memcpy(&z,lb+j*Bits,8);
            U64 v=0;
            for(int s=0;s<8;++s)v|=((z>>(s*Bits))&mask)<<(8*s);
            return v;
        }
        void pack(int j,U64 word)noexcept{
            U64 z=0;
            for(int s=0;s<8;++s)z|=U64(mn(int(U8(word>>(8*s))),int(mask)))<<(s*Bits);
            __builtin_memcpy(lb+j*Bits,&z,8);
        }
        bool affordable(int j,int syn,int slack)const noexcept{
            if constexpr(Bits==8)return lb[j*Bits+(syn&7)]<=slack;
            int off=(syn&7)*Bits;
            U64 w;
            __builtin_memcpy(&w,lb+j*Bits,8);
            return Unit*int((w>>off)&mask)<=slack;
        }
        U16 path[DepthCap];
        CanalFrame stack[DepthCap];
    };
    struct alignas(64) Trace {
        Beta<false> b;

        U8 saved[Blocks][S];
        U64 bitset[W][S/64];
        U16 result[(MaxK+15)/16][64];
        Metric anchor[Blocks];
    };
    struct alignas(64) Toggles { U64 lane[MaxK]; };
    using Forest=Arc[Cap+1];
    static constexpr size_t Space=canal_round(sizeof(Forest));
    static constexpr size_t Work1=Space+sizeof(Build);
    static constexpr size_t Work2=Space+sizeof(Walk)+sizeof(Toggles);
    static constexpr size_t Work3=sizeof(Trace)+sizeof(Toggles);
    static constexpr size_t Bytes=mx(mx(Work1,Work2),Work3);
    struct Signals {
        PairCost weight[T];
        struct Check {
            U8 col[T];
            consteval Check():col{}{
                unsigned rem=1,g=Generator?Generator:wire::formula::polynomial(R);
                for(int t=MaxK+R-1;t>=0;--t){
                    col[t]=U8(rem);rem<<=1;if(rem>>R)rem^=g;
                }
            }
        };
        inline static constexpr Check check{};
        BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void init(const Format& c,const I8* rx,int scale)noexcept{
            c.puncture([&](int i,int j,int l){
                int a=j<0?0:rx[j],b=l<0?0:rx[l];
                int aa=mn(60,(mag(a)*scale+4)/8),bb=mn(60,(mag(b)*scale+4)/8);
                for(int u=0;u<4;++u){
                    weight[i].x[u]=U8((bool(u&1)!=(a<0)?aa:0)+(bool(u&2)!=(b<0)?bb:0));
#if defined(__GNUC__) || defined(__clang__)
                    __asm__ volatile("" : : "r"(weight) : "memory");
#endif
                }
            });
        }
    }obs;
    U16 boundaries[Slots];
    inline int tick(const Arc* e,int id)const noexcept{
        if constexpr(!SkipJump)return Stride*e[id].score()+(e[id].tag&(Stride-1));
        int q=0;
#if O14A_ZEN
        if constexpr(Slots==32){
            const auto stops=_mm512_loadu_si512(boundaries);
            uint32_t x = static_cast<uint32_t>(_mm512_cmple_epu16_mask(_mm512_set1_epi16(short(id)),stops));
            x = x - ((x >> 1u) & 0x55555555u);
            x = (x & 0x33333333u) + ((x >> 2u) & 0x33333333u);
            q = static_cast<int>((((x + (x >> 4u)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24u);
        }else
#endif
        for(U16 stop:boundaries)q+=id<=stop;
        return Stride*q+(e[id].tag&(Stride-1));
    }
    CanalStats stat;
    int opt,wanted;
    U32 root;
    alignas(64) U8 arena[Bytes];
    template<class A> A& make(size_t offset) noexcept {
        return *reinterpret_cast<A*>(arena+offset);
    }
    struct Nodes {Arc e[Cap+1];};
    static_assert(sizeof(Nodes)==sizeof(Forest));
    struct Writer {
        Build& a; CanalStats& stat; Arc* events;
        const U8* alpha;
        int t,gate,cap,basecost;U8 label;
#if O14A_ZEN
        inline __attribute__((always_inline)) void route_both(int i,U64 s0,U64 s1)noexcept{
            auto src=a.check(t+1)+2*i,dst=a.check(t)+i;
            auto u=_mm512_load_si512(src),v=_mm512_load_si512(src+64);
            auto x=even(u,v),y=_mm512_xor_si512(odd(u,v),_mm512_set1_epi8(char(label)));
            _mm512_store_si512(dst,_mm512_mask_blend_epi8(s0,x,y));
            _mm512_store_si512(dst+H,_mm512_mask_blend_epi8(s1,x,y));
        }
#else
        void route(int i,U64 win,int size)noexcept{
            auto src=a.check(t+1)+2*(i%H),dst=a.check(t)+i;
            for(int k=0;k<size;++k){
                int bit=int((win>>k)&1);
                dst[k]=src[2*k+bit]^(bit?label:0);
            }
        }
#endif
        void add(int i,bool win,int penalty,int score) noexcept {
            auto from=a.link(t+1)+2*(i%H);
            unsigned c0=from[0],c1=from[1];
            unsigned k=++stat.nodes;
            auto syn=a.check(t+1)+2*(i%H);
            int diff=syn[0]^syn[1]^label;
            events[k].set({U16((win?c1:c0)&M),U16((win?c0:c1)&M),U16(t|(mn(127,mx(0,score-basecost))<<9)),U8(mn(penalty,127)),U8(diff)});
            a.link(t)[i]=U16(k);
        }
#if O14A_ZEN
        inline __attribute__((always_inline)) void operator()(int i,__m512i x,__m512i y) noexcept {
            U64 win=_mm512_cmpgt_epu8_mask(x,y);

            auto costs=_mm512_adds_epu8(_mm512_load_si512(alpha+i),_mm512_max_epu8(x,y));
            U64 forks=gate<0?0:_mm512_cmple_epu8_mask(costs,_mm512_set1_epi8(char(gate)));
            auto from=a.link(t+1)+2*(i%H);
            auto to=a.link(t)+i;

#if defined(__clang__)
            #pragma unroll
#endif
            for(int j=0;j<64;j+=32){
                auto u=_mm512_load_si512(from+2*j),v=_mm512_load_si512(from+2*j+32);
                auto m=__mmask32(win>>j);
                auto idx=_mm512_mask_blend_epi16(m,_mm512_load_si512(pick.word[0]),_mm512_load_si512(pick.word[1]));
                auto w=_mm512_permutex2var_epi16(u,idx,v);
                _mm512_store_si512(to+j,w);
            }
            if(forks&&stat.nodes<cap){
                alignas(64) U8 d[64],h[64];
                U8 *hp = h, *dp = d;
#if defined(__GNUC__) || defined(__clang__)
                __asm__("" : "+r"(hp), "+r"(dp));
#endif
                _mm512_storeu_si512(hp,costs);
                _mm512_storeu_si512(dp,_mm512_sub_epi8(_mm512_max_epu8(x,y),_mm512_min_epu8(x,y)));
                while(forks&&stat.nodes<cap){
                    int j=ctz64_nb(forks);
                    if(t>=V||i+j<(1<<t))add(i+j,bool((win>>j)&1),dp[j],hp[j]);
                    forks&=forks-1;
                }
            }
        }
#elif O14A_V128
        inline void operator()(int i,v128::B x,v128::B y) noexcept {
            auto win=(v128::S)(x>y);
            route(i,v128::bits(win),16);
            auto m=v128::max(x,y);
            auto costs=v128::adds(v128::rd(alpha+i),m);
            auto from=a.link(t+1)+2*(i%H),to=a.link(t)+i;
            v128::select<0>(to,from,win,0);
            v128::select<8>(to,from,win,0);
            unsigned forks=gate<0?0:v128::bits((v128::S)(costs<=v128::splat(U8(gate))));
            if(forks&&stat.nodes<cap){
                U8 d[16],v[16];
                U8 *vp = v, *dp = d;
#if defined(__GNUC__) || defined(__clang__)
                __asm__("" : "+r"(vp), "+r"(dp));
#endif
                unsigned mask=v128::bits(win);
                v128::wr(vp,costs);v128::wr(dp,m-v128::min(x,y));
                while(forks&&stat.nodes<cap){
                    int j=ctz32_nb(static_cast<uint32_t>(forks));
                    if(t>=V||i+j<(1<<t))add(i+j,(mask>>j)&1,dp[j],vp[j]);
                    forks&=forks-1;
                }
            }
        }
#else
        inline void operator()(int i,int x,int y) noexcept {
            bool win=y<x;route(i,win,1);
            a.link(t)[i]=U16(a.link(t+1)[2*(i%H)+win]);
            if(stat.nodes<cap&&alpha[i]+mx(x,y)<=gate&&(t>=V||i<(1<<t)))add(i,win,mag(x-y),alpha[i]+mx(x,y));
        }
#endif
    };
    // Between suffix updates, the new beta row and the free half of
    // the descriptor slab hold the two alternating prefix rows.
#if (BOBCAT_FEC_TU_ISA == 3) || (BOBCAT_FEC_TU_ISA == 4)
    __attribute__((noinline)) static Metric
#else
    static inline Metric
#endif
    advance(Build& a,const Signals& o,const Format& c,int depth,int hi,int tick,U8* save) noexcept {
        auto sp=a.tree[depth];
        int lo=sp.lo,acc=sp.value.offset;
        U8 low=sp.value.minimum;
        int enter=mx(0,mn(hi,V)-lo),len=hi-lo-enter;
#if (BOBCAT_FEC_TU_ISA == 4) || ((BOBCAT_FEC_TU_ISA == 3) && defined(__clang__))
        int calls=enter+(len>>1)+(len&1);
#else
        int calls=enter+(len>>2)+((len&2)!=0)+(len&1);
#endif
        auto last=a.b.cost(tick&1),tmp=a.temp(tick);
        const U8* src=a.prefix(depth,(calls&1)?tmp:last,low);
        auto dest=[&](){return (calls--&1)?last:tmp;};
        int i=lo;
        for(;i<lo+enter;++i){
            acc+=low;auto dst=dest();
            Forward<V>::template transition<false,true>(o.weight[i],fixed.pat,src,dst,low,nullptr,c.pin(i));
            src=dst;
        }
#if (BOBCAT_FEC_TU_ISA != 4) && !((BOBCAT_FEC_TU_ISA == 3) && defined(__clang__))
        for(;i+4<=hi;i+=4){
            acc+=low;auto dst=dest();
            low=packet::step<V,4>(o.weight+i,fixed.pat,src,dst,low,c,i);src=dst;
        }
#endif
        for(;i+2<=hi;i+=2){
            acc+=low;auto dst=dest();
            low=packet::step<V,2>(o.weight+i,fixed.pat,src,dst,low,c,i);src=dst;
        }
        if(i<hi){
            acc+=low;auto dst=dest();
            low=packet::step<V,1>(o.weight+i,fixed.pat,src,dst,low,c,i);src=dst;
        }
        if(save)Build::write_row(save,src,low);
        return {U16(acc),low,low};
    }
    // Discard the most expensive forks. A removed event is equivalent to
    // taking its normal edge. Children are older, so a single ascending
    // pass can rewrite all references before we update the current row.
    BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void fold(Build& a,Arc* events,int t,int /*cap*/,int frac,int radius) noexcept {
        U16 hist[128];
        zero_bytes_novec(hist, sizeof(hist));
        for(int i=1;i<=stat.nodes;++i)++hist[events[i].score()];
        int total=0,remain=frac;
        int limit=0;
        while(limit<128&&total+hist[limit]<=remain)total+=hist[limit++];
        // The spare link half and the old suffix row are free until
        // regeneration of the next prefix starts.
        constexpr int free_words=H+Shift;
        constexpr int overlap=mx(0,Cap+1-free_words);
        static_assert(2*overlap<=Shift);
        // Save the small overlap with the live link row in the unused
        // half of the check plane. The remap now occupies one interval.
        auto cur=a.link(t);
        const int first=(t&1)?0:S-overlap;
        auto spare=a.byte+((t&1)?0:S);
        if constexpr(overlap)__builtin_memcpy(spare,cur+first,2*overlap);
        auto map=a.b.plane+((t&1)?0:(H+S-overlap));
        auto get=[&](int i)noexcept{return map[i];};
        auto put=[&](int i,U16 v)noexcept{map[i]=v;};
        map[0]=0;
        int n=0,i=1;
        for(int rank=Slots-1;rank>=-1;--rank){
            int stop=rank<0?stat.nodes:boundaries[rank];
            for(;i<=stop;++i){
                auto e=events[i];
                U16 x=get(e.lo&M),y=get(e.hi&M);
                bool keep=e.score()<limit;
                e.redirect(x,y);
                events[n+1]=e;n+=keep;
                put(i,keep?U16(n):x);
            }
            if(rank>=0)boundaries[rank]=U16(n);
        }
        // Translate the unshared part before writing into the map.
        auto live=cur+((t&1)?overlap:0);
        for(int j=0;j<S-overlap;++j)live[j]=get(live[j]);
        if constexpr(overlap){
            for(int j=0;j<overlap;++j){
                U16 z;
                __builtin_memcpy(&z,spare+2*j,2);
                z=get(z);
                __builtin_memcpy(spare+2*j,&z,2);
            }
            __builtin_memcpy(cur+first,spare,2*overlap);
        }
        stat.staged+=stat.nodes-n;stat.nodes=n;
        stat.cut=radius-limit+1;
        ++stat.folds;
    }
    BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void survey(const Format& c,const I8* rx,const Limits& l,Arc* events) noexcept {
        auto& a=make<Build>(Space);
        zero_bytes_novec(&stat, sizeof(stat));opt=0;
        obs.init(c,rx,l.scale);
        int end=c.rows(),cap=mn(Cap,l.max_nodes);
        a.b.start(c.length());
        for(int t=c.length()-1;t>=end;--t)
            a.b.template step<0>(fixed.pat,obs.weight[t],t,0,0);
        zero_bytes_novec(a.check(end),S);
        zero_bytes_novec(a.link(end),sizeof(Link)*S);
        a.tree[0]={0,U16(end),{0,0,0}};
        // The event table is filled in descending time order.
        // Adjust the retention threshold from realized insertions.
        const int mode=mx(0,l.adaptive),len=8;
        const int policy=mode/16,gain=mode%8+2;
        const int rounds=policy==0?mn(10,mx(0,-l.adaptive)):policy>=5?1:2;
        int d=0,old=0,acc=0,floor=0;
        events[0]={};zero_bytes_novec(boundaries,sizeof(boundaries));
        while(d>=0){
            auto& sp=a.tree[d];
            int t=sp.lo;
            if(t+1<sp.hi&&d+1<Depth){
                int mid=t+checkpoint_split(Depth-d,sp.hi-t);
                auto now=advance(a,obs,c,d,mid,sp.hi-1,a.saved[d]);
                stat.alpha_rows+=mid-t;
                a.tree[d+1]={U16(mid),sp.hi,now};
                sp.hi=U16(mid);
                ++d;
                continue;
            }
            auto f=sp.value;
            const U8* alpha;
            if(t+1<sp.hi){
                t=sp.hi-1;
                f=advance(a,obs,c,d,t,t,nullptr);
                stat.alpha_rows+=t-sp.lo;
                alpha=a.b.cost(t&1);
            }else alpha=a.prefix(d,a.b.cost(t&1),f.minimum);
            if(t==end-1){
                // Match the last unforced prefix against the fixed suffix
                // once. This is the minimum complete path cost at the seam.
                const auto metric=a.b.value;
                if(alpha==a.b.cost(t&1)){
                    auto v=a.temp(t);__builtin_memcpy(v,alpha,S);alpha=v;
                }
                a.b.template step<0>(fixed.pat,obs.weight[t],t,c.pin(t),0);
                int best=512;
                auto z=a.b.cost(t&1);
                for(int i=0;i<S;++i)best=mn(best,int(alpha[i])+z[i]);
                opt=f.offset+a.b.value.offset+best;
                a.b.value=metric;
                // The temporary row will be overwritten by new links.
                // Restore it to the beta destination, which is consumed
                // one complete vector before its replacement is written.
                if(alpha==a.temp(t)){__builtin_memcpy(z,alpha,S);alpha=z;}
                int g=guide(c.n,c.k-c.count/2,rx,(opt*8+l.scale/2)/l.scale,127,l.guided);
                wanted=l.guided<=-128?l.radius:mn(l.radius,(g*l.scale+4)/8);
            }
            int gate=opt+wanted-stat.cut-f.offset-a.b.value.offset-a.b.value.low;
            Writer wr{a,stat,events,alpha,t,mn(gate,254),cap,gate-wanted+stat.cut,obs.check.col[t+MaxK-c.k]};
            a.b.template step<1>(fixed.pat,obs.weight[t],t,c.pin(t),wr);
            if(policy&&!(t&(len-1))){
                // A two-sided fixed-point update. The remaining space
                // supplies a target number of insertions per eight ticks.
                int done=end-t;
                int rate=mx(1,(cap-stat.nodes)*len/(t+len));
                int newcount=stat.nodes-old;
                int error=newcount-rate;
                if(policy==1||policy==5){
                    int target=cap*(done+20)/(end+20);
                    int delta=stat.nodes-target;
                    if(delta>0)acc+=mn(36,gain*(1+delta*32/cap));
                    else if(delta<-cap/12)acc=mx(0,acc-gain);
                }else if(policy==2||policy==6){
                    if(error>0)acc+=mn(36,(error*gain+rate/2)/rate);
                    else acc=mx(0,acc+error*gain/(3*rate));
                }else if(policy==3||policy==7){
                    int allowance=cap*(done+12)/(end+12);
                    int need=mn(63,mx(0,stat.nodes-allowance)*gain*16/cap);
                    acc=(2*acc+4*need+1)/3;
                }else{
                    int target=cap*(done+10)/(end+10);
                    int change=mn(16,mx(-4,3*gain*error/rate));
                    acc=mx(0,acc+change+(stat.nodes>target?gain:0));
                }
                stat.cut=mn(wanted,mx(floor,acc/4));
                old=stat.nodes;
            }
            if(stat.nodes*16>=cap*15&&stat.folds<rounds&&t>0){
                int f=mn(11,6+((end-t)*6)/end);
                if(policy)f=mn(11,mx(2,(end-t)*(mode&8?11:14)/end));
                fold(a,events,t,cap,cap*f/16,wanted);
                if(policy){floor=stat.cut;acc=4*floor;old=stat.nodes;}
            }
            if(!(t&(Stride-1))&&t>0&&t<=MaxK)boundaries[t/Stride-1]=U16(stat.nodes);
            if(t==sp.lo)--d;
            else --sp.hi;
        }
        root=U32(a.link(0)[0])|(U32(a.check(0)[0])<<B);
    }
    void search(Arc* e,Toggles& tape,int budget,const Limits& l) noexcept {
        auto& x=make<Walk>(Space);
        stat.candidates=0;stat.paths=1;
        __builtin_memset(tape.lane,0,sizeof(tape.lane));
        int syndrome=root>>B;
        int start=root&M;
        if(!syndrome)++stat.candidates;
        if(!start||stat.candidates>=budget)return;
        __builtin_memset(x.lb,255,8);__builtin_memset(x.lb+(Cap+1)*Bits,0,4);
        // No score is needed after compaction. Reuse its seven bits
        // to skip over bounded costs that are already too large.
        int block=Slots;
        for(int j=1;j<=stat.nodes;++j){
            auto a=e[j].get();
            auto l=x.unpack(a.win),r=x.unpack(a.lose)&~U64(255);
            int k=a.diff&7,add=a.delta/Walk::Unit;
#if O14A_ZEN
            auto v=_mm_cvtsi64_si128(l),w=_mm_cvtsi64_si128(r);
            auto p=_mm_xor_si128(_mm_set1_epi64x(0x0706050403020100LL),_mm_set1_epi8(char(k)));
            auto u=_mm_adds_epu8(_mm_shuffle_epi8(w,p),_mm_set1_epi8(char(add)));
            x.pack(j,U64(_mm_cvtsi128_si64(_mm_min_epu8(v,u))));
#else
            U64 q=0;
            for(int h=0;h<8;++h)q|=U64(mn(U8(l>>(8*h)),U8(r>>(8*(h^k)))+add))<<(h*8);
            x.pack(j,q);
#endif
        }
        for(int j=1;j<=stat.nodes;++j){
            auto a=e[j].get();
            if constexpr(SkipJump){
                int z=a.win;
                for(int i=0;i<4&&z&&e[z].get().delta>=a.delta;++i){
                    int next=e[z].score()?z-e[z].score():(e[z].lo&M);
                    if(j-next>127)break;
                    z=next;
                }
                e[j].tag=U16((e[j].tag&511)|((j-z<=127?j-z:0)<<9));
            }else{
                while(block&&j>boundaries[block-1])--block;
                e[j].tag=U16((e[j].tag&511)|(block<<9));
            }
        }
        for(int lo=0;lo<=wanted;lo+=l.band){
            int hi=mn(wanted,lo+l.band-1);
            if(!x.affordable(start,syndrome,hi))continue;
            int depth=0;
            x.stack[0]={U16(start),U8(syndrome),U8(hi)};
            while(depth>=0){
                auto& f=x.stack[depth];
                if(!f.id){--depth;continue;}
                if(stat.steps>=l.max_steps)return;
                ++stat.steps;
                if(!x.affordable(f.id,f.syn,f.slack)){--depth;continue;}
                auto a=e[f.id].get();
                if(f.slack<a.delta){f.id=SkipJump&&e[f.id].score()?f.id-e[f.id].score():a.win;continue;}
                x.path[depth]=f.id;
                f.id=a.win;
                int res=f.slack-a.delta,d=f.syn^a.diff;

                stat.paths+=int(hi-res>=lo);
                if(!d && hi-res>=lo){
                    U64 mask=bit(stat.candidates++);
                    for(int j=0;j<=depth;++j){
                        int time=tick(e,x.path[j]);
                        if(time<MaxK)tape.lane[time]|=mask;
                    }
                    if(stat.candidates>=budget)return;
                }
                if(depth+1<DepthCap&&a.lose&&x.affordable(a.lose,d,res))x.stack[++depth]={a.lose,U8(d),U8(res)};
            }
        }
    }
    void recover(const Format& c,const Toggles& tape,Trace& a) noexcept {
        int end=c.length(),blocks=(c.k+W-1)/W;
        a.b.start(end);
        for(int i=end-1;i>=mn(c.k,SpanWidth);--i){
            a.b.template step<0>(fixed.pat,obs.weight[i],i,i>=c.rows()?0:c.pin(i),0);
            if(i==c.k||(i<c.k&&i%SpanWidth==0)){
                int b=(i-1)/SpanWidth;
                a.anchor[b]=a.b.value;
                __builtin_memcpy(a.saved[b],a.b.cost(i&1),S);
            }
        }
        alignas(64) U16 st[64];
        zero_bytes_novec(st, sizeof(st));
        for(int b=0;b<blocks;++b){
            int base=b*W,last=mn(c.k,base+W);
            int group=b/Group,other=mn(c.k,(group+1)*SpanWidth);
            a.b.value=a.anchor[group];
            __builtin_memcpy(a.b.cost(other&1),a.saved[group],S);
            for(int i=other-1;i>=last;--i)a.b.template step<0>(fixed.pat,obs.weight[i],i,c.pin(i),0);
            for(int i=last-1;i>=base;--i){
                auto z=a.bitset[i-base];
#if O14A_ZEN
                auto mark=[&](int j,__m512i l,__m512i r){z[j/64]=_mm512_cmpgt_epu8_mask(l,r);};
#elif O14A_V128
                auto mark=[&](int j,v128::B l,v128::B r){
                    if(!(j&63))z[j/64]=0;
                    z[j/64]|=U64(v128::bits((v128::S)(l>r)))<<(j&63);
                };
#else
                auto mark=[&](int j,int l,int r){
                    if(!(j&63))z[j/64]=0;
                    z[j/64]|=U64(l>r)<<(j&63);
                };
#endif
                a.b.template step<2>(fixed.pat,obs.weight[i],i,c.pin(i),mark);
            }
#if O14A_ZEN && defined(__GFNI__)
            for(int j=0;j<stat.candidates;j+=32){
                auto hist=_mm512_load_si512(st+j);
                const auto one=_mm512_set1_epi16(1);
                for(int i=base;i<last;++i){
                    auto bits=a.bitset[i-base];
                    auto ix=_mm512_and_si512(_mm512_srli_epi16(hist,3),_mm512_set1_epi16(S/8-1));
                    __m512i by;
                    if constexpr(V==8){
                        by=_mm512_permutexvar_epi8(ix,_mm512_broadcast_i64x4(_mm256_loadu_si256((const __m256i*)bits)));
                    }else if constexpr(V==9){
                        by=_mm512_permutexvar_epi8(ix,_mm512_load_si512(bits));
                    }else{
                        by=_mm512_setzero_si512();
#if defined(__clang__)
                        #pragma unroll
#endif
                        for(int o=0;o<S/64;o+=16){
                            auto a0=_mm512_load_si512(bits+o),a1=_mm512_load_si512(bits+o+8);
                            auto pick=_mm512_permutex2var_epi8(a0,ix,a1);
                            auto take=_mm512_cmpge_epu16_mask(ix,_mm512_set1_epi16(o*8));
                            by=_mm512_mask_mov_epi16(by,take,pick);
                        }
                    }
                    auto v=_mm512_srlv_epi16(by,_mm512_and_si512(hist,_mm512_set1_epi16(7)));
                    auto flip=_mm512_maskz_mov_epi16(__mmask32(tape.lane[i]>>j),one);
                    auto t=_mm512_ternarylogic_epi32(v,flip,one,0x28);
                    hist=_mm512_or_si512(_mm512_slli_epi16(hist,1),t);
                    if((i&15)==15||i+1==c.k){
                        auto q=hist;
                        if((i&15)!=15)q=_mm512_sllv_epi16(hist,_mm512_set1_epi16(15-(i&15)));
                        auto rev=_mm512_gf2p8affine_epi64_epi8(q,_mm512_set1_epi64(0x8040201008040201LL),0);
                        _mm512_store_si512(a.result[i/16]+j,_mm512_or_si512(_mm512_slli_epi16(rev,8),_mm512_srli_epi16(rev,8)));
                    }
                }
                _mm512_store_si512(st+j,hist);
            }
#else
            for(int j=0;j<stat.candidates;++j){
                int cur=st[j];
                for(int i=base;i<last;++i){
                    int d=test(a.bitset[i-base],cur)^((tape.lane[i]>>j)&1);
                    if(!(i&15))a.result[i/16][j]=0;
                    a.result[i/16][j]|=U16(d<<(i&15));
                    cur=(cur*2+d)&(S-1);
                }
                st[j]=U16(cur);
            }
#endif
        }
    }
    bool verify(const Format& c,const Toggles& tape,auto& ctx,U64* out) noexcept {
        if(!stat.candidates)return false;
        auto& a=make<Trace>(0);
        recover(c,tape,a);
        for(int j=0;j<stat.candidates&&ctx.remaining()&&ctx.checks_used<64;++j){
            U64 u[6];
            zero_bytes_novec(u, sizeof(u));
            for(int i=0;i<(c.k+15)/16;++i)u[i/4]|=U64(a.result[i][j])<<((i%4)*16);
            if(ctx.verify_candidate(u,out))return true;
        }
        return false;
    }
    bool decode(const Format& c,const I8* rx,const Limits& l,auto& ctx,U64* out) noexcept {
        int budget=mn(int(ctx.budget),64)-ctx.checks_used;
        if(budget<=0)return false;
        auto e=make<Nodes>(0).e;
        survey(c,rx,l,e);
        auto& tape=make<Toggles>(Bytes-sizeof(Toggles));
        search(e,tape,budget,l);
        return verify(c,tape,ctx,out);
    }
};
}
