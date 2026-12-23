#!/usr/bin/env python3
"""Holdout Clopper-Pearson calibrated cell table generator & verifier (BOBCAT_1.0 v1.0.1).

Modes:
  python3 tools/gen_cells.py                      # Verify data/calibration.json & emit src/generated/cell_bounds.inc
  python3 tools/gen_cells.py --self-test          # Verify 100-digit Decimal Clopper-Pearson, SHA-256 & spec injectivity
  python3 tools/gen_cells.py --bootstrap          # Emit bootstrap src/generated/cell_bounds.inc before holdout run
  python3 tools/gen_cells.py --emit-runner-table PATH
  python3 tools/gen_cells.py --ingest RAW_JSON    # Ingest measured Box-Muller holdout counts & emit JSON + .inc
"""

from __future__ import annotations

import argparse
from decimal import Decimal, ROUND_CEILING, ROUND_FLOOR, localcontext
import hashlib
import json
import math
from pathlib import Path
import struct
from typing import Any, Dict, List, Tuple

ONE_Q48 = 1 << 48
ONE_Q60 = 1 << 60
ALPHA_TOTAL_STR = "0.001"
SAMPLER_ID = "box_muller_f64_untruncated"
CALIBRATED_LLR_SCALE_Q16 = 65536  # Exact 1.0x calibrated LLR scale (R2-P0-03)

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

FAMILY_STANDALONE = 0
FAMILY_RS1B = 1
FAMILY_QR_HEADER = 2
FAMILY_GOLAY_SHORT = 3
FAMILY_VITERBI_WAVA = 4
FAMILY_VITERBI_CCSDS = 5
FAMILY_MLSE = 6
FAMILY_OSD = 7
FAMILY_LDPC_HF = 8
FAMILY_VARA_BULK = 9
FAMILY_VARA_CTRL = 10
FAMILY_ADSB = 11
FAMILY_BLE = 12
FAMILY_RFID = 13


def _pack_u32_pair(hi: int, lo: int) -> int:
    return ((hi & 0xFFFFFFFF) << 32) | (lo & 0xFFFFFFFF)


def sha256_tagged_words4(tag_a: int, tag_b: int, data: bytes) -> Tuple[int, int, int, int]:
    """Exact mirror of bobcat::verify::detail::sha256_tagged_words4."""
    msg = struct.pack("<II", tag_a & 0xFFFFFFFF, tag_b & 0xFFFFFFFF) + data
    dig = hashlib.sha256(msg).digest()
    return struct.unpack(">QQQQ", dig)


def encode_llr_widths(data_width: int = 16, ref_width: int = 16) -> int:
    if int(data_width) == 16 and int(ref_width) == 16:
        return 0
    return 0x80000000 | (int(data_width) & 0x7FFF) | ((int(ref_width) & 0x7FFF) << 16)


def matched_sigma2_q20(es_n0_q20: int) -> int:
    if es_n0_q20 <= 0:
        return 0
    q = ((1 << 39) + (es_n0_q20 >> 1)) // es_n0_q20
    return max(1, min(0xFFFFFFFF, int(q)))


def _make_spec(
    family: int,
    params6: Tuple[int, int, int, int, int, int],
    digest4: Tuple[int, int, int, int] = (0, 0, 0, 0),
    llr_widths: int = 0,
) -> Dict[str, Any]:
    out = {
        "family": int(family),
        "param": [int(x) for x in params6],
        "digest": [int(x) for x in digest4],
    }
    if int(llr_widths) != 0:
        out["llr_widths"] = int(llr_widths)
    return out


def _spec_key(spec: Dict[str, Any]) -> Tuple[Any, ...]:
    return (
        int(spec["family"]),
        int(spec.get("llr_widths", 0)),
        tuple(int(x) for x in spec["param"]),
        tuple(int(x) for x in spec["digest"]),
    )


U64_MAX = (1 << 64) - 1
U32_MAX = (1 << 32) - 1
I32_MIN = -(1 << 31)
I32_MAX = (1 << 31) - 1

SHORT_OBS_BITS = {1: 24, 2: 31, 3: 32, 4: 15, 5: 54, 6: 64, 7: 64, 8: 16}
LDPC_N_WIRE = {
    1: 174, 2: 128, 3: 128, 4: 240, 5: 240, 6: 128, 7: 256, 8: 512,
    9: 112, 10: 224, 11: 256, 12: 512, 13: 504, 14: 2580, 15: 2048,
    16: 8192, 17: 256, 18: 8192, 19: 2048, 20: 1472, 21: 384, 22: 420,
}


def _loads_no_dup_keys(text: str) -> Any:
    def _pairs_hook(pairs: List[Tuple[str, Any]]) -> Dict[str, Any]:
        out: Dict[str, Any] = {}
        for k, v in pairs:
            if k in out:
                raise RuntimeError(f"Duplicate JSON object key: {k!r}")
            out[k] = v
        return out
    return json.loads(text, object_pairs_hook=_pairs_hook)


def _strict_int(val: Any, name: str, lo: int = 0, hi: int = U64_MAX) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise RuntimeError(f"{name}: expected strict integer, got {type(val).__name__} ({val!r})")
    if val < lo or val > hi:
        raise RuntimeError(f"{name}: value {val} outside [{lo}, {hi}]")
    return val


def _cell_non_erased_bits(family: str, runner_params: Tuple[int, ...], erased_bits: int) -> int:
    if family == "rs1b":
        cw = int(runner_params[0]) * 8
    elif family == "qr_header":
        cw = (15 if int(runner_params[0]) == 1 else 18) * int(runner_params[1])
    elif family == "golay_short":
        cw = SHORT_OBS_BITS[int(runner_params[0])]
    elif family == "viterbi_wava":
        if int(runner_params[8]) == 1:
            cw = 368
        elif int(runner_params[5]) == 3:
            cw = 2 * int(runner_params[1])
        else:
            cw = 2 * (int(runner_params[1]) + int(runner_params[0]) - 1)
    elif family == "mlse":
        cw = 2 * int(runner_params[1])
    elif family == "osd":
        cw = int(runner_params[1])
    elif family == "ldpc_hf":
        cw = LDPC_N_WIRE[int(runner_params[0])]
    elif family == "vara_bulk":
        k_v = int(runner_params[0])
        comb = int(runner_params[3])
        cw = 2 * k_v + (((k_v >> 2) + k_v) if comb == 2 else 0)
    elif family == "vara_ctrl":
        cw = 128
    else:
        raise RuntimeError(f"Unsupported calibration family for non_erased_bits: {family!r}")
    if cw <= erased_bits:
        raise RuntimeError(f"Invalid cw_bits={cw} <= erased_bits={erased_bits} for {family}")
    return cw - erased_bits


def canonical_experiment_sha256(s: Dict[str, Any], n_trials_override: int | None = None) -> str:
    spec = s["spec"]
    n_tr = int(s["n_trials"]) if n_trials_override is None else int(n_trials_override)
    exp_fe = int(s.get("expected_forced_erasures", 0))
    if n_trials_override is not None and int(s.get("erased_bits_per_trial", 0)) > 0:
        exp_fe = int(s["erased_bits_per_trial"]) * n_tr
    preimage = b"BOBCAT-CAL-EXP-V2\x00" + struct.pack(
        "<II6Q4QIIIIIIIIIIiIQ2Q",
        int(spec["family"]) & 0xFFFFFFFF,
        int(spec.get("llr_widths", 0)) & 0xFFFFFFFF,
        *(int(x) & 0xFFFFFFFFFFFFFFFF for x in spec["param"]),
        *(int(x) & 0xFFFFFFFFFFFFFFFF for x in spec["digest"]),
        int(s["model"]) & 0xFFFFFFFF,
        int(s["fa_bits"]) & 0xFFFFFFFF,
        int(s["odds_bits"]) & 0xFFFFFFFF,
        int(s["looks"]) & 0xFFFFFFFF,
        int(s["min_cands"]) & 0xFFFFFFFF,
        int(s["min_np_excess_q16"]) & 0xFFFFFFFF,
        int(s["cal_ref_bits"]) & 0xFFFFFFFF,
        int(s["min_ref_bits"]) & 0xFFFFFFFF,
        int(s["min_llr_scale_q16"]) & 0xFFFFFFFF,
        int(s["max_llr_scale_q16"]) & 0xFFFFFFFF,
        int(s["es_n0_cdb"]),
        int(s["min_es_n0_q20"]) & 0xFFFFFFFF,
        int(s["seed_hex"], 16) & 0xFFFFFFFFFFFFFFFF,
        n_tr & 0xFFFFFFFFFFFFFFFF,
        exp_fe & 0xFFFFFFFFFFFFFFFF,
    )
    return hashlib.sha256(preimage).hexdigest()


