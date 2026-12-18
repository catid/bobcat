#!/usr/bin/env python3
"""Holdout Clopper-Pearson calibrated cell table generator & verifier (BOBCAT_1.0 v1.0.1).

Modes:
  python3 tools/gen_cells.py                      # Verify data/calibration.json & emit src/generated/cell_bounds.inc
  python3 tools/gen_cells.py --self-test          # Verify 100-digit Decimal Clopper-Pearson & tag injectivity
  python3 tools/gen_cells.py --bootstrap          # Emit bootstrap src/generated/cell_bounds.inc before holdout run
  python3 tools/gen_cells.py --emit-runner-table PATH
  python3 tools/gen_cells.py --ingest RAW_JSON    # Ingest measured Box-Muller holdout counts & emit JSON + .inc
"""

from __future__ import annotations

import argparse
from decimal import Decimal, ROUND_CEILING, ROUND_FLOOR, localcontext
import hashlib
import json
from pathlib import Path
from typing import Any, Dict, List, Tuple

ONE_Q48 = 1 << 48
ONE_Q60 = 1 << 60
ALPHA_TOTAL_STR = "0.001"
SAMPLER_ID = "box_muller_f64_untruncated"
DEFAULT_MIN_LLR_SCALE_Q16 = 16384
DEFAULT_MAX_LLR_SCALE_Q16 = 229376

POW2_NEG_K_CEIL_Q60 = [
    1630477228166597777,
    1371062456318104878,
    1257269815929830109,
    1203965700457697123,
    1178167198179750971,
    1165475996665667823,
    1159181754367685998,
    1156047391917129431,
    1154483390303177195,
    1153702183144312518,
    1153311777820267003,
    1153116624702523244,
    1153019060527275927,
    1152970281535252810,
    1152945892813103189,
    1152933698645489089,
]

MASK64 = 0xFFFFFFFFFFFFFFFF


