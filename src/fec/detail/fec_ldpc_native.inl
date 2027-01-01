// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_ldpc_native_simd.inl"
#include "fec_ldpc_compact.inl"
#include "fec_ldpc_large.inl"
namespace native_search {

template <class T, bool Pack = false> struct Solver : Lane<T> {
    using Base = Lane<T>;
    using V = typename Base::V;
    using Base::byte;
    using Base::hard;
    using Base::L;
    using Base::load;
    using Base::negative;
    using Base::val;

    BC_INLINE int source(uint32_t off, int i) {
        if constexpr (Pack)
            return (off & 0x3ffffu) + (((off >> 18) + i) & 511u);
        return off + i;
    }
    // The Z=256 retry admits at most 128 failed checks across all rows.
    // Ordinary convergence testing still exits at the first failed strip.
    template <bool Retry = false>
    BC_KERNEL bool valid(const Graph &g, const Plan &p, const T *x) {
        static_assert(!Retry || (!byte && L <= 32));
        int budget = 128;
        for (int r = 0; r < g.rows(); ++r) {
            for (int i = 0; i < g.Z; i += L) {
                // Builder::append enforces six sockets per native half-rate check.
                auto read = [&](int j) { return load(x + source(p.check[6 * r + j], i)); };
                V parity = (read(0) ^ read(1)) ^ (read(2) ^ read(3)) ^ (read(4) ^ read(5));
                if constexpr (Retry) {
                    unsigned m = unsigned(Base::signs(parity));
                    m -= (m >> 1) & 0x55555555u;
                    m = (m & 0x33333333u) + ((m >> 2) & 0x33333333u);
                    budget -= int((((m + (m >> 4)) & 0x0f0f0f0fu) * 0x01010101u) >> 24);
                    if (budget < 0)
                        return false;
                } else if (negative(parity))
                    return false;
            }
        }
        return true;
    }
    BC_KERNEL void initialize(const Graph &g, const Plan &p, Channel y, T *x, T *work_area = nullptr) {
        const int z = g.Z;
        for (int c = 0; c < g.K + g.P; ++c) {
            const int offset = p.cut[c];
            T *d = x + p.slot(g, c);
#if BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            if (y.soft) {
                // No messages are live during the rotation.
                T *work = work_area ? work_area : x + p.elements;
                for (int i = 0; i < z; i += L) {
                    const auto *src = y.soft + c * z + i;
#if BOBCAT_FEC_TU_ISA == 2
                    if constexpr (byte) {
                        auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src));
                        auto m = _mm256_avg_epu8(_mm256_abs_epi8(a), _mm256_setzero_si256());
                        Base::put(work + i, V(_mm256_sign_epi8(m, a)));
                    } else {
                        auto a = _mm_max_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src)),
                                              _mm_set1_epi8(-127));
                        Base::put(work + i, V(_mm256_slli_epi16(_mm256_cvtepi8_epi16(a), 1)));
                    }
#elif BOBCAT_FEC_TU_ISA == 4
                    if constexpr (byte) {
                        auto a = vld1q_s8(src);
                        auto m = vrshrq_n_u8(vreinterpretq_u8_s8(vabsq_s8(a)), 1);
                        Base::put(work + i, V(vbslq_s8(vcltzq_s8(a), vnegq_s8((int8x16_t)m), (int8x16_t)m)));
                    } else {
                        auto a = vmax_s8(vld1_s8(src), vdup_n_s8(-127));
                        Base::put(work + i, V(vshll_n_s8(a, 1)));
                    }
#else
                    if constexpr (byte) {
                        auto a = _mm512_loadu_si512(src);
                        auto m = _mm512_avg_epu8(_mm512_abs_epi8(a), _mm512_setzero_si512());
                        _mm512_storeu_si512(work + i, _mm512_mask_sub_epi8(m, _mm512_movepi8_mask(a),
                                                                           _mm512_setzero_si512(), m));
                    } else {
                        auto a = _mm256_max_epi8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(src)),
                                                 _mm256_set1_epi8(-127));
                        _mm512_storeu_si512(work + i, _mm512_slli_epi16(_mm512_cvtepi8_epi16(a), 1));
                    }
#endif
                }
                __builtin_memcpy(d, work + offset, (z - offset) * sizeof(T));
                if (offset)
                    __builtin_memcpy(d + z - offset, work, offset * sizeof(T));
            } else
