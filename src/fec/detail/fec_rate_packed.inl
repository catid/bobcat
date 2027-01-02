// SPDX-License-Identifier: BSD-3-Clause
// Low-memory layered decoding. Store either edge nibbles for one residue
// class, or two minima, an index and signs per check for the entire graph.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("no-tree-loop-distribute-patterns","no-tree-pre","no-tree-loop-im","no-move-loop-invariants","no-code-hoisting","no-schedule-insns","no-schedule-insns2","no-gcse")
#endif
namespace packed {
using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8  = int8_t;
using i16 = int16_t;


constexpr int MAX_COLS = max_columns, MAX_ROWS = max_columns, MAX_EDGES = max_edges;
constexpr int MAX_DEG = max_degree, MAX_SPAN = 384, LOCAL_HARD = local_bytes;
#if defined(__AVX512BW__)
static constexpr int VL16 = 32;
using V16 = __m512i;
using M16 = __mmask32;
static inline __attribute__((always_inline)) V16 v16_zero() { return _mm512_setzero_si512(); }
static inline __attribute__((always_inline)) V16 v16_set1(i16 x) { return _mm512_set1_epi16(x); }
static inline __attribute__((always_inline)) V16 v16_load(const i16 *p) { return _mm512_loadu_si512(p); }
static inline __attribute__((always_inline)) void v16_store(i16 *p, V16 v) { _mm512_storeu_si512(p, v); }
static inline __attribute__((always_inline)) V16 v16_mul(V16 a, V16 b) { return _mm512_mullo_epi16(a, b); }
static inline __attribute__((always_inline)) V16 v16_add(V16 a, V16 b) { return _mm512_add_epi16(a, b); }
static inline __attribute__((always_inline)) V16 v16_sub(V16 a, V16 b) { return _mm512_sub_epi16(a, b); }
static inline __attribute__((always_inline)) V16 v16_min(V16 a, V16 b) { return _mm512_min_epi16(a, b); }
static inline __attribute__((always_inline)) V16 v16_max(V16 a, V16 b) { return _mm512_max_epi16(a, b); }
static inline __attribute__((always_inline)) V16 v16_abs(V16 a) { return _mm512_abs_epi16(a); }
static inline __attribute__((always_inline)) V16 v16_srai(V16 a, int n) { return _mm512_srai_epi16(a, n); }
static inline __attribute__((always_inline)) V16 v16_srli(V16 a, int n) { return _mm512_srli_epi16(a, n); }
static inline __attribute__((always_inline)) V16 v16_slli(V16 a, int n) { return _mm512_slli_epi16(a, n); }
static inline __attribute__((always_inline)) V16 v16_and(V16 a, V16 b) { return _mm512_and_si512(a, b); }
static inline __attribute__((always_inline)) V16 v16_or(V16 a, V16 b) { return _mm512_or_si512(a, b); }
static inline __attribute__((always_inline)) M16 v16_lt(V16 a, V16 b) { return _mm512_cmplt_epi16_mask(a, b); }
static inline __attribute__((always_inline)) M16 v16_ge(V16 a, V16 b) { return _mm512_cmpge_epi16_mask(a, b); }
static inline __attribute__((always_inline)) M16 v16_eq(V16 a, V16 b) { return _mm512_cmpeq_epi16_mask(a, b); }
static inline __attribute__((always_inline)) M16 v16_neg_mask(V16 a) { return _mm512_cmplt_epi16_mask(a, _mm512_setzero_si512()); }
static inline __attribute__((always_inline)) V16 v16_blend(M16 m, V16 if_true, V16 if_false) { return _mm512_mask_blend_epi16(m, if_false, if_true); }
static inline __attribute__((always_inline)) V16 v16_neg_if(V16 mag, M16 neg) { return _mm512_mask_sub_epi16(mag, neg, _mm512_setzero_si512(), mag); }
static inline __attribute__((always_inline)) V16 v16_add_mask(V16 a, M16 m, V16 b) { return _mm512_mask_add_epi16(a, m, a, b); }
static inline __attribute__((always_inline)) V16 v16_load_u8_zext(const u8 *p) {
    return _mm512_cvtepu8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(p)));
}
static inline __attribute__((always_inline)) V16 v16_load_i8_sext(const i8 *p) {
    return _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(p)));
}
static inline __attribute__((always_inline)) void v16_store_u8_trunc(u8 *p, V16 v) {
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(p), _mm512_cvtepi16_epi8(v));
}
static inline __attribute__((always_inline)) u32 m16_to_u32(M16 m) { return u32(m); }
static inline __attribute__((always_inline)) M16 u32_to_m16(u32 x) { return M16(x); }
static inline __attribute__((always_inline)) V16 v16_lut16_i16(V16 idx, const i16 tbl[16]) {
    __m512i t = _mm512_broadcast_i64x4(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(tbl)));
    return _mm512_permutexvar_epi16(idx, t);
}
#elif defined(__ARM_NEON)
static constexpr int VL16 = 8;
using V16 = int16x8_t;
using M16 = uint16x8_t;
static inline __attribute__((always_inline)) V16 v16_zero() { return vdupq_n_s16(0); }
static inline __attribute__((always_inline)) V16 v16_set1(i16 x) { return vdupq_n_s16(x); }
static inline __attribute__((always_inline)) V16 v16_load(const i16 *p) { return vld1q_s16(p); }
static inline __attribute__((always_inline)) void v16_store(i16 *p, V16 v) { vst1q_s16(p, v); }
static inline __attribute__((always_inline)) V16 v16_mul(V16 a, V16 b) { return vmulq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_add(V16 a, V16 b) { return vaddq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_sub(V16 a, V16 b) { return vsubq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_min(V16 a, V16 b) { return vminq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_max(V16 a, V16 b) { return vmaxq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_abs(V16 a) { return vabsq_s16(a); }
static inline __attribute__((always_inline)) V16 v16_srai(V16 a, int n) {
    switch (n) {
        case 1: return vshrq_n_s16(a, 1);
        case 2: return vshrq_n_s16(a, 2);
        case 3: return vshrq_n_s16(a, 3);
        case 4: return vshrq_n_s16(a, 4);
        default: return vshlq_s16(a, vdupq_n_s16(i16(-n)));
    }
}
static inline __attribute__((always_inline)) V16 v16_srli(V16 a, int n) {
    switch (n) {
        case 1: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 1));
        case 2: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 2));
        case 3: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 3));
        case 4: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 4));
        case 5: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 5));
        case 6: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 6));
        case 7: return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), 7));
        default: return vreinterpretq_s16_u16(vshlq_u16(vreinterpretq_u16_s16(a), vdupq_n_s16(i16(-n))));
    }
}
static inline __attribute__((always_inline)) V16 v16_slli(V16 a, int n) {
    switch (n) {
        case 1: return vshlq_n_s16(a, 1);
        case 2: return vshlq_n_s16(a, 2);
        case 3: return vshlq_n_s16(a, 3);
        case 4: return vshlq_n_s16(a, 4);
        case 5: return vshlq_n_s16(a, 5);
        case 6: return vshlq_n_s16(a, 6);
        case 7: return vshlq_n_s16(a, 7);
        default: return vshlq_s16(a, vdupq_n_s16(i16(n)));
    }
}
static inline __attribute__((always_inline)) V16 v16_and(V16 a, V16 b) { return vandq_s16(a, b); }
static inline __attribute__((always_inline)) V16 v16_or(V16 a, V16 b) { return vorrq_s16(a, b); }
static inline __attribute__((always_inline)) M16 v16_lt(V16 a, V16 b) { return vcltq_s16(a, b); }
static inline __attribute__((always_inline)) M16 v16_ge(V16 a, V16 b) { return vcgeq_s16(a, b); }
static inline __attribute__((always_inline)) M16 v16_eq(V16 a, V16 b) { return vceqq_s16(a, b); }
static inline __attribute__((always_inline)) M16 v16_neg_mask(V16 a) { return vcltzq_s16(a); }
static inline __attribute__((always_inline)) V16 v16_blend(M16 m, V16 if_true, V16 if_false) { return vbslq_s16(m, if_true, if_false); }
static inline __attribute__((always_inline)) V16 v16_neg_if(V16 mag, M16 neg) { return vbslq_s16(neg, vnegq_s16(mag), mag); }
static inline __attribute__((always_inline)) V16 v16_add_mask(V16 a, M16 m, V16 b) { return vaddq_s16(a, vandq_s16(vreinterpretq_s16_u16(m), b)); }
static inline __attribute__((always_inline)) V16 v16_load_u8_zext(const u8 *p) { return vreinterpretq_s16_u16(vmovl_u8(vld1_u8(p))); }
static inline __attribute__((always_inline)) V16 v16_load_i8_sext(const i8 *p) { return vmovl_s8(vld1_s8(p)); }
static inline __attribute__((always_inline)) void v16_store_u8_trunc(u8 *p, V16 v) { vst1_u8(p, vmovn_u16(vreinterpretq_u16_s16(v))); }
static inline __attribute__((always_inline)) u32 m16_to_u32(M16 m) {
    // Comparison lanes are all ones or zero. Narrow before weighting
    // so the weights fit in a call-preserved D register.
    const uint8x8_t w = {1, 2, 4, 8, 16, 32, 64, 128};
    return u32(vaddv_u8(vand_u8(vmovn_u16(m), w)));
}
static inline __attribute__((always_inline)) M16 u32_to_m16(u32 x) {
    const uint8x8_t w = {1, 2, 4, 8, 16, 32, 64, 128};
    auto bits = vtst_u8(vdup_n_u8(uint8_t(x)), w);
    return vreinterpretq_u16_s16(vmovl_s8(vreinterpret_s8_u8(bits)));
}
static inline __attribute__((always_inline)) V16 v16_lut16_i16(V16 idx, const i16 tbl[16]) {
    uint8x8_t id8 = vmovn_u16(vreinterpretq_u16_s16(idx));
    uint8x16x2_t t = vld2q_u8(reinterpret_cast<const uint8_t *>(tbl));
    uint8x8_t lo = vqtbl1_u8(t.val[0], id8);
    uint8x8_t hi = vqtbl1_u8(t.val[1], id8);
    return vreinterpretq_s16_u8(vzip1q_u8(vcombine_u8(lo, lo), vcombine_u8(hi, hi)));
}
#else
static constexpr int VL16 = 8;
struct V16 { i16 d[8]; };
struct M16 { u8 m; };
static inline __attribute__((always_inline)) V16 v16_zero() { V16 r{}; return r; }
static inline __attribute__((always_inline)) V16 v16_set1(i16 x) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = x; return r; }
static inline __attribute__((always_inline)) V16 v16_load(const i16 *p) { V16 r; std::memcpy(r.d, p, 16); return r; }
static inline __attribute__((always_inline)) void v16_store(i16 *p, V16 v) { std::memcpy(p, v.d, 16); }
static inline __attribute__((always_inline)) V16 v16_mul(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] * b.d[i]); return r; }
static inline __attribute__((always_inline)) V16 v16_add(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] + b.d[i]); return r; }
static inline __attribute__((always_inline)) V16 v16_sub(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] - b.d[i]); return r; }
static inline __attribute__((always_inline)) V16 v16_min(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = a.d[i] < b.d[i] ? a.d[i] : b.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_max(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = a.d[i] > b.d[i] ? a.d[i] : b.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_abs(V16 a) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = a.d[i] < 0 ? i16(-a.d[i]) : a.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_srai(V16 a, int n) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] >> n); return r; }
static inline __attribute__((always_inline)) V16 v16_srli(V16 a, int n) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(u16(a.d[i]) >> n); return r; }
static inline __attribute__((always_inline)) V16 v16_slli(V16 a, int n) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(u16(a.d[i]) << n); return r; }
static inline __attribute__((always_inline)) V16 v16_and(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] & b.d[i]); return r; }
static inline __attribute__((always_inline)) V16 v16_or(V16 a, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(a.d[i] | b.d[i]); return r; }
static inline __attribute__((always_inline)) M16 v16_lt(V16 a, V16 b) { u8 m = 0; for (int i = 0; i < 8; ++i) if (a.d[i] < b.d[i]) m |= u8(1u << i); return {m}; }
static inline __attribute__((always_inline)) M16 v16_ge(V16 a, V16 b) { u8 m = 0; for (int i = 0; i < 8; ++i) if (a.d[i] >= b.d[i]) m |= u8(1u << i); return {m}; }
static inline __attribute__((always_inline)) M16 v16_eq(V16 a, V16 b) { u8 m = 0; for (int i = 0; i < 8; ++i) if (a.d[i] == b.d[i]) m |= u8(1u << i); return {m}; }
static inline __attribute__((always_inline)) M16 v16_neg_mask(V16 a) { u8 m = 0; for (int i = 0; i < 8; ++i) if (a.d[i] < 0) m |= u8(1u << i); return {m}; }
static inline __attribute__((always_inline)) V16 v16_blend(M16 m, V16 t, V16 f) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = (m.m & (1u << i)) ? t.d[i] : f.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_neg_if(V16 mag, M16 neg) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = (neg.m & (1u << i)) ? i16(-mag.d[i]) : mag.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_add_mask(V16 a, M16 m, V16 b) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = (m.m & (1u << i)) ? i16(a.d[i] + b.d[i]) : a.d[i]; return r; }
static inline __attribute__((always_inline)) V16 v16_load_u8_zext(const u8 *p) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(p[i]); return r; }
static inline __attribute__((always_inline)) V16 v16_load_i8_sext(const i8 *p) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = i16(p[i]); return r; }
static inline __attribute__((always_inline)) void v16_store_u8_trunc(u8 *p, V16 v) { for (int i = 0; i < 8; ++i) p[i] = u8(v.d[i]); }
static inline __attribute__((always_inline)) u32 m16_to_u32(M16 m) { return m.m; }
static inline __attribute__((always_inline)) M16 u32_to_m16(u32 x) { return {u8(x & 255u)}; }
static inline __attribute__((always_inline)) V16 v16_lut16_i16(V16 idx, const i16 tbl[16]) { V16 r; for (int i = 0; i < 8; ++i) r.d[i] = tbl[idx.d[i] & 15]; return r; }
#endif

