#!/usr/bin/env python3
"""Deterministic table generator for bobcat_golay_short (src/soft_decision/generated/short_codes.inc).

Generates and self-verifies immutable lookup tables for all 8 BOBCAT_SHORT_* profiles:
  1. BOBCAT_SHORT_M17       (24,12) Extended Golay 0xc75 + Turyn (A0,A1,A2)/(H,T) maps
  2. BOBCAT_SHORT_POCSAG31  (31,21) BCH 0x769 + natural-order reduced syndrome trellis
  3. BOBCAT_SHORT_POCSAG32  (32,21) Extended BCH 0x769 + pinned 32-col reduced trellis
  4. BOBCAT_SHORT_BT15      (15,10) Expurgated BCH 0x35 + pinned 15-col reduced trellis
  5. BOBCAT_SHORT_BT_HEC    (54,10) Bluetooth BR/EDR 0xA7 affine HEC + 3x repetition
  6. BOBCAT_SHORT_TC63      (64,56) CCSDS TC BCH 0xc5 + complemented check + natural trellis
  7. BOBCAT_SHORT_P25_NID   (64,16) APCO P25 BCH(63,16,23) 0xcd930bdd3b2b + DUID flag
  8. BOBCAT_SHORT_DMR_QR16  (16, 7) Extended DMR QR(16,7,6) 0x139
"""

from __future__ import annotations
import argparse
from pathlib import Path
from typing import Dict, List, Sequence, Tuple


def deg(g: int) -> int:
    return g.bit_length() - 1


def rem_poly(val: int, g: int) -> int:
    d = deg(g)
    for b in range(val.bit_length() - 1, d - 1, -1):
        if (val >> b) & 1:
            val ^= (g << (b - d))
    return val


def cyc(m: int, g: int) -> int:
    d = deg(g)
    return (m << d) ^ rem_poly(m << d, g)


def ext(x: int) -> int:
    return (x << 1) | (x.bit_count() & 1)


def bt_hec_lfsr(uap: int, bits10: Sequence[int]) -> int:
    reg = uap & 0xFF
    for b in bits10:
        fb = (b ^ ((reg >> 7) & 1)) & 1
        reg = ((reg << 1) & 0xFF) ^ (0xA7 if fb else 0)
    return reg


def span_set(vecs: Sequence[int]) -> set[int]:
    s = {0}
    for v in vecs:
        s = s | {x ^ v for x in s}
    return s


