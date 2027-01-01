// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause

#include "fec_v2_spc.inl"
namespace short_impl {
using namespace ::bobcat::fec_detail::v2short;
template <class T> static inline void swap_val(T &a, T &b) noexcept {
    T tmp = a; a = b; b = tmp;
}
static inline int iabs(int x) noexcept { return x < 0 ? -x : x; }

#include "fec_v2_fwht.inl"
#include "fec_v2_alg.inl"
#include "fec_v2_trellis.inl"
} // namespace short_impl

static __attribute__((noinline)) void short_decode(
    int n, int k, Channel y, uint8_t *arena, Gate &gate, bool low, bool greedy,
    const uint8_t *cache) noexcept {
    using namespace short_impl;
    switch (v2::classify(n,k)) {
    case v2::Engine::Spc:
        spc_list::decode(n,y,arena,gate,greedy);
        break;
    case v2::Engine::Fwht:
        fwht::decode_fwht(n,k,y,arena,gate,greedy,cache);
        break;
    case v2::Engine::Algebraic: {
        AlgPlan w;
        if (cache) __builtin_memcpy(&w,cache,sizeof(w));
        else build_alg_plan(n,k,w);
        i8 q[kMaxN];
        for(int i=0;i<n;++i) q[i]=i8(y[i]);
        if (greedy) {
            Checks check=0;
            __builtin_memset(arena,0,(k+7)/8);
            for (int i=0;i<n;++i) {
                int pos=w.sys_perm[i];
                if (!q[pos]) return;
                if (q[pos]<0) {
                    check ^= w.column(pos);
                    if (i<k) flip_bit(arena,i);
                }
            }
            if (!check) gate.offer(arena);
        } else reinterpret_cast<DualOsd *>(arena)->run(w,q,gate,false);
        break;
    }
    case v2::Engine::Trellis:
        trellis::decode_trellis(n,k,y,arena,gate,low,greedy,cache);
        break;
    default: __builtin_trap();
    }
}