static inline __attribute__((always_inline)) V16 load_u8_cyclic(const u8 *p, int pos, int len) {
    if (pos + VL16 <= len) return v16_load_u8_zext(p + pos);
    alignas(64) u8 tmp[VL16];
    int r = len - pos;
    for (int i = 0; i < VL16; ++i)
        tmp[i] = p[i < r ? pos + i : i - r];
    return v16_load_u8_zext(tmp);
}

static inline __attribute__((always_inline)) V16 load_i16_cyclic(const i16 *p, int pos, int len) {
    if (pos + VL16 <= len) return v16_load(p + pos);
    alignas(64) i16 tmp[VL16];
    int r = len - pos;
    for (int i = 0; i < VL16; ++i)
        tmp[i] = p[i < r ? pos + i : i - r];
    return v16_load(tmp);
}

static inline __attribute__((always_inline)) void add_i16_cyclic(i16 *p, int pos, int len, V16 delta, i16 *tmp) {
    if (pos + VL16 <= len) {
        v16_store(p + pos, v16_add(v16_load(p + pos), delta));
        return;
    }
    // Once the row is staged, the channel buffer is free for the wraparound.
    int r = len - pos;
    for (int i = 0; i < VL16; ++i)
        tmp[i] = p[i < r ? pos + i : i - r];
    v16_store(tmp, v16_add(v16_load(tmp), delta));
    for (int i = 0; i < VL16; ++i)
        p[i < r ? pos + i : i - r] = tmp[i];
}

static inline __attribute__((always_inline)) u32 load_bits_cyclic(const u8 *bits, int pos, int len) {
    int byte_pos = pos >> 3;
    int bit_off  = pos & 7;
    int nbytes   = len >> 3;
    if constexpr (VL16 == 32) {
        u64 w = 0;
        if (byte_pos + 5 <= nbytes) {
            std::memcpy(&w, bits + byte_pos, 5);
        } else {
            u8 tmp[8]{};
            for (int i = 0; i < 5; ++i) tmp[i] = bits[(byte_pos + i) % nbytes];
            std::memcpy(&w, tmp, 5);
        }
        return u32((w >> bit_off) & 0xffffffffu);
    } else {
        if (byte_pos + 2 <= nbytes) {
            u16 w16 = 0;
            std::memcpy(&w16, bits + byte_pos, 2);
            return u32((w16 >> bit_off) & 0xffu);
        } else {
            u16 w16 = u16(bits[byte_pos]) | (u16(bits[(byte_pos + 1) % nbytes]) << 8);
            return u32((w16 >> bit_off) & 0xffu);
        }
    }
}

static inline __attribute__((always_inline)) void store_bits_aligned(u8 *bits, int l, u32 m) {
    if constexpr (VL16 == 32) std::memcpy(bits + (l >> 3), &m, 4);
    else                      bits[l >> 3] = u8(m);
}

static inline __attribute__((always_inline)) V16 combine_box(V16 a, V16 b) {
    V16 z = v16_zero();
    V16 diff = v16_abs(v16_sub(a, b));
    V16 sum  = v16_add(a, b);
    V16 fd = v16_add(v16_srai(v16_max(z, v16_sub(v16_set1(20), diff)), 2),
                     v16_srai(v16_max(z, v16_sub(v16_set1(48), diff)), 3));
    V16 fs = v16_add(v16_srai(v16_max(z, v16_sub(v16_set1(20), sum)), 2),
                     v16_srai(v16_max(z, v16_sub(v16_set1(48), sum)), 3));
    return v16_max(z, v16_add(v16_sub(v16_min(a, b), fd), fs));
}

static inline __attribute__((always_inline)) V16 adjust_min(V16 a, V16 b, i16 gap) {
    V16 z = v16_zero();
    V16 corr = v16_srai(v16_max(z, v16_sub(v16_set1(gap), v16_sub(b, a))), 2);
    return v16_max(z, v16_sub(a, corr));
}

static inline __attribute__((always_inline)) V16 scale_clamp_vec(V16 raw, int ch_scale_num, i16 cap_v) {
    V16 v = v16_max(raw, v16_set1(-127));
    if (ch_scale_num == 4)
        v = v16_add(v, v);
    else if (ch_scale_num == 6)
        v = v16_add(v16_add(v, v), v);
    else if (ch_scale_num & 1) {
        V16 round = v16_blend(v16_neg_mask(v), v16_zero(), v16_set1(1));
        V16 half = v16_srai(v16_add(v, round), 1);
        v = ch_scale_num == 3 ? v16_add(v, half) : half;
    }
    return v16_min(v16_set1(cap_v), v16_max(v16_set1(i16(-cap_v)), v));
}

// -----------------------------------------------------------------------------
// Column adjacency for reconstructing check messages on demand.
// -----------------------------------------------------------------------------
struct Graph {
    const Match &m;
    const Layout &p;
    const Base *b = nullptr;
    int n = 0, k = 0, length = 0, first = 0, z = 0;
    int wire_groups = 1, wire_span = 0;
    int cols = 0, rows = 0, edges = 0, max_deg = 0;