def build_two_flag_trellis(
    name: str, cols: Sequence[int], order: Sequence[int]
) -> Dict[str, object]:
    perm = [cols[i] for i in order]
    n = len(perm)
    cuts = [sorted(span_set(perm[:k]) & span_set(perm[k:])) for k in range(n + 1)]
    sizes = [len(c) for c in cuts]
    peak = sizes.index(max(sizes))

    e_left: List[int] = []
    cur_span = {0}
    for k in range(1, peak + 1):
        if sizes[k] > sizes[k - 1]:
            v_new = perm[k - 1]
            assert v_new in set(cuts[k]) and v_new not in cur_span
            e_left.append(v_new)
            cur_span = cur_span | {x ^ v_new for x in cur_span}
            assert cur_span == set(cuts[k])

    e_right: List[int] = []
    cur_span = {0}
    for k in range(n - 1, peak - 1, -1):
        if sizes[k] > sizes[k + 1]:
            v_new = perm[k]
            assert v_new in set(cuts[k]) and v_new not in cur_span
            e_right.append(v_new)
            cur_span = cur_span | {x ^ v_new for x in cur_span}
            assert cur_span == set(cuts[k])

    def basis_maps(basis: Sequence[int], dim: int) -> Tuple[List[int], Dict[int, int]]:
        idx_to_syn = [0] * (1 << dim)
        syn_to_idx: Dict[int, int] = {}
        for idx in range(1 << dim):
            syn = 0
            for b in range(dim):
                if (idx >> b) & 1:
                    syn ^= basis[b]
            idx_to_syn[idx] = syn
            syn_to_idx[syn] = idx
        return idx_to_syn, syn_to_idx

    cut_idx_to_syn: List[List[int]] = []
    cut_syn_to_idx: List[Dict[int, int]] = []
    for k in range(n + 1):
        dim = sizes[k].bit_length() - 1
        assert (1 << dim) == sizes[k]
        if k <= peak:
            i2s, s2i = basis_maps(e_left, dim)
        else:
            i2s, s2i = basis_maps(e_right, dim)
        assert set(i2s) == set(cuts[k]), f"{name} basis mismatch at cut {k}"
        cut_idx_to_syn.append(i2s)
        cut_syn_to_idx.append(s2i)

    # Step opcodes:
    #   0 = EXPAND   (next_size = 2 * cur_size; next[i]=cur[i]+c0, next[i+M]=cur[i]+c1)
    #   1 = STAY     (next_size = cur_size; next[i] = min(cur[i]+c0, cur[i^delta]+c1))
    #   2 = CONTRACT (next_size = cur_size / 2; next[i] = min(cur[i]+c0, cur[i+M]+c1))
    #   3 = BRIDGE   (at step == peak; next[i] = min(cur[src0[i]]+c0, cur[src1[i]]+c1))
    step_ops: List[int] = []
    step_cur_sz: List[int] = []
    step_nxt_sz: List[int] = []
    step_delta: List[int] = []
    bridge_src0: List[int] = []
    bridge_src1: List[int] = []

    for t in range(n):
        c_sz = sizes[t]
        n_sz = sizes[t + 1]
        ht = perm[t]
        step_cur_sz.append(c_sz)
        step_nxt_sz.append(n_sz)

        if t == peak:
            step_ops.append(3)
            step_delta.append(0)
            for dst_idx in range(n_sz):
                syn_dst = cut_idx_to_syn[t + 1][dst_idx]
                s0 = cut_syn_to_idx[t][syn_dst]
                s1 = cut_syn_to_idx[t][syn_dst ^ ht]
                bridge_src0.append(s0)
                bridge_src1.append(s1)
        elif n_sz == 2 * c_sz:
            step_ops.append(0)
            step_delta.append(0)
            for src_idx in range(c_sz):
                syn_src = cut_idx_to_syn[t][src_idx]
                assert cut_syn_to_idx[t + 1][syn_src] == src_idx
                assert cut_syn_to_idx[t + 1][syn_src ^ ht] == src_idx + c_sz
        elif n_sz == c_sz:
            step_ops.append(1)
            d_mask = cut_syn_to_idx[t][ht]
            step_delta.append(d_mask)
            for dst_idx in range(n_sz):
                syn_dst = cut_idx_to_syn[t + 1][dst_idx]
                assert cut_syn_to_idx[t][syn_dst] == dst_idx
                assert cut_syn_to_idx[t][syn_dst ^ ht] == (dst_idx ^ d_mask)
        elif 2 * n_sz == c_sz:
            step_ops.append(2)
            step_delta.append(0)
            for dst_idx in range(n_sz):
                syn_dst = cut_idx_to_syn[t + 1][dst_idx]
                assert cut_syn_to_idx[t][syn_dst] == dst_idx
                assert cut_syn_to_idx[t][syn_dst ^ ht] == dst_idx + n_sz
        else:
            raise AssertionError(f"Unexpected cut transition {c_sz} -> {n_sz}")

    return {
        "name": name,
        "n": n,
        "peak": peak,
        "max_states": max(sizes),
        "order": list(order),
        "h_perm": perm,
        "e_left": e_left,
        "e_right": e_right,
        "cut_sizes": sizes,
        "step_ops": step_ops,
        "step_cur_sz": step_cur_sz,
        "step_nxt_sz": step_nxt_sz,
        "step_delta": step_delta,
        "bridge_src0": bridge_src0,
        "bridge_src1": bridge_src1,
    }