# --- Lossless structural DecoderCellSpec constructors (mirror src/verify/cell_registry.hpp) ---

def spec_rs1b(
    n: int,
    k: int,
    poly: int,
    fcr: int,
    prim: int,
    basis: int,
    soft_mode: int,
    erased_count: int = 0,
    er_mask: bytes = b"",
) -> Dict[str, Any]:
    dig = (0, 0, 0, 0)
    if erased_count != 0 and er_mask and n != 0:
        assert len(er_mask) == n
        dig = sha256_tagged_words4(n, soft_mode, er_mask)
    return _make_spec(
        FAMILY_RS1B,
        (
            _pack_u32_pair(n, k),
            _pack_u32_pair(poly, fcr),
            _pack_u32_pair(prim, basis),
            _pack_u32_pair(soft_mode, erased_count),
            0,
            0,
        ),
        dig,
    )


def spec_qr_header(profile: int, copies: int) -> Dict[str, Any]:
    return _make_spec(FAMILY_QR_HEADER, (_pack_u32_pair(profile, copies), 0, 0, 0, 0, 0))


def spec_golay_short(profile: int, algorithm: int, uap_or_flags: int = 0) -> Dict[str, Any]:
    if profile == 5:  # BOBCAT_SHORT_BT_HEC
        eff_uap = uap_or_flags & 0xFF
    elif profile == 6:  # BOBCAT_SHORT_TC63
        eff_uap = 1 if (uap_or_flags & 1) != 0 else 0
    else:
        eff_uap = 0
    return _make_spec(FAMILY_GOLAY_SHORT, (_pack_u32_pair(profile, algorithm), eff_uap, 0, 0, 0, 0))


def spec_viterbi_wava(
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
) -> Dict[str, Any]:
    return _make_spec(
        FAMILY_VITERBI_WAVA,
        (
            _pack_u32_pair(constraint, data_bits),
            _pack_u32_pair(g0, g1),
            _pack_u32_pair(invert, termination),
            _pack_u32_pair(profile, list_sz),
            _pack_u32_pair(period, start_state),
            puncture & 0xFFFFFFFFFFFFFFFF,
        ),
    )


def spec_mlse(
    line_code: int,
    data_bits: int,
    m: int,
    list_sz: int,
    last_level: int = 1,
    last_bit: int = 0,
) -> Dict[str, Any]:
    return _make_spec(
        FAMILY_MLSE,
        (
            _pack_u32_pair(line_code, data_bits),
            _pack_u32_pair(m, list_sz),
            _pack_u32_pair(last_level, last_bit),
            0,
            0,
            0,
        ),
    )


def build_rs1b_er160_mask() -> bytes:
    # Exact 160-bit (20-byte) contiguous glare mask from tests/rs1b/perf_smoke.cpp:173
    return (b"\xff" * 20) + (b"\x00" * (155 - 20))


def build_custom_osd_16_4() -> bytes:
    # Exact 4x16 matrix from tests/osd/kat.cpp:228
    return bytes([0xFF, 0x81, 0x00, 0x43, 0x00, 0x25, 0x00, 0x19])


def build_custom_osd_99_37() -> bytes:
    # Exact 37x99 matrix from tests/osd/differential.cpp:219-236 (seed 0xD1FFE2E471A105D0)
    mask64 = 0xFFFFFFFFFFFFFFFF
    state = 0xD1FFE2E471A105D0
    row_bytes = (99 + 7) // 8
    buf = bytearray(37 * row_bytes)
    for r in range(37):
        base = r * row_bytes
        buf[base + (r >> 3)] |= 1 << (7 - (r & 7))
        for c in range(37, 99):
            state = (state + 0x9E3779B97F4A7C15) & mask64
            z = state
            z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & mask64
            z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & mask64
            z = (z ^ (z >> 31)) & mask64
            if (z & 1) != 0:
                buf[base + (c >> 3)] |= 1 << (7 - (c & 7))
    return bytes(buf)