    int shared_cnt = 0;

    u16 edge_rot[MAX_EDGES];
    u16 edge_sh[MAX_EDGES];
    u8  edge_side[MAX_EDGES];
    u8  edge_col[MAX_EDGES];
    u8  edge_row[MAX_EDGES];
    u8  edge_pos[MAX_EDGES];

    u16 col_start[MAX_COLS + 1];
    u16 col_edges[MAX_EDGES];
    u8  col_present[MAX_COLS];
    i8  col_shared[MAX_COLS];


    const Input &input;

    explicit Graph(const Input &in) : m(in.m), p(in.p), input(in) {
        n = in.n;
        k = in.k;
        b = m.base;
        z = m.z;
        wire_groups = m.parts;
        wire_span = z / wire_groups;
        length = m.period(n, k);
        first  = m.first(k);
        cols   = b->cols();
        rows   = b->rows();
        edges  = b->size();
        shared_cnt = m.shared_count();

        int deg[MAX_COLS]{};
        std::memset(col_present, 0, sizeof(col_present));
        max_deg = 0;
        for (int r = 0; r < rows; ++r) {
            int d = b->start[r + 1] - b->start[r];
            if (d > max_deg) max_deg = d;
            for (int j = b->start[r]; j < b->start[r + 1]; ++j) {
                int c = b->edge[j].col;
                int rot = p.rotation[j];
                edge_rot[j]  = u16(rot);
                edge_sh[j]   = u16(rot / wire_groups);
                edge_side[j] = u8(rot % wire_groups);
                edge_col[j]  = u8(c);
                edge_row[j]  = u8(r);
                edge_pos[j]  = u8(j - b->start[r]);
                col_present[c] |= u8(1u << edge_side[j]);
                ++deg[c];
            }
        }
        col_start[0] = 0;
        for (int c = 0; c < cols; ++c) {
            col_start[c + 1] = u16(col_start[c] + deg[c]);
            col_shared[c] = i8(m.shared(c));
        }
        int cur[MAX_COLS]{};
        for (int j = 0; j < edges; ++j) {
            int c = edge_col[j];
            col_edges[col_start[c] + cur[c]++] = u16(j);
        }
    }

    // The packed check levels can round all corrections to zero when even
    // the strongest Q8 observation is below half a unit. Only after all
    // ordinary verified passes fail, try the direct frame at Q6 precision.
    int retry_scale() const {
        const int s = input.y.llr_frac_bits;
        return input.y.q8 && length == n && s >= 8 ? (4 << (s - 6)) : 0;
    }

    // Only directly mapped wire columns can bypass folding and pinning.
    // For a split column, gather just the requested residue into dst.
    __attribute__((noinline)) bool stream_column(int c, int groups, int rc, int wrap,
                                                int scale, i16 limit, i16 *dst) const {
        if (!input.y.q8 || input.opts.known_mask || length != n)
            return false;
        const int offset = c < b->K ? (c - first) * z : k + (c - b->K) * z;
        if (c < b->K ? offset < 0 || offset + z > k : n - k != b->P * z)
            return false;
        const int span = z / groups;
        assert(span <= MAX_SPAN && span % VL16 == 0);
        const i16 *src = input.y.q8 + offset + rc;
        if (groups != 1 || wrap) {
            for (int l = 0; l < span - wrap; ++l)
                dst[l] = src[(l + wrap) * groups];
            if (wrap)
                dst[span - 1] = src[0];
            src = dst;
        }
        alignas(64) i8 tile[MAX_SPAN];
        const int fraction = input.y.llr_frac_bits;
        bf::convert(src, span, input.y.llr_frac_bits, tile);
        if (fraction == 4) {
            for (int l = 0; l < span; l += VL16)
                v16_store(dst + l, scale_clamp_vec(v16_load_i8_sext(tile + l), scale, limit));
        } else {
            // scale_observation uses gain = 8*scale. Round once, after
            // multiplying. Even the retry fits in a lane (64*127 + 64).
            const int shift = fraction - 3;
            const V16 bias = v16_set1(i16(1 << (shift - 1)));
            for (int l = 0; l < span; l += VL16) {
                V16 v = v16_load_i8_sext(tile + l);
                v = v16_mul(v, v16_set1(i16(scale)));
                v = v16_srai(v16_add(v, v16_add(bias, v16_srai(v, 15))), shift);
                v16_store(dst + l, v16_min(v16_set1(limit), v16_max(v16_set1(i16(-limit)), v)));
            }
        }
        return true;
    }

    void fill_channel_rc(const i8 *soft, int c, int rc, int wrap, int ch_scale_num, int ch_clip,
                         bool clamp_shared, i16 *dst) const {
        if (c >= b->K + b->P) {
            std::memset(dst, 0, size_t(wire_span) * sizeof(i16));
            return;
        }
        const i16 cap_v = i16(clamp_shared ? std::min(ch_clip, 112) : ch_clip);
        if (!soft && stream_column(c, wire_groups, rc, wrap, ch_scale_num, cap_v, dst))
            return;
        auto fill_strided_fast = [&](const i8 *base_ptr) {
            if (wire_groups == 1 && wrap == 0) {
                for (int l = 0; l < wire_span; l += VL16)
                    v16_store(dst + l, scale_clamp_vec(v16_load_i8_sext(base_ptr + l), ch_scale_num, cap_v));
            } else {
                alignas(64) i8 tmp[MAX_SPAN];
                const i8 *p = base_ptr + rc;
                if (wrap == 0) {
                    for (int l = 0; l < wire_span; ++l) tmp[l] = p[l * wire_groups];
                } else {
                    for (int l = 0; l < wire_span - 1; ++l) tmp[l] = p[(l + 1) * wire_groups];
                    tmp[wire_span - 1] = p[0];
                }
                for (int l = 0; l < wire_span; l += VL16)
                    v16_store(dst + l, scale_clamp_vec(v16_load_i8_sext(tmp + l), ch_scale_num, cap_v));
            }
        };

        if (c < b->K) {
            int col_base = (c - first) * z;
            if (col_base + z <= 0 || col_base >= k) {
                V16 f = v16_set1(4096);
                for (int l = 0; l < wire_span; l += VL16) v16_store(dst + l, f);
                return;
            }
            if (soft && length >= n && col_base >= 0 && col_base + z <= k) {
                fill_strided_fast(soft + col_base);
                return;
            }
            for (int l = 0; l < wire_span; ++l) {
                int l_rc = l + wrap; if (l_rc >= wire_span) l_rc -= wire_span;
                int pos = col_base + l_rc * wire_groups + rc;
                if (pos < 0 || pos >= k) dst[l] = 4096;
                else if (input.pinned(pos)) dst[l] = i16(input.bias(pos, 12000));
                else {
                    int v = input.scaled(pos, 8 * ch_scale_num, cap_v);
                    dst[l] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
                }
            }
            return;
        }
        const int count = length - k;
        const int total = b->P * z;
        const int pcol  = c - b->K;
        if (soft && count == total && length >= n) {
            fill_strided_fast(soft + k + pcol * z);
            return;
        }
        if (count == total) {
            for (int l = 0; l < wire_span; ++l) {
                int l_rc = l + wrap; if (l_rc >= wire_span) l_rc -= wire_span;
                int v = input.scaled(k + pcol * z + l_rc * wire_groups + rc, 8 * ch_scale_num, cap_v);
                dst[l] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
            }
            return;
        }
        std::memset(dst, 0, size_t(wire_span) * sizeof(i16));
        const int kept  = (count + wire_groups - 1 - rc) / wire_groups;
        if (kept <= 0) return;
        const int width = total / wire_groups;
        const int lo_j  = pcol * wire_span;
        const int hi_j  = lo_j + wire_span;
        int t = int((u64(lo_j) * u64(kept) + u64(width) - 1) / u64(width));
        for (; t < kept; ++t) {
            int j = int(u64(t) * u64(width) / u64(kept));
            if (j >= hi_j) break;
            int l_rc = j - lo_j;
            int l = l_rc - wrap; if (l < 0) l += wire_span;
            int v = input.scaled(k + t * wire_groups + rc, 8 * ch_scale_num, cap_v);
            dst[l] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
        }
    }