#endif
                for (int i = 0; i < z; ++i) {
                    int a = y.raw(c * z + ((i + offset) & (z - 1)));
                    d[i] = T(byte ? (a + 1 - (a < 0)) >> 1 : 2 * a);
                }
            if (!g.half() || c < 65 || c >= 127) {
                if (work_area)
                    Base::put(d + z, val(0));
                else
                    __builtin_memcpy(d + z, d, (p.stride - z) * sizeof(T));
            }
        }
        __builtin_memset(x + p.slot(g, g.K + g.P), 0, g.H * p.stride * sizeof(T));
        if (!work_area)
            __builtin_memset(x + p.elements, 0, (p.state_size(g) - p.elements) * sizeof(T));
    }
    BC_KERNEL void systematic(const Graph &g, const Plan &p, const T *x, B *trial) {
        for (int c = 0; c < g.K; ++c) {
            const T *src = x + c * p.stride;
            const int start = (-int(p.cut[c])) & (g.Z - 1);
            B *dst = trial + c * g.Z / 8;
            if constexpr (Pack) {
                for (int i = 0; i < g.Z; i += 64)
                    hard(src + ((start + i) & (g.Z - 1)), dst + i / 8, 64);
            } else
                hard(src + start, dst, g.Z);
        }
    }

    template <bool Box>
    BC_KERNEL void sweep(const Graph &g, const Plan &p, T *x, bool damp, [[maybe_unused]] B *temp) {
        for (int i = 0; i < g.rows(); ++i) {
            int r = byte ? i : i < g.H ? 64 + i : ((i - g.H) * 7 & 63);
            T *m = x + p.elements + r * p.row_stride;
            const Link *link = p.link + 6 * i;
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            Update<T>::template stripe<Box, Pack>(x, m, link, g.Z, unsigned(r - 1) < 63, damp,
                                                  reinterpret_cast<T *>(temp));
#else
            auto apply = [&]<int Lift>() {
                if (unsigned(r - 1) < 63)
                    Update<T>::template row<Box, Pack, true, Lift>(x, m, link, g.Z, damp);
                else
                    Update<T>::template row<Box, Pack, false, Lift>(x, m, link, g.Z, damp);
            };
#if BOBCAT_FEC_TU_ISA == 3
            // Constant strides keep the address work out of the two,
            // four and eight vector byte loops. Packed words use Z=512.
            if constexpr (Pack)
                apply.template operator()<512>();
            else if constexpr (byte) {
                if (g.Z == 128)
                    apply.template operator()<128>();
                else if (g.Z == 256)
                    apply.template operator()<256>();
                else
                    apply.template operator()<512>();
            } else
#endif
                apply.template operator()<0>();
#endif
        }
    }
    BC_INLINE V widen(const Y *src) {
#if BOBCAT_FEC_TU_ISA == 0
        return 3 * int(*src);
#else
        using Bytes = int8_t __attribute__((vector_size(width / 2)));
        Bytes a;
        __builtin_memcpy(&a, src, sizeof(a));
        return __builtin_convertvector(a, V) * val(3);
#endif
    }

    // Byte and word schedules have identical physical check coordinates.
    // The word messages remain indexed by natural row even when the sweep
    // visits rows in a different order. Expand high rows first, before
    // touching the posterior area. Each output row starts after its input.
    BC_KERNEL void transfer(const Graph &g, const Plan &p, Channel y, T *x, B *trial) {
        static_assert(!byte && L <= 32);
        const int z = g.Z;
        const auto &initial = find(g.n(), g.k())->regular;
        const Y *src = reinterpret_cast<const Y *>(x) + initial.elements;
        for (int r = g.rows() - 1; r >= 0; --r) {
            const Y *in = src + 6 * r * z;
            S *dst = x + p.elements + r * p.row_stride;
            if constexpr (Pack) {
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < z; i += L) {
                        const auto *s = in + 3 * j * z + i;
                        Triple10::pack(dst + 2 * j * z + i, z, widen(s), widen(s + z), widen(s + 2 * z));
                    }
            } else {
                for (int i = 0; i < 6 * z; i += L)
                    Base::put(dst + i, widen(in + i));
            }
        }

        // Restore the original Q4 information at word precision. Each
        // incoming magnitude is <= 168 and the maximum degree is 15.
        initialize(g, p, y, x, reinterpret_cast<S *>(trial));
        for (int r = 0; r < g.rows(); ++r) {
            S *msg = x + p.elements + r * p.row_stride;
            for (int j = 0; j < 6; ++j) {
                int e = r * 6 + j, c = g.edge[e].col;
                int base = p.slot(g, c);
                int offset = Pack ? p.check[e] >> 18 : p.check[e] - base;
                for (int i = 0; i < z; i += L) {
                    V value;
                    if constexpr (Pack) {
                        auto a = Triple10::unpack(msg + i + 2 * (j / 3) * z, z);
                        value = j % 3 == 0 ? a.x : j % 3 == 1 ? a.y : a.z;
                    } else
                        value = load(msg + i + j * z);
                    auto *dst = x + base + ((offset + i) & (z - 1));
                    Base::put(dst, load(dst) + value);
                }
            }
        }
        // A cyclic write can extend by at most L-1 lanes. The chain
        // interior has no rotation, so those columns never use a suffix.
        for (int c = 0; c < g.cols(); ++c) {
            if (c >= 65 && c < 127)
                continue;
            auto *dst = x + p.slot(g, c);
            Base::put(dst, load(dst) + load(dst + z));
            __builtin_memcpy(dst + z, dst, (p.stride - z) * sizeof(S));
        }
    }

    BC_KERNEL bool run(const Graph &g, const Plan &p, Channel y, T *x, B *trial, Gate &gate) {
        
        if constexpr (byte)
            initialize(g, p, y, x);
        else
            transfer(g, p, y, x, trial);
        const int last = byte ? smaller(2, int(gate.opts.effort)) : int(gate.opts.effort);
        int it = 0;
        for (int stage = !byte ? 3 : 0; stage <= last; ++stage) {
            gate.stage = gate.opts.verify_cb ? static_cast<bobcat_effort_t>(stage) : gate.opts.effort;
            const int cap = stage == 0 ? 44 : stage == 1 ? 76 : stage == 2 ? (g.Z == 512 ? 120 : 116) : 104;
            bool converged = false;
            while (it < cap) {
                ++it;
                if constexpr (byte) {
                    sweep<false>(g, p, x, false, trial);
                } else if (it <= 64) {
                    sweep<true>(g, p, x, it >= 14, trial);
                } else {
                    sweep<false>(g, p, x, false, trial);
                }
                if (!(it % (!byte ? 2 : 4)) && valid(g, p, x)) {
                    converged = true;
                    break;
                }
            }
            if (gate.opts.verify_cb || converged || stage == int(gate.opts.effort)) {
                systematic(g, p, x, trial);
                if (gate.offer(trial))
                    return true;
            }
            if constexpr (!byte && !Pack) {
                // DEEP exact history holds five words including the hard
                // slice. Never append when the fifth slot is occupied.
                if (g.Z == 256 && !converged && gate.opts.verify_cb && gate.diag.verify_calls < 5 &&
                    gate.diag.verify_calls < gate.cap && valid<true>(g, p, x)) {
                    for (int j = 0; j < 32; ++j)
                        sweep<false>(g, p, x, false, trial);
                    systematic(g, p, x, trial);
                    return gate.offer(trial);
                }
            }
            if (converged)
                break;
        }
        return false;
    }
};