def spec_osd(profile: int, n: int, k: int, order: int, custom_gen: bytes = b"") -> Dict[str, Any]:
    dig = (0, 0, 0, 0)
    if profile == 0 and custom_gen:
        req_len = k * ((n + 7) // 8)
        assert len(custom_gen) == req_len
        dig = sha256_tagged_words4(n, k, custom_gen)
    return _make_spec(FAMILY_OSD, (_pack_u32_pair(profile, n), _pack_u32_pair(k, order), 0, 0, 0, 0), dig)


def spec_ldpc_hf(graph: int, iterations: int, order: int, fold_crc: int) -> Dict[str, Any]:
    return _make_spec(
        FAMILY_LDPC_HF,
        (_pack_u32_pair(graph, iterations), _pack_u32_pair(order, 1 if fold_crc else 0), 0, 0, 0, 0),
    )


def spec_vara_bulk(k: int, rate: int, seen_mask: int = 1, combine_count: int = 1) -> Dict[str, Any]:
    return _make_spec(
        FAMILY_VARA_BULK,
        (_pack_u32_pair(k, rate), _pack_u32_pair(seen_mask, combine_count), 0, 0, 0, 0),
    )


def spec_vara_ctrl(control: int, rate: int) -> Dict[str, Any]:
    return _make_spec(FAMILY_VARA_CTRL, (_pack_u32_pair(control, rate), 0, 0, 0, 0, 0))


def es_n0_cdb_to_min_q20(es_n0_cdb: int) -> int:
    """Compute downward-rounded Q20 linear Es/N0 floor for es_n0_cdb (centi-dB) at 100-digit precision."""
    with localcontext() as ctx:
        ctx.prec = 100
        ln10 = Decimal(10).ln()
        lin = ((Decimal(es_n0_cdb) / Decimal(1000)) * ln10).exp()
        q20 = int((lin * Decimal(1 << 20)).to_integral_value(rounding=ROUND_FLOOR))
        return max(1, q20)


# Sync-mandatory LDPC profiles (mirror get_profile_spec require_sync)
LDPC_REQUIRE_SYNC = {1, 2, 3, 4, 5, 17, 18, 19, 20, 21}


def build_cell_specs() -> List[Dict[str, Any]]:
    """Build exhaustive injective list of calibrated decoder cells across BOBCAT_1.0 (0 standalone cells)."""
    specs: List[Dict[str, Any]] = []
    seen_keys = set()

    def add(
        name: str,
        family: str,
        runner_params: Tuple[int, ...],
        spec_obj: Dict[str, Any],
        model: int,
        fa_bits: int,
        odds_bits: int,
        looks: int,
        es_n0_cdb: int,
        cal_ref_bits: int,
        min_cands: int = 1,
        min_np_excess_q16: int = 16384,
    ) -> None:
        if spec_obj["family"] == FAMILY_STANDALONE:
            raise RuntimeError("Standalone external bobcat_verify cells are forbidden (R2-P0-02)")
        if min_np_excess_q16 <= 0:
            raise RuntimeError(f"{name}: min_np_excess_q16 must be > 0 (R2-P0-03)")
        skey = (_spec_key(spec_obj), model, fa_bits, odds_bits, looks)
        if skey in seen_keys:
            return
        seen_keys.add(skey)
        n_trials = 18_000_000 if fa_bits >= 24 else (10_000_000 if odds_bits > 10 else 3_000_000)
        canon_spec = json.dumps(spec_obj, sort_keys=True, separators=(",", ":"))
        seed_bytes = hashlib.sha256(
            f"BOBCAT_V101_R3_CELL:{canon_spec}:{model}:{fa_bits}:{odds_bits}:{looks}:{es_n0_cdb}:{cal_ref_bits}".encode("utf-8")
        ).digest()[:8]
        seed_u64 = int.from_bytes(seed_bytes, "big") | 1
        min_q20 = es_n0_cdb_to_min_q20(es_n0_cdb)
        erased_bits_per_trial = (
            int(runner_params[7])
            if (family == "rs1b" and len(runner_params) >= 8 and int(runner_params[6]) == 2)
            else 0
        )
        expected_forced_erasures = erased_bits_per_trial * n_trials
        # Exact regime equality: min_ref_bits == cal_ref_bits and [min,max]_llr_scale_q16 == 65536 (R2-P0-03)
        entry = {
            "profile": name,
            "family": family,
            "params": list(runner_params),
            "spec": spec_obj,
            "model": model,
            "fa_bits": fa_bits,
            "odds_bits": odds_bits,
            "looks": looks,
            "min_cands": min_cands,
            "min_np_excess_q16": min_np_excess_q16,
            "cal_ref_bits": cal_ref_bits,
            "min_ref_bits": cal_ref_bits,
            "min_llr_scale_q16": CALIBRATED_LLR_SCALE_Q16,
            "max_llr_scale_q16": CALIBRATED_LLR_SCALE_Q16,
            "n_trials": n_trials,
            "es_n0_cdb": es_n0_cdb,
            "min_es_n0_q20": min_q20,
            "es_n0_q20": min_q20,
            "sigma2_q20": matched_sigma2_q20(min_q20),
            "seed_hex": f"0x{seed_u64:016x}",
            "erased_bits_per_trial": erased_bits_per_trial,
            "non_erased_bits_per_trial": _cell_non_erased_bits(family, runner_params, erased_bits_per_trial),
            "expected_forced_erasures": expected_forced_erasures,
        }
        entry["experiment_sha256"] = canonical_experiment_sha256(entry)
        specs.append(entry)

    # 1. RS1B soft GMD-Chase (0 byte erasures) & Bit-Erasures (exact 160-bit mask SHA-256)
    for b, looks in [(8, 1), (8, 16)]:
        add(
            f"RS1B_26_9_POLY_GMD_B{b}_L{looks}",
            "rs1b",
            (26, 9, 0x11D, 0, 1, 0, 1, 0),
            spec_rs1b(26, 9, 0x11D, 0, 1, 0, 1, 0),
            1, 20, b, looks,
            es_n0_cdb=550, cal_ref_bits=0,
        )
    for b, looks in [(4, 1), (8, 1), (8, 2), (10, 1)]:
        add(
            f"RS1B_44_28_POLY_GMD_B{b}_L{looks}",
            "rs1b",
            (44, 28, 0x11D, 0, 1, 0, 1, 0),
            spec_rs1b(44, 28, 0x11D, 0, 1, 0, 1, 0),
            1, 20, b, looks,
            es_n0_cdb=(150 if (b == 4 and looks == 1) else 225), cal_ref_bits=0,
        )
    add(
        "RS1B_155_125_POLY_GMD_B10_L1",
        "rs1b",
        (155, 125, 0x11D, 1, 1, 0, 1, 0),
        spec_rs1b(155, 125, 0x11D, 1, 1, 0, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    add(
        "RS1B_155_125_POLY_ERAS_B10_L1",
        "rs1b",
        (155, 125, 0x11D, 1, 1, 0, 2, 160),
        spec_rs1b(155, 125, 0x11D, 1, 1, 0, 2, 160, build_rs1b_er160_mask()),
        1, 20, 10, 1,
        es_n0_cdb=840, cal_ref_bits=0,
    )
    add(
        "RS1B_60_36_12D_GMD_B10_L1",
        "rs1b",
        (60, 36, 0x12D, 1, 1, 0, 1, 0),
        spec_rs1b(60, 36, 0x12D, 1, 1, 0, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=550, cal_ref_bits=0,
    )
    add(
        "RS1B_98_62_12D_GMD_B10_L1",
        "rs1b",
        (98, 62, 0x12D, 1, 1, 0, 1, 0),
        spec_rs1b(98, 62, 0x12D, 1, 1, 0, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=550, cal_ref_bits=0,
    )
    add(
        "RS1B_255_223_11D_GMD_B10_L1",
        "rs1b",
        (255, 223, 0x11D, 0, 1, 0, 1, 0),
        spec_rs1b(255, 223, 0x11D, 0, 1, 0, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=600, cal_ref_bits=0,
    )
    add(
        "RS1B_255_223_CCSDS_DUAL_GMD_B10_L1",
        "rs1b",
        (255, 223, 0x187, 112, 11, 1, 1, 0),
        spec_rs1b(255, 223, 0x187, 112, 11, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=600, cal_ref_bits=0,
    )

    # 2. QR Header
    for prof, pname in [(1, "FORMAT"), (2, "VERSION")]:
        add(
            f"QR_HDR_{pname}_C2_B6_L1",
            "qr_header",
            (prof, 2),
            spec_qr_header(prof, 2),
            1, 20, 6, 1,
            es_n0_cdb=480, cal_ref_bits=0, min_cands=2,
        )

    # 3. Golay & Short Block Codes (BT_HEC binds exact session uap = 0x47; cal_ref_bits == min_ref_bits == 32)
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
        uap_val = 0x47 if prof == 5 else 0
        snr_s = 520 if prof in (4, 5, 6, 8) else 480
        for b in (8, 10):
            add(
                f"SHORT_{short_names[prof]}_ML_B{b}_L1",
                "golay_short",
                (prof, 1, uap_val),
                spec_golay_short(prof, 1, uap_val),
                1, 20, b, 1,
                es_n0_cdb=snr_s, cal_ref_bits=32, min_cands=2,
            )
    add(
        "SHORT_TC63_IGN_ML_B8_L1",
        "golay_short",
        (6, 1, 1),
        spec_golay_short(6, 1, 1),
        1, 20, 8, 1,
        es_n0_cdb=520, cal_ref_bits=32, min_cands=2,
    )
    for prof in (2, 3):
        add(
            f"SHORT_{short_names[prof]}_CHASE_B8_L1",
            "golay_short",
            (prof, 2, 0),
            spec_golay_short(prof, 2, 0),
            1, 20, 8, 1,
            es_n0_cdb=520, cal_ref_bits=32, min_cands=1,
        )
    for b in (6, 8):
        add(
            f"SHORT_M17_ML_B{b}_L2",
            "golay_short",
            (1, 1, 0),
            spec_golay_short(1, 1, 0),
            1, 20, b, 2,
            es_n0_cdb=480, cal_ref_bits=32, min_cands=2,
        )

    # 4-6. Viterbi WAVA & MLSE (MLSE binds exact last_level & last_bit)
    for b, looks in [(10, 1), (6, 1), (6, 2)]:
        add(
            f"WAVA_K9_64_TB_L1_B{b}_LK{looks}",
            "viterbi_wava",
            (9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 0),
            spec_viterbi_wava(9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 1, 1, 0),
            1, 20, b, looks,
            es_n0_cdb=460, cal_ref_bits=0,
        )
    add(
        "VIT_K4_144_ZT_L1_B10_LK1",
        "viterbi_wava",
        (4, 144, 0x0F, 0x0D, 0, 1, 0, 1, 0),
        spec_viterbi_wava(4, 144, 0x0F, 0x0D, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=0,
    )
    add(
        "VIT_K5_144_ZT_L1_B10_LK1",
        "viterbi_wava",
        (5, 144, 0x19, 0x17, 0, 1, 0, 1, 0),
        spec_viterbi_wava(5, 144, 0x19, 0x17, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=0,
    )
    add(
        "VIT_M17_LSF_K5_240_L8_B10_LK1",
        "viterbi_wava",
        (5, 240, 0x19, 0x17, 0, 1, 1, 8, 1),
        spec_viterbi_wava(5, 240, 0x19, 0x17, 0, 1, 1, 8, 61, 0x1BBBBBBBBBBBBBBB, 0),
        1, 20, 10, 1,
        es_n0_cdb=560, cal_ref_bits=0, min_cands=2,
    )
    add(
        "VIT_K7_1024_ZT_L1_B6_LK1",
        "viterbi_wava",
        (7, 1024, 0x6D, 0x4F, 0, 1, 0, 1, 0),
        spec_viterbi_wava(7, 1024, 0x6D, 0x4F, 0, 1, 0, 1, 1, 1, 0),
        1, 20, 6, 1,
        es_n0_cdb=245, cal_ref_bits=0,
    )
    add(
        "VIT_K7_1024_CCSDS_ZT_L1_B10_LK1",
        "viterbi_wava",
        (7, 1024, 0x4F, 0x6D, 2, 1, 0, 1, 0),
        spec_viterbi_wava(7, 1024, 0x4F, 0x6D, 2, 1, 0, 1, 1, 1, 0),
        1, 20, 10, 1,
        es_n0_cdb=460, cal_ref_bits=0,
    )
    add(
        "VIT_K7_32_ZT_REF_B10_LK1",
        "viterbi_wava",
        (7, 32, 0x4F, 0x6D, 2, 1, 0, 1, 0),
        spec_viterbi_wava(7, 32, 0x4F, 0x6D, 2, 1, 0, 1, 1, 1, 0),
        2, 20, 10, 1,
        es_n0_cdb=540, cal_ref_bits=32,
    )
    for b in (6, 10):
        add(
            f"MLSE_FM0_128_M1_L1_B{b}_LK1",
            "mlse",
            (1, 128, 1, 1, 1, 0),
            spec_mlse(1, 128, 1, 1, 1, 0),
            1, 20, b, 1,
            es_n0_cdb=740, cal_ref_bits=0,
        )
    add(
        "MLSE_MILLER_128_M4_L1_B10_LK1",
        "mlse",
        (2, 128, 4, 1, 1, 1),
        spec_mlse(2, 128, 4, 1, 1, 1),
        1, 20, 10, 1,
        es_n0_cdb=1020, cal_ref_bits=0,
    )

    # 7. Binary Image & Block OSD (custom OSD binds full 256-bit SHA-256 generator digest)
    for prof, pname, n, k in [
        (1, "QR1H", 208, 72),
        (2, "QR2H", 352, 128),
        (3, "EBCH128", 128, 64),
        (4, "IL2P15", 120, 104),
    ]:
        crefb = 24 if (n - k) < 32 else 0
        for b in (4, 6, 8):
            add(
                f"OSD_{pname}_O2_B{b}_L1",
                "osd",
                (prof, n, k, 2),
                spec_osd(prof, n, k, 2),
                1, 20, b, 1,
                es_n0_cdb=({1: -312, 2: -190, 3: -205, 4: 385}[prof] if b == 4 else 680),
                cal_ref_bits=crefb,
            )
    add(
        "OSD_EBCH128_O2_B6_L2",
        "osd",
        (3, 128, 64, 2),
        spec_osd(3, 128, 64, 2),
        1, 20, 6, 2,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    for model, mname in [(1, "SIGN"), (2, "REF")]:
        crefb_eb = 32 if model == 2 else 0
        add(
            f"OSD_EBCH128_O2_{mname}_B10_L1",
            "osd",
            (3, 128, 64, 2),
            spec_osd(3, 128, 64, 2),
            model, 20, 10, 1,
            es_n0_cdb=600, cal_ref_bits=crefb_eb,
        )
        for prof, pname, n, k in [
            (1, "QR1H", 208, 72),
            (2, "QR2H", 352, 128),
            (4, "IL2P15", 120, 104),
        ]:
            crefb = 32 if model == 2 else (24 if (n - k) < 32 else 0)
            add(
                f"OSD_{pname}_O1_{mname}_B10_L1",
                "osd",
                (prof, n, k, 1),
                spec_osd(prof, n, k, 1),
                model, 20, 10, 1,
                es_n0_cdb=680 if prof == 4 else 620,
                cal_ref_bits=crefb,
            )
    for b in (4, 6, 8):
        add(
            f"OSD_EBCH128_O3_B{b}_L1",
            "osd",
            (3, 128, 64, 3),
            spec_osd(3, 128, 64, 3),
            1, 20, b, 1,
            es_n0_cdb=(-205 if b == 4 else 680), cal_ref_bits=0,
        )
    add(
        "OSD_EBCH128_O1_B8_L2",
        "osd",
        (3, 128, 64, 1),
        spec_osd(3, 128, 64, 1),
        1, 20, 8, 2,
        es_n0_cdb=620, cal_ref_bits=0,
    )
    add(
        "OSD_CUSTOM_99_37_O2_B4_L1",
        "osd",
        (0, 99, 37, 2),
        spec_osd(0, 99, 37, 2, build_custom_osd_99_37()),
        1, 20, 4, 1,
        es_n0_cdb=680, cal_ref_bits=0,
    )
    add(
        "OSD_CUSTOM_16_4_O0_B2_L1",
        "osd",
        (0, 16, 4, 0),
        spec_osd(0, 16, 4, 0, build_custom_osd_16_4()),
        1, 20, 2, 1,
        es_n0_cdb=700, cal_ref_bits=24, min_np_excess_q16=65536,
    )

    # 8. LDPC_HF (22 graphs, full iterations budget bound, cal_ref_bits == min_ref_bits)
    ldpc_max_order = {
        1: 3, 2: 3, 3: 3, 4: 3, 5: 3, 6: 3,
        7: 2, 8: 0, 9: 2, 10: 2, 11: 2, 12: 0,
        13: 0, 14: 0, 15: 0, 16: 0, 17: 2, 18: 0,
        19: 0, 20: 0, 21: 0, 22: 0,
    }
    high_rate_ldpc = {13, 14, 18, 19, 20, 22}

    def ldpc_ref_exact(gid: int, model: int) -> int:
        req = (gid in LDPC_REQUIRE_SYNC) or (model == 2)
        return 32 if req else 0

    for gid in range(1, 23):
        mo = ldpc_max_order[gid]
        snr = 620 if gid in high_rate_ldpc else 520
        crb = ldpc_ref_exact(gid, 1)
        add(
            f"LDPC_G{gid}_O{mo}_F0_B4_L2",
            "ldpc_hf",
            (gid, 25, mo, 0),
            spec_ldpc_hf(gid, 25, mo, 0),
            1, 20, 4, 2,
            es_n0_cdb=snr, cal_ref_bits=crb,
        )
        if mo == 3:
            add(
                f"LDPC_G{gid}_O2_F0_B4_L2",
                "ldpc_hf",
                (gid, 25, 2, 0),
                spec_ldpc_hf(gid, 25, 2, 0),
                1, 20, 4, 2,
                es_n0_cdb=snr, cal_ref_bits=crb,
            )
        if mo == 0:
            add(
                f"LDPC_G{gid}_O0_F0_B4_L1",
                "ldpc_hf",
                (gid, 25, 0, 0),
                spec_ldpc_hf(gid, 25, 0, 0),
                1, 20, 4, 1,
                es_n0_cdb=snr, cal_ref_bits=crb,
            )

    add(
        "LDPC_FT8_O3_F1_B4_L2",
        "ldpc_hf",
        (1, 25, 3, 1),
        spec_ldpc_hf(1, 25, 3, 1),
        1, 20, 4, 2,
        es_n0_cdb=520, cal_ref_bits=32,
    )
    for fc in (0, 1):
        add(
            f"LDPC_FT8_I1_O3_F{fc}_B4_L2",
            "ldpc_hf",
            (1, 1, 3, fc),
            spec_ldpc_hf(1, 1, 3, fc),
            1, 20, 4, 2,
            es_n0_cdb=580, cal_ref_bits=32,
        )
    for looks in (1, 2):
        add(
            f"LDPC_FT8_O0_F0_B4_L{looks}",
            "ldpc_hf",
            (1, 25, 0, 0),
            spec_ldpc_hf(1, 25, 0, 0),
            1, 20, 4, looks,
            es_n0_cdb=540, cal_ref_bits=32,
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
            crb = ldpc_ref_exact(gid, model)
            add(
                f"LDPC_G{gid}_O{ord_v}_F{fc}_{mname}_B8_L2",
                "ldpc_hf",
                (gid, it_v, ord_v, fc),
                spec_ldpc_hf(gid, it_v, ord_v, fc),
                model, 20, 8, 2,
                es_n0_cdb=560 if model == 2 else 540, cal_ref_bits=crb,
            )

    add(
        "LDPC_FT8_I25_O2_F0_REF_B8_L2",
        "ldpc_hf",
        (1, 25, 2, 0),
        spec_ldpc_hf(1, 25, 2, 0),
        2, 20, 8, 2,
        es_n0_cdb=560, cal_ref_bits=32,
    )
    add(
        "LDPC_G17_I16_O0_F0_B8_L2",
        "ldpc_hf",
        (17, 16, 0, 0),
        spec_ldpc_hf(17, 16, 0, 0),
        1, 20, 8, 2,
        es_n0_cdb=560, cal_ref_bits=32,
    )

    oss_ldpc_cdb = {1: 265, 6: 285, 10: 335, 17: 295}
    for gid, ord_v in [(1, 0), (1, 2), (6, 3), (17, 2), (10, 2), (6, 2)]:
        crb = ldpc_ref_exact(gid, 1)
        snr_oss = oss_ldpc_cdb[gid] if (gid, ord_v) != (6, 2) else 540
        add(
            f"LDPC_G{gid}_O{ord_v}_F0_B6_L2",
            "ldpc_hf",
            (gid, 25, ord_v, 0),
            spec_ldpc_hf(gid, 25, ord_v, 0),
            1, 20, 6, 2,
            es_n0_cdb=snr_oss, cal_ref_bits=crb,
        )
    for gid in (1, 6, 10, 17):
        crb = ldpc_ref_exact(gid, 1)
        add(
            f"LDPC_G{gid}_O0_F0_B8_L2",
            "ldpc_hf",
            (gid, 25, 0, 0),
            spec_ldpc_hf(gid, 25, 0, 0),
            1, 20, 8, 2,
            es_n0_cdb=oss_ldpc_cdb[gid], cal_ref_bits=crb,
        )

    # 9. VARA_HF Bulk (exact HARQ seen_mask & combine_count bound!) & Control
    add(
        "VARA_BULK_K256_R12_F24_B20_L12",
        "vara_bulk",
        (256, 2, 1, 1),
        spec_vara_bulk(256, 2, 1, 1),
        1, 24, 20, 12,
        es_n0_cdb=640, cal_ref_bits=128,
    )
    add(
        "VARA_BULK_K512_R12_F24_B20_L12",
        "vara_bulk",
        (512, 2, 1, 1),
        spec_vara_bulk(512, 2, 1, 1),
        1, 24, 20, 12,
        es_n0_cdb=-80, cal_ref_bits=128,
    )
    add(
        "VARA_BULK_K512_R12_2RV_F24_B20_L16",
        "vara_bulk",
        (512, 2, 17, 2),
        spec_vara_bulk(512, 2, 17, 2),
        1, 24, 20, 16,
        es_n0_cdb=-250, cal_ref_bits=256,
    )
    vara_rate_tags = [(0, "R78"), (1, "R34"), (2, "R12"), (3, "R13"), (4, "R14")]
    for ctrl, cname in [(1, "WAVA"), (2, "EBCH")]:
        for rate_id, rtag in vara_rate_tags:
            prof_name = (
                f"VARA_CTRL_{cname}_F24_B20_L12"
                if rate_id == 2
                else f"VARA_CTRL_{cname}_{rtag}_F24_B20_L12"
            )
            add(
                prof_name,
                "vara_ctrl",
                (ctrl, rate_id),
                spec_vara_ctrl(ctrl, rate_id),
                1, 24, 20, 12,
                es_n0_cdb=680, cal_ref_bits=128, min_cands=(1 if ctrl == 1 else 2),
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
    max_iters = 10 * int(math.isqrt(max(0, int(qab)) + 1)) + 400
    converged = False
    for m in range(1, max_iters + 1):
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
            converged = True
            break
    if not converged:
        raise ArithmeticError(
            f"_betacf_dec failed to converge within {max_iters} iterations (a={a}, b={b}, x={x})"
        )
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
    log_bt = (
        _lgamma_stirling_dec(a + b)
        - _lgamma_stirling_dec(a)
        - _lgamma_stirling_dec(b)
        + a * x.ln()
        + b * (Decimal(1) - x).ln()
    )
    bt = log_bt.exp()
    thresh = (a + Decimal(1)) / (a + b + Decimal(2))
    if x < thresh:
        return bt * _betacf_dec(a, b, x) / a
    return Decimal(1) - bt * _betacf_dec(b, a, Decimal(1) - x) / b


def _beta_quantile_dec(a: Decimal, b: Decimal, target: Decimal) -> Decimal:
    lo = Decimal(0)
    hi = Decimal(1)
    for _ in range(320):
        mid = (lo + hi) / Decimal(2)
        val = _betainc_dec(a, b, mid)
        if val < target:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / Decimal(2)


def clopper_pearson_q48(n_trials: int, n_event_t: int, n_false_event_t: int, m_cells: int) -> Tuple[int, int]:
    if not (0 < n_event_t <= n_trials and 0 <= n_false_event_t <= n_event_t and m_cells >= 1):
        raise ValueError("Invalid trial counts for Clopper-Pearson")
    with localcontext() as ctx:
        ctx.prec = 100
        alpha = Decimal(ALPHA_TOTAL_STR) / Decimal(2 * m_cells)
        n_dec = Decimal(n_trials)
        ev_dec = Decimal(n_event_t)
        fa_dec = Decimal(n_false_event_t)

        if n_event_t == n_trials:
            l_exact = alpha.ln() / n_dec
            l_exact = l_exact.exp()
        else:
            l_exact = _beta_quantile_dec(ev_dec, n_dec - ev_dec + Decimal(1), alpha)

        if n_false_event_t == 0:
            u_exact = Decimal(1) - (alpha.ln() / ev_dec).exp()
        elif n_false_event_t == n_event_t:
            u_exact = Decimal(1)
        else:
            u_exact = _beta_quantile_dec(fa_dec + Decimal(1), ev_dec - fa_dec, Decimal(1) - alpha)

        q48 = Decimal(ONE_Q48)
        l_lo_q48 = int((l_exact * q48).to_integral_value(rounding=ROUND_FLOOR))
        u_hi_q48 = int((u_exact * q48).to_integral_value(rounding=ROUND_CEILING))
        l_lo_q48 = max(1, min(ONE_Q48, l_lo_q48))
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
    if num <= 0 or den <= 0:
        return -(1 << 62)
    nlz_n = num.bit_length()
    nlz_d = den.bit_length()
    k = nlz_n - nlz_d
    if k >= 0:
        den_s = den << k
    else:
        den_s = den
    num_s = num << (-k) if k < 0 else num
    if num_s < den_s:
        k -= 1
        if k >= 0:
            den_s >>= 1
        else:
            num_s <<= 1
    elif num_s >= (den_s << 1):
        k += 1
        den_s <<= 1

    kq = 60
    ratio_q60 = (num_s << kq) // den_s
    frac_bits = 0
    for _ in range(16):
        ratio_q60 = (ratio_q60 * ratio_q60) >> kq
        frac_bits <<= 1
        if ratio_q60 >= (2 << kq):
            frac_bits |= 1
            ratio_q60 >>= 1
    return (k * 65536) + frac_bits


def compute_cell_posterior_q16(l_lo_q48: int, u_hi_q48: int, fa_bits: int, log_h0_h1_q16: int = 0) -> int:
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
        "es_n0_cdb": int(rec_no_id["es_n0_cdb"]),
        "fa_bits": int(rec_no_id["fa_bits"]),
        "l_lo_q48": int(rec_no_id["l_lo_q48"]),
        "looks": int(rec_no_id["looks"]),
        "max_llr_scale_q16": int(rec_no_id["max_llr_scale_q16"]),
        "min_cands": int(rec_no_id["min_cands"]),
        "min_es_n0_q20": int(rec_no_id["min_es_n0_q20"]),
        "min_llr_scale_q16": int(rec_no_id["min_llr_scale_q16"]),
        "min_np_excess_q16": int(rec_no_id["min_np_excess_q16"]),
        "min_ref_bits": int(rec_no_id["min_ref_bits"]),
        "model": int(rec_no_id["model"]),
        "n_event_t": int(rec_no_id["n_event_t"]),
        "n_false_event_t": int(rec_no_id["n_false_event_t"]),
        "n_forced_erasures": int(rec_no_id.get("n_forced_erasures", 0)),
        "n_trials": int(rec_no_id["n_trials"]),
        "odds_bits": int(rec_no_id["odds_bits"]),
        "profile": str(rec_no_id["profile"]),
        "sampler": str(rec_no_id.get("sampler", SAMPLER_ID)),
        "seed_hex": str(rec_no_id["seed_hex"]),
        "spec": rec_no_id["spec"],
        "u_hi_q48": int(rec_no_id["u_hi_q48"]),
    }
    canon = json.dumps(hash_fields, sort_keys=True, separators=(",", ":")).encode("utf-8")
    cid = int.from_bytes(hashlib.sha256(canon).digest()[:4], "big")
    if cid == 0:
        cid = 1
    return cid


def _format_cpp_spec(spec: Dict[str, Any]) -> str:
    p_str = ", ".join(f"0x{int(x):016x}ULL" for x in spec["param"])
    d_str = ", ".join(f"0x{int(x):016x}ULL" for x in spec["digest"])
    lw = int(spec.get("llr_widths", 0))
    return f"DecoderCellSpec{{ {int(spec['family'])}u, 0x{lw:08x}u, {{ {p_str} }}, {{ {d_str} }} }}"


def emit_cell_bounds_inc(cells: List[Dict[str, Any]], out_path: Path) -> None:
    seen_cids = set()
    lines = [
        "// Auto-generated by tools/gen_cells.py — DO NOT EDIT.",
        "struct CalibratedCellRecord {",
        "    uint32_t calibration_id;",
        "    DecoderCellSpec spec;",
        "    uint32_t model;",
        "    uint32_t fa_bits;",
        "    uint32_t odds_bits;",
        "    uint32_t looks;",
        "    uint32_t min_cands;",
        "    uint32_t min_np_excess_q16;",
        "    uint64_t l_lo_q48;",
        "    uint64_t u_hi_q48;",
        "    int32_t  es_n0_cdb;",
        "    uint32_t min_es_n0_q20;",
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
        spec_cpp = _format_cpp_spec(c["spec"])
        lines.append(
            f"    {{ 0x{cid:08x}u, {spec_cpp}, {int(c['model'])}u, "
            f"{int(c['fa_bits'])}u, {int(c['odds_bits'])}u, {int(c['looks'])}u, "
            f"{int(c['min_cands'])}u, {int(c['min_np_excess_q16'])}u, "
            f"{int(c['l_lo_q48'])}ULL, {int(c['u_hi_q48'])}ULL, "
            f"{int(c['es_n0_cdb'])}, {int(c['min_es_n0_q20'])}u, "
            f"{int(c['cal_ref_bits'])}u, {int(c['min_ref_bits'])}u, "
            f"{int(c['min_llr_scale_q16'])}u, {int(c['max_llr_scale_q16'])}u }},"
        )
    lines.append("};")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def emit_runner_table(specs: List[Dict[str, Any]], out_path: Path) -> None:
    lines = [
        "// Auto-generated runner table for tools/calibrate_cells_runner.cpp",
        "struct RunnerCellSpec {",
        "    const char *profile;",
        "    const char *expected_experiment_sha256;",
        "    uint32_t family_id;",
        "    bobcat::verify::DecoderCellSpec spec;",
        "    uint32_t model;",
        "    uint32_t fa_bits;",
        "    uint32_t odds_bits;",
        "    uint32_t looks;",
        "    uint32_t min_cands;",
        "    uint32_t min_np_excess_q16;",
        "    uint32_t n_trials;",
        "    int32_t es_n0_cdb;",
        "    uint32_t min_es_n0_q20;",
        "    uint32_t cal_ref_bits;",
        "    uint32_t min_ref_bits;",
        "    uint64_t seed;",
        "    uint64_t expected_forced_erasures;",
        "    uint32_t p[9];",
        "};",
        f"static constexpr size_t kRunnerCellCount = {len(specs)}u;",
        "static constexpr RunnerCellSpec kRunnerCells[] = {",
    ]
    for s in specs:
        ps = list(s["params"]) + [0] * (9 - len(s["params"]))
        p_str = ", ".join(f"{int(v)}u" for v in ps)
        prof_q = json.dumps(s["profile"])
        exp_q = json.dumps(s["experiment_sha256"])
        spec_cpp = "bobcat::verify::" + _format_cpp_spec(s["spec"])
        fam_id = int(s["spec"]["family"])
        lines.append(
            f"    {{ {prof_q}, {exp_q}, {fam_id}u, {spec_cpp}, "
            f"{s['model']}u, {s['fa_bits']}u, {s['odds_bits']}u, {s['looks']}u, "
            f"{s['min_cands']}u, {s['min_np_excess_q16']}u, "
            f"{s['n_trials']}u, {s['es_n0_cdb']}, {s['min_es_n0_q20']}u, "
            f"{s['cal_ref_bits']}u, {s['min_ref_bits']}u, "
            f"{s['seed_hex']}ULL, {s['expected_forced_erasures']}ULL, {{ {p_str} }} }},"
        )
    lines.append("};")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def validate_and_enrich_raw_doc(specs: List[Dict[str, Any]], raw_doc: Dict[str, Any]) -> List[Dict[str, Any]]:
    if raw_doc.get("sampler") != SAMPLER_ID:
        raise RuntimeError(f"Expected sampler={SAMPLER_ID}, got {raw_doc.get('sampler')}")
    results = raw_doc.get("results")
    if not isinstance(results, list):
        raise RuntimeError("Missing results list in raw calibration JSON")
    by_prof: Dict[str, Dict[str, Any]] = {}
    seen_exp_digests: set[str] = set()
    for r in results:
        prof = str(r.get("profile", ""))
        exp_dig = str(r.get("experiment_sha256", ""))
        if not prof or prof in by_prof:
            raise RuntimeError(f"Duplicate or empty raw calibration profile row: {prof!r}")
        if len(exp_dig) != 64 or exp_dig in seen_exp_digests:
            raise RuntimeError(f"{prof}: missing/duplicate 64-hex experiment_sha256 ({exp_dig!r})")
        by_prof[prof] = r
        seen_exp_digests.add(exp_dig)

    if len(by_prof) != len(specs):
        raise RuntimeError(f"Expected {len(specs)} unique raw result rows, got {len(by_prof)}")

    m_cells = len(specs)
    enriched: List[Dict[str, Any]] = []
    for s in specs:
        if s["profile"] not in by_prof:
            raise RuntimeError(f"Missing raw calibration result for {s['profile']}")
        r = by_prof[s["profile"]]
        # R4-P1-01: Verify exact spec acceptance thresholds & recompute BOBCAT-CAL-EXP-V2 digest from s
        if s["cal_ref_bits"] != s["min_ref_bits"]:
            raise RuntimeError(f"{s['profile']}: spec min_ref_bits ({s['min_ref_bits']}) != cal_ref_bits ({s['cal_ref_bits']})")
        if s["min_cands"] <= 0 or s["min_np_excess_q16"] <= 0:
            raise RuntimeError(f"{s['profile']}: invalid min_cands/min_np_excess_q16")
        exp_v2_sha = canonical_experiment_sha256(s)
        if exp_v2_sha != s["experiment_sha256"]:
            raise RuntimeError(f"{s['profile']}: spec experiment_sha256 drift ({s['experiment_sha256']} != {exp_v2_sha})")
        if r.get("experiment_sha256") != exp_v2_sha:
            raise RuntimeError(
                f"{s['profile']}: experiment_sha256 mismatch "
                f"(got {r.get('experiment_sha256')}, expected {exp_v2_sha})"
            )
        # Verify runner-reported acceptance thresholds if present (and require them in V2 raw docs)
        for tk in ("min_cands", "min_np_excess_q16", "cal_ref_bits", "min_ref_bits"):
            if tk not in r:
                raise RuntimeError(f"{s['profile']}: missing required raw field {tk!r}")
            tv = _strict_int(r[tk], f"{s['profile']}.{tk}", 0, U32_MAX)
            if tv != s[tk]:
                raise RuntimeError(f"{s['profile']}: raw {tk}={tv} != spec {s[tk]}")
        if r["min_ref_bits"] != r["cal_ref_bits"]:
            raise RuntimeError(f"{s['profile']}: raw min_ref_bits ({r['min_ref_bits']}) != cal_ref_bits ({r['cal_ref_bits']})")
        r_snr = _strict_int(r.get("es_n0_cdb"), f"{s['profile']}.es_n0_cdb", I32_MIN, I32_MAX)
        if r_snr != s["es_n0_cdb"]:
            raise RuntimeError(f"{s['profile']}: es_n0_cdb mismatch ({r_snr} != {s['es_n0_cdb']})")
        if not isinstance(r.get("seed_hex"), str) or r["seed_hex"].lower() != s["seed_hex"].lower():
            raise RuntimeError(f"{s['profile']}: seed_hex mismatch ({r.get('seed_hex')} != {s['seed_hex']})")
        n_tr = _strict_int(r.get("n_trials"), f"{s['profile']}.n_trials", 3_000_000, U64_MAX)
        n_ev = _strict_int(r.get("n_event_t"), f"{s['profile']}.n_event_t", 0, U64_MAX)
        n_fa = _strict_int(r.get("n_false_event_t"), f"{s['profile']}.n_false_event_t", 0, U64_MAX)
        n_cf = _strict_int(r.get("n_corrupted_frames"), f"{s['profile']}.n_corrupted_frames", 1, U64_MAX)
        n_bf = _strict_int(r.get("n_total_bit_flips"), f"{s['profile']}.n_total_bit_flips", 1, U64_MAX)
        n_fe = _strict_int(r.get("n_forced_erasures"), f"{s['profile']}.n_forced_erasures", 0, U64_MAX)
        if n_tr != s["n_trials"]:
            raise RuntimeError(f"{s['profile']}: expected n_tr={s['n_trials']}, got {n_tr}")
        if not (0 <= n_fa <= n_ev <= n_tr):
            raise RuntimeError(f"{s['profile']}: invalid event counts (n_fa={n_fa}, n_ev={n_ev}, n_tr={n_tr})")
        if not (0 < n_cf <= n_tr):
            raise RuntimeError(f"{s['profile']}: n_corrupted_frames={n_cf} outside (0, {n_tr}]")
        max_flips = n_cf * s["non_erased_bits_per_trial"]
        if not (n_cf <= n_bf <= max_flips):
            raise RuntimeError(
                f"{s['profile']}: n_total_bit_flips={n_bf} outside [{n_cf}, {max_flips}]"
            )
        if n_fe != s["expected_forced_erasures"]:
            raise RuntimeError(
                f"{s['profile']}: n_forced_erasures mismatch ({n_fe} != {s['expected_forced_erasures']})"
            )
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
            "spec": s["spec"],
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
            "min_es_n0_q20": s["min_es_n0_q20"],
            "es_n0_q20": s["es_n0_q20"],
            "sigma2_q20": s["sigma2_q20"],
            "sampler": SAMPLER_ID,
            "seed_hex": s["seed_hex"],
            "experiment_sha256": s["experiment_sha256"],
            "n_trials": n_tr,
            "n_event_t": n_ev,
            "n_false_event_t": n_fa,
            "n_corrupted_frames": n_cf,
            "n_total_bit_flips": n_bf,
            "n_forced_erasures": n_fe,
            "l_lo_q48": l_lo,
            "u_hi_q48": u_hi,
            "q_cell_h0_bits": round(q_cell / 65536.0, 4),
        }
        rec["calibration_id"] = canonical_calibration_id(rec)
        enriched.append(rec)
    return enriched


def run_self_test() -> None:
    specs = build_cell_specs()
    m = len(specs)
    if not (m >= 150):
        raise RuntimeError(f"Expected >= 150 cells, got {m}")
    # R2-P0-02: Zero standalone verify cells permitted
    if any(s["spec"]["family"] == FAMILY_STANDALONE for s in specs):
        raise RuntimeError("Standalone external cell leaked into specs!")
    # R2-P0-03: 100% of cells enforce cal_ref_bits == min_ref_bits, scale == 65536, min_np_excess_q16 > 0
    for s in specs:
        if s["cal_ref_bits"] != s["min_ref_bits"]:
            raise RuntimeError(f"{s['profile']}: cal_ref_bits != min_ref_bits")
        if s["min_llr_scale_q16"] != CALIBRATED_LLR_SCALE_Q16 or s["max_llr_scale_q16"] != CALIBRATED_LLR_SCALE_Q16:
            raise RuntimeError(f"{s['profile']}: non-exact scale bounds")
        if s["min_np_excess_q16"] <= 0:
            raise RuntimeError(f"{s['profile']}: min_np_excess_q16 <= 0")
    # R2-P0-01: Verify exact parameter sensitivity (0 folding!)
    assert spec_viterbi_wava(9, 64, 0x100, 0x001, 0, 3, 0, 1, 1, 1, 0) != spec_viterbi_wava(9, 64, 0x1AF, 0x11D, 0, 3, 0, 1, 1, 1, 0)
    assert spec_rs1b(155, 125, 0x11D, 0, 1, 0, 1) != spec_rs1b(155, 125, 0x11D, 1, 1, 0, 1)
    assert spec_rs1b(44, 28, 0x11D, 0, 1, 0, 1, 0) != spec_rs1b(44, 28, 0x11D, 0, 1, 0, 1, 1, b"\xff" + b"\x00" * 43)
    assert spec_rs1b(155, 125, 0x11D, 1, 1, 0, 2, 160, build_rs1b_er160_mask()) != spec_rs1b(
        155, 125, 0x11D, 1, 1, 0, 2, 160, (b"\x00" * 20) + (b"\xff" * 20) + (b"\x00" * 115)
    )
    assert spec_golay_short(5, 1, 0x47) != spec_golay_short(5, 1, 0x48)
    assert spec_mlse(1, 128, 1, 1, 1, 0) != spec_mlse(1, 128, 1, 1, 0, 0)
    assert spec_mlse(2, 128, 4, 1, 1, 1) != spec_mlse(2, 128, 4, 1, 1, 0)
    assert spec_vara_bulk(512, 2, 1, 1) != spec_vara_bulk(512, 2, 3, 2)
    assert spec_osd(0, 16, 4, 0, build_custom_osd_16_4()) != spec_osd(
        0, 16, 4, 0, bytes([0x80, 0x01, 0x40, 0x03, 0x20, 0x05, 0x10, 0x09])
    )
    assert spec_ldpc_hf(1, 1, 3, 0) != spec_ldpc_hf(1, 25, 3, 0)
    # R3-P0-02: VARA control binds all 5 rate regimes (0..4) distinctly
    for r_a in range(5):
        for r_b in range(r_a + 1, 5):
            assert spec_vara_ctrl(1, r_a) != spec_vara_ctrl(1, r_b)
            assert spec_vara_ctrl(2, r_a) != spec_vara_ctrl(2, r_b)
    # R3-P0-03: LLR width encoding distinguishes 16-bit Q8/Q8 from any 8-bit Q3 width
    assert encode_llr_widths(16, 16) == 0
    assert encode_llr_widths(8, 16) != 0 and encode_llr_widths(16, 8) != 0 and encode_llr_widths(8, 8) != 0
    assert _spec_key(_make_spec(FAMILY_MLSE, (1, 0, 0, 0, 0, 0), llr_widths=0)) != _spec_key(
        _make_spec(FAMILY_MLSE, (1, 0, 0, 0, 0, 0), llr_widths=encode_llr_widths(8, 16))
    )
    # R3-P0-01 / R4-NIT-01: 100% of calibrated cells enforce min_es_n0_q20 > 0, and all 155 non-waterfall-B4 cells > 1048576 (0 dB)
    neg_esn0_waterfall_b4 = {"OSD_QR1H_O2_B4_L1", "OSD_QR2H_O2_B4_L1", "OSD_EBCH128_O2_B4_L1", "OSD_EBCH128_O3_B4_L1", "VARA_BULK_K512_R12_F24_B20_L12", "VARA_BULK_K512_R12_2RV_F24_B20_L16"}
    for s in specs:
        if s["min_es_n0_q20"] <= 0:
            raise RuntimeError(f"{s['profile']}: min_es_n0_q20={s['min_es_n0_q20']} <= 0")
        if s["profile"] not in neg_esn0_waterfall_b4 and s["min_es_n0_q20"] <= 1048576:
            raise RuntimeError(f"{s['profile']}: min_es_n0_q20={s['min_es_n0_q20']} <= 1048576")
    # R3-P1-01: Negative tamper tests for validate_and_enrich_raw_doc (stale/relabeled experiment rejection)
    valid_raw = {
        "sampler": SAMPLER_ID,
        "results": [
            {
                "profile": s["profile"],
                "experiment_sha256": s["experiment_sha256"],
                "min_cands": s["min_cands"],
                "min_np_excess_q16": s["min_np_excess_q16"],
                "cal_ref_bits": s["cal_ref_bits"],
                "min_ref_bits": s["min_ref_bits"],
                "es_n0_cdb": s["es_n0_cdb"],
                "seed_hex": s["seed_hex"],
                "n_trials": s["n_trials"],
                "n_event_t": s["n_trials"],
                "n_false_event_t": 0,
                "n_corrupted_frames": 1000,
                "n_total_bit_flips": 2000,
                "n_forced_erasures": s["expected_forced_erasures"],
            }
            for s in specs
        ],
    }
    assert len(validate_and_enrich_raw_doc(specs, valid_raw)) == m

    def _expect_ingest_fail(mut_fn) -> None:
        bad = json.loads(json.dumps(valid_raw))
        mut_fn(bad)
        try:
            validate_and_enrich_raw_doc(specs, bad)
        except RuntimeError:
            return
        raise RuntimeError("Expected validate_and_enrich_raw_doc to reject tampered raw calibration input!")

    er_idx = next(i for i, s in enumerate(specs) if s["profile"] == "RS1B_155_125_POLY_ERAS_B10_L1")
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_forced_erasures", 0))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("es_n0_cdb", 820))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("experiment_sha256", "0" * 64))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("seed_hex", "0x0000000000000001"))
    _expect_ingest_fail(lambda d: d["results"].append(dict(d["results"][0])))

    # R4-P1-01: Mutating min_cands, min_np_excess_q16, or min_ref_bits MUST change BOBCAT-CAL-EXP-V2 digest & fail ingestion!
    vc_idx = next(i for i, s in enumerate(specs) if s["profile"] == "VARA_CTRL_EBCH_R14_F24_B20_L12")
    vc_spec = specs[vc_idx]
    for field_mut, new_val in (
        ("min_cands", vc_spec["min_cands"] + 1),
        ("min_np_excess_q16", 1),
        ("min_ref_bits", vc_spec["min_ref_bits"] - 1),
    ):
        mut_spec = dict(vc_spec)
        mut_spec[field_mut] = new_val
        if canonical_experiment_sha256(mut_spec) == vc_spec["experiment_sha256"]:
            raise RuntimeError(f"R4-P1-01 regression: mutating {field_mut} left experiment_sha256 unchanged!")
        _expect_ingest_fail(lambda d, fm=field_mut, nv=new_val: d["results"][vc_idx].__setitem__(fm, nv))
        # Also test spec-side mutation with stale V1/unchanged runner digest
        mut_specs = list(specs)
        mut_specs[vc_idx] = dict(mut_spec)
        mut_specs[vc_idx]["experiment_sha256"] = canonical_experiment_sha256(mut_spec)
        try:
            validate_and_enrich_raw_doc(mut_specs, valid_raw)
        except RuntimeError:
            pass
        else:
            raise RuntimeError(f"R4-P1-01 regression: spec mutation on {field_mut} was not rejected!")

    # Reject min_ref_bits != cal_ref_bits even when raw hash is recomputed to match the mismatched spec
    bad_ref_specs = list(specs)
    bad_ref_s = dict(vc_spec)
    bad_ref_s["min_ref_bits"] = vc_spec["cal_ref_bits"] - 1
    bad_ref_s["experiment_sha256"] = canonical_experiment_sha256(bad_ref_s)
    bad_ref_specs[vc_idx] = bad_ref_s
    bad_ref_raw = json.loads(json.dumps(valid_raw))
    bad_ref_raw["results"][vc_idx]["min_ref_bits"] = bad_ref_s["min_ref_bits"]
    bad_ref_raw["results"][vc_idx]["experiment_sha256"] = bad_ref_s["experiment_sha256"]
    try:
        validate_and_enrich_raw_doc(bad_ref_specs, bad_ref_raw)
    except RuntimeError:
        pass
    else:
        raise RuntimeError("R4-P1-01 regression: min_ref_bits != cal_ref_bits was not rejected during ingestion!")

    # R4-P2-02: Strict integer coercion, counter invariants, uint64 bounds & duplicate JSON key rejection
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_corrupted_frames", d["results"][er_idx]["n_trials"] + 1))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_false_event_t", d["results"][er_idx]["n_event_t"] + 1))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_total_bit_flips", d["results"][er_idx]["n_corrupted_frames"] - 1))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_total_bit_flips", d["results"][er_idx]["n_corrupted_frames"] * specs[er_idx]["non_erased_bits_per_trial"] + 1))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_trials", 3000000.5))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_corrupted_frames", True))
    _expect_ingest_fail(lambda d: d["results"][er_idx].__setitem__("n_total_bit_flips", 1 << 64))
    try:
        _loads_no_dup_keys('{"a": 1, "a": 2}')
    except RuntimeError:
        pass
    else:
        raise RuntimeError("R4-P2-02 regression: duplicate JSON keys were not rejected!")

    # Clopper-Pearson outward monotonicity spot check
    l0, u0 = clopper_pearson_q48(3_000_000, 2_900_000, 0, m)
    l1, u1 = clopper_pearson_q48(3_000_000, 2_900_000, 5, m)
    assert l0 == l1 and u1 > u0
    print(f"PASS: tools/gen_cells.py --self-test ({m} lossless structural cells + R3-P1-01 tamper checks verified)")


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
            n_ev_boot = s["n_trials"]
            l_lo, u_hi = clopper_pearson_q48(s["n_trials"], n_ev_boot, 0, m_cells)
            rec = dict(s)
            rec["sampler"] = "bootstrap_unmeasured"
            rec["n_event_t"] = n_ev_boot
            rec["n_false_event_t"] = 0
            rec["n_forced_erasures"] = 0
            rec["l_lo_q48"] = l_lo
            rec["u_hi_q48"] = u_hi
            rec["calibration_id"] = canonical_calibration_id(rec)
            boot_cells.append(rec)
        emit_cell_bounds_inc(boot_cells, root / "src/generated/cell_bounds.inc")
        print(f"Bootstrapped {len(boot_cells)} unmeasured cells into src/generated/cell_bounds.inc")
        return

    if args.ingest is not None:
        raw_doc = _loads_no_dup_keys(args.ingest.read_text(encoding="utf-8"))
        enriched = validate_and_enrich_raw_doc(specs, raw_doc)

        cal_doc = {
            "campaign_mode": "measured_holdout",
            "sampler": SAMPLER_ID,
            "alpha_total": float(ALPHA_TOTAL_STR),
            "alpha_per_side": float(Decimal(ALPHA_TOTAL_STR) / Decimal(2 * m_cells)),
            "cell_count": len(enriched),
            "total_trials": sum(int(c["n_trials"]) for c in enriched),
            "total_corrupted_frames": sum(int(c["n_corrupted_frames"]) for c in enriched),
            "total_bit_flips": sum(int(c["n_total_bit_flips"]) for c in enriched),
            "total_forced_erasures": sum(int(c["n_forced_erasures"]) for c in enriched),
            "cells": enriched,
        }
        (root / "data/calibration.json").write_text(
            json.dumps(cal_doc, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
        emit_cell_bounds_inc(enriched, root / "src/generated/cell_bounds.inc")
        print(
            f"Ingested {len(enriched)} measured cells ({cal_doc['total_trials']:,} trials, "
            f"{cal_doc['total_bit_flips']:,} AWGN bit flips, {cal_doc['total_forced_erasures']:,} forced erasures) "
            f"-> data/calibration.json & cell_bounds.inc"
        )
        return

    # Default verification mode
    cal_path = root / "data/calibration.json"
    doc = _loads_no_dup_keys(cal_path.read_text(encoding="utf-8"))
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
            "spec", "model", "fa_bits", "odds_bits", "looks",
            "min_cands", "min_np_excess_q16", "cal_ref_bits", "min_ref_bits",
            "min_llr_scale_q16", "max_llr_scale_q16", "es_n0_cdb", "min_es_n0_q20",
            "es_n0_q20", "sigma2_q20", "experiment_sha256", "seed_hex", "n_trials",
        ):
            if c[k] != s[k]:
                raise RuntimeError(f"{s['profile']}: field {k} mismatch ({c[k]} != {s[k]})")
        n_tr_c = _strict_int(c.get("n_trials"), f"{s['profile']}.n_trials", 3_000_000, U64_MAX)
        n_ev_c = _strict_int(c.get("n_event_t"), f"{s['profile']}.n_event_t", 0, U64_MAX)
        n_fa_c = _strict_int(c.get("n_false_event_t"), f"{s['profile']}.n_false_event_t", 0, U64_MAX)
        n_cf_c = _strict_int(c.get("n_corrupted_frames"), f"{s['profile']}.n_corrupted_frames", 1, U64_MAX)
        n_bf_c = _strict_int(c.get("n_total_bit_flips"), f"{s['profile']}.n_total_bit_flips", 1, U64_MAX)
        n_fe_c = _strict_int(c.get("n_forced_erasures"), f"{s['profile']}.n_forced_erasures", 0, U64_MAX)
        if n_fe_c != s["expected_forced_erasures"]:
            raise RuntimeError(f"{s['profile']}: n_forced_erasures mismatch in calibration.json")
        if c["cal_ref_bits"] != c["min_ref_bits"] or c["min_np_excess_q16"] <= 0:
            raise RuntimeError(f"{s['profile']}: invalid ref/np_excess regime")
        if not (0 <= n_fa_c <= n_ev_c <= n_tr_c) or not (0 < n_cf_c <= n_tr_c):
            raise RuntimeError(f"{s['profile']}: invalid counter invariants in calibration.json")
        if not (n_cf_c <= n_bf_c <= n_cf_c * s["non_erased_bits_per_trial"]):
            raise RuntimeError(f"{s['profile']}: invalid AWGN bit flip bounds in calibration.json")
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