    void fill_channel_full(const i8 *soft, int c, int ch_scale_num, int ch_clip, i16 *dst) const {
        if (c >= b->K + b->P) {
            std::memset(dst, 0, size_t(z) * sizeof(i16));
            return;
        }
        const i16 cap_v = i16(ch_clip);
        if (!soft && stream_column(c, 1, 0, 0, ch_scale_num, cap_v, dst))
            return;
        if (c < b->K) {
            int col_base = (c - first) * z;
            if (col_base + z <= 0 || col_base >= k) {
                V16 f = v16_set1(4096);
                for (int l = 0; l < z; l += VL16) v16_store(dst + l, f);
                return;
            }
            if (soft && length >= n && col_base >= 0 && col_base + z <= k) {
                const i8 *src = soft + col_base;
                for (int l = 0; l < z; l += VL16)
                    v16_store(dst + l, scale_clamp_vec(v16_load_i8_sext(src + l), ch_scale_num, cap_v));
                return;
            }
            for (int l = 0; l < z; ++l) {
                int pos = col_base + l;
                if (pos < 0 || pos >= k) dst[l] = 4096;
                else if (input.pinned(pos)) dst[l] = i16(input.bias(pos, 12000));
                else {
                    int v = input.scaled(pos, 8 * ch_scale_num, cap_v);
                    dst[l] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
                }
            }
            return;
        }
        const int count = length - k;
        const int total = b->P * z;
        const int pcol  = c - b->K;
        if (soft && count == total && length >= n) {
            const i8 *src = soft + k + pcol * z;
            for (int l = 0; l < z; l += VL16)
                v16_store(dst + l, scale_clamp_vec(v16_load_i8_sext(src + l), ch_scale_num, cap_v));
            return;
        }
        if (count == total) {
            for (int l = 0; l < z; ++l) {
                int v = input.scaled(k + pcol * z + l, 8 * ch_scale_num, cap_v);
                dst[l] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
            }
            return;
        }
        std::memset(dst, 0, size_t(z) * sizeof(i16));
        const int width = total / wire_groups;
        for (int rc = 0; rc < wire_groups; ++rc) {
            const int kept = (count + wire_groups - 1 - rc) / wire_groups;
            if (kept <= 0) continue;
            const int lo_j = pcol * wire_span;
            const int hi_j = lo_j + wire_span;
            int t = int((u64(lo_j) * u64(kept) + u64(width) - 1) / u64(width));
            for (; t < kept; ++t) {
                int j = int(u64(t) * u64(width) / u64(kept));
                if (j >= hi_j) break;
                int a = (j - lo_j) * wire_groups + rc;
                int v = input.scaled(k + t * wire_groups + rc, 8 * ch_scale_num, cap_v);
                dst[a] = i16(std::clamp(v, -int(cap_v), int(cap_v)));
            }
        }
    }

    static inline __attribute__((always_inline)) int get_hard(const u8 *hard, const u8 *tail, int bit) {
        if (bit < LOCAL_HARD * 8) return (hard[bit >> 3] >> (bit & 7)) & 1;
        int tb = bit - LOCAL_HARD * 8;
        return (tail[tb >> 3] >> (tb & 7)) & 1;
    }
    static inline __attribute__((always_inline)) void set_hard(u8 *hard, u8 *tail, int bit, int val) {
        if (bit < LOCAL_HARD * 8) {
            if (val) hard[bit >> 3] |= u8(1u << (bit & 7));
            else     hard[bit >> 3] &= u8(~(1u << (bit & 7)));
        } else {
            int tb = bit - LOCAL_HARD * 8;
            if (val) tail[tb >> 3] |= u8(1u << (tb & 7));
            else     tail[tb >> 3] &= u8(~(1u << (tb & 7)));
        }
    }
    static inline __attribute__((always_inline)) void store_hard_col_full(u8 *hard, u8 *tail, int c, int z, const i16 *buf) {
        int col_bit0 = c * z;
        if (col_bit0 + z <= LOCAL_HARD * 8) {
            u8 *dst = hard + (col_bit0 >> 3);
            for (int l = 0; l < z; l += VL16)
                store_bits_aligned(dst, l, m16_to_u32(v16_neg_mask(v16_load(buf + l))));
        } else {
            for (int l = 0; l < z; ++l) set_hard(hard, tail, col_bit0 + l, buf[l] < 0);
        }
    }

    bool check_closed(const u8 *hard, const u8 *tail, int first_rc = 0, int step = 1) const {
        for (int r = 0; r < rows; ++r) {
            const int s0 = b->start[r], s1 = b->start[r + 1];
            if (step == 1 && (z & 63) == 0) {
                const int nwords = z >> 6;
                for (int w = 0; w < nwords; ++w) {
                    u64 acc = 0;
                    for (int j = s0; j < s1; ++j) {
                        int c = edge_col[j], rot = edge_rot[j];
                        int off = w * 64 + rot; if (off >= z) off -= z;
                        int col_bit0 = c * z;
                        u64 v = 0;
                        if (col_bit0 + z <= LOCAL_HARD * 8) {
                            const u8 *cp = hard + (col_bit0 >> 3);
                            int bo = off >> 3, bi = off & 7, cb = z >> 3;
                            if (bi == 0 && bo + 8 <= cb) {
                                std::memcpy(&v, cp + bo, 8);
                            } else {
                                u8 tmp[9];
                                for (int q = 0; q < 9; ++q) tmp[q] = cp[(bo + q) % cb];
                                u64 lo = 0; std::memcpy(&lo, tmp, 8);
                                v = bi ? ((lo >> bi) | (u64(tmp[8]) << (64 - bi))) : lo;
                            }
                        } else {
                            for (int q = 0; q < 64; ++q) {
                                int a = off + q; if (a >= z) a -= z;
                                if (get_hard(hard, tail, col_bit0 + a)) v |= (1ULL << q);
                            }
                        }
                        acc ^= v;
                    }
                    if (acc) return false;
                }
            } else {
                for (int l = first_rc; l < z; l += step) {
                    int chk = 0;
                    for (int j = s0; j < s1; ++j) {
                        int a = l + edge_rot[j]; if (a >= z) a -= z;
                        chk ^= get_hard(hard, tail, edge_col[j] * z + a);
                    }
                    if (chk) return false;
                }
            }
        }
        return true;
    }
};

struct Boundary4 {
    u8 *base = nullptr;
    int dec_groups = 1;
    int wire_span = 0;
    int half_span = 0;
    int shared_cnt = 0;

    static constexpr i16 kLevels[16] = {
        0, 5, 10, 17, 28, 44, 72, 144,
        0, -5, -10, -17, -28, -44, -72, -144
    };

    int total_bytes() const {
        return (dec_groups > 1) ? (dec_groups * half_span * shared_cnt) : 0;
    }

    inline void read_vec(int sc, int b_id, i16 *dst) const {
        const u8 *p = base + (sc * dec_groups + b_id) * half_span;
        for (int l = 0; l < half_span; l += VL16) {
            V16 packed = v16_load_u8_zext(p + l);
            v16_store(dst + l,             v16_lut16_i16(v16_and(packed, v16_set1(15)), kLevels));
            v16_store(dst + l + half_span, v16_lut16_i16(v16_srli(packed, 4), kLevels));
        }
    }

    static inline __attribute__((always_inline)) V16 quant_code(V16 x) {
        M16 neg = v16_neg_mask(x);
        V16 m   = v16_abs(x);
        V16 v   = v16_zero();
        V16 one = v16_set1(1);
        v = v16_add_mask(v, v16_ge(m, v16_set1(3)),   one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(8)),   one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(14)),  one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(23)),  one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(36)),  one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(58)),  one);
        v = v16_add_mask(v, v16_ge(m, v16_set1(108)), one);
        v = v16_add_mask(v, neg, v16_set1(8));
        return v;
    }

    inline void write_vec(int sc, int b_id, const i16 *src) const {
        u8 *p = base + (sc * dec_groups + b_id) * half_span;
        for (int l = 0; l < half_span; l += VL16) {
            V16 c0 = quant_code(v16_load(src + l));
            V16 c1 = quant_code(v16_load(src + l + half_span));
            v16_store_u8_trunc(p + l, v16_or(c0, v16_slli(c1, 4)));
        }
    }
};

// A single verification must see the same completed proposal as a
// verifier-free decode. With a list, each effort consumes a prefix of
// the full schedule. Later passes are reserved for DEEP.
inline int first_pass_limit(int maximum, const Gate &gate) {
    return (maximum * (int(gate.opts.effort) + 1) + 3) / 4;
}

inline bobcat_effort_t iteration_effort(int iteration, int maximum) {
    return static_cast<bobcat_effort_t>(4 * (iteration - 1) / maximum);
}

// Four-bit edge messages. Two sockets share each byte at the same lane.
struct Nibbles {
    static constexpr i16 kLevels[16] = {
        0, 5, 10, 17, 28, 44, 72, 144,
        0, -5, -10, -17, -28, -44, -72, -144
    };

    static inline __attribute__((always_inline)) V16 read_edge_cyclic(const u8 *edge_data, int e, int pos, int span) {
        const u8 *p = edge_data + (e >> 1) * span;
        V16 raw = load_u8_cyclic(p, pos, span);
        V16 nib = (e & 1) ? v16_srli(raw, 4) : v16_and(raw, v16_set1(15));
        return v16_lut16_i16(nib, kLevels);
    }

    static inline __attribute__((always_inline)) V16 read_edge_aligned(const u8 *edge_data, int e, int l, int span) {
        const u8 *p = edge_data + (e >> 1) * span;
        V16 raw = v16_load_u8_zext(p + l);
        V16 nib = (e & 1) ? v16_srli(raw, 4) : v16_and(raw, v16_set1(15));
        return v16_lut16_i16(nib, kLevels);
    }

    static inline __attribute__((always_inline)) void write_edge_aligned(u8 *edge_data, int e, int l, int span, V16 code) {
        u8 *p = edge_data + (e >> 1) * span;
        V16 cur = v16_load_u8_zext(p + l);
        V16 out = (e & 1)
            ? v16_or(v16_and(cur, v16_set1(15)), v16_slli(code, 4))
            : v16_or(v16_and(cur, v16_set1(0xf0)), code);
        v16_store_u8_trunc(p + l, out);
    }

