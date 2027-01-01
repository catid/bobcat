// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause

namespace fwht {
struct List {
    int count, limit;
    u32 pinned, values;
    int score[64];
    u16 m[64];
    __attribute__((noinline)) void put(int cost, int a) noexcept {
        if ((u32(a) & pinned) != values) return;
        if (count == limit && cost >= score[count - 1]) return;
        if (count < limit) ++count;
        int i = count - 1;
        while (i && score[i - 1] > cost) {
            score[i] = score[i - 1];
            m[i] = m[i - 1];
            --i;
        }
        score[i] = cost;
        m[i] = a;
    }
};

struct Scratch {
    List list;
    int acc[2048];
    int v[4096];
};
static_assert(sizeof(Scratch) <= 32768);


static __attribute__((noinline)) void ranker(Scratch *s, Channel q, int n, int k,
                                             const u16 *c, int period) noexcept {
    auto &l = s->list;
    l.count = 0;
    for (int i = 0; i < period; ++i) s->acc[i] = 0;
    for (int j = 0; j < n; j += period) {
        int lim = (period < n - j) ? period : (n - j);
        for (int i = 0; i < lim; ++i) s->acc[i] += q[j + i];
    }
    const int b = (k < 12) ? (1 << k) : 4096;
    const int total = 1 << k;
    for (int hi = 0; hi < total; hi += b) {
        for (int i = 0; i < b; ++i) s->v[i] = 0;
        for (int i = 0; i < period; ++i) {
            int val = s->acc[i];
            s->v[c[i] & (b - 1)] += __builtin_parity(unsigned(hi & c[i])) ? -val : val;
        }
        int init = 1;
#if defined(__AVX512BW__)
        if (b >= 16) {
            for (int i = 0; i < b; i += 16) {
                auto x = _mm512_loadu_si512(s->v + i);
                auto apply = [](__m512i a, __m512i y, __mmask16 mask) {
                    return _mm512_mask_sub_epi32(_mm512_add_epi32(a, y), mask, y, a);
                };
                x = apply(x, _mm512_shuffle_epi32(x, _MM_PERM_CDAB), 0xaaaa);
                x = apply(x, _mm512_shuffle_epi32(x, _MM_PERM_BADC), 0xcccc);
                x = apply(x, _mm512_shuffle_i32x4(x, x, 0xb1), 0xf0f0);
                x = apply(x, _mm512_shuffle_i32x4(x, x, 0x4e), 0xff00);
                _mm512_storeu_si512(s->v + i, x);
            }
            init = 16;
        }
#elif defined(__ARM_NEON)
        if (b >= 4) {
            for (int i = 0; i < b; i += 4) {
                int32x4_t x = vld1q_s32(s->v + i);
                // Stage h=1: (0+1, 0-1, 2+3, 2-3)
                int32x4_t e = vtrn1q_s32(x, x);
                int32x4_t o = vtrn2q_s32(x, x);
                int32x4_t s1 = vaddq_s32(e, o);
                int32x4_t d1 = vsubq_s32(e, o);
                x = vtrn1q_s32(s1, d1);
                // Stage h=2: (0+2, 1+3, 0-2, 1-3)
                int32x2_t lo = vget_low_s32(x);
                int32x2_t hi2 = vget_high_s32(x);
                x = vcombine_s32(vadd_s32(lo, hi2), vsub_s32(lo, hi2));
                vst1q_s32(s->v + i, x);
            }
            init = 4;
        }
#elif defined(__wasm_simd128__)
        if (b >= 4) {
            for (int i = 0; i < b; i += 4) {
                v128_t x = wasm_v128_load(s->v + i);
                v128_t e = wasm_i32x4_shuffle(x, x, 0, 0, 2, 2);
                v128_t o = wasm_i32x4_shuffle(x, x, 1, 1, 3, 3);
                v128_t s1 = wasm_i32x4_add(e, o);
                v128_t d1 = wasm_i32x4_sub(e, o);
                x = wasm_i32x4_shuffle(s1, d1, 0, 4, 2, 6);
                v128_t lo = wasm_i32x4_shuffle(x, x, 0, 1, 0, 1);
                v128_t hi2 = wasm_i32x4_shuffle(x, x, 2, 3, 2, 3);
                v128_t s2 = wasm_i32x4_add(lo, hi2);
                v128_t d2 = wasm_i32x4_sub(lo, hi2);
                x = wasm_i32x4_shuffle(s2, d2, 0, 1, 6, 7);
                wasm_v128_store(s->v + i, x);
            }
            init = 4;
        }
#endif
        for (int h = init; h < b; h <<= 1) {
            for (int j = 0; j < b; j += 2 * h) {
                int i = j;
#if defined(__AVX512BW__)
                for (; i + 16 <= j + h; i += 16) {
                    __m512i x = _mm512_loadu_si512(s->v + i);
                    __m512i y = _mm512_loadu_si512(s->v + i + h);
                    _mm512_storeu_si512(s->v + i, _mm512_add_epi32(x, y));
                    _mm512_storeu_si512(s->v + i + h, _mm512_sub_epi32(x, y));
                }
#elif defined(__ARM_NEON)
                for (; i + 4 <= j + h; i += 4) {
                    int32x4_t x = vld1q_s32(s->v + i);
                    int32x4_t y = vld1q_s32(s->v + i + h);
                    vst1q_s32(s->v + i, vaddq_s32(x, y));
                    vst1q_s32(s->v + i + h, vsubq_s32(x, y));
                }
#elif defined(__wasm_simd128__)
                for (; i + 4 <= j + h; i += 4) {
                    v128_t x = wasm_v128_load(s->v + i);
                    v128_t y = wasm_v128_load(s->v + i + h);
                    wasm_v128_store(s->v + i, wasm_i32x4_add(x, y));
                    wasm_v128_store(s->v + i + h, wasm_i32x4_sub(x, y));
                }
#endif
                for (; i < j + h; ++i) {
                    int x = s->v[i], y = s->v[i + h];
                    s->v[i] = x + y;
                    s->v[i + h] = x - y;
                }
            }
        }
        int i = 0;
#if defined(__AVX512BW__)
        for (; i + 16 <= b; i += 16) {
            __m512i x = _mm512_loadu_si512(s->v + i);
            unsigned hits = (l.count < l.limit)
                ? 65535u
                : _mm512_cmpgt_epi32_mask(x, _mm512_set1_epi32(-l.score[l.limit - 1]));
            for (; hits; hits &= hits - 1u) {
                int j = i + __builtin_ctz(hits);
                l.put(-s->v[j], j + hi);
            }
        }
#elif defined(__ARM_NEON)
        for (; i + 4 <= b; i += 4) {
            if (l.count == l.limit) {
                int32x4_t x = vld1q_s32(s->v + i);
                int32x4_t cut = vdupq_n_s32(-l.score[l.limit - 1]);
                if (vmaxvq_u32(vcgtq_s32(x, cut)) == 0u) continue;
            }
            for (int r = 0; r < 4; ++r)
                l.put(-s->v[i + r], i + r + hi);
        }
#elif defined(__wasm_simd128__)
        for (; i + 4 <= b; i += 4) {
            if (l.count == l.limit) {
                v128_t x = wasm_v128_load(s->v + i);
                v128_t cut = wasm_i32x4_splat(-l.score[l.limit - 1]);
                if (!wasm_v128_any_true(wasm_i32x4_gt(x, cut))) continue;
            }
            for (int r = 0; r < 4; ++r)
                l.put(-s->v[i + r], i + r + hi);
        }
#endif
        for (; i < b; ++i) l.put(-s->v[i], i + hi);
    }
}
static __attribute__((noinline)) bool decode_fwht(int n, int k, Channel q, uint8_t *arena,
                                                  Gate &gate, bool greedy, const uint8_t *cache) noexcept {
    FwhtPlan w;
    if (cache) __builtin_memcpy(&w, cache, sizeof(w));
    else       build_fwht_plan(n, k, w);

    u32 pinned_mask = 0, pinned_vals = 0;
    if (gate.opts.known_mask) {
        for (int i = 0; i < k; ++i) {
            if (bit_bytes(gate.opts.known_mask, i)) {
                pinned_mask |= u32(1) << i;
                pinned_vals |= u32(bit_bytes(gate.opts.known_bits, i)) << i;
            }
        }
    }

    // Fast hard-slice greedy check (uses < 1 KiB RAM, covers GREEDY_ONLY & clean frames!)
    {
        u32 u = 0;
        bool ok = true;
        for (int i = 0; i < k; ++i) {
            const int s = q[w.sys_pos[i]];
            if (greedy && !s) { ok = false; break; }
            int b = s < 0;
            if ((pinned_mask >> i) & 1u) {
                const int fb = int((pinned_vals >> i) & 1u);
                if (greedy && fb != b) { ok = false; break; }
                b = fb;
            }
            u |= u32(b) << i;
        }
        if (ok) {
            for (int j = 0; j < n; ++j) {
                if (!q[j] || parity32(u & w.col[j%w.period]) != (q[j] < 0)) {
                    ok = false; break;
                }
            }
        }
        if (ok) {
            u8 msg[2] = {u8(u & 255u), u8(u >> 8)};
            if (gate.offer(msg)) return true;
        }
        if (greedy) return false;
    }

    // Exact split-FWHT over 4,096 int32 bins (16,384 B)

    auto *s = reinterpret_cast<Scratch *>(arena);
    s->list.pinned = pinned_mask;
    s->list.values = pinned_vals;
    s->list.limit = gate.opts.verify_cb ? int(gate.cap) : 1;
    ranker(s,q,n,k,w.col,w.period);
    for (int i = 0; i < s->list.count; ++i) {
        u16 m = s->list.m[i];
        u8 msg[2] = {u8(m), u8(m >> 8)};
        if (gate.offer(msg)) return true;
    }
    return false;
}
} // namespace fwht