def _mix64_step(h: int, x: int) -> int:
    h = (h ^ ((x + 0x9E3779B97F4A7C15) & MASK64)) & MASK64
    h = ((h ^ (h >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
    h = ((h ^ (h >> 27)) * 0x94D049BB133111EB) & MASK64
    return (h ^ (h >> 31)) & MASK64


def _finish_family_tag(family_nibble: int, h: int) -> int:
    body = (h ^ (h >> 28)) & 0x0FFFFFFF
    if body == 0:
        body = 1
    return ((family_nibble & 0xF) << 28) | body


# --- Parameter-complete 32-bit DecoderCellTag constructors (mirror src/verify/cell_registry.hpp) ---

def tag_verify() -> int:
    return 0


def tag_rs1b(n: int, k: int, poly: int, fcr: int, prim: int, basis: int, soft_mode: int) -> int:
    h = 1
    for x in (n, k, poly, fcr, prim, basis, soft_mode):
        h = _mix64_step(h, x)
    return _finish_family_tag(1, h)


def tag_qr_header(profile: int, copies: int) -> int:
    h = 2
    for x in (profile, copies):
        h = _mix64_step(h, x)
    return _finish_family_tag(2, h)


def tag_golay_short(profile: int, algorithm: int, tc63_ignore_filler: int = 0) -> int:
    h = 3
    for x in (profile, algorithm, 1 if tc63_ignore_filler else 0):
        h = _mix64_step(h, x)
    return _finish_family_tag(3, h)


def tag_viterbi_wava(
    constraint: int,
    data_bits: int,
    g0: int,
    g1: int,
    invert: int,
    termination: int,
    profile: int,
    list_sz: int,
    period: int,
    puncture: int,
    start_state: int = 0,
) -> int:
    h = 4
    for x in (
        constraint,
        data_bits,
        g0,
        g1,
        invert,
        termination,
        profile,
        list_sz,
        period,
        puncture,
        start_state,
    ):
        h = _mix64_step(h, x)
    return _finish_family_tag(4, h)


def tag_viterbi_ccsds(
    constraint: int,
    data_bits: int,
    g0: int,
    g1: int,
    invert: int,
    termination: int,
    interleave: int,
    list_sz: int,
    period: int,
    puncture: int,
    start_state: int = 0,
) -> int:
    h = 5
    for x in (
        constraint,
        data_bits,
        g0,
        g1,
        invert,
        termination,
        interleave,
        list_sz,
        period,
        puncture,
        start_state,
    ):
        h = _mix64_step(h, x)
    return _finish_family_tag(5, h)


def tag_mlse(line_code: int, data_bits: int, m: int, list_sz: int) -> int:
    h = 6
    for x in (line_code, data_bits, m, list_sz):
        h = _mix64_step(h, x)
    return _finish_family_tag(6, h)


def hash_osd_generator(gen_bytes: bytes) -> int:
    if not gen_bytes:
        return 0
    h = 0xCBF29CE484222325
    for b in gen_bytes:
        h = ((h ^ b) * 0x100000001B3) & MASK64
    h = _mix64_step(h, len(gen_bytes))
    return 1 if h == 0 else h


def build_custom_osd_16_4() -> bytes:
    # Exact 4x16 matrix from tests/osd/kat.cpp:228
    return bytes([0xFF, 0x81, 0x00, 0x43, 0x00, 0x25, 0x00, 0x19])


def build_custom_osd_99_37() -> bytes:
    # Exact 37x99 matrix from tests/osd/differential.cpp:219-236 (seed 0xD1FFE2E471A105D0)
    state = 0xD1FFE2E471A105D0
    row_bytes = (99 + 7) // 8
    buf = bytearray(37 * row_bytes)
    for r in range(37):
        base = r * row_bytes
        buf[base + (r >> 3)] |= 1 << (7 - (r & 7))
        for j in range(37, 99):
            state = (state + 0x9E3779B97F4A7C15) & MASK64
            z = state
            z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
            z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
            z = (z ^ (z >> 31)) & MASK64
            if (z & 1) != 0:
                buf[base + (j >> 3)] |= 1 << (7 - (j & 7))
    return bytes(buf)


def tag_osd(profile: int, n: int, k: int, order: int, custom_gen_hash: int = 0) -> int:
    h = 7
    for x in (profile, n, k, order, custom_gen_hash if profile == 0 else 0):
        h = _mix64_step(h, x)
    return _finish_family_tag(7, h)


def tag_ldpc_hf(graph: int, iterations: int, order: int, fold_crc: int) -> int:
    h = 8
    for x in (graph, iterations, order, 1 if fold_crc else 0):
        h = _mix64_step(h, x)
    return _finish_family_tag(8, h)


def tag_vara_bulk(k: int, rate: int) -> int:
    h = 9
    for x in (0, k, rate):
        h = _mix64_step(h, x)
    return _finish_family_tag(9, h)


def tag_vara_ctrl(control: int) -> int:
    h = 9
    for x in (1, control):
        h = _mix64_step(h, x)
    return _finish_family_tag(9, h)


def tag_adsb(track_confirmed: int, has_known_addr: bool, has_burst: bool) -> int:
    h = 10
    for x in (1, 1 if track_confirmed else 0, 1 if has_known_addr else 0, 1 if has_burst else 0):
        h = _mix64_step(h, x)
    return _finish_family_tag(10, h)


def tag_ble(spreading: int, pdu_bits: int, list_sz: int) -> int:
    h = 10
    for x in (2, spreading, pdu_bits, list_sz):
        h = _mix64_step(h, x)
    return _finish_family_tag(10, h)


def tag_rfid(profile: int, line_code: int, data_bits: int, m: int, list_sz: int) -> int:
    h = 10
    for x in (3, profile, line_code, data_bits, m, list_sz):
        h = _mix64_step(h, x)
    return _finish_family_tag(10, h)


# Sync-mandatory LDPC profiles (mirror get_profile_spec require_sync)
LDPC_REQUIRE_SYNC = {1, 2, 3, 4, 5, 17, 18, 19, 20, 21}


def build_cell_specs() -> List[Dict[str, Any]]:
    """Build exhaustive injective list of calibrated observation cells across BOBCAT_1.0."""
    specs: List[Dict[str, Any]] = []
    seen_keys = set()
    tag_to_desc: Dict[int, Tuple[Any, ...]] = {}

    def add(
        name: str,
        family: str,
        params: Tuple[int, ...],
        decoder_tag: int,
        model: int,
        fa_bits: int,
        odds_bits: int,
        looks: int,
        es_n0_cdb: int,
        cal_ref_bits: int,
        min_ref_bits: int = 0,
        min_cands: int = 1,
        min_np_excess_q16: int = 16384,
        min_llr_scale_q16: int = DEFAULT_MIN_LLR_SCALE_Q16,
        max_llr_scale_q16: int = DEFAULT_MAX_LLR_SCALE_Q16,
    ) -> None:
        desc = (family, params)
        if decoder_tag in tag_to_desc:
            if tag_to_desc[decoder_tag] != desc:
                raise RuntimeError(
                    f"Tag collision 0x{decoder_tag:08x}: {tag_to_desc[decoder_tag]} vs {desc}"
                )
        tag_to_desc[decoder_tag] = desc
        key = (decoder_tag, model, fa_bits, odds_bits, looks)
        if key in seen_keys:
            return
        seen_keys.add(key)
        n_trials = 18_000_000 if fa_bits >= 24 else (10_000_000 if odds_bits > 10 else 3_000_000)
        seed_bytes = hashlib.sha256(
            f"BOBCAT_V101_BM_CELL:{decoder_tag:08x}:{model}:{fa_bits}:{odds_bits}:{looks}:{es_n0_cdb}".encode("utf-8")
        ).digest()[:8]
        seed_u64 = int.from_bytes(seed_bytes, "big") | 1
        specs.append(
            {
                "profile": name,
                "family": family,
                "params": list(params),
                "decoder_tag": decoder_tag,
                "model": model,
                "fa_bits": fa_bits,
                "odds_bits": odds_bits,
                "looks": looks,
                "min_cands": min_cands,
                "min_np_excess_q16": min_np_excess_q16,
                "cal_ref_bits": cal_ref_bits,
                "min_ref_bits": min_ref_bits,
                "min_llr_scale_q16": min_llr_scale_q16,
                "max_llr_scale_q16": max_llr_scale_q16,
                "n_trials": n_trials,
                "es_n0_cdb": es_n0_cdb,
                "seed_hex": f"0x{seed_u64:016x}",
            }
        )

    # 0. Standalone bobcat_verify (BC-P0-04: min_cands = 2 mandatory)
    for model, b, looks in [
        (1, 6, 2),
        (1, 8, 2),
        (1, 10, 1),
        (1, 18, 1),
        (1, 18, 16),
        (2, 18, 1),
        (2, 18, 16),
    ]:
        mname = "SIGN" if model == 1 else "REF"
        add(
            f"VERIFY_{mname}_F20_B{b}_L{looks}",
            "verify",
            (64, 128),
            tag_verify(),
            model,
            20,
            b,
            looks,
            es_n0_cdb=360,
            cal_ref_bits=64,
            min_ref_bits=0,
            min_cands=2,
            min_np_excess_q16=0,
        )

    # 1. RS1B soft GMD-Chase & Bit-Erasures (full 7-tuple incl. fcr & prim)
    for b, looks in [(8, 1), (8, 16)]:
        add(
            f"RS1B_26_9_POLY_GMD_B{b}_L{looks}",
            "rs1b",
            (26, 9, 0x11D, 0, 1, 0, 1),
            tag_rs1b(26, 9, 0x11D, 0, 1, 0, 1),
            1, 20, b, looks,
            es_n0_cdb=550, cal_ref_bits=0,
        )
    for b, looks in [(4, 1), (8, 1), (8, 2), (10, 1)]:
        add(
            f"RS1B_44_28_POLY_GMD_B{b}_L{looks}",
            "rs1b",
            (44, 28, 0x11D, 0, 1, 0, 1),
            tag_rs1b(44, 28, 0x11D, 0, 1, 0, 1),
            1, 20, b, looks,
            es_n0_cdb=550, cal_ref_bits=0,
        )
    add(
        "RS1B_155_125_POLY_GMD_B10_L1",
        "rs1b",
        (155, 125, 0x11D, 1, 1, 0, 1),
        tag_rs1b(155, 125, 0x11D, 1, 1, 0, 1),
        1, 20, 10, 1,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    add(
        "RS1B_155_125_POLY_ERAS_B10_L1",
        "rs1b",
        (155, 125, 0x11D, 1, 1, 0, 2),
        tag_rs1b(155, 125, 0x11D, 1, 1, 0, 2),
        1, 20, 10, 1,
        es_n0_cdb=820, cal_ref_bits=0,
    )
    add(
        "RS1B_60_36_12D_GMD_B10_L1",
        "rs1b",
        (60, 36, 0x12D, 1, 1, 0, 1),
        tag_rs1b(60, 36, 0x12D, 1, 1, 0, 1),
        1, 20, 10, 1,
        es_n0_cdb=550, cal_ref_bits=0,
    )
    add(
        "RS1B_98_62_12D_GMD_B10_L1",
        "rs1b",
        (98, 62, 0x12D, 1, 1, 0, 1),
        tag_rs1b(98, 62, 0x12D, 1, 1, 0, 1),
        1, 20, 10, 1,
        es_n0_cdb=550, cal_ref_bits=0,
    )
    add(
        "RS1B_255_223_11D_GMD_B10_L1",
        "rs1b",
        (255, 223, 0x11D, 0, 1, 0, 1),
        tag_rs1b(255, 223, 0x11D, 0, 1, 0, 1),
        1, 20, 10, 1,
        es_n0_cdb=600, cal_ref_bits=0,
    )
    add(
        "RS1B_255_223_CCSDS_DUAL_GMD_B10_L1",
        "rs1b",
        (255, 223, 0x187, 112, 11, 1, 1),
        tag_rs1b(255, 223, 0x187, 112, 11, 1, 1),
        1, 20, 10, 1,
        es_n0_cdb=600, cal_ref_bits=0,
    )

    # 2. QR Header
    for prof, pname in [(1, "FORMAT"), (2, "VERSION")]:
        add(
            f"QR_HDR_{pname}_C2_B6_L1",
            "qr_header",
            (prof, 2),
            tag_qr_header(prof, 2),
            1, 20, 6, 1,
            es_n0_cdb=480, cal_ref_bits=0, min_cands=2,
        )

    # 3. Golay & Short Block Codes
    short_names = {
        1: "M17",
        2: "POCSAG31",
        3: "POCSAG32",
        4: "BT15",
        5: "BT_HEC",
        6: "TC63",
        7: "P25_NID",
        8: "DMR_QR16",
    }
    for prof in range(1, 9):
        for b in (8, 10):
            add(
                f"SHORT_{short_names[prof]}_ML_B{b}_L1",
                "golay_short",
                (prof, 1, 0),
                tag_golay_short(prof, 1, 0),
                1, 20, b, 1,
                es_n0_cdb=480, cal_ref_bits=48, min_cands=2,
            )
    add(
        "SHORT_TC63_IGN_ML_B8_L1",
        "golay_short",
        (6, 1, 1),
        tag_golay_short(6, 1, 1),
        1, 20, 8, 1,
        es_n0_cdb=480, cal_ref_bits=48, min_cands=2,
    )
    for prof in (2, 3):
        add(
            f"SHORT_{short_names[prof]}_CHASE_B8_L1",
            "golay_short",
            (prof, 2, 0),
            tag_golay_short(prof, 2, 0),
            1, 20, 8, 1,
            es_n0_cdb=520, cal_ref_bits=48, min_cands=1,
        )
    for b in (6, 8):
        add(
            f"SHORT_M17_ML_B{b}_L2",
            "golay_short",
            (1, 1, 0),
            tag_golay_short(1, 1, 0),
            1, 20, b, 2,
            es_n0_cdb=480, cal_ref_bits=48, min_cands=2,
        )

    # 4-6. Viterbi WAVA & MLSE (full g0, g1, invert, period, puncture bound)
    for b, looks in [(10, 1), (6, 1), (6, 2)]:
        add(
            f"WAVA_K9_64_TB_L1_B{b}_LK{looks}",
            "viterbi_wava",
            (9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 0),
            tag_viterbi_wava(9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 1, 1, 0),
            1, 20, b, looks,
            es_n0_cdb=460, cal_ref_bits=48,
        )
    add(
        "VIT_K4_144_ZT_L1_B10_LK1",
        "viterbi_wava",
        (4, 144, 0x0F, 0x0D, 0, 1, 0, 1, 0),
        tag_viterbi_wava(4, 144, 0x0F, 0x0D, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=48,
    )
    add(
        "VIT_K5_144_ZT_L1_B10_LK1",
        "viterbi_wava",
        (5, 144, 0x19, 0x17, 0, 1, 0, 1, 0),
        tag_viterbi_wava(5, 144, 0x19, 0x17, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=48,
    )
    add(
        "VIT_M17_LSF_K5_240_L8_B10_LK1",
        "viterbi_wava",
        (5, 240, 0x19, 0x17, 0, 1, 1, 8, 1),
        tag_viterbi_wava(5, 240, 0x19, 0x17, 0, 1, 1, 8, 61, 0x1BBBBBBBBBBBBBBB, 0),
        1, 20, 10, 1,
        es_n0_cdb=560, cal_ref_bits=48, min_cands=2,
    )
    add(
        "VIT_K7_1024_ZT_L1_B6_LK1",
        "viterbi_wava",
        (7, 1024, 0x6D, 0x4F, 0, 1, 0, 1, 0),
        tag_viterbi_wava(7, 1024, 0x6D, 0x4F, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 6, 1,
        es_n0_cdb=460, cal_ref_bits=48,
    )
    add(
        "VIT_K7_1024_CCSDS_ZT_L1_B10_LK1",
        "viterbi_wava",
        (7, 1024, 0x4F, 0x6D, 2, 1, 0, 1, 0),
        tag_viterbi_wava(7, 1024, 0x4F, 0x6D, 2, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=48,
    )
    add(
        "VIT_K7_32_ZT_REF_B10_LK1",
        "viterbi_wava",
        (7, 32, 0x4F, 0x6D, 2, 1, 0, 1, 0),
        tag_viterbi_wava(7, 32, 0x4F, 0x6D, 2, 1, 0, 1, 1, 1, 0),
        2, 20, 10, 1,
        es_n0_cdb=520, cal_ref_bits=48, min_ref_bits=16,
    )
    for b in (6, 10):
        add(
            f"MLSE_FM0_128_M1_L1_B{b}_LK1",
            "mlse",
            (1, 128, 1, 1),
            tag_mlse(1, 128, 1, 1),
            1, 20, b, 1,
            es_n0_cdb=740, cal_ref_bits=64,
        )
    add(
        "MLSE_MILLER_128_M4_L1_B10_LK1",
        "mlse",
        (2, 128, 4, 1),
        tag_mlse(2, 128, 4, 1),
        1, 20, 10, 1,
        es_n0_cdb=1020, cal_ref_bits=64,
    )

    # 7. Binary Image & Block OSD (custom OSD binds exact generator matrix SHA/FNV64)
    for prof, pname, n, k in [
        (1, "QR1H", 208, 72),
        (2, "QR2H", 352, 128),
        (3, "EBCH128", 128, 64),
        (4, "IL2P15", 120, 104),
    ]:
        crefb = 48 if (n - k) < 32 else 0
        for b in (4, 6, 8):
            add(
                f"OSD_{pname}_O2_B{b}_L1",
                "osd",
                (prof, n, k, 2),
                tag_osd(prof, n, k, 2),
                1, 20, b, 1,
                es_n0_cdb=680,
                cal_ref_bits=crefb,
            )
    add(
        "OSD_EBCH128_O2_B6_L2",
        "osd",
        (3, 128, 64, 2),
        tag_osd(3, 128, 64, 2),
        1, 20, 6, 2,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    for model, mname in [(1, "SIGN"), (2, "REF")]:
        crefb_eb = 48 if model == 2 else 0
        mrefb = 16 if model == 2 else 0
        add(
            f"OSD_EBCH128_O2_{mname}_B10_L1",
            "osd",
            (3, 128, 64, 2),
            tag_osd(3, 128, 64, 2),
            model, 20, 10, 1,
            es_n0_cdb=600, cal_ref_bits=crefb_eb, min_ref_bits=mrefb,
        )
        for prof, pname, n, k in [
            (1, "QR1H", 208, 72),
            (2, "QR2H", 352, 128),
            (4, "IL2P15", 120, 104),
        ]:
            crefb = 48 if ((n - k) < 32 or model == 2) else 0
            add(
                f"OSD_{pname}_O1_{mname}_B10_L1",
                "osd",
                (prof, n, k, 1),
                tag_osd(prof, n, k, 1),
                model, 20, 10, 1,
                es_n0_cdb=680 if prof == 4 else 620,
                cal_ref_bits=crefb, min_ref_bits=mrefb,
            )
    for b in (4, 6, 8):
        add(
            f"OSD_EBCH128_O3_B{b}_L1",
            "osd",
            (3, 128, 64, 3),
            tag_osd(3, 128, 64, 3),
            1, 20, b, 1,
            es_n0_cdb=680, cal_ref_bits=0,
        )
    add(
        "OSD_EBCH128_O1_B8_L2",
        "osd",
        (3, 128, 64, 1),
        tag_osd(3, 128, 64, 1),
        1, 20, 8, 2,
        es_n0_cdb=620, cal_ref_bits=0,
    )
    gh_99_37 = hash_osd_generator(build_custom_osd_99_37())
    add(
        "OSD_CUSTOM_99_37_O2_B4_L1",
        "osd",
        (0, 99, 37, 2),
        tag_osd(0, 99, 37, 2, gh_99_37),
        1, 20, 4, 1,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    gh_16_4 = hash_osd_generator(build_custom_osd_16_4())
    add(
        "OSD_CUSTOM_16_4_O0_B2_L1",
        "osd",
        (0, 16, 4, 0),
        tag_osd(0, 16, 4, 0, gh_16_4),
        1, 20, 2, 1,
        es_n0_cdb=700, cal_ref_bits=48, min_ref_bits=16, min_np_excess_q16=0,
    )

    # 8. LDPC_HF (22 graphs, full iterations budget bound)
    ldpc_max_order = {
        1: 3, 2: 3, 3: 3, 4: 3, 5: 3, 6: 3,
        7: 2, 8: 0, 9: 2, 10: 2, 11: 2, 12: 0,
        13: 0, 14: 0, 15: 0, 16: 0, 17: 2, 18: 0,
        19: 0, 20: 0, 21: 0, 22: 0,
    }
    high_rate_ldpc = {13, 14, 18, 19, 20, 22}

    def ldpc_ref(gid: int, model: int) -> Tuple[int, int]:
        req = (gid in LDPC_REQUIRE_SYNC) or (model == 2)
        return (64 if req else 0, 16 if req else 0)

    for gid in range(1, 23):
        mo = ldpc_max_order[gid]
        snr = 620 if gid in high_rate_ldpc else 520
        crb, mrb = ldpc_ref(gid, 1)
        add(
            f"LDPC_G{gid}_O{mo}_F0_B4_L2",
            "ldpc_hf",
            (gid, 25, mo, 0),
            tag_ldpc_hf(gid, 25, mo, 0),
            1, 20, 4, 2,
            es_n0_cdb=snr, cal_ref_bits=crb, min_ref_bits=mrb,
        )
        if mo == 3:
            add(
                f"LDPC_G{gid}_O2_F0_B4_L2",
                "ldpc_hf",
                (gid, 25, 2, 0),
                tag_ldpc_hf(gid, 25, 2, 0),
                1, 20, 4, 2,
                es_n0_cdb=snr, cal_ref_bits=crb, min_ref_bits=mrb,
            )
        if mo == 0:
            add(
                f"LDPC_G{gid}_O0_F0_B4_L1",
                "ldpc_hf",
                (gid, 25, 0, 0),
                tag_ldpc_hf(gid, 25, 0, 0),
                1, 20, 4, 1,
                es_n0_cdb=snr, cal_ref_bits=crb, min_ref_bits=mrb,
            )

    add(
        "LDPC_FT8_O3_F1_B4_L2",
        "ldpc_hf",
        (1, 25, 3, 1),
        tag_ldpc_hf(1, 25, 3, 1),
        1, 20, 4, 2,
        es_n0_cdb=520, cal_ref_bits=64, min_ref_bits=16,
    )
    for fc in (0, 1):
        add(
            f"LDPC_FT8_I1_O3_F{fc}_B4_L2",
            "ldpc_hf",
            (1, 1, 3, fc),
            tag_ldpc_hf(1, 1, 3, fc),
            1, 20, 4, 2,
            es_n0_cdb=580, cal_ref_bits=64, min_ref_bits=16,
        )
    for looks in (1, 2):
        add(
            f"LDPC_FT8_O0_F0_B4_L{looks}",
            "ldpc_hf",
            (1, 25, 0, 0),
            tag_ldpc_hf(1, 25, 0, 0),
            1, 20, 4, looks,
            es_n0_cdb=540, cal_ref_bits=64, min_ref_bits=16,
        )

    noise_ldpc = [
        (1, 12, 2, 0),
        (1, 12, 2, 1),
        (2, 12, 2, 0),
        (3, 12, 2, 0),
        (4, 12, 2, 0),
        (6, 12, 2, 0),
        (10, 12, 2, 0),
        (17, 12, 2, 0),
        (21, 16, 0, 0),
    ]
    for gid, it_v, ord_v, fc in noise_ldpc:
        for model, mname in [(1, "SIGN"), (2, "REF")]:
            crb, mrb = ldpc_ref(gid, model)
            add(
                f"LDPC_G{gid}_O{ord_v}_F{fc}_{mname}_B8_L2",
                "ldpc_hf",
                (gid, it_v, ord_v, fc),
                tag_ldpc_hf(gid, it_v, ord_v, fc),
                model, 20, 8, 2,
                es_n0_cdb=540, cal_ref_bits=crb, min_ref_bits=mrb,
            )

    # H0 suite 25-iter FT8 REF & 16-iter DATAC0 BP cells
    add(
        "LDPC_FT8_I25_O2_F0_REF_B8_L2",
        "ldpc_hf",
        (1, 25, 2, 0),
        tag_ldpc_hf(1, 25, 2, 0),
        2, 20, 8, 2,
        es_n0_cdb=540, cal_ref_bits=64, min_ref_bits=16,
    )
    add(
        "LDPC_G17_I16_O0_F0_B8_L2",
        "ldpc_hf",
        (17, 16, 0, 0),
        tag_ldpc_hf(17, 16, 0, 0),
        1, 20, 8, 2,
        es_n0_cdb=560, cal_ref_bits=64, min_ref_bits=16,
    )

    for gid, ord_v in [(1, 0), (1, 2), (6, 3), (17, 2), (10, 2), (6, 2)]:
        crb, mrb = ldpc_ref(gid, 1)
        add(
            f"LDPC_G{gid}_O{ord_v}_F0_B6_L2",
            "ldpc_hf",
            (gid, 25, ord_v, 0),
            tag_ldpc_hf(gid, 25, ord_v, 0),
            1, 20, 6, 2,
            es_n0_cdb=540, cal_ref_bits=crb, min_ref_bits=mrb,
        )
    for gid in (1, 6, 10, 17):
        crb, mrb = ldpc_ref(gid, 1)
        add(
            f"LDPC_G{gid}_O0_F0_B8_L2",
            "ldpc_hf",
            (gid, 25, 0, 0),
            tag_ldpc_hf(gid, 25, 0, 0),
            1, 20, 8, 2,
            es_n0_cdb=540, cal_ref_bits=crb, min_ref_bits=mrb,
        )

    # 9. VARA_HF Bulk & Control (F=24, b=20, N=18,000,000 -> Q_cell >= 20.2 bits)
    add(
        "VARA_BULK_K256_R12_F24_B20_L12",
        "vara_bulk",
        (256, 2),
        tag_vara_bulk(256, 2),
        1, 24, 20, 12,
        es_n0_cdb=640, cal_ref_bits=128, min_ref_bits=32,
    )
    for looks in (12, 16):
        add(
            f"VARA_BULK_K512_R12_F24_B20_L{looks}",
            "vara_bulk",
            (512, 2),
            tag_vara_bulk(512, 2),
            1, 24, 20, looks,
            es_n0_cdb=640, cal_ref_bits=128, min_ref_bits=32,
        )
    for ctrl, cname in [(1, "WAVA"), (2, "EBCH")]:
        add(
            f"VARA_CTRL_{cname}_F24_B20_L12",
            "vara_ctrl",
            (ctrl,),
            tag_vara_ctrl(ctrl),
            1, 24, 20, 12,
            es_n0_cdb=680, cal_ref_bits=128, min_ref_bits=32, min_cands=(1 if ctrl == 1 else 2),
        )

    return specs


# --- Exact 100-digit Decimal Bonferroni Clopper-Pearson outward-rounded Q48 bounds ---

def _betacf_dec(a: Decimal, b: Decimal, x: Decimal) -> Decimal:
    qab = a + b
    qap = a + Decimal(1)
    qam = a - Decimal(1)
    tiny = Decimal("1e-95")
    eps = Decimal("1e-88")
    c = Decimal(1)
    d = Decimal(1) - qab * x / qap
    if abs(d) < tiny:
        d = tiny
    d = Decimal(1) / d
    h = d
    for m in range(1, 400):
        md = Decimal(m)
        m2 = Decimal(2 * m)
        aa = md * (b - md) * x / ((qam + m2) * (a + m2))
        d = Decimal(1) + aa * d
        if abs(d) < tiny:
            d = tiny
        c = Decimal(1) + aa / c
        if abs(c) < tiny:
            c = tiny
        d = Decimal(1) / d
        h *= d * c
        aa = -(a + md) * (qab + md) * x / ((a + m2) * (qap + m2))
        d = Decimal(1) + aa * d
        if abs(d) < tiny:
            d = tiny
        c = Decimal(1) + aa / c
        if abs(c) < tiny:
            c = tiny
        d = Decimal(1) / d
        delt = d * c
        h *= delt
        if abs(delt - Decimal(1)) < eps:
            break
    return h


def _lgamma_stirling_dec(z: Decimal) -> Decimal:
    acc = Decimal(0)
    cur = z
    while cur < Decimal(40):
        acc -= cur.ln()
        cur += Decimal(1)
    ln_2pi = Decimal(
        "1.83787706640934548356065947281123527972279494727556682563430308096553139185452079585960915873904979685"
    )
    inv = Decimal(1) / cur
    inv2 = inv * inv
    bernoulli_coeffs = [
        (1, 12), (-1, 360), (1, 1260), (-1, 1680), (1, 1188),
        (-691, 360360), (1, 156), (-3617, 122400), (43867, 244188),
        (-174611, 125400), (77683, 5796), (-236364091, 1506960),
        (657931, 300), (-3392780147, 93960),
        (1723168255201, 2492028), (-7709321041217, 505920),
    ]
    series = Decimal(0)
    p = inv
    for num, den in bernoulli_coeffs:
        series += (Decimal(num) / Decimal(den)) * p
        p *= inv2
    return acc + (cur - Decimal("0.5")) * cur.ln() - cur + Decimal("0.5") * ln_2pi + series


def _betainc_dec(a: Decimal, b: Decimal, x: Decimal) -> Decimal:
    if x <= Decimal(0):
        return Decimal(0)
    if x >= Decimal(1):
        return Decimal(1)
    lbeta = _lgamma_stirling_dec(a) + _lgamma_stirling_dec(b) - _lgamma_stirling_dec(a + b)
    bt = (a * x.ln() + b * (Decimal(1) - x).ln() - lbeta).exp()
    if x < (a + Decimal(1)) / (a + b + Decimal(2)):
        return bt * _betacf_dec(a, b, x) / a
    return Decimal(1) - bt * _betacf_dec(b, a, Decimal(1) - x) / b


def clopper_pearson_q48(
    n_trials: int,
    n_event_t: int,
    n_false_event_t: int,
    m_cells: int,
) -> Tuple[int, int]:
    if n_trials <= 0 or n_event_t <= 0 or n_event_t > n_trials:
        raise ValueError(f"Invalid event_t counts: {n_event_t} / {n_trials}")
    if n_false_event_t < 0 or n_false_event_t >= n_event_t:
        raise ValueError(f"Invalid false_event_t counts: {n_false_event_t} / {n_event_t}")

    with localcontext() as ctx:
        ctx.prec = 100
        alpha_side = Decimal(ALPHA_TOTAL_STR) / Decimal(2 * m_cells)
        scale_q48 = Decimal(ONE_Q48)

        if n_event_t == n_trials:
            l_lo = (alpha_side.ln() / Decimal(n_trials)).exp()
        else:
            a = Decimal(n_event_t)
            b = Decimal(n_trials - n_event_t + 1)
            lo = Decimal(0)
            hi = Decimal(1)
            for _ in range(180):
                mid = (lo + hi) * Decimal("0.5")
                if _betainc_dec(a, b, mid) < alpha_side:
                    lo = mid
                else:
                    hi = mid
            l_lo = lo

        l_lo_q48 = int((l_lo * scale_q48).to_integral_value(rounding=ROUND_FLOOR))
        l_lo_q48 = max(1, min(ONE_Q48, l_lo_q48))

        if n_false_event_t == 0:
            u_hi = Decimal(1) - (alpha_side.ln() / Decimal(n_event_t)).exp()
        else:
            a_u = Decimal(n_false_event_t + 1)
            b_u = Decimal(n_event_t - n_false_event_t)
            lo = Decimal(0)
            hi = Decimal(1)
            for _ in range(180):
                mid = (lo + hi) * Decimal("0.5")
                lower_tail = Decimal(1) - _betainc_dec(a_u, b_u, mid)
                if lower_tail > alpha_side:
                    lo = mid
                else:
                    hi = mid
            u_hi = hi

        u_hi_q48 = int((u_hi * scale_q48).to_integral_value(rounding=ROUND_CEILING))
        u_hi_q48 = max(1, min(ONE_Q48 - 1, u_hi_q48))
        return l_lo_q48, u_hi_q48


def _exp2_frac_ceil_q60(frac_q16: int) -> int:
    if frac_q16 == 0:
        return ONE_Q60
    acc = ONE_Q60
    for bit in range(16):
        if ((frac_q16 >> (15 - bit)) & 1) != 0:
            prod = acc * POW2_NEG_K_CEIL_Q60[bit]
            acc = (prod + (ONE_Q60 - 1)) >> 60
    return acc


def _log2_ratio_floor_q16(num: int, den: int) -> int:
    def scale_down_to_62(x: int) -> Tuple[int, int]:
        bx = x.bit_length()
        if bx > 62:
            shr = bx - 62
            return (x >> shr), -shr
        shl = 62 - bx
        return (x << shl), shl

    def scale_up_to_62(x: int) -> Tuple[int, int]:
        bx = x.bit_length()
        if bx > 62:
            shr = bx - 62
            mask = (1 << shr) - 1
            return ((x >> shr) + (1 if (x & mask) != 0 else 0)), -shr
        shl = 62 - bx
        return (x << shl), shl

    n62, sn = scale_down_to_62(num)
    d62, sd = scale_up_to_62(den)
    k = sd - sn
    ratio_q60 = (n62 << 60) // d62
    while ratio_q60 < ONE_Q60:
        ratio_q60 <<= 1
        k -= 1
    while ratio_q60 >= (2 * ONE_Q60):
        ratio_q60 >>= 1
        k += 1
    frac_bits = 0
    for _ in range(16):
        ratio_q60 = (ratio_q60 * ratio_q60) >> 60
        frac_bits <<= 1
        if ratio_q60 >= (2 * ONE_Q60):
            frac_bits |= 1
            ratio_q60 >>= 1
    return k * 65536 + frac_bits


def compute_cell_posterior_q16(
    l_lo_q48: int, u_hi_q48: int, fa_bits: int, log_h0_h1_q16: int = 0
) -> int:
    num96 = (ONE_Q48 - u_hi_q48) * l_lo_q48
    ul96 = u_hi_q48 * l_lo_q48
    h_int = log_h0_h1_q16 >> 16
    h_frac = log_h0_h1_q16 & 0xFFFF
    frac_q60 = _exp2_frac_ceil_q60(h_frac)
    shift = 36 + h_int - fa_bits
    if shift >= 0:
        noise_term96 = frac_q60 << shift
    else:
        rsh = -shift
        mask = (1 << rsh) - 1
        noise_term96 = (frac_q60 >> rsh) + (1 if (frac_q60 & mask) != 0 else 0)
    return _log2_ratio_floor_q16(num96, ul96 + noise_term96)


def canonical_calibration_id(rec_no_id: Dict[str, Any]) -> int:
    hash_fields = {
        "cal_ref_bits": int(rec_no_id["cal_ref_bits"]),
        "decoder_tag": int(rec_no_id["decoder_tag"]),
        "es_n0_cdb": int(rec_no_id["es_n0_cdb"]),
        "fa_bits": int(rec_no_id["fa_bits"]),
        "l_lo_q48": int(rec_no_id["l_lo_q48"]),
        "looks": int(rec_no_id["looks"]),
        "max_llr_scale_q16": int(rec_no_id["max_llr_scale_q16"]),
        "min_cands": int(rec_no_id["min_cands"]),
        "min_llr_scale_q16": int(rec_no_id["min_llr_scale_q16"]),
        "min_np_excess_q16": int(rec_no_id["min_np_excess_q16"]),
        "min_ref_bits": int(rec_no_id["min_ref_bits"]),
        "model": int(rec_no_id["model"]),
        "n_event_t": int(rec_no_id["n_event_t"]),
        "n_false_event_t": int(rec_no_id["n_false_event_t"]),
        "n_trials": int(rec_no_id["n_trials"]),
        "odds_bits": int(rec_no_id["odds_bits"]),
        "profile": str(rec_no_id["profile"]),
        "sampler": str(rec_no_id.get("sampler", SAMPLER_ID)),
        "seed_hex": str(rec_no_id["seed_hex"]),
        "u_hi_q48": int(rec_no_id["u_hi_q48"]),
    }
    canon = json.dumps(hash_fields, sort_keys=True, separators=(",", ":")).encode("utf-8")
    cid = int.from_bytes(hashlib.sha256(canon).digest()[:4], "big")
    if cid == 0:
        cid = 1
    return cid


def emit_cell_bounds_inc(cells: List[Dict[str, Any]], out_path: Path) -> None:
    seen_cids = set()
    lines = [
        "// Auto-generated by tools/gen_cells.py — DO NOT EDIT.",
        "struct CalibratedCellRecord {",
        "    uint32_t calibration_id;",
        "    uint32_t decoder_tag;",
        "    uint32_t model;",
        "    uint32_t fa_bits;",
        "    uint32_t odds_bits;",
        "    uint32_t looks;",
        "    uint32_t min_cands;",
        "    uint32_t min_np_excess_q16;",
        "    uint64_t l_lo_q48;",
        "    uint64_t u_hi_q48;",
        "    int32_t  es_n0_cdb;",
        "    uint32_t cal_ref_bits;",
        "    uint32_t min_ref_bits;",
        "    uint32_t min_llr_scale_q16;",
        "    uint32_t max_llr_scale_q16;",
        "};",
        f"static constexpr size_t kCalibratedCellCount = {len(cells)}u;",
        "static constexpr CalibratedCellRecord kCalibratedCells[] = {",
    ]
    for c in sorted(cells, key=lambda x: int(x["calibration_id"])):
        cid = int(c["calibration_id"])
        if not (cid != 0 and cid not in seen_cids):
            raise RuntimeError(f"Duplicate/zero calibration_id 0x{cid:08x}")
        seen_cids.add(cid)
        lines.append(
            f"    {{ 0x{cid:08x}u, 0x{int(c['decoder_tag']):08x}u, {int(c['model'])}u, "
            f"{int(c['fa_bits'])}u, {int(c['odds_bits'])}u, {int(c['looks'])}u, "
            f"{int(c['min_cands'])}u, {int(c['min_np_excess_q16'])}u, "
            f"{int(c['l_lo_q48'])}ULL, {int(c['u_hi_q48'])}ULL, "
            f"{int(c['es_n0_cdb'])}, {int(c['cal_ref_bits'])}u, {int(c['min_ref_bits'])}u, "
            f"{int(c['min_llr_scale_q16'])}u, {int(c['max_llr_scale_q16'])}u }},"
        )
    lines.append("};")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def emit_runner_table(specs: List[Dict[str, Any]], out_path: Path) -> None:
    fam_enum = {
        "verify": 0,
        "rs1b": 1,
        "qr_header": 2,
        "golay_short": 3,
        "viterbi_wava": 4,
        "viterbi_ccsds": 5,
        "mlse": 6,
        "osd": 7,
        "ldpc_hf": 8,
        "vara_bulk": 9,
        "vara_ctrl": 10,
        "ble": 11,
        "rfid": 12,
    }
    lines = [
        "// Auto-generated runner table for tools/calibrate_cells_runner.cpp",
        "struct RunnerCellSpec {",
        "    const char *profile;",
        "    uint32_t family_id;",
        "    uint32_t decoder_tag;",
        "    uint32_t model;",
        "    uint32_t fa_bits;",
        "    uint32_t odds_bits;",
        "    uint32_t looks;",
        "    uint32_t n_trials;",
        "    int32_t es_n0_cdb;",
        "    uint32_t cal_ref_bits;",
        "    uint64_t seed;",
        "    uint32_t p[9];",
        "};",
        f"static constexpr size_t kRunnerCellCount = {len(specs)}u;",
        "static constexpr RunnerCellSpec kRunnerCells[] = {",
    ]
    for s in specs:
        ps = list(s["params"]) + [0] * (9 - len(s["params"]))
        p_str = ", ".join(f"{int(v)}u" for v in ps)
        prof_q = json.dumps(s["profile"])
        lines.append(
            f"    {{ {prof_q}, {fam_enum[s['family']]}u, 0x{s['decoder_tag']:08x}u, "
            f"{s['model']}u, {s['fa_bits']}u, {s['odds_bits']}u, {s['looks']}u, "
            f"{s['n_trials']}u, {s['es_n0_cdb']}, {s['cal_ref_bits']}u, "
            f"{s['seed_hex']}ULL, {{ {p_str} }} }},"
        )
    lines.append("};")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def run_self_test() -> None:
    specs = build_cell_specs()
    m = len(specs)
    if not (m >= 155):
        raise RuntimeError(f"Expected >= 155 cells, got {m}")
    # Verify weak trellis (0x100, 0x001) != calibrated (0x1AF, 0x11D) (BC-P0-03)
    if tag_viterbi_wava(9, 64, 0x100, 0x001, 0, 3, 0, 1, 1, 1, 0) == tag_viterbi_wava(9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 1, 1, 0):
        raise RuntimeError("Weak trellis tag collision!")
    # Verify fcr/prim distinction on RS1B (BC-P0-03)
    if tag_rs1b(155, 125, 0x11D, 0, 1, 0, 1) == tag_rs1b(155, 125, 0x11D, 1, 1, 0, 1):
        raise RuntimeError("RS1B fcr tag collision!")
    # Verify custom OSD matrix distinction (BC-P0-03)
    if tag_osd(0, 16, 4, 0, hash_osd_generator(build_custom_osd_16_4())) == tag_osd(0, 16, 4, 0, hash_osd_generator(bytes([0x80, 0x01, 0x40, 0x03, 0x20, 0x05, 0x10, 0x09]))):
        raise RuntimeError("Custom OSD generator hash collision!")
    # Verify LDPC iterations distinction (BC-P0-03)
    if tag_ldpc_hf(1, 1, 3, 0) == tag_ldpc_hf(1, 25, 3, 0):
        raise RuntimeError("LDPC iterations tag collision!")
    # Verify all standalone verify cells enforce min_cands >= 2 (BC-P0-04)
    for s in specs:
        if s["family"] == "verify" and s["min_cands"] < 2:
            raise RuntimeError(f"Standalone cell {s['profile']} has min_cands < 2")

    l_lo, u_hi = clopper_pearson_q48(10_000_000, 9_850_000, 0, m)
    q16 = compute_cell_posterior_q16(l_lo, u_hi, 20, 0)
    if not (q16 >= 18 * 65536):
        raise RuntimeError(f"Expected >= 18 bits at F=20 N=10M, got {q16 / 65536:.3f}")

    l_lo24, u_hi24 = clopper_pearson_q48(18_000_000, 17_800_000, 0, m)
    q16_24 = compute_cell_posterior_q16(l_lo24, u_hi24, 24, 0)
    if not (q16_24 >= 20 * 65536):
        raise RuntimeError(f"Expected >= 20 bits at F=24 N=18M, got {q16_24 / 65536:.3f}")
    print(
        f"gen_cells.py --self-test PASS: M={m} unique parameter-complete cells, "
        f"Q_cell(F=20,10M)={q16/65536:.3f}b, Q_cell(F=24,18M)={q16_24/65536:.3f}b"
    )


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--bootstrap", action="store_true")
    ap.add_argument("--emit-runner-table", type=Path, default=None)
    ap.add_argument("--ingest", type=Path, default=None)
    args = ap.parse_args()

    root = Path(__file__).resolve().parent.parent
    specs = build_cell_specs()
    m_cells = len(specs)

    if args.self_test:
        run_self_test()
        return

    if args.emit_runner_table is not None:
        emit_runner_table(specs, args.emit_runner_table)
        return

    if args.bootstrap:
        boot_cells = []
        for s in specs:
            # Bootstrap uses distinct synthetic count n_trials - 1 + "bootstrap_unmeasured" sampler tag
            # so bootstrap IDs are strictly disjoint from measured holdout IDs and never write calibration.json.
            n_ev_boot = s["n_trials"]
            l_lo, u_hi = clopper_pearson_q48(s["n_trials"], n_ev_boot, 0, m_cells)
            rec = dict(s)
            rec["sampler"] = "bootstrap_unmeasured"
            rec["n_event_t"] = n_ev_boot
            rec["n_false_event_t"] = 0
            rec["l_lo_q48"] = l_lo
            rec["u_hi_q48"] = u_hi
            rec["calibration_id"] = canonical_calibration_id(rec)
            boot_cells.append(rec)
        emit_cell_bounds_inc(boot_cells, root / "src/generated/cell_bounds.inc")
        print(f"Bootstrapped {len(boot_cells)} unmeasured cells into src/generated/cell_bounds.inc")
        return

    if args.ingest is not None:
        raw_doc = json.loads(args.ingest.read_text(encoding="utf-8"))
        if raw_doc.get("sampler") != SAMPLER_ID:
            raise RuntimeError(f"Expected sampler={SAMPLER_ID}, got {raw_doc.get('sampler')}")
        by_prof = {r["profile"]: r for r in raw_doc["results"]}
        enriched = []
        for s in specs:
            if s["profile"] not in by_prof:
                raise RuntimeError(f"Missing raw calibration result for {s['profile']}")
            r = by_prof[s["profile"]]
            n_tr = int(r["n_trials"])
            n_ev = int(r["n_event_t"])
            n_fa = int(r["n_false_event_t"])
            n_cf = int(r["n_corrupted_frames"])
            n_bf = int(r["n_total_bit_flips"])
            if not (n_tr == s["n_trials"] and n_tr >= 3_000_000):
                raise RuntimeError(f"{s['profile']}: expected n_tr={s['n_trials']}, got {n_tr}")
            if n_cf <= 0 or n_bf <= 0:
                raise RuntimeError(f"{s['profile']}: zero noisy bit flips ({n_cf}, {n_bf})")
            l_lo, u_hi = clopper_pearson_q48(n_tr, n_ev, n_fa, m_cells)
            q_cell = compute_cell_posterior_q16(l_lo, u_hi, s["fa_bits"], 0)
            if q_cell < s["odds_bits"] * 65536:
                raise RuntimeError(
                    f"Cell {s['profile']} Q_cell={q_cell/65536:.3f} < odds_bits={s['odds_bits']} "
                    f"(n_ev={n_ev}/{n_tr}, n_fa={n_fa})"
                )
            rec = {
                "profile": s["profile"],
                "family": s["family"],
                "decoder_tag": s["decoder_tag"],
                "model": s["model"],
                "fa_bits": s["fa_bits"],
                "odds_bits": s["odds_bits"],
                "looks": s["looks"],
                "min_cands": s["min_cands"],
                "min_np_excess_q16": s["min_np_excess_q16"],
                "cal_ref_bits": s["cal_ref_bits"],
                "min_ref_bits": s["min_ref_bits"],
                "min_llr_scale_q16": s["min_llr_scale_q16"],
                "max_llr_scale_q16": s["max_llr_scale_q16"],
                "es_n0_cdb": s["es_n0_cdb"],
                "sampler": SAMPLER_ID,
                "seed_hex": s["seed_hex"],
                "n_trials": n_tr,
                "n_event_t": n_ev,
                "n_false_event_t": n_fa,
                "n_corrupted_frames": n_cf,
                "n_total_bit_flips": n_bf,
                "l_lo_q48": l_lo,
                "u_hi_q48": u_hi,
                "q_cell_h0_bits": round(q_cell / 65536.0, 4),
            }
            rec["calibration_id"] = canonical_calibration_id(rec)
            enriched.append(rec)

        cal_doc = {
            "campaign_mode": "measured_holdout",
            "sampler": SAMPLER_ID,
            "alpha_total": float(ALPHA_TOTAL_STR),
            "alpha_per_side": float(Decimal(ALPHA_TOTAL_STR) / Decimal(2 * m_cells)),
            "cell_count": len(enriched),
            "total_trials": sum(int(c["n_trials"]) for c in enriched),
            "total_corrupted_frames": sum(int(c["n_corrupted_frames"]) for c in enriched),
            "total_bit_flips": sum(int(c["n_total_bit_flips"]) for c in enriched),
            "cells": enriched,
        }
        (root / "data/calibration.json").write_text(
            json.dumps(cal_doc, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
        emit_cell_bounds_inc(enriched, root / "src/generated/cell_bounds.inc")
        print(
            f"Ingested {len(enriched)} measured cells ({cal_doc['total_trials']:,} trials, "
            f"{cal_doc['total_bit_flips']:,} noisy bit flips) -> data/calibration.json & cell_bounds.inc"
        )
        return

    # Default verification mode
    cal_path = root / "data/calibration.json"
    doc = json.loads(cal_path.read_text(encoding="utf-8"))
    if doc.get("campaign_mode") != "measured_holdout" or doc.get("sampler") != SAMPLER_ID:
        raise RuntimeError("data/calibration.json is not a measured untruncated Box-Muller holdout campaign!")
    cells = doc["cells"]
    if len(cells) != m_cells:
        raise RuntimeError(f"Expected {m_cells} cells in data/calibration.json, got {len(cells)}")
    by_prof = {c["profile"]: c for c in cells}
    for s in specs:
        if s["profile"] not in by_prof:
            raise RuntimeError(f"Missing cell {s['profile']} in data/calibration.json")
        c = by_prof[s["profile"]]
        for k in (
            "decoder_tag", "model", "fa_bits", "odds_bits", "looks",
            "min_cands", "min_np_excess_q16", "cal_ref_bits", "min_ref_bits",
            "min_llr_scale_q16", "max_llr_scale_q16", "es_n0_cdb", "seed_hex", "n_trials",
        ):
            if c[k] != s[k]:
                raise RuntimeError(f"{s['profile']}: field {k} mismatch ({c[k]} != {s[k]})")
        if int(c.get("n_corrupted_frames", 0)) <= 0 or int(c.get("n_total_bit_flips", 0)) <= 0:
            raise RuntimeError(f"{s['profile']}: zero corrupted frames or bit flips in calibration.json")
        exp_l, exp_u = clopper_pearson_q48(int(c["n_trials"]), int(c["n_event_t"]), int(c["n_false_event_t"]), m_cells)
        if int(c["l_lo_q48"]) != exp_l or int(c["u_hi_q48"]) != exp_u:
            raise RuntimeError(f"{s['profile']}: Clopper-Pearson Q48 mismatch")
        exp_cid = canonical_calibration_id(c)
        if int(c["calibration_id"]) != exp_cid:
            raise RuntimeError(f"{s['profile']}: calibration_id mismatch")
        q_cell = compute_cell_posterior_q16(exp_l, exp_u, s["fa_bits"], 0)
        if q_cell < s["odds_bits"] * 65536:
            raise RuntimeError(f"{s['profile']}: Q_cell < odds_bits")

    emit_cell_bounds_inc(cells, root / "src/generated/cell_bounds.inc")
    print(f"Verified {len(cells)} measured cells in data/calibration.json & emitted cell_bounds.inc")


if __name__ == "__main__":
    main()