    static __attribute__((noinline)) bool decode(const Graph &g, const i8 *soft, u8 *mem, int mem_bytes,
                                                 Gate &gate, i16 *const *vals) {
        const int span   = g.wire_span;
        const int groups = g.wire_groups;
        const int epairs = (g.edges + 1) >> 1;
        const int edge_bytes = epairs * span;
        Boundary4 bnd;
        bnd.dec_groups = groups;
        bnd.wire_span  = span;
        bnd.half_span  = span >> 1;
        bnd.shared_cnt = g.shared_cnt;
        const int bnd_bytes  = bnd.total_bytes();
        const int tail_bytes = g.m.tail_bytes();
        const int base_need  = edge_bytes + bnd_bytes + tail_bytes;
        assert(base_need <= mem_bytes && base_need <= 32768);

        // Optional exact in-arena int16_t hub cache (1 slot per (hub_col, active_side))!
        const int hub_col0 = g.b->K + g.b->P;
        const int H = g.b->H;
        int hub_slot[16][2];
        int nhub_slots = 0;
        for (int h = 0; h < H && h < 16; ++h) {
            for (int s = 0; s < 2; ++s) {
                if (g.col_present[hub_col0 + h] & (1u << s)) hub_slot[h][s] = nhub_slots++;
                else hub_slot[h][s] = -1;
            }
        }
        const int align_off = (base_need + 1) & ~1;
        const int hub_bytes = nhub_slots * span * int(sizeof(i16));
        const bool use_hub_cache = (nhub_slots > 0) && (align_off + hub_bytes <= mem_bytes) &&
                                   (align_off + hub_bytes <= 32768);

        u8 *edge_data = mem;
        bnd.base      = mem + edge_bytes;
        u8 *tail      = mem + edge_bytes + bnd_bytes;
        i16 *hubs     = use_hub_cache ? reinterpret_cast<i16 *>(mem + align_off) : nullptr;
        u8 hard[LOCAL_HARD]{};
        std::memset(tail, 0, size_t(tail_bytes));

        alignas(64) i16 ch_buf[MAX_SPAN];
        alignas(64) i16 bnd_buf[MAX_SPAN];

        auto sum_col_side = [&](int group, int c, int s, int skip_e, int ch_scale_num,
                                i16 *dst, bool include_channel_and_bnd) __attribute__((noinline)) {
            if (use_hub_cache && c >= hub_col0) {
                const i16 *hp = hubs + hub_slot[c - hub_col0][s] * span;
                std::memcpy(dst, hp, size_t(span) * sizeof(i16));
                if (skip_e >= 0) {
                    int sh = g.edge_sh[skip_e];
                    for (int l = 0; l < span; l += VL16) {
                        int pos = l - sh; if (pos < 0) pos += span;
                        V16 old_m = read_edge_cyclic(edge_data, skip_e, pos, span);
                        v16_store(dst + l, v16_sub(v16_load(dst + l), old_m));
                    }
                }
                if (include_channel_and_bnd && g.col_present[c] == 3) {
                    int rc = group + s, wrap = 0;
                    if (rc >= groups) { rc -= groups; wrap = 1; }
                    int b_id = (group + s) % groups;
                    bnd.read_vec(g.col_shared[c], b_id, bnd_buf);
                    if (wrap == 0) {
                        for (int l = 0; l < span; l += VL16)
                            v16_store(dst + l, v16_add(v16_load(dst + l), v16_load(bnd_buf + l)));
                    } else {
                        for (int l = 0; l < span; ++l) dst[l] = i16(dst[l] + bnd_buf[(l + 1) % span]);
                    }
                }
                return;
            }
            if (include_channel_and_bnd) {
                int rc = group + s, wrap = 0;
                if (rc >= groups) { rc -= groups; wrap = 1; }
                g.fill_channel_rc(soft, c, rc, wrap, ch_scale_num, 254, g.col_present[c] == 3, dst);
                if (g.col_present[c] == 3) {
                    int b_id = (group + s) % groups;
                    bnd.read_vec(g.col_shared[c], b_id, bnd_buf);
                    if (wrap == 0) {
                        for (int l = 0; l < span; l += VL16)
                            v16_store(dst + l, v16_add(v16_load(dst + l), v16_load(bnd_buf + l)));
                    } else {
                        for (int l = 0; l < span; ++l) dst[l] = i16(dst[l] + bnd_buf[(l + 1) % span]);
                    }
                }
            } else {
                std::memset(dst, 0, size_t(span) * sizeof(i16));
            }
            const int cs0 = g.col_start[c], cs1 = g.col_start[c + 1];
            for (int t = cs0; t < cs1; ++t) {
                int e = g.col_edges[t];
                if (e == skip_e || g.edge_side[e] != s) continue;
                int sh = g.edge_sh[e];
                for (int l = 0; l < span; l += VL16) {
                    int pos = l - sh; if (pos < 0) pos += span;
                    V16 m = read_edge_cyclic(edge_data, e, pos, span);
                    v16_store(dst + l, v16_add(v16_load(dst + l), m));
                }
            }
        };

        // Returns true if ALL rows had zero posterior syndrome during this sweep!
        auto sweep_group = [&](int group, int ch_scale_num, bool rev_rows) __attribute__((noinline)) -> bool {
            u32 any_unsat = 0;
            for (int ri = 0; ri < g.rows; ++ri) {
                int r = rev_rows ? (g.rows - 1 - ri) : ri;
                int s0 = g.b->start[r], s1 = g.b->start[r + 1];
                int deg = s1 - s0;
                for (int j = 0; j < deg; ++j) {
                    int e = s0 + j, sh = g.edge_sh[e];
                    sum_col_side(group, g.edge_col[e], g.edge_side[e], e, ch_scale_num, ch_buf, true);
                    if (sh == 0) std::memcpy(vals[j], ch_buf, size_t(span) * sizeof(i16));
                    else {
                        int rem = span - sh;
                        std::memcpy(vals[j], ch_buf + sh, size_t(rem) * sizeof(i16));
                        std::memcpy(vals[j] + rem, ch_buf, size_t(sh) * sizeof(i16));
                    }
                }
                const int damp_sh = (g.b->K <= g.b->P) ? 2 : 1;
                for (int l = 0; l < span; l += VL16) {
                    V16 a = v16_set1(1024), u = a, v = a, w = a;
                    u32 sign_all = 0;
                    u32 post_par = 0;
                    for (int j = 0; j < deg; ++j) {
                        int e = s0 + j;
                        V16 x = v16_load(vals[j] + l);
                        V16 prev = read_edge_aligned(edge_data, e, l, span);
                        post_par ^= m16_to_u32(v16_neg_mask(v16_add(x, prev)));
                        sign_all ^= m16_to_u32(v16_neg_mask(x));
                        V16 h = v16_abs(x);
                        V16 i1 = v16_max(h, a);
                        V16 t1 = v16_max(i1, u);
                        w = v16_min(w, v16_max(v, t1));
                        v = v16_min(v, t1);
                        u = v16_min(u, i1);
                        a = v16_min(a, h);
                    }
                    any_unsat |= post_par;
                    V16 au    = combine_box(a, u);
                    V16 vw    = combine_box(v, w);
                    V16 other = combine_box(au, vw);
                    V16 ma    = combine_box(combine_box(u, v), w);
                    V16 mu    = combine_box(combine_box(a, v), w);
                    V16 mv    = combine_box(au, w);
                    V16 mw    = combine_box(au, v);
                    for (int j = 0; j < deg; ++j) {
                        int e = s0 + j;
                        V16 x = v16_load(vals[j] + l);
                        V16 m = v16_abs(x);
                        V16 h = other;
                        h = v16_blend(v16_eq(m, w), mw, h);
                        h = v16_blend(v16_eq(m, v), mv, h);
                        h = v16_blend(v16_eq(m, u), mu, h);
                        h = v16_blend(v16_eq(m, a), ma, h);
                        u32 ns = sign_all ^ m16_to_u32(v16_neg_mask(x));
                        V16 prev = read_edge_aligned(edge_data, e, l, span);
                        M16 prev_nz = v16_lt(v16_zero(), v16_abs(prev));
                        u32 ps = m16_to_u32(v16_neg_mask(prev));
                        M16 flip_m = u32_to_m16((ps ^ ns) & m16_to_u32(prev_nz));
                        h = v16_blend(flip_m, v16_sub(h, v16_srai(h, damp_sh)), h);
                        V16 code = Boundary4::quant_code(v16_neg_if(h, u32_to_m16(ns)));
                        write_edge_aligned(edge_data, e, l, span, code);
                        if (use_hub_cache && g.edge_col[e] >= hub_col0) {
                            V16 new_v = v16_lut16_i16(code, kLevels);
                            V16 diff  = v16_sub(new_v, prev);
                            int c = g.edge_col[e], s = g.edge_side[e];
                            int pos = l + g.edge_sh[e]; if (pos >= span) pos -= span;
                            add_i16_cyclic(hubs + hub_slot[c - hub_col0][s] * span, pos, span, diff, ch_buf);
                        }
                    }
                }
            }
            return any_unsat == 0;
        };

        auto pack_group = [&](int group, int ch_scale_num, bool send_bnd) __attribute__((noinline)) {
            for (int c = 0; c < g.cols; ++c) {
                if (send_bnd && g.col_present[c] != 3) continue;
                for (int s = 0; s < 2; ++s) {
                    if (!(g.col_present[c] & (1u << s))) continue;
                    if (!send_bnd) {
                        sum_col_side(group, c, s, -1, ch_scale_num, ch_buf, true);
                        int rc = group + s, wrap = 0;
                        if (rc >= groups) { rc -= groups; wrap = 1; }
                        if (groups == 1 && wrap == 0) {
                            Graph::store_hard_col_full(hard, tail, c, g.z, ch_buf);
                        } else {
                            for (int l = 0; l < span; ++l) {
                                int l_rc = l + wrap; if (l_rc >= span) l_rc -= span;
                                Graph::set_hard(hard, tail, c * g.z + l_rc * groups + rc, ch_buf[l] < 0);
                            }
                        }
                    } else {
                        sum_col_side(group, c, s, -1, ch_scale_num, ch_buf, false);
                        int b_id = (group + s) % groups;
                        if (group + s >= groups) {
                            alignas(64) i16 rot_buf[MAX_SPAN];
                            for (int l = 0; l < span; ++l) rot_buf[(l + 1) % span] = ch_buf[l];
                            bnd.write_vec(g.col_shared[c], b_id, rot_buf);
                        } else {
                            bnd.write_vec(g.col_shared[c], b_id, ch_buf);
                        }
                    }
                }
            }
        };

        const bool list = gate.opts.verify_cb && gate.cap > 1;
        const int retry = g.retry_scale();
        const int max_passes = list && gate.opts.effort == BOBCAT_EFFORT_DEEP ? 3 + int(retry != 0) : 1;
        static constexpr int kScales[3] = {4, 2, 3};

        for (int pass = 0; pass < max_passes; ++pass) {
            gate.stage = gate.opts.effort;
            if (bnd_bytes) std::memset(bnd.base, 0, size_t(bnd_bytes));
            int ch_scale = pass == 3 ? retry : kScales[pass];
            bool rev = (pass == 2);
            int rounds = (groups == 1) ? 1 : (std::max(8, 2 * groups));
            if (pass > 0 && groups > 1) rounds = std::max(6, groups + 2);

            for (int q = 1; q <= rounds; ++q) {
                if (list && groups > 1) {
                    const int tier = pass || q > 4 ? 3 : q > 2 ? 2 : q - 1;
                    if (tier > int(gate.opts.effort))
                        return false;
                    gate.stage = static_cast<bobcat_effort_t>(tier);
                }
                for (int group = 0; group < groups; ++group) {
                    std::memset(edge_data, 0, size_t(edge_bytes));
                    if (use_hub_cache) std::memset(hubs, 0, size_t(hub_bytes));
                    int it_cap;
                    if (groups == 1) it_cap = (pass == 0) ? 96 : 64;
                    else it_cap = (q == rounds) ? 64 : (q <= 2 ? 16 : 24);

                    bool packed_last = false;
                    const int limit = list && groups > 1 ? it_cap : first_pass_limit(it_cap, gate);
                    int it = 1;
                    for (; it <= limit; ++it) {
                        bool likely_closed = sweep_group(group, ch_scale, rev);
                        // Fast zero-overhead syndrome gate: only run pack_group when likely closed or on final iter!
                        if (likely_closed) {
                            pack_group(group, ch_scale, false);
                            packed_last = true;
                            if (g.check_closed(hard, tail, group, groups)) {
                                if (list && groups == 1 && !pass)
                                    gate.stage = iteration_effort(it, it_cap);
                                break;
                            }
                        } else {
                            packed_last = false;
                        }
                    }
                    if (list && it > limit && limit < it_cap)
                        return false;
                    if (!packed_last) pack_group(group, ch_scale, false);
                    if (groups > 1) pack_group(group, ch_scale, true);
                }
                bool done = g.check_closed(hard, tail, 0, 1);
                u8 *out = hard + g.first * (g.z >> 3);
                if (g.k & 7) out[g.k >> 3] &= u8((1u << (g.k & 7)) - 1);
                if ((list || done || q == rounds) && gate.offer(out))
                    return true;
                if (done) break;

            }
        }
        return false;
    }
};

