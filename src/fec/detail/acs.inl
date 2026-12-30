namespace zt_impl::multirate {
// A stripe is always visited in increasing state order, independently of
// register width. Low-index states break ACS ties. A value of 255 is
// reserved for an unreachable prefix. Legal costs saturate at 254.
constexpr int S=1<<wire::kMaxV, H=S/2, T=wire::kMaxT, K=wire::kMaxK;
struct PlaceOnWire { U16 first; U8 omitted,col; };
struct alignas(64) Layout {
    U8 pattern[H];
    PlaceOnWire at[T];
    void set(const wire::Format& c) noexcept {
        const int h=1<<(c.v-1);
        // A new state differs from an earlier state by one polynomial tap.
        pattern[0]=0;
        for(int j=1;j<h;j*=2){
            int p=0;
            for(int b=0;b<c.m;++b) p|=int(bool(c.g.g[b]&(2*j)))<<b;
            for(int i=0;i<j;++i) pattern[j+i]=U8(pattern[i]^p);
        }
        c.puncture_masks([&](int i,int first,unsigned omit){
#if BOBCAT_FEC_TU_ISA != 4
            at[i].first=U16(c.wire(first)); at[i].omitted=U8(omit);
#else
            at[i].first=U16(first); at[i].omitted=U8(omit);
#endif
        });
        unsigned r=c.r?1:0;
        for(int t=c.length()-1;t>=0;--t){
            if(t>=c.rows()){at[t].col=0;continue;}
            at[t].col=U8(r);
            r*=2;
            if(r>>c.r)r^=c.polynomial();
        }
    }
};
struct alignas(16) Metric {
    U8 w[2][16];
    U8 total;
    I8 pin; // -1 permits both branches. 0 and 1 select only that input.
};
struct Input {
    const wire::Format& c;
    const I8* rx;
    const U64* mask;
    const U64* bits;
    const Layout& map;
    int scale;
    int states() const noexcept {return 1<<c.v;}
    int forced(int i) const noexcept {
        if(i>=c.rows())return 0;
        return i<c.k && mask && test(mask,i) ? int(test(bits,i)) : -1;
    }
    BOBCAT_FEC_SCALAR_FN Metric metric(int t) const noexcept {
#if BOBCAT_FEC_TU_ISA != 4
        Metric z{};
        const auto a=map.at[t];
        int j=a.first;
#else
        Metric z;
        zero_bytes_novec(&z, sizeof(z));
        const auto a=map.at[t];
        int j=c.wire(a.first);
#endif
        if(c.m==2){
            // Patterns for a pair have only two bits. A missing leg has
            // weight zero and consumes no channel byte.
            const int x=(a.omitted&1)?0:rx[j];
            if(!(a.omitted&1)){j+=c.stride_s;if(j>=c.n)j-=c.n;}
            const int y=(a.omitted&2)?0:rx[j];
            const int u=mn(60,(mag(x)*scale+4)/8),v=mn(60,(mag(y)*scale+4)/8);
            const int lo=x<0?u:0,hi=y<0?v:0;
            z.w[0][0]=U8(lo+hi);
            z.w[0][1]=U8(u-lo+hi);
            z.w[0][2]=U8(lo+v-hi);
            z.w[0][3]=U8(u-lo+v-hi);
            z.total=U8(u+v);z.pin=I8(forced(t));
            return z;
        }
        const int clip=120/c.m;
#if BOBCAT_FEC_TU_ISA != 4
        int base=0,total=0,diff[8]{};
#else
        int base=0,total=0,diff[8];
        zero_bytes_novec(diff, sizeof(diff));
#endif
        BOBCAT_FEC_NOVEC_LOOP
        for(int b=0;b<c.m;++b){
            if(a.omitted&(1u<<b))continue;
            const int ll=rx[j], w=mn(clip,(mag(ll)*scale+4)/8);
            j+=c.stride_s; if(j>=c.n) j-=c.n;
            total+=w; base+=ll<0?w:0; diff[b]=ll<0?-w:w;
        }
        // Nibble tables are computed from this observation. They are never
        // stored per (N,K). Each includes its own zero-pattern penalty.
        BOBCAT_FEC_NOVEC_LOOP
        for(int half=0;half<2;++half){
            auto p=z.w[half];
            int start=half?0:base;
            if(c.m>4){
                BOBCAT_FEC_NOVEC_LOOP
                for(int b=4;b<8;++b)if(diff[b]<0) start+=half?-diff[b]:diff[b];
            }
            p[0]=U8(start);
            BOBCAT_FEC_NOVEC_LOOP
            for(int b=0;b<4;++b){
                BOBCAT_FEC_NOVEC_LOOP
                for(int i=0;i<(1<<b);++i)
                    p[i+(1<<b)]=U8(int(p[i])+diff[4*half+b]);
            }
        }
        z.total=U8(total); z.pin=I8(forced(t));
        return z;
    }
};
struct Scalar {
    using W=U8;
    static constexpr int width=1;
    static constexpr bool kIsReachedFast=false;
    static W splat(int v)noexcept{return W(v);}
    static W load(const U8* p)noexcept{return *p;}
    static void store(U8* p,W x)noexcept{*p=x;}
    static W least(W x,W y)noexcept{return U8(mn(x,y));}
    static W most(W x,W y)noexcept{return U8(mx(x,y));}
    static W minus(W x,W y)noexcept{return U8(x-y);}
    static W add(W x,W y)noexcept{return U8(mn(254,x+y));}
    static W sub(W x,W y)noexcept{return x==255?x:minus(x,y);}
    static W finite(W x,W y,W cost)noexcept{return x==255&&y==255?255:cost;}
    static W cost(const Metric& m,W p)noexcept{return U8(m.w[0][p&15]+m.w[1][p>>4]);}
    static W even_lane(W x,W)noexcept{return x;}
    static W odd_lane(W,W y)noexcept{return y;}
    static void interleave(U8* p,W x,W y)noexcept{p[0]=x;p[1]=y;}
    static U8 reduce(W x)noexcept{return x;}
    static U64 win(W x,W y)noexcept{return x>y;}
    static U64 forks(W x,int gate)noexcept{return x<=gate;}
    template<class L> static void link(L* d,const L* src,U64 pick_one,L col)noexcept{
        d[0]=L(src[pick_one]^(pick_one?col:0));
    }
};
#if O14A_ZEN
struct Wide {
    using W=__m512i;
    static constexpr int width=64;
    static W splat(int v)noexcept{return _mm512_set1_epi8(char(v));}
    static W load(const U8* p)noexcept{return _mm512_loadu_si512(p);}
    static void store(U8* p,W x)noexcept{_mm512_storeu_si512(p,x);}
    static W least(W x,W y)noexcept{return _mm512_min_epu8(x,y);}
    static W most(W x,W y)noexcept{return _mm512_max_epu8(x,y);}
    static W minus(W x,W y)noexcept{return _mm512_sub_epi8(x,y);}
    static W add(W x,W y)noexcept{return least(_mm512_adds_epu8(x,y),splat(254));}
    static W sub(W x,W y)noexcept{return _mm512_mask_sub_epi8(x,_mm512_cmpneq_epi8_mask(x,splat(255)),x,y);}
    static W finite(W x,W y,W cost)noexcept{
        return _mm512_mask_set1_epi8(cost,_mm512_cmpeq_epi8_mask(_mm512_and_si512(x,y),splat(255)),-1);
    }
    static W cost(const Metric& m,W p)noexcept{
        auto a=_mm512_broadcast_i32x4(_mm_load_si128((const __m128i*)m.w[0]));
        auto b=_mm512_broadcast_i32x4(_mm_load_si128((const __m128i*)m.w[1]));
        return _mm512_add_epi8(_mm512_shuffle_epi8(a,_mm512_and_si512(p,splat(15))),
            _mm512_shuffle_epi8(b,_mm512_and_si512(_mm512_srli_epi16(p,4),splat(15))));
    }
    static W even_lane(W x,W y)noexcept{return even(x,y);}
    static W odd_lane(W x,W y)noexcept{return odd(x,y);}
    static void interleave(U8* p,W x,W y)noexcept{store(p,ziplo(x,y));store(p+64,ziphi(x,y));}
    static U8 reduce(W x)noexcept{return minbyte(x);}
    static U64 win(W x,W y)noexcept{return _mm512_cmpgt_epu8_mask(x,y);}
    static U64 forks(W x,int gate)noexcept{return _mm512_cmple_epu8_mask(x,splat(gate));}
    template<class L> static void link(L* dst,const L* src,U64 pick_one,L col)noexcept{
        constexpr int block=64/sizeof(L);
#if defined(__clang__)
        #pragma unroll
#endif
        for(int i=0;i<64;i+=block){
            auto a=_mm512_loadu_si512(src+2*i),b=_mm512_loadu_si512(src+2*i+block);
            if constexpr(sizeof(L)==2){
                auto mask=__mmask32(pick_one>>i);
                auto sel=_mm512_mask_blend_epi16(mask,_mm512_load_si512(pick.word[0]),_mm512_load_si512(pick.word[1]));
                auto z=_mm512_permutex2var_epi16(a,sel,b);
                _mm512_storeu_si512(dst+i,_mm512_xor_si512(z,_mm512_maskz_set1_epi16(mask,short(col))));
            }else{
                auto mask=__mmask16(pick_one>>i);
                auto sel=_mm512_mask_blend_epi32(mask,_mm512_load_si512(pick.dword[0]),_mm512_load_si512(pick.dword[1]));
                auto z=_mm512_permutex2var_epi32(a,sel,b);
                _mm512_storeu_si512(dst+i,_mm512_xor_si512(z,_mm512_maskz_set1_epi32(mask,int(col))));
            }
        }
    }
};
#elif O14A_AVX2
struct Wide {
    using W=__m256i;
    static constexpr int width=32;
    static W splat(int v)noexcept{return _mm256_set1_epi8(char(v));}
    static W load(const U8* p)noexcept{return _mm256_loadu_si256((const __m256i*)p);}
    static void store(U8* p,W x)noexcept{_mm256_storeu_si256((__m256i*)p,x);}
    static W least(W x,W y)noexcept{return _mm256_min_epu8(x,y);}
    static W most(W x,W y)noexcept{return _mm256_max_epu8(x,y);}
    static W minus(W x,W y)noexcept{return _mm256_sub_epi8(x,y);}
    static W add(W x,W y)noexcept{return least(_mm256_adds_epu8(x,y),splat(254));}
    static W sub(W x,W y)noexcept{
        return _mm256_blendv_epi8(_mm256_sub_epi8(x,y),x,_mm256_cmpeq_epi8(x,splat(255)));
    }
    static W finite(W x,W y,W cost)noexcept{
        return _mm256_blendv_epi8(cost,splat(255),_mm256_cmpeq_epi8(_mm256_and_si256(x,y),splat(255)));
    }
    static W cost(const Metric& m,W p)noexcept{
        auto a=_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)m.w[0]));
        auto b=_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)m.w[1]));
        return _mm256_add_epi8(_mm256_shuffle_epi8(a,_mm256_and_si256(p,splat(15))),
            _mm256_shuffle_epi8(b,_mm256_and_si256(_mm256_srli_epi16(p,4),splat(15))));
    }
    static W even_lane(W x,W y)noexcept{
        const auto deint=_mm256_setr_epi8(0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15,
                                          0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15);
        auto sx=_mm256_shuffle_epi8(x,deint),sy=_mm256_shuffle_epi8(y,deint);
        return _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(sx,sy),0xD8);
    }
    static W odd_lane(W x,W y)noexcept{
        const auto deint=_mm256_setr_epi8(0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15,
                                          0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15);
        auto sx=_mm256_shuffle_epi8(x,deint),sy=_mm256_shuffle_epi8(y,deint);
        return _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(sx,sy),0xD8);
    }
    static void interleave(U8* p,W x,W y)noexcept{
        auto lo=_mm256_unpacklo_epi8(x,y),hi=_mm256_unpackhi_epi8(x,y);
        store(p,_mm256_permute2x128_si256(lo,hi,0x20));
        store(p+32,_mm256_permute2x128_si256(lo,hi,0x31));
    }
    static U8 reduce(W x)noexcept{
        auto p=_mm_min_epu8(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
        p=_mm_min_epu8(_mm_srli_epi16(p,8),p);
        return U8(_mm_extract_epi16(_mm_minpos_epu16(_mm_and_si128(p,_mm_set1_epi16(255))),0));
    }
    static U64 win(W x,W y)noexcept{
        return U32(~U32(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(x,y),x))));
    }
    static U64 forks(W x,int gate)noexcept{
        return U32(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(x,splat(gate)),x)));
    }
    template<class L> static void link(L* d,const L* src,U64 pick_one,L col)noexcept{
        v128::B m=v128::B{1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
        for(int half=0;half<2;++half){
            U64 pk=pick_one>>(16*half);
            v128::B loc=__builtin_shufflevector(v128::splat(U8(pk)),v128::splat(U8(pk>>8)),
                0,1,2,3,4,5,6,7,16,17,18,19,20,21,22,23);
            auto mask=(v128::S)((m&loc)!=v128::B{});
            v128::select<0>(d+16*half,src+32*half,mask,col);
            v128::select<8>(d+16*half,src+32*half,mask,col);
            if constexpr(sizeof(L)==4){
                v128::select<4>(d+16*half,src+32*half,mask,col);
                v128::select<12>(d+16*half,src+32*half,mask,col);
            }
        }
    }
};
#elif O14A_V128
struct Wide {
    using W=v128::B;
    static constexpr int width=16;
    static W splat(int v)noexcept{return v128::splat(U8(v));}
    static W load(const U8* p)noexcept{return v128::rd(p);}
    static void store(U8* p,W x)noexcept{v128::wr(p,x);}
    static W least(W x,W y)noexcept{return v128::min(x,y);}
    static W most(W x,W y)noexcept{return v128::max(x,y);}
    static W minus(W x,W y)noexcept{return x-y;}
    static W add(W x,W y)noexcept{return least(v128::adds(x,y),splat(254));}
    static W sub(W x,W y)noexcept{return v128::blend_eq_u8(x,x-y,x,splat(255));}
    static W finite(W x,W y,W cost)noexcept{return v128::blend_eq_u8(splat(255),cost,x&y,splat(255));}
    static W cost(const Metric& m,W p)noexcept{
        return v128::perm(load(m.w[0]),p&splat(15))+v128::perm(load(m.w[1]),v128::shr4(p));
    }
    static W even_lane(W x,W y)noexcept{return v128::left(x,y);}
    static W odd_lane(W x,W y)noexcept{return v128::right(x,y);}
    static void interleave(U8* p,W x,W y)noexcept{store(p,v128::low(x,y));store(p+16,v128::high(x,y));}
    static U8 reduce(W x)noexcept{return v128::hmin(x);}
    static U64 win(W x,W y)noexcept{return v128::gt_mask_u8(x,y);}
    static U64 forks(W x,int gate)noexcept{return v128::le_mask_u8(x,splat(gate));}
    template<class L> static void link(L* d,const L* src,U64 pick_one,L col)noexcept{
        W m= W{1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
        W loc=__builtin_shufflevector(splat(U8(pick_one)),splat(U8(pick_one>>8)),0,1,2,3,4,5,6,7,16,17,18,19,20,21,22,23);
        auto mask=(v128::S)((m&loc)!=W{});
        v128::select<0>(d,src,mask,col);v128::select<8>(d,src,mask,col);
        if constexpr(sizeof(L)==4){v128::select<4>(d,src,mask,col);v128::select<12>(d,src,mask,col);}
    }
};
#else
using Wide=Scalar;
#endif

#if O14A_ZEN
struct OneNibble : Wide {
    static W cost(const Metric& m,W p)noexcept{
        auto a=_mm512_broadcast_i32x4(_mm_load_si128((const __m128i*)m.w[0]));
        return _mm512_shuffle_epi8(a,p);
    }
};
#endif

struct Level {int offset;U8 least;};
template<class Ops>
__attribute__((noinline)) Level forward(const Input& in,const Metric& m,const U8* src,U8* dst,Level prev) noexcept {
    const int h=in.states()/2;
    const auto inf=Ops::splat(255),low=Ops::splat(prev.least),total=Ops::splat(m.total);
    auto best=inf;
    // Pins are on trellis inputs. The forbidden destination is unreachable
    // from both predecessors and is excluded before computing the minimum.
    for(int j=0;j<h;j+=Ops::width){
        auto x=Ops::sub(Ops::load(src+j),low),y=Ops::sub(Ops::load(src+h+j),low);
        auto q=Ops::cost(m,Ops::load(in.map.pattern+j)),r=Ops::minus(total,q);
        auto z=m.pin==1?inf:Ops::finite(x,y,Ops::least(Ops::add(x,q),Ops::add(y,r)));
        auto o=m.pin==0?inf:Ops::finite(x,y,Ops::least(Ops::add(x,r),Ops::add(y,q)));
        best=Ops::least(best,Ops::least(z,o));
        Ops::interleave(dst+2*j,z,o);
    }
    return {prev.offset+prev.least,Ops::reduce(best)};
}
// V free binary inputs reach every state. With no pins, costs at
// rows V through K+R-1 are all finite. The tail uses the general rule.
template<class Ops>
struct Reached : Ops {
    using W=typename Ops::W;
    static constexpr bool kIsReachedFast=true;
    static W sub(W x,W y)noexcept{return Ops::minus(x,y);}
    static W finite(W,W,W cost)noexcept{return cost;}
};
template<class Ops>
inline Level advance(const Input& in,int t,const U8* src,U8* dst,Level prev) noexcept {
    const auto m=in.metric(t);
    if(!in.mask&&t>=in.c.v&&t<in.c.rows())return forward<Reached<Ops>>(in,m,src,dst,prev);
    return forward<Ops>(in,m,src,dst,prev);
}
struct Ignore {
    static constexpr int kVisKind = 0;
    template<class Ops>
#if defined(__clang__)
    __attribute__((always_inline)) inline
#endif
    void put(int,typename Ops::W,typename Ops::W)const noexcept {}
};
template<class Ops,class Visitor>
__attribute__((noinline)) Level backward(const Input& in,const Metric& m,const U8* src,U8* dst,Level prev,Visitor& visitor) noexcept {
    const int h=in.states()/2;
    if constexpr(Visitor::kVisKind==2){
        int best_s=255;
        for(int half=0;half<2;++half)for(int j=0;j<h;j+=Ops::width){
            const auto low=Ops::splat(prev.least),total=Ops::splat(m.total);
            const auto pin_z=Ops::splat(m.pin==1?255:0),pin_o=Ops::splat(m.pin==0?255:0);
            auto a=Ops::minus(Ops::load(src+2*j),low);
            auto b=Ops::minus(Ops::load(src+2*j+Ops::width),low);
            auto q=Ops::cost(m,Ops::load(in.map.pattern+j));
            if(half)q=Ops::minus(total,q);
            auto z=Ops::most(pin_z,Ops::add(Ops::even_lane(a,b),q));
            auto o=Ops::most(pin_o,Ops::add(Ops::odd_lane(a,b),Ops::minus(total,q)));
            auto v=Ops::least(z,o);
            best_s=mn(best_s,int(Ops::reduce(v)));
            Ops::store(dst+j+half*h,v);
            visitor.template put<Ops>(j+half*h,z,o);
        }
        return {prev.offset+prev.least,U8(best_s)};
    }
    const auto inf=Ops::splat(255),low=Ops::splat(prev.least),total=Ops::splat(m.total);
    const auto pin_z=Ops::splat(m.pin==1?255:0),pin_o=Ops::splat(m.pin==0?255:0);
    auto best=inf;
    // No forbidden arc may appear in a sidetrack or in regeneration.
    for(int half=0;half<2;++half)for(int j=0;j<h;j+=Ops::width){
        auto a=Ops::minus(Ops::load(src+2*j),low);
        auto b=Ops::minus(Ops::load(src+2*j+Ops::width),low);
        auto q=Ops::cost(m,Ops::load(in.map.pattern+j));
        if(half)q=Ops::minus(total,q);
        auto z=Ops::most(pin_z,Ops::add(Ops::even_lane(a,b),q));
        auto o=Ops::most(pin_o,Ops::add(Ops::odd_lane(a,b),Ops::minus(total,q)));
        auto v=Ops::least(z,o);best=Ops::least(best,v);
        Ops::store(dst+j+half*h,v);
        visitor.template put<Ops>(j+half*h,z,o);
    }
    return {prev.offset+prev.least,Ops::reduce(best)};
}
inline void start(U8* alpha,int states) noexcept {
    __builtin_memset(alpha,255,states);alpha[0]=0;
}
} // namespace zt_impl::multirate
