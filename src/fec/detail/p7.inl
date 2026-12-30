namespace zt_impl {
// Balanced, Compact (32 KiB L1), and Deep memory lifetimes for P7 (512, 256).
// ULTRA_FAST and FAST now run on the unified 6-ISA u8 half-gap + IDA* engine (`fec_fast_u8.inl`).
using Prefix = WavePrefix<11,7,1536,256,2048,10,16,2,8,0,1,4,2>;
using Full = WaveDense<11,7,256,4480,6,1>;
using Compact = Canal<11,7,2255,3,256,32,3,2,p7_gen,2,0,112,6,8,true>;
using Thorough = Paged<11,7,256,16500,4,true>;
static_assert(sizeof(Compact)<=32768 && sizeof(Thorough)<=524288);
static_assert(Full::Bank >= Prefix::Bank && (Prefix::Bank%64)==0);
static_assert(Full::Bank-Full::Tail >= (Full::Steps-1)*(1024-256)+1024-11*256);

constexpr int fast_nodes=760, fast_steps=1630;
constexpr int balanced_nodes=4270, balanced_steps=8660;
inline constexpr Limits fast_limits{102,fast_nodes,fast_steps,9,8,0,-128};
inline constexpr Limits pinned_fast{102,1536,3120,9,8,0,-128};
inline constexpr Limits mid_limits{115,balanced_nodes,balanced_steps,7,8,-7,20};
inline constexpr Limits tiny_limits{84,2255,7780,13,7,-9,22};
inline constexpr Limits deep_limits{124,16450,48500,5,8,-7,31};

struct alignas(64) Middle {
    alignas(64) U64 bank[Full::Bank/8];
    Observations obs;
    WaveSeen seen;
    union {Prefix first; Full next;};
    Middle() noexcept {}
    bool begin(const Format& c,const I8* rx,auto& judge,int first_cap) noexcept {
        auto& a=use(first);
        a.seen[0].n=0;
        a.max_first=first_cap;
        return a.decode(reinterpret_cast<I8*>(bank),c,rx,c.count?pinned_fast:fast_limits,judge,nullptr);
    }
    bool resume(const Format& c,const I8* rx,auto& judge) noexcept {
        if(!judge.remaining()) return false;
        int sum=0;
        for(int j=0;j<c.n;++j) sum+=mag(rx[j]);
        const int energy=(sum*8+c.n/2)/c.n;
        const int upper=guide(c.n,c.k-c.count/2,rx,first.score,mid_limits.radius,mid_limits.guided);
        const int limit=mx(12,first.stat.radius+31+mn(16,c.count/2)+(mn(208,energy)-164)*4/8);
        obs=first.obs;
        seen.n=first.seen[0].n;
        for(int j=0;j<seen.n;++j)__builtin_memcpy(seen.w[j],first.seen[0].w[j],32);
        auto& b=use(next);
        b.obs=obs;
        b.seen[0].n=seen.n;
        for(int j=0;j<seen.n;++j)__builtin_memcpy(b.seen[0].w[j],seen.w[j],32);
        for(int j=0;j<1024;++j) b.m.forward.pattern[j]=U8(__builtin_parity((2*j)&c.g.a)+2*__builtin_parity((2*j)&c.g.b));
        b.wanted=mn(upper,limit);
        b.backward(bank,c,mid_limits);
        return b.search(bank,c,mid_limits,judge,nullptr);
    }
};
static_assert(sizeof(Middle)<=524288);
}