// Check packets. Only use the complete lift when it fits the arena.
struct CheckPackets {
    enum Mode { P2_16B = 0, P1_8B_D8 = 1 };

    static constexpr i16 kP1Base[16] = {
        0, 8, 16, 32,   0, 8, 16, 32,   0, 8, 16, 32,   0, 8, 16, 32
    };
    static constexpr i16 kP1High[16] = {
        0, 8, 16, 32,   8, 16, 24, 40,  16, 24, 32, 48,  32, 40, 48, 64
    };
    static constexpr i16 kP2Lvl[16] = {
        0, 3, 6, 9, 12, 16, 20, 25, 31, 38, 46, 56, 68, 82, 98, 116
    };

    struct Plan {
        int dg = 1;
        Mode mode = P1_8B_D8;
        int hdr_bytes_per_lane = 1;
        int sign_planes = 0;
        int hdr_bytes = 0;
        int sign_bytes = 0;
        int bnd_bytes = 0;
        int total_bytes = 0;
        u16 row_sign_off[MAX_ROWS]{};
    };

    static Plan make_plan(const Graph &g, int mem_bytes) {
        const int tail = g.m.tail_bytes();
        auto try_cfg = [&](int dg, Mode md, Plan &out) -> bool {
            if (md == P1_8B_D8 && g.max_deg > 8) return false;
            int dspan = g.z / dg;
            int hbpl = (md == P2_16B) ? 2 : 1;
            int sp = 0;
            for (int r = 0; r < g.rows; ++r) {
                int d = g.b->start[r + 1] - g.b->start[r];
                out.row_sign_off[r] = u16(sp);
                if (md == P2_16B)        sp += std::max(0, d - 3);
                else                     sp += std::max(0, d - 1);
            }
            int hbytes = g.rows * dspan * hbpl;
            int sbytes = sp * (dspan >> 3);
            int bbytes = (dg > 1) ? (dg * (g.wire_span >> 1) * g.shared_cnt) : 0;
            int tot = hbytes + sbytes + bbytes + tail;
            if (tot <= mem_bytes && tot <= 32768) {
                out.dg = dg;
                out.mode = md;
                out.hdr_bytes_per_lane = hbpl;
                out.sign_planes = sp;
                out.hdr_bytes = hbytes;
                out.sign_bytes = sbytes;
                out.bnd_bytes = bbytes;
                out.total_bytes = tot;
                return true;
            }
            return false;
        };

        Plan pl{};

        if (try_cfg(1, P2_16B, pl)) return pl;
        if (g.b->K == g.b->P && try_cfg(1, P1_8B_D8, pl)) return pl;
        return {};
    }

    static inline __attribute__((always_inline)) V16 quant_p1_2b(V16 x) {
        V16 one = v16_set1(1), q = v16_zero();
        q = v16_add_mask(q, v16_ge(x, v16_set1(4)),  one);
        q = v16_add_mask(q, v16_ge(x, v16_set1(12)), one);
        q = v16_add_mask(q, v16_ge(x, v16_set1(24)), one);
        return q;
    }

    static inline __attribute__((always_inline)) V16 quant_p2_4b(V16 x) {
        // The last element pads the 16-word lookup. The search only
        // indexes 0..14 and builds the count of thresholds <= x.
        static constexpr i16 kMid[16] = {2, 5, 8, 11, 14, 18, 23, 28, 35, 42, 51, 62, 75, 90, 107, 0};
#if defined(__AVX512BW__)
        V16 q = v16_zero();
        for (int step = 8; step; step >>= 1) {
            V16 increment = v16_set1(i16(step));
            V16 idx = v16_add(q, v16_set1(i16(step - 1)));
            q = v16_add_mask(q, v16_ge(x, v16_lut16_i16(idx, kMid)), increment);
        }
#else
        V16 q = v16_zero(), one = v16_set1(1);
        for (int i = 0; i < 15; ++i) q = v16_add_mask(q, v16_ge(x, v16_set1(kMid[i])), one);
#endif
        return q;
    }

    static inline __attribute__((always_inline)) V16 read_msg_cyclic(const Plan &pl, const u8 *hdr, const u8 *signs,
                                      int r, int j_in_row, int blk_off, int pos, int len, int dspan) {
        if (pl.mode == P2_16B) {
            const u8 *h0 = hdr + (r * 2) * dspan + blk_off;
            const u8 *h1 = hdr + (r * 2 + 1) * dspan + blk_off;
            V16 b0 = load_u8_cyclic(h0, pos, len);
            V16 b1 = load_u8_cyclic(h1, pos, len);
            V16 idx = v16_and(b1, v16_set1(31));
            M16 is_min1 = v16_eq(idx, v16_set1(i16(j_in_row)));
            V16 m1 = v16_lut16_i16(v16_and(b0, v16_set1(15)), kP2Lvl);
            V16 m2 = v16_lut16_i16(v16_srli(b0, 4), kP2Lvl);
            V16 mag = v16_blend(is_min1, m2, m1);
            M16 neg;
            if (j_in_row < 3) {
                int sbit = 1 << (5 + j_in_row);
                neg = v16_eq(v16_and(b1, v16_set1(i16(sbit))), v16_set1(i16(sbit)));
            } else {
                const u8 *sp = signs + (pl.row_sign_off[r] + (j_in_row - 3)) * (dspan >> 3) + (blk_off >> 3);
                neg = u32_to_m16(load_bits_cyclic(sp, pos, len));
            }
            return v16_neg_if(mag, neg);
        } else {
            const u8 *hp = hdr + r * dspan + blk_off;
            V16 code = load_u8_cyclic(hp, pos, len);
            V16 idx = v16_and(code, v16_set1(7));
            V16 mq  = v16_and(v16_srli(code, 3), v16_set1(15));
            M16 is_min1 = v16_eq(idx, v16_set1(i16(j_in_row)));
            V16 mag = v16_blend(is_min1, v16_lut16_i16(mq, kP1High), v16_lut16_i16(mq, kP1Base));
            M16 neg;
            if (j_in_row == 0) neg = v16_eq(v16_and(code, v16_set1(128)), v16_set1(128));
            else {
                const u8 *sp = signs + (pl.row_sign_off[r] + (j_in_row - 1)) * (dspan >> 3) + (blk_off >> 3);
                neg = u32_to_m16(load_bits_cyclic(sp, pos, len));
            }
            return v16_neg_if(mag, neg);
        }
    }

