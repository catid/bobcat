namespace zt_impl::multirate {
struct alignas(64) Scheduled64 {
    static constexpr int Cap=Small::Cap, Window=16, Lanes=64, Depth=4;
    static_assert(K%Window==0 && Lanes*sizeof(U16)==Window*sizeof(U64));

    struct alignas(64) Trace {
        U8 beta[2][S];
        U8 saved[Depth-1][S];
        U64 choice[Window][S/64];
        U16 state[Lanes],answer[Lanes];
        struct Span {int start,stop; Level cost;};
        Span stack[Depth];

        // Window indices run backwards from the end. At depth zero we
        // reconstruct the endpoint from its zero boundary condition.
        template<class Ops>
        Level advance(const Input& in,int blocks,int depth,int hi,const U8* tail) noexcept {
            const auto v=stack[depth];
            int t=depth?(blocks-v.start)*Window:tail?in.c.k:in.c.length();
            if(depth)__builtin_memcpy(beta[t&1],saved[depth-1],in.states());
            else if(tail)__builtin_memcpy(beta[t&1],tail,in.states());
            else __builtin_memset(beta[t&1],0,in.states());
            Ignore unused;
            Level level=v.cost;
            while(t>hi){
                --t;
                level=backward<Ops>(in,in.metric(t),beta[(t+1)&1],beta[t&1],level,unused);
            }
            return level;
        }
        void emit_window(U64* plane,int count,int lo,int hi,int states) noexcept {
            for(int lane=0;lane<count;++lane){
                int st=state[lane];
                unsigned row=0;
                for(int i=lo;i<hi;++i){
                    const int bit=int(test(choice[i-lo],st))^int((plane[i]>>lane)&1u);
                    row|=unsigned(bit)<<(i-lo);
                    st=(st*2+bit)&(states-1);
                }
                answer[lane]=U16(row);
                state[lane]=U16(st);
            }
            // Every lane has consumed its deviations for the same window.
            // At most 64 x 16 bits replace its 16 x 64 bits in-place.
            __builtin_memcpy(plane+lo,answer,count*sizeof(U16));
        }
        template<class Ops>
        void recover(const Input& in,U64* plane,int count) noexcept {
            const int n=in.c.k,blocks=(n+Window-1)/Window;
            __builtin_memset(state,0,count*sizeof(U16));
            stack[0]={0,blocks,{}};
            // If a full metric row fits beyond all active windows, memoize
            // the suffix after the last data bit. The padded output window
            // ends strictly before this unused part of the plane.
            U8* tail=nullptr;
            if(blocks>1&&(K-blocks*Window)*int(sizeof(U64))>=in.states()){
                tail=reinterpret_cast<U8*>(plane+blocks*Window);
                auto level=advance<Ops>(in,blocks,0,n,nullptr);
                __builtin_memcpy(tail,beta[n&1],in.states());
                stack[0].cost=level;
            }
            for(int d=0;d>=0;){
                auto& frame=stack[d];
                if(d+1<Depth&&frame.start+1<frame.stop){
                    const int mid=frame.start+checkpoint_split(Depth-d,frame.stop-frame.start);
                    const int t=(blocks-mid)*Window;
                    const auto level=advance<Ops>(in,blocks,d,t,tail);
                    __builtin_memcpy(saved[d],beta[t&1],in.states());
                    stack[d+1]={mid,frame.stop,level};
                    frame.stop=mid;++d;
                }else{
                    // Visit windows in increasing input order to preserve
                    // state for each candidate, including the partial last row.
                    const int lo=(blocks-frame.stop)*Window,hi=mn(n,lo+Window);
                    auto level=advance<Ops>(in,blocks,d,hi,tail);
                    for(int j=hi-1;j>=lo;--j){
                        Mark mark{choice[j-lo]};
                        level=backward<Ops>(in,in.metric(j),beta[(j+1)&1],beta[j&1],level,mark);
                    }
                    emit_window(plane,count,lo,hi,in.states());
                    if(--frame.stop==frame.start)--d;
                }
            }
        }
    };
    struct Candidates {
        U64 plane[K];
        union {Search<Cap> search; Trace trace;};
    };
    Layout map;
    Graph<Cap> graph;
    union {Small::Build build; Candidates candidates;};
    Scheduled64() noexcept {}
    void decode(const wire::Format& c,const I8* rx,const U64* mask,const U64* bits,
                const Limits& l,auto& judge) noexcept {
        map.set(c);
        Input in{c,rx,mask,bits,map,l.scale};
        auto& a=use(build);
        if(in.states()>=2*Wide::width)a.construct<Wide>(in,l,graph);
        else a.construct<Scalar>(in,l,graph);
        auto& p=use(candidates);
        __builtin_memset(p.plane,0,c.k*sizeof(U64));
        const int limit=mn(Lanes,judge.budget-judge.checks_used);
        if(limit<=0)return;
        int count=0;
        use(p.search).walk(graph,l,[&](const U16* path,int depth){
            for(int i=0;i<depth&&path[i]<c.k;++i)p.plane[path[i]]|=U64(1)<<count;
            return ++count>=limit;
        });
        if(!count)return;
        auto& x=use(p.trace);
        if(in.states()>=2*Wide::width)x.recover<Wide>(in,p.plane,count);
        else x.recover<Scalar>(in,p.plane,count);
        for(int j=0;j<count&&judge.remaining();++j){
            U64 u[(K+63)/64];
            zero_bytes_novec(u, sizeof(u));
            for(int i=0;i<c.k;i+=Window){
                U16 val;
                const auto* src=reinterpret_cast<const U8*>(p.plane+i)+j*sizeof(U16);
                __builtin_memcpy(&val,src,sizeof val);
                u[i>>6]|=U64(val)<<(i&63);
            }
            if(judge.verify_candidate(u,nullptr))return;
        }
    }
};
static_assert(sizeof(Scheduled64)==sizeof(Small)&&sizeof(Scheduled64)<=32768);
}
