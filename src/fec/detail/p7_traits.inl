// p7_traits.inl — internal TU-local P7 primitives
// Receiver kernels adapted from O11 Atlas1. This specialization consumes
// the public Format directly. All puncture and CRC choices belong to TX.
namespace zt_impl {
struct Gen { U16 a,b; };
inline constexpr wire::Format p7_format(512,256);
inline constexpr Gen p7_gen{p7_format.g.g[0],p7_format.g.g[1]};
static_assert(p7_format.v==11 && p7_format.r==7 && p7_format.m==2);
struct Format {
    // Frame-local input constraints. The last V inputs are terminating zeros.
    static_assert(p7_format.k==256&&p7_format.v==11);
    int count=0;
    I8 choices[p7_format.v+p7_format.length()];
    Format(const U64* known=nullptr,const U64* values=nullptr) noexcept
        : count(0) {
        fill_bytes_novec(choices, 0xFFu, sizeof(choices));
        if(known)for(int j=0;j<k/64;++j) {
            for(U64 x=known[j];x;x&=x-1) {
                const int i=ctz64_nb(x);
                ++count;
                choices[v+64*j+i]=I8((values[j]>>i)&1);
            }
        }
    }
    int pin(int t) const noexcept {return choices[t+v];}
    // Entries here are remaining path allowances, so zero removes an arc.
    void prune_slack(U8* row,int t) const noexcept {
        const int choice=pin(t);
        if(choice<0)return;
        const U8 pair[2]={U8(choice?0:255),U8(choice?255:0)};
        U16 pat;
        __builtin_memcpy(&pat,pair,2);
        const U64 keep=U64(pat)*UINT64_C(0x0001000100010001);
        for(int j=0;j<(1<<v);j+=8) {
            U64 word;
            __builtin_memcpy(&word,row+j,8);
            word&=keep;
            __builtin_memcpy(row+j,&word,8);
        }
    }
    static constexpr int k=p7_format.k,n=p7_format.n,v=p7_format.v,r=p7_format.r;
    static constexpr Gen g=p7_gen;
    static constexpr int rows() noexcept {return p7_format.rows();}
    static constexpr int length() noexcept {return p7_format.length();}
    static void columns(U16* col) noexcept {p7_format.columns(col);}
    template<class F> static void puncture(F step) noexcept {
        p7_format.puncture([&](int i,const int* pos){step(i,pos[0],pos[1]);});
    }
};
struct PairCost {U8 x[4];};
struct alignas(64) Observations {
    PairCost weight[Format::length()];
    U16 col[Format::length()];
    BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void init(const Format& c,const I8* rx,int scale=8) noexcept {
        c.columns(col);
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
};
struct alignas(64) Reindex {
    U8 p[64];
    consteval Reindex():p{} {for(int i=0;i<64;++i)p[i]=i;}
};
inline constexpr Reindex slot{};
#if O14A_ZEN
struct alignas(64) Butterfly {
    U64 qzip_lo[8],qzip_hi[8],qdeint_ev[8],qdeint_od[8],qxor_lane[4][8];
    U8  deint16[64];
    consteval Butterfly():qzip_lo{0,1,8,9,2,3,10,11},qzip_hi{4,5,12,13,6,7,14,15},
                          qdeint_ev{0,2,4,6,8,10,12,14},qdeint_od{1,3,5,7,9,11,13,15},
                          qxor_lane{},deint16{} {
        for(int lane=0;lane<4;++lane){
            for(int i=0;i<8;++i)deint16[16*lane+i]=U8(2*i);
            for(int i=0;i<8;++i)deint16[16*lane+8+i]=U8(2*i+1);
            for(int q=0;q<8;++q){
                int l128=(q>>1)^lane;
                qxor_lane[lane][q]=U64(2*l128+(q&1));
            }
        }
    }
};
inline constexpr Butterfly mask{};
inline __m512i ziplo(__m512i x,__m512i y) noexcept{
    auto lo=_mm512_unpacklo_epi8(x,y),hi=_mm512_unpackhi_epi8(x,y);
    return _mm512_permutex2var_epi64(lo,_mm512_load_si512(mask.qzip_lo),hi);
}
inline __m512i ziphi(__m512i x,__m512i y) noexcept{
    auto lo=_mm512_unpacklo_epi8(x,y),hi=_mm512_unpackhi_epi8(x,y);
    return _mm512_permutex2var_epi64(lo,_mm512_load_si512(mask.qzip_hi),hi);
}
inline __m512i even(__m512i x,__m512i y) noexcept{
    auto d=_mm512_load_si512(mask.deint16);
    auto sx=_mm512_shuffle_epi8(x,d),sy=_mm512_shuffle_epi8(y,d);
    return _mm512_permutex2var_epi64(sx,_mm512_load_si512(mask.qdeint_ev),sy);
}
inline __m512i odd(__m512i x,__m512i y) noexcept{
    auto d=_mm512_load_si512(mask.deint16);
    auto sx=_mm512_shuffle_epi8(x,d),sy=_mm512_shuffle_epi8(y,d);
    return _mm512_permutex2var_epi64(sx,_mm512_load_si512(mask.qdeint_od),sy);
}
inline __m512i xor_permute_512(__m512i v,int x6) noexcept{
    auto idx16=_mm512_xor_si512(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i*)slot.p)),
                                _mm512_set1_epi8(char(x6&15)));
    auto sh=_mm512_shuffle_epi8(v,idx16);
    return _mm512_permutexvar_epi64(_mm512_load_si512(mask.qxor_lane[(x6>>4)&3]),sh);
}
inline __m256i xor_permute_256(__m256i v,int x5) noexcept{
    auto idx16=_mm256_xor_si256(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)slot.p)),
                                _mm256_set1_epi8(char(x5&15)));
    auto sh=_mm256_shuffle_epi8(v,idx16);
    return (x5&16)?_mm256_permute2x128_si256(sh,sh,0x01):sh;
}
inline U8 minbyte(__m512i x) noexcept{
    auto q=_mm256_min_epu8(_mm512_castsi512_si256(x),_mm512_extracti64x4_epi64(x,1));
    auto p=_mm_min_epu8(_mm256_castsi256_si128(q),_mm256_extracti128_si256(q,1));
    p=_mm_min_epu8(_mm_srli_epi16(p,8),p);
    return U8(_mm_extract_epi16(_mm_minpos_epu16(_mm_and_si128(p,_mm_set1_epi16(255))),0));
}
#endif
template<int V> struct alignas(64) Forward {
    static constexpr int S=1<<V,H=S/2;
    alignas(64) U8 pattern[H];
    alignas(64) U8 metrics[2][S];
    U8 low;
    void start(const Format& c) noexcept {
        for(int j=0;j<H;++j)pattern[j]=U8(__builtin_parity((2*j)&c.g.a)+2*__builtin_parity((2*j)&c.g.b));
        __builtin_memset(metrics[0],255,S);metrics[0][0]=0;low=0;
    }
    // Before the first V steps only the lower predecessor exists. We never
    // assign a competing branch to an illegal transition.
    template<int Delta,bool Start=false>
    inline void step(const PairCost& w,int t,I8* out,const Format& c) noexcept {
        transition<Delta,Start>(w,pattern,metrics[t&1],metrics[(t&1)^1],low,out,c.pin(t),c.pin(t-V));
    }
    template<int Delta,bool Start=false>
#if BOBCAT_FEC_TU_ISA == 4
    __attribute__((noinline)) static void
#else
    static inline void
#endif
    transition(const PairCost& w,const U8* pattern,const U8* src,U8* dst,U8& low,I8* out,int fixed=-1,int past=-1) noexcept {
        // A bit enters as the low state bit and leaves V steps later as
        // the predecessor selector. Suppress both occurrences directly.
#if O14A_ZEN
        if constexpr (V>=7) {
            auto base=_mm512_set1_epi8(char(low));
            auto costs=_mm512_set1_epi32(__builtin_bit_cast(I32,w));
            auto tot=_mm512_set1_epi8(char(w.x[0]+w.x[3]));
            auto bias=_mm512_set1_epi8(-128);
            auto best=_mm512_set1_epi8(-1);
            auto nozero=_mm512_set1_epi8(char(-(fixed==1))),noone=_mm512_set1_epi8(char(-(fixed==0)));
            auto nox=_mm512_set1_epi8(char(-(past==1))),noy=_mm512_set1_epi8(char(-(past==0)));
            for(int j=0;j<H;j+=64){
                auto a=_mm512_subs_epu8(_mm512_load_si512(src+j),base);
                auto b=_mm512_subs_epu8(_mm512_load_si512(src+H+j),base);
                auto q=_mm512_shuffle_epi8(costs,_mm512_load_si512(pattern+j));
                auto z=_mm512_sub_epi8(tot,q);
                if constexpr(!Start){a=_mm512_or_si512(a,nox);b=_mm512_or_si512(b,noy);}
                auto p0=_mm512_adds_epu8(a,q),p1=_mm512_adds_epu8(a,z);
                if constexpr(!Start){
                    auto r0=_mm512_adds_epu8(b,z),r1=_mm512_adds_epu8(b,q);
                    if constexpr(Delta==2)
                        _mm512_store_si512(out+j,_mm512_subs_epi8(_mm512_xor_si512(b,bias),_mm512_xor_si512(a,bias)));
                    if constexpr(Delta==1){
                        auto d0=_mm512_subs_epi8(_mm512_xor_si512(r0,bias),_mm512_xor_si512(p0,bias));
                        auto d1=_mm512_subs_epi8(_mm512_xor_si512(r1,bias),_mm512_xor_si512(p1,bias));
                        _mm512_store_si512(out+j,d0);
                        _mm512_store_si512(out+H+j,d1);
                    }
                    p0=_mm512_min_epu8(p0,r0);p1=_mm512_min_epu8(p1,r1);
                }
                p0=_mm512_or_si512(p0,nozero);p1=_mm512_or_si512(p1,noone);
                best=_mm512_min_epu8(best,_mm512_min_epu8(p0,p1));
                _mm512_store_si512(dst+2*j,ziplo(p0,p1));
                _mm512_store_si512(dst+2*j+64,ziphi(p0,p1));
            }
            if constexpr(Delta==2&&!Start)if(past>=0){
                const auto fv=_mm512_set1_epi8(past?-127:127);
                for(int j=0;j<H;j+=64)_mm512_store_si512(out+j,fv);
            }
            low=minbyte(best);
            return;
        }
#elif O14A_V128
        {
            using namespace v128;
            auto base=splat(low);
            auto costs=(B)(D{}+__builtin_bit_cast(U32,w));
            auto tot=splat(U8(w.x[0]+w.x[3]));
            auto bias=splat(128);
            auto best=splat(255);
            for(int j=0;j<H;j+=16){
                auto a=subs(rd(src+j),base);
                auto b=subs(rd(src+H+j),base);
                auto q=perm(costs,rd(pattern+j));
                auto z=tot-q;
                if constexpr(!Start){if(past==1)a=splat(255);if(past==0)b=splat(255);}
                auto p0=adds(a,q),p1=adds(a,z);
                if constexpr(!Start){
                    auto r0=adds(b,z),r1=adds(b,q);
                    if constexpr(Delta==2)wr(out+j,diff((v128::S)(b^bias),(v128::S)(a^bias)));
                    if constexpr(Delta==1){
                        wr(out+j,diff((v128::S)(r0^bias),(v128::S)(p0^bias)));
                        wr(out+H+j,diff((v128::S)(r1^bias),(v128::S)(p1^bias)));
                    }
                    p0=min(p0,r0);p1=min(p1,r1);
                }
                if(fixed==1)p0=splat(255);
                if(fixed==0)p1=splat(255);
                best=min(best,min(p0,p1));
                wr(dst+2*j,v128::low(p0,p1));
                wr(dst+2*j+16,high(p0,p1));
            }
            if constexpr(Delta==2&&!Start){
                if(past>=0){
                    const auto fill_v = (v128::S)splat(U8(past ? -127 : 127));
                    for(int j=0;j<H;j+=16) wr(out+j, fill_v);
                }
            }
            low=hmin(best);
            return;
        }
#endif
        int best=255;
        for(int j=0;j<H;++j){
            int a=past==1?255:src[j]-low,b=past==0?255:src[H+j]-low;
            for(int d=0;d<2;++d) {
                int n=pattern[j]^(d?3:0);
                int x=mn(255,a+w.x[n]),y=mn(255,b+w.x[n^3]);
                if constexpr(Start)y=255;
                if constexpr(Delta==2&&!Start)out[j]=I8(past>=0?(past?-127:127):mx(-128,mn(127,b-a)));
                if constexpr(Delta==1&&!Start)out[j+d*H]=I8(mx(-128,mn(127,y-x)));
                int z=fixed>=0&&d!=fixed?255:mn(x,y);dst[2*j+d]=U8(z);
                best=mn(best,z);
            }
        }
        low=U8(best);
    }
};
}
namespace zt_impl {
// The reliability guide uses round(1024 log(1+exp(-v/8))). Compute it
// with Q30 arithmetic once per magnitude present in this observation.
// For x in (0,1], z=x/(2+x) <= 1/3 and log(1+x)=2 atanh(z).
constexpr U64 q30_product(U64 a,U64 b) noexcept {
    return (a*b+(U64(1)<<29))>>30;
}
constexpr int information_penalty(U64 x) noexcept {
    const U64 z=(x<<30)/((U64(2)<<30)+x),q=q30_product(z,z);
    U64 u=z,s=z;
    for(int j=3;j<=13;j+=2){u=q30_product(u,q);s+=u/j;}
    return int((s+(U64(1)<<18))>>19);
}
constexpr U64 exp_neg_eighth_q30=947573834;
BOBCAT_FEC_SCALAR_FN __attribute__((noinline))
inline int guide(int n,int k,const I8* rx,int mincost,int radius,int mode=0) noexcept {
    int h=0,a=0;
    U16 counts[61];
    zero_bytes_novec(counts, sizeof(counts));
    for(int j=0;j<n;++j){
        int v=mag(rx[j]);++counts[mn(v,60)];a+=v;
    }
    U64 x=U64(1)<<30;
    for(int v=0;v<=60;++v){
        if(counts[v])h+=int(counts[v])*information_penalty(x);
        x=q30_product(x,exp_neg_eighth_q30);
    }
    int budget=((n-k+6)*710-h+64)/128+25-mincost;
    // A reliability-dependent work budget. The algorithm is still bounded
    // by the same caps. All decisions use the received metrics alone.
    int energy=(a*8+n/2)/n;
    return mn(radius,mx(15,45+budget/5+(energy-164)*3/8+mode));
}
}
namespace zt_impl {
struct Limits {
    int radius=80;     // maximum excess in scaled channel units
    int max_nodes=4096;
    int max_steps=20000;
    int band=10;
    int scale=8;
    int adaptive=1;
    int guided=-128;
};
struct Counts {
    int nodes,steps,paths,kept,radius,min_cost,skips,rounds;
};
struct Event {
    U16 win,lose,next,diff,t,delta;
};
#if O14A_ZEN
struct alignas(64) Select {
    U16 word[2][32];
    U32 dword[2][16];
    consteval Select():word{},dword{} {
        for(int d=0;d<2;++d){
            for(int j=0;j<32;++j)word[d][j]=2*j+d;
            for(int j=0;j<16;++j)dword[d][j]=2*j+d;
        }
    }
};
inline constexpr Select pick{};
#endif
template<bool> struct LinkType{using type=U32;};
template<> struct LinkType<true>{using type=U16;};
}