    static __attribute__((noinline)) bool decode(const Graph &g, const i8 *soft, u8 *mem, int mem_bytes,
                                                 Gate &gate, i16 *const *vals) {
        const Plan pl = make_plan(g, mem_bytes);
        const int dg    = pl.dg;
        const int dspan = g.z / dg;

        const int H = g.b->H;
        const int hub_col0 = g.b->K + g.b->P;
        const bool use_hub_i8  = (dg == 1) && (H > 0) && (pl.mode == P1_8B_D8) &&
                                 (pl.total_bytes + H * dspan <= mem_bytes) && (pl.total_bytes + H * dspan <= 32768);
        const int align_off = (pl.total_bytes + 1) & ~1;
        const bool use_hub_i16 = (!use_hub_i8) && (dg == 1) && (H > 0) &&
                                 (align_off + H * dspan * 2 <= mem_bytes) && (align_off + H * dspan * 2 <= 32768);
        const int hub_bytes = use_hub_i8 ? (H * dspan) : (use_hub_i16 ? (H * dspan * 2) : 0);

        u8 *hdr   = mem;
        u8 *signs = mem + pl.hdr_bytes;
        u8 *tail       = mem + pl.hdr_bytes + pl.sign_bytes + pl.bnd_bytes;
        i8 *hubs8      = use_hub_i8  ? reinterpret_cast<i8 *>(tail + g.m.tail_bytes()) : nullptr;
        i16 *hubs16    = use_hub_i16 ? reinterpret_cast<i16 *>(mem + align_off) : nullptr;
        u8 hard[LOCAL_HARD]{};
        std::memset(tail, 0, size_t(g.m.tail_bytes()));

        alignas(64) i16 ch_buf[MAX_SPAN];

        auto sum_col_unsplit = [&](int c, int skip_e, int ch_scale_num, int ch_clip, i16 *dst) __attribute__((noinline)) {
            if (use_hub_i8 && c >= hub_col0) {
                const i8 *hp = hubs8 + (c - hub_col0) * g.z;
                for (int l = 0; l < g.z; l += VL16) {
                    V16 hv = v16_slli(v16_load_i8_sext(hp + l), 3);
                    if (skip_e >= 0) {
                        int pos = l - g.edge_rot[skip_e]; if (pos < 0) pos += g.z;
                        hv = v16_sub(hv, read_msg_cyclic(pl, hdr, signs, g.edge_row[skip_e], g.edge_pos[skip_e], 0, pos, g.z, g.z));
                    }
                    v16_store(dst + l, v16_min(v16_set1(120), v16_max(v16_set1(-120), hv)));
                }
                return;
            }
            if (use_hub_i16 && c >= hub_col0) {
                const i16 *hp = hubs16 + (c - hub_col0) * g.z;
                if (skip_e < 0) {
                    std::memcpy(dst, hp, size_t(g.z) * sizeof(i16));
                    return;
                }
                int rot = g.edge_rot[skip_e];
                for (int l = 0; l < g.z; l += VL16) {
                    int pos = l - rot;
                    if (pos < 0) pos += g.z;
                    V16 msg = read_msg_cyclic(pl, hdr, signs, g.edge_row[skip_e], g.edge_pos[skip_e],
                                              0, pos, g.z, g.z);
                    v16_store(dst + l, v16_sub(v16_load(hp + l), msg));
                }
                return;
            }
            g.fill_channel_full(soft, c, ch_scale_num, ch_clip, dst);
            const int cs0 = g.col_start[c], cs1 = g.col_start[c + 1];
            for (int t = cs0; t < cs1; ++t) {
                int e = g.col_edges[t];
                if (e == skip_e) continue;
                int rot = g.edge_rot[e], r = g.edge_row[e], j = g.edge_pos[e];
                for (int l = 0; l < g.z; l += VL16) {
                    int pos = l - rot; if (pos < 0) pos += g.z;
                    V16 msg = read_msg_cyclic(pl, hdr, signs, r, j, 0, pos, g.z, g.z);
                    v16_store(dst + l, v16_add(v16_load(dst + l), msg));
                }
            }
        };

        auto run_check_row = [&](int r, int blk_off, int len) __attribute__((noinline)) -> u32 {
            const int s0 = g.b->start[r], s1 = g.b->start[r + 1];
            const int deg = s1 - s0;
            u32 row_unsat = 0;
            for (int l = 0; l < len; l += VL16) {
                u32 prev_parity = 0;
                u32 prev_s[MAX_DEG];
                V16 prev_code_p1 = v16_zero(), prev_b0 = v16_zero(), prev_b1 = v16_zero();
                if (pl.mode == P2_16B) {
                    prev_b0 = v16_load_u8_zext(hdr + (r * 2) * dspan + blk_off + l);
                    prev_b1 = v16_load_u8_zext(hdr + (r * 2 + 1) * dspan + blk_off + l);
                    for (int j = 0; j < deg; ++j) {
                        if (j < 3) {
                            int sbit = 1 << (5 + j);
                            prev_s[j] = m16_to_u32(v16_eq(v16_and(prev_b1, v16_set1(i16(sbit))), v16_set1(i16(sbit))));
                        } else {
                            const u8 *sp = signs + (pl.row_sign_off[r] + (j - 3)) * (dspan >> 3) + (blk_off >> 3);
                            prev_s[j] = load_bits_cyclic(sp, l, len);
                        }
                        prev_parity ^= prev_s[j];
                    }
                } else {
                    prev_code_p1 = v16_load_u8_zext(hdr + r * dspan + blk_off + l);
                    prev_s[0] = m16_to_u32(v16_eq(v16_and(prev_code_p1, v16_set1(128)), v16_set1(128)));
                    prev_parity = prev_s[0];
                    for (int j = 1; j < deg; ++j) {
                        const u8 *sp = signs + (pl.row_sign_off[r] + (j - 1)) * (dspan >> 3) + (blk_off >> 3);
                        prev_s[j] = load_bits_cyclic(sp, l, len);
                        prev_parity ^= prev_s[j];
                    }
                }

                V16 min1 = v16_set1(1024), min2 = v16_set1(1024), min3 = v16_set1(1024), min4 = v16_set1(1024);
                V16 idx1 = v16_zero();
                u32 sign_all = 0, post_par = 0;
                u32 in_s[MAX_DEG];
                const u32 damp_bits = m16_to_u32(v16_lt(
                    v16_zero(), v16_and(prev_code_p1, v16_set1(24))));
                for (int j = 0; j < deg; ++j) {
                    V16 x = v16_load(vals[j] + l);
                    in_s[j] = m16_to_u32(v16_neg_mask(x));
                    sign_all ^= in_s[j];
                    V16 a = v16_abs(x);
                    V16 w = a;
                    if (pl.mode != P2_16B) {
                        M16 changed = u32_to_m16(damp_bits & (prev_parity ^ prev_s[j] ^ in_s[j]));
                        w = v16_blend(changed, v16_sub(a, v16_srai(a, 1)), a);
                    }
                    M16 lt1 = v16_lt(w, min1);
                    idx1 = v16_blend(lt1, v16_set1(i16(j)), idx1);
                    V16 hi1 = v16_max(w, min1);
                    min1 = v16_min(w, min1);
                    V16 hi2 = v16_max(hi1, min2);
                    min2 = v16_min(hi1, min2);
                    V16 hi3 = v16_max(hi2, min3);
                    min3 = v16_min(hi2, min3);
                    min4 = v16_min(hi3, min4);
                }

                V16 low, high;
                if (pl.mode == P2_16B) {
                    V16 au = combine_box(min1, min2);
                    V16 vw = combine_box(min3, min4);
                    low  = combine_box(au, vw);
                    high = combine_box(combine_box(min2, min3), min4);
                    // Form this mask at the point of use. Carrying it
                    // across both sign and minimum loops can spill k5.
                    const u32 active = m16_to_u32(v16_lt(
                        v16_zero(), v16_and(prev_b0, v16_set1(15))));
                    M16 par_flip = u32_to_m16(active & (prev_parity ^ sign_all));
                    low = v16_blend(par_flip, v16_sub(low, v16_srai(low, 1)), low);
                } else {
                    low = adjust_min(min1, min2, 20);
                    V16 extra = v16_srai(v16_max(v16_zero(), v16_sub(v16_set1(25), v16_sub(min3, min1))), 3);
                    low = v16_max(v16_zero(), v16_sub(low, extra));
                    M16 par_flip = u32_to_m16(damp_bits & (prev_parity ^ sign_all));
                    low = v16_blend(par_flip, v16_sub(low, v16_srai(low, 1)), low);
                    high = adjust_min(min2, min3, 20);
                }

                // Approximate posterior check parity using new output magnitudes!
                if (pl.mode == P2_16B) {
                    V16 q1 = quant_p2_4b(low);
                    V16 q2 = quant_p2_4b(high);
                    V16 m1v = v16_lut16_i16(q1, kP2Lvl), m2v = v16_lut16_i16(q2, kP2Lvl);
                    V16 om1v = v16_lut16_i16(v16_and(prev_b0, v16_set1(15)), kP2Lvl);
                    V16 om2v = v16_lut16_i16(v16_srli(prev_b0, 4), kP2Lvl);
                    V16 oidx = v16_and(prev_b1, v16_set1(31));
                    V16 b0 = v16_or(q1, v16_slli(q2, 4));
                    V16 b1 = idx1;
                    for (int j = 0; j < deg; ++j) {
                        u32 ns = sign_all ^ in_s[j];
                        V16 nv = v16_neg_if(v16_blend(v16_eq(idx1, v16_set1(i16(j))), m2v, m1v), u32_to_m16(ns));
                        post_par ^= m16_to_u32(v16_neg_mask(v16_add(v16_load(vals[j] + l), nv)));
                        if (j < 3) b1 = v16_add_mask(b1, u32_to_m16(ns), v16_set1(i16(1 << (5 + j))));
                        else {
                            u8 *sp = signs + (pl.row_sign_off[r] + (j - 3)) * (dspan >> 3) + (blk_off >> 3);
                            store_bits_aligned(sp, l, ns);
                        }
                        if (use_hub_i16 && g.edge_col[s0 + j] >= hub_col0) {
                            V16 ov = v16_neg_if(v16_blend(v16_eq(oidx, v16_set1(i16(j))), om2v, om1v), u32_to_m16(prev_s[j]));
                            int c = g.edge_col[s0 + j];
                            int pos = l + g.edge_rot[s0 + j]; if (pos >= g.z) pos -= g.z;
                            add_i16_cyclic(hubs16 + (c - hub_col0) * g.z, pos, g.z, v16_sub(nv, ov), ch_buf);
                        }
                    }
                    v16_store_u8_trunc(hdr + (r * 2) * dspan + blk_off + l, b0);
                    v16_store_u8_trunc(hdr + (r * 2 + 1) * dspan + blk_off + l, b1);
                } else {
                    V16 q = quant_p1_2b(low);
                    V16 base_v = v16_lut16_i16(q, kP1Base);
                    V16 dt = quant_p1_2b(v16_max(v16_zero(), v16_sub(high, base_v)));
                    u32 ns0 = sign_all ^ in_s[0];
                    V16 next_code = v16_or(idx1, v16_or(v16_slli(q, 3), v16_slli(dt, 5)));
                    next_code = v16_add_mask(next_code, u32_to_m16(ns0), v16_set1(128));
                    V16 next_mq = v16_or(q, v16_slli(dt, 2));
                    V16 nbase = v16_lut16_i16(next_mq, kP1Base), nhigh = v16_lut16_i16(next_mq, kP1High);
                    V16 prev_idx = v16_and(prev_code_p1, v16_set1(7));
                    V16 prev_mq  = v16_and(v16_srli(prev_code_p1, 3), v16_set1(15));
                    V16 obase = v16_lut16_i16(prev_mq, kP1Base), ohigh = v16_lut16_i16(prev_mq, kP1High);
                    for (int j = 0; j < deg; ++j) {
                        u32 ns = sign_all ^ in_s[j];
                        V16 nv = v16_neg_if(v16_blend(v16_eq(idx1, v16_set1(i16(j))), nhigh, nbase), u32_to_m16(ns));
                        post_par ^= m16_to_u32(v16_neg_mask(v16_add(v16_load(vals[j] + l), nv)));
                        if (use_hub_i8 && g.edge_col[s0 + j] >= hub_col0) {
                            V16 ov = v16_neg_if(v16_blend(v16_eq(prev_idx, v16_set1(i16(j))), ohigh, obase), u32_to_m16(prev_s[j]));
                            V16 diff_u = v16_srai(v16_sub(nv, ov), 3);
                            v16_store(ch_buf, diff_u);
                            int e = s0 + j, c = g.edge_col[e], rot = g.edge_rot[e];
                            i8 *hp = hubs8 + (c - hub_col0) * g.z;
                            for (int qx = 0; qx < VL16; ++qx) {
                                int pos = l + qx + rot; if (pos >= g.z) pos -= g.z;
                                hp[pos] = i8(hp[pos] + ch_buf[qx]);
                            }
                        }
                        if (j) {
                            u8 *sp = signs + (pl.row_sign_off[r] + (j - 1)) * (dspan >> 3) + (blk_off >> 3);
                            store_bits_aligned(sp, l, ns);
                        }
                    }
                    v16_store_u8_trunc(hdr + r * dspan + blk_off + l, next_code);
                }
                row_unsat |= post_par;
            }
            return row_unsat;
        };

        auto sweep_unsplit = [&](int ch_scale_num, int ch_clip, bool rev) __attribute__((noinline)) -> bool {
            u32 unsat = 0;
            for (int ri = 0; ri < g.rows; ++ri) {
                int r = rev ? (g.rows - 1 - ri) : ri;
                int s0 = g.b->start[r], s1 = g.b->start[r + 1], deg = s1 - s0;
                for (int j = 0; j < deg; ++j) {
                    int e = s0 + j, rot = g.edge_rot[e];
                    sum_col_unsplit(g.edge_col[e], e, ch_scale_num, ch_clip, ch_buf);
                    if (rot == 0) std::memcpy(vals[j], ch_buf, size_t(g.z) * sizeof(i16));
                    else {
                        int rem = g.z - rot;
                        std::memcpy(vals[j], ch_buf + rot, size_t(rem) * sizeof(i16));
                        std::memcpy(vals[j] + rem, ch_buf, size_t(rot) * sizeof(i16));
                    }
                }
                unsat |= run_check_row(r, 0, g.z);
            }
            return unsat == 0;
        };

        auto pack_unsplit = [&](int ch_scale_num, int ch_clip) __attribute__((noinline)) {
            for (int c = 0; c < g.cols; ++c) {
                sum_col_unsplit(c, -1, ch_scale_num, ch_clip, ch_buf);
                Graph::store_hard_col_full(hard, tail, c, g.z, ch_buf);
            }
        };

        const int base_scale = (pl.mode == P2_16B) ? 4 : 2;
        const int base_clip  = (pl.mode == P2_16B) ? 160 : 60;
        const bool list = gate.opts.verify_cb && gate.cap > 1;
        const int retry = g.retry_scale();
        const int max_passes = list && gate.opts.effort == BOBCAT_EFFORT_DEEP ? 3 + int(retry != 0) : 1;

        for (int pass = 0; pass < max_passes; ++pass) {
            gate.stage = gate.opts.effort;
            int ch_scale = pass == 0 ? base_scale : pass == 1 ? std::max(1, base_scale / 2) :
                           pass == 2 ? (base_scale * 3) / 2 : retry;
            bool rev = (pass == 2);

            {
                std::memset(hdr, 0, size_t(pl.hdr_bytes + pl.sign_bytes));
                if (use_hub_i8)  std::memset(hubs8,  0, size_t(hub_bytes));
                if (use_hub_i16) std::memset(hubs16, 0, size_t(hub_bytes));
                int it_cap = (pass == 0) ? 156 : 96;
                int finish_it = (pass == 0) ? 124 : 64;
                const int limit = first_pass_limit(it_cap, gate);
                int it = 1;
                for (; it <= limit; ++it) {
                    int sc = (it > finish_it) ? std::max(1, ch_scale / 2) : ch_scale;
                    if (sweep_unsplit(sc, base_clip, rev)) {
                        pack_unsplit(sc, base_clip);
                        if (g.check_closed(hard, tail, 0, 1)) {
                            u8 *out = hard + g.first * (g.z >> 3);
                            if (g.k & 7) out[g.k >> 3] &= u8((1u << (g.k & 7)) - 1);
                            if (list && !pass)
                                gate.stage = iteration_effort(it, it_cap);
                            if (gate.offer(out)) return true;
                            break;
                        }
                    }
                }
                // An open partial pass is not a proposal in the full list.
                // A rejected closure retains its half-scale alternative.
                if (list && it > limit && limit < it_cap)
                    return false;
                pack_unsplit(std::max(1, ch_scale / 2), base_clip);
                u8 *out = hard + g.first * (g.z >> 3);
                if (g.k & 7) out[g.k >> 3] &= u8((1u << (g.k & 7)) - 1);
                if (gate.offer(out)) return true;

            }
        }
        return false;
    }
};