BC_KERNEL bool decode(const Profile &profile, Channel y, B *arena, Gate &gate, bool low, bool greedy) {
    const auto &g = profile.graph;
    B *trial = nullptr;
    if (!low && !greedy) {
        trial = arena + profile.scratch(gate.opts.effort) - (int(gate.opts.effort) + 3) * (g.k() / 8);
        gate.exact = trial + g.k() / 8;
    }
    y.pack(0, g.n(), arena);
    if (consistent(g, arena)) {
        if (greedy && y.soft)
            for (int i = 0; i < g.n(); ++i)
                if (!y.soft[i])
                    return false;
        if (gate.offer(arena))
            return true;
    }
    if (greedy)
        return false;
    if (low) {
        if (g.Z == 256 && g.half())
            return Thirteen(g, y, arena).run(gate);
        if (g.n() == 16384)
            return Compact(half_low, y, arena).run(gate);
        return Seven::search(g, y, arena, gate);
    }
    if (g.half()) {
        if (Solver<Y>::run(g, profile.regular, y, reinterpret_cast<Y *>(arena), trial, gate))
            return true;
        if (gate.opts.effort != BOBCAT_EFFORT_DEEP)
            return false;
    }
    auto *x = reinterpret_cast<S *>(arena);
    if (g.Z == 512)
        return Solver<S, true>::run(g, profile.deep, y, x, trial, gate);
    return Solver<S>::run(g, profile.deep, y, x, trial, gate);
}
} // namespace native_search
#undef BC_KERNEL
#undef BC_INLINE