def fmt_array(ctype: str, name: str, vals: Sequence[int], hex_width: int = 0, per_line: int = 12) -> List[str]:
    lines = [f"[[maybe_unused]] static constexpr {ctype} {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), per_line):
        chunk = vals[i : i + per_line]
        if hex_width > 0:
            suf = "ULL" if "64" in ctype else "u"
            items = ", ".join(f"0x{v:0{hex_width}x}{suf}" for v in chunk)
        else:
            suf = "u" if ctype.startswith("u") else ""
            items = ", ".join(f"{v}{suf}" for v in chunk)
        lines.append(f"    {items},")
    lines.append("};")
    return lines


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Check the generated include without writing it")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent

    # 1. M17 Extended Golay (24,12), g = 0xc75
    m17_enc_hi8 = [ext(cyc(hi << 4, 0xC75)) for hi in range(256)]
    m17_enc_lo4 = [ext(cyc(lo, 0xC75)) for lo in range(16)]
    for m in range(4096):
        assert (m17_enc_hi8[m >> 4] ^ m17_enc_lo4[m & 0xF]) == ext(cyc(m, 0xC75))

    def m17_syn(w24: int) -> int:
        return (rem_poly(w24 >> 1, 0xC75) << 1) | (w24.bit_count() & 1)

    m17_syn_b0 = [m17_syn(b << 16) for b in range(256)]
    m17_syn_b1 = [m17_syn(b << 8) for b in range(256)]
    m17_syn_b2 = [m17_syn(b) for b in range(256)]

    m17_leader = [0xFFFFFFFF] * 4096
    m17_leader[0] = 0
    for i in range(24):
        e = 1 << i
        s = m17_syn(e)
        assert m17_leader[s] == 0xFFFFFFFF
        m17_leader[s] = e
    for i in range(24):
        for j in range(i + 1, 24):
            e = (1 << i) | (1 << j)
            s = m17_syn(e)
            assert m17_leader[s] == 0xFFFFFFFF
            m17_leader[s] = e
    for i in range(24):
        for j in range(i + 1, 24):
            for k in range(j + 1, 24):
                e = (1 << i) | (1 << j) | (1 << k)
                s = m17_syn(e)
                assert m17_leader[s] == 0xFFFFFFFF
                m17_leader[s] = e
    assert sum(1 for x in m17_leader if x != 0xFFFFFFFF) == 2325

    # Turyn maps in actual M17 coordinates (wire index = 23 - pos)
    a_pos = [
        [0, 1, 3, 5, 6, 7, 11, 12],
        [2, 9, 19, 16, 8, 4, 14, 13],
        [10, 17, 20, 21, 15, 23, 22, 18],
    ]
    h_gens = [0x1B, 0x2D, 0x4E]
    t_gens = [0x1E, 0x2B, 0x47]
    h_rep = [
        ((h_gens[0] if (a & 1) else 0) ^ (h_gens[1] if (a & 2) else 0) ^ (h_gens[2] if (a & 4) else 0))
        for a in range(8)
    ]
    t_rep = [
        ((t_gens[0] if (t & 1) else 0) ^ (t_gens[1] if (t & 2) else 0) ^ (t_gens[2] if (t & 4) else 0))
        for t in range(8)
    ]

    # Map Walsh coordinate u in 0..7 to block bit index j in 0..7 such that
    # ((h_rep[a] >> j_of_u[u]) & 1) == (popcount(a & u) & 1) for all a, u in 0..7
    j_of_u = [0] * 8
    for j in range(8):
        col3 = (((h_gens[0] >> j) & 1) << 0) | (((h_gens[1] >> j) & 1) << 1) | (((h_gens[2] >> j) & 1) << 2)
        j_of_u[col3] = j
    for a in range(8):
        for u in range(8):
            assert ((h_rep[a] >> j_of_u[u]) & 1) == ((a & u).bit_count() & 1)

    turyn_wire_u: List[int] = []
    for blk in range(3):
        for u in range(8):
            turyn_wire_u.append(23 - a_pos[blk][j_of_u[u]])

    # Sign mask for T_rep[t] at Walsh input u: 0 if bit==0 (+1), -1 (0xFFFFFFFF) if bit==1 (-1)
    turyn_t_neg_mask: List[int] = []
    for u in range(8):
        for t in range(8):
            bit = (t_rep[t] >> j_of_u[u]) & 1
            turyn_t_neg_mask.append(-1 if bit else 0)

    # Direct 24-bit codeword mask for each block k=0..2 and original octet val=0..255
    turyn_blk_cw24: List[int] = []
    for blk in range(3):
        for oct_val in range(256):
            w = 0
            for j in range(8):
                if (oct_val >> j) & 1:
                    w |= (1 << a_pos[blk][j])
            turyn_blk_cw24.append(w)

    # Verify all 512 triples x 8 sign bits reconstruct all 4096 M17 codewords
    rec_set = set()
    for t in range(8):
        for a in range(8):
            for b in range(8):
                for s_mask in range(8):
                    o0 = t_rep[t] ^ h_rep[a] ^ (0xFF if (s_mask & 1) else 0)
                    o1 = t_rep[t] ^ h_rep[b] ^ (0xFF if (s_mask & 2) else 0)
                    o2 = t_rep[t] ^ h_rep[a ^ b] ^ (0xFF if (s_mask & 4) else 0)
                    cw = (
                        turyn_blk_cw24[0 * 256 + o0]
                        | turyn_blk_cw24[1 * 256 + o1]
                        | turyn_blk_cw24[2 * 256 + o2]
                    )
                    rec_set.add(cw)
    assert rec_set == {ext(cyc(m, 0xC75)) for m in range(4096)}

    # 2. POCSAG31 & POCSAG32 (g = 0x769)
    poc_enc_b0 = [ext(cyc(b << 13, 0x769)) for b in range(256)]
    poc_enc_b1 = [ext(cyc(b << 5, 0x769)) for b in range(256)]
    poc_enc_b2 = [ext(cyc(b, 0x769)) for b in range(32)]

    def poc31_syn(w31: int) -> int:
        return rem_poly(w31, 0x769)

    def poc32_syn(w32: int) -> int:
        return (rem_poly(w32 >> 1, 0x769) << 1) | (w32.bit_count() & 1)

    poc31_syn_bytes: List[int] = []
    # w31 is stored MSB-aligned in 32-bit word (w31 << 1), so byte 0..3 shift by 24,16,8,0 then >>1
    for b_idx in range(4):
        sh = 24 - 8 * b_idx
        for val in range(256):
            w31_part = ((val << sh) >> 1) if (b_idx < 3) else (val >> 1)
            poc31_syn_bytes.append(poc31_syn(w31_part))

    poc32_syn_bytes: List[int] = []
    for b_idx in range(4):
        sh = 24 - 8 * b_idx
        for val in range(256):
            poc32_syn_bytes.append(poc32_syn(val << sh))

    poc31_leader = [0xFFFFFFFF] * 1024
    poc31_leader[0] = 0
    for i in range(31):
        e = 1 << i
        s = poc31_syn(e)
        assert poc31_leader[s] == 0xFFFFFFFF
        poc31_leader[s] = e
    for i in range(31):
        for j in range(i + 1, 31):
            e = (1 << i) | (1 << j)
            s = poc31_syn(e)
            assert poc31_leader[s] == 0xFFFFFFFF
            poc31_leader[s] = e
    assert sum(1 for x in poc31_leader if x != 0xFFFFFFFF) == 497

    poc32_leader = [0xFFFFFFFF] * 2048
    poc32_leader[0] = 0
    for i in range(32):
        e = 1 << i
        s = poc32_syn(e)
        assert poc32_leader[s] == 0xFFFFFFFF
        poc32_leader[s] = e
    for i in range(32):
        for j in range(i + 1, 32):
            e = (1 << i) | (1 << j)
            s = poc32_syn(e)
            assert poc32_leader[s] == 0xFFFFFFFF
            poc32_leader[s] = e
    assert sum(1 for x in poc32_leader if x != 0xFFFFFFFF) == 529

    # 3. BT15 (15,10), g = 0x35
    bt15_cws = [cyc(m, 0x35) for m in range(1024)]
    bt15_leader = [0xFFFF] * 32
    bt15_leader[0] = 0
    for i in range(15):
        e = 1 << i
        s = rem_poly(e, 0x35)
        assert bt15_leader[s] == 0xFFFF
        bt15_leader[s] = e
    assert sum(1 for x in bt15_leader if x != 0xFFFF) == 16

    # 4. BT_HEC (54,10), affine 8-bit LFSR 0xA7
    bt_hec_hdr0 = [bt_hec_lfsr(0, [(m >> (9 - i)) & 1 for i in range(10)]) for m in range(1024)]
    bt_hec_uap0 = [bt_hec_lfsr(u, [0] * 10) for u in range(256)]
    for u in (0x00, 0x47, 0xA5, 0xFF):
        for m in (0, 1, 0x155, 0x2AA, 0x3FF):
            assert (bt_hec_hdr0[m] ^ bt_hec_uap0[u]) == bt_hec_lfsr(
                u, [(m >> (9 - i)) & 1 for i in range(10)]
            )

    # 5. TC63 (64,56), g = 0xc5
    tc63_rem_bytes: List[int] = []
    for b_idx in range(7):
        sh = (6 - b_idx) * 8 + 7
        for val in range(256):
            tc63_rem_bytes.append(rem_poly(val << sh, 0xC5))

    tc63_syn_bytes: List[int] = []
    # u63 is stored in bits 62..0 of uint64_t; byte b_idx (0..7) of (u63 << 1) shifts by (56 - 8*b_idx) >> 1
    for b_idx in range(8):
        sh = 56 - 8 * b_idx
        for val in range(256):
            u63_part = ((val << sh) >> 1) if (b_idx < 7) else (val >> 1)
            tc63_syn_bytes.append(rem_poly(u63_part, 0xC5))

    tc63_leader = [0xFFFFFFFFFFFFFFFF] * 128
    tc63_leader[0] = 0
    for i in range(63):
        e = 1 << i
        s = rem_poly(e, 0xC5)
        assert tc63_leader[s] == 0xFFFFFFFFFFFFFFFF
        tc63_leader[s] = e
    assert sum(1 for x in tc63_leader if x != 0xFFFFFFFFFFFFFFFF) == 64

    # 6. P25_NID (64,16), g = 0xcd930bdd3b2b, legal DUIDs {0,3,5,7,10,12,15}
    g_p25 = 0xCD930BDD3B2B
    p25_legal_duids = [0, 3, 5, 7, 10, 12, 15]
    p25_duid_flag = {0: 0, 3: 0, 5: 1, 7: 0, 10: 1, 12: 0, 15: 0}
    p25_nac_hi6 = [(cyc(hi << 10, g_p25) << 1) for hi in range(64)]
    p25_nac_lo6 = [(cyc(lo << 4, g_p25) << 1) for lo in range(64)]
    p25_duid_cw64 = [
        ((cyc(d, g_p25) << 1) | p25_duid_flag[d]) if d in p25_duid_flag else 0xFFFFFFFFFFFFFFFF
        for d in range(16)
    ]

    # 7. DMR_QR16 (16,7), g = 0x139
    dmr_cws = [ext(cyc(m, 0x139)) for m in range(128)]
    assert dmr_cws[1] == 0x0273

    def dmr_syn(w16: int) -> int:
        return (rem_poly(w16 >> 1, 0x139) << 1) | (w16.bit_count() & 1)

    dmr_syn_b0 = [dmr_syn(val << 8) for val in range(256)]
    dmr_syn_b1 = [dmr_syn(val) for val in range(256)]
    dmr_leader = [0xFFFFFFFF] * 512
    dmr_leader[0] = 0
    for i in range(16):
        e = 1 << i
        s = dmr_syn(e)
        assert dmr_leader[s] == 0xFFFFFFFF
        dmr_leader[s] = e
    for i in range(16):
        for j in range(i + 1, 16):
            e = (1 << i) | (1 << j)
            s = dmr_syn(e)
            assert dmr_leader[s] == 0xFFFFFFFF
            dmr_leader[s] = e
    assert sum(1 for x in dmr_leader if x != 0xFFFFFFFF) == 137

    # 8. Four reduced syndrome trellises
    h_poc31 = [rem_poly(1 << (30 - i), 0x769) for i in range(31)]
    h_poc32 = [2 * h + 1 for h in h_poc31] + [1]
    poc32_order = [
        7, 31, 16, 30, 26, 11, 18, 28, 3, 17, 12, 2, 24, 23, 8, 13,
        21, 5, 10, 20, 27, 15, 25, 9, 4, 1, 22, 29, 19, 14, 6, 0,
    ]
    bt15_order = [13, 14, 5, 0, 10, 1, 8, 7, 11, 6, 12, 9, 3, 2, 4]
    h_bt15 = [rem_poly(1 << (14 - i), 0x35) for i in range(15)]
    h_tc63 = [rem_poly(1 << (62 - i), 0xC5) for i in range(63)]

    trellises = [
        build_two_flag_trellis("Pocsag32", h_poc32, poc32_order),
        build_two_flag_trellis("Pocsag31", h_poc31, list(range(31))),
        build_two_flag_trellis("Bt15", h_bt15, bt15_order),
        build_two_flag_trellis("Tc63", h_tc63, list(range(63))),
    ]

    out: List[str] = [
        "// Auto-generated by tools/gen_short_codes.py — DO NOT EDIT.",
        "",
    ]
    out += fmt_array("uint32_t", "kM17EncHi8", m17_enc_hi8, 6, 8)
    out += fmt_array("uint32_t", "kM17EncLo4", m17_enc_lo4, 6, 8)
    out += fmt_array("uint16_t", "kM17SynByte0", m17_syn_b0, 3, 12)
    out += fmt_array("uint16_t", "kM17SynByte1", m17_syn_b1, 3, 12)
    out += fmt_array("uint16_t", "kM17SynByte2", m17_syn_b2, 3, 12)
    out += fmt_array("uint32_t", "kM17Leader24", m17_leader, 8, 8)
    out += fmt_array("uint8_t", "kTurynHr8", h_rep, 2, 8)
    out += fmt_array("uint8_t", "kTurynTr8", t_rep, 2, 8)
    out += fmt_array("uint8_t", "kTurynWireIdx24", turyn_wire_u, 0, 8)
    out += fmt_array("int32_t", "kTurynTNegMask64", turyn_t_neg_mask, 0, 8)
    out += fmt_array("uint32_t", "kTurynBlkCw24", turyn_blk_cw24, 6, 8)

    out += fmt_array("uint32_t", "kPocsagEncB0", poc_enc_b0, 8, 8)
    out += fmt_array("uint32_t", "kPocsagEncB1", poc_enc_b1, 8, 8)
    out += fmt_array("uint32_t", "kPocsagEncB2", poc_enc_b2, 8, 8)
    out += fmt_array("uint16_t", "kPocsag31SynBytes", poc31_syn_bytes, 3, 12)
    out += fmt_array("uint16_t", "kPocsag32SynBytes", poc32_syn_bytes, 3, 12)
    out += fmt_array("uint32_t", "kPocsag31Leader", poc31_leader, 8, 8)
    out += fmt_array("uint32_t", "kPocsag32Leader", poc32_leader, 8, 8)

    out += fmt_array("uint16_t", "kBt15Codewords", bt15_cws, 4, 12)
    out += fmt_array("uint16_t", "kBt15Leader", bt15_leader, 4, 12)

    out += fmt_array("uint8_t", "kBtHecHdr0", bt_hec_hdr0, 2, 16)
    out += fmt_array("uint8_t", "kBtHecUap0", bt_hec_uap0, 2, 16)

    out += fmt_array("uint8_t", "kTc63RemBytes", tc63_rem_bytes, 2, 16)
    out += fmt_array("uint8_t", "kTc63SynBytes", tc63_syn_bytes, 2, 16)
    out += fmt_array("uint64_t", "kTc63Leader", tc63_leader, 16, 4)

    out += fmt_array("uint8_t", "kP25LegalDuids", p25_legal_duids, 0, 7)
    out += fmt_array("uint64_t", "kP25NacHi6", p25_nac_hi6, 16, 4)
    out += fmt_array("uint64_t", "kP25NacLo6", p25_nac_lo6, 16, 4)
    out += fmt_array("uint64_t", "kP25DuidCw64", p25_duid_cw64, 16, 4)

    out += fmt_array("uint16_t", "kDmrQr16Codewords", dmr_cws, 4, 12)
    out += fmt_array("uint16_t", "kDmrQr16SynB0", dmr_syn_b0, 3, 12)
    out += fmt_array("uint16_t", "kDmrQr16SynB1", dmr_syn_b1, 3, 12)
    out += fmt_array("uint32_t", "kDmrQr16Leader", dmr_leader, 8, 8)

    for tr in trellises:
        nm = str(tr["name"])
        out += fmt_array("uint8_t", f"kTrellis{nm}Order", tr["order"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}HPerm", tr["h_perm"], 3, 12)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}ELeft", tr["e_left"], 3, 12)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}ERight", tr["e_right"], 3, 12)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}CutSizes", tr["cut_sizes"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint8_t", f"kTrellis{nm}StepOps", tr["step_ops"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}StepCurSz", tr["step_cur_sz"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}StepNxtSz", tr["step_nxt_sz"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}StepDelta", tr["step_delta"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}BridgeSrc0", tr["bridge_src0"], 0, 16)  # type: ignore[arg-type]
        out += fmt_array("uint16_t", f"kTrellis{nm}BridgeSrc1", tr["bridge_src1"], 0, 16)  # type: ignore[arg-type]

    inc_path = root / "src/soft_decision/generated/short_codes.inc"
    generated = "\n".join(out) + "\n"
    if args.check:
        if inc_path.read_text(encoding="utf-8") != generated:
            raise SystemExit(f"Generated table differs from {inc_path}")
        print(f"PASS: {inc_path} matches the generator")
        return
    inc_path.write_text(generated, encoding="utf-8")
    print(f"Generated {inc_path} ({inc_path.stat().st_size} bytes) cleanly.")


if __name__ == "__main__":
    main()