// Large-span checks have few edges. Size row storage by the number
// of lifted sockets, including up to seven extra edges on high rates.
static __attribute__((noinline)) bool decode_rows(const Graph &graph, const i8 *soft, Byte *mem,
                                                  Gate &gate, i16 *extra) {
    bool packets = graph.z <= MAX_SPAN && graph.b->K >= graph.b->P &&
                   CheckPackets::make_plan(graph, 32768).total_bytes;
    int stride = packets ? graph.z : graph.wire_span;
    alignas(64) i16 row[15 * MAX_SPAN];
    i16 *vals[MAX_DEG];
    int capacity = int(sizeof(row) / sizeof(i16)) / stride;
    assert(graph.max_deg <= MAX_DEG && (graph.max_deg - capacity) * stride <= 7 * MAX_SPAN);
    for (int j = 0; j < graph.max_deg; ++j)
        vals[j] = j < capacity ? row + j * stride : extra + (j - capacity) * stride;
    if (packets)
        return CheckPackets::decode(graph, soft, mem, 32768, gate, vals);
    return Nibbles::decode(graph, soft, mem, 32768, gate, vals);
}

static __attribute__((noinline)) bool decode(const Input &in, Byte *mem, Gate &gate) {
    Graph graph(in);
    const auto *soft = !in.opts.known_mask && in.y.llr_frac_bits == 4 ? in.y.soft : nullptr;
    assert(graph.wire_span <= MAX_SPAN && graph.wire_span % 64 == 0);
    alignas(64) i16 extra[7 * MAX_SPAN];
    return decode_rows(graph, soft, mem, gate, extra);
}
} // namespace packed
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
