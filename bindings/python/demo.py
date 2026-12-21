#!/usr/bin/env python3
# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Runnable end-to-end demonstration of catid/bobcat (BOBCAT_1.0) Python bindings."""

from __future__ import annotations

import array
import json
from pathlib import Path
import sys

_HERE = Path(__file__).resolve().parent
if (_HERE / "bobcat").is_dir() and not [f for f in (_HERE / "bobcat").glob("_libbobcat_ext*") if f.suffix != ".c"]:
    sys.path[:] = [p for p in sys.path if Path(p or ".").resolve() != _HERE]

import bobcat


def _require(cond: bool, msg: str) -> None:
    if not cond:
        raise RuntimeError(f"Bobcat demo check failed: {msg}")


def _bits_to_llrs_q8(packed: bytes, n_bits: int, mag: int = 1536) -> array.array:
    out = array.array("h", [0]) * n_bits
    for i in range(n_bits):
        bit = (packed[i >> 3] >> (7 - (i & 7))) & 1
        out[i] = -mag if bit else mag
    return out


def main() -> int:
    print(
        f"Bobcat {bobcat.version_string()} (ABI 0x{bobcat.abi_version():08x}, "
        f"detected ISA: {bobcat.isa_name(bobcat.detected_isa())})"
    )

    with bobcat.Context() as ctx:
        print(f"Active context ISA: {bobcat.isa_name(ctx.active_isa)}")
        policy = bobcat.VerifyPolicy(odds_bits=8)
        cal_json = _HERE.parent.parent / "data" / "calibration.json"
        cal_cells = json.loads(cal_json.read_text(encoding="utf-8"))["cells"]
        rs26_cell = next(
            c for c in cal_cells
            if c.get("profile") == "RS1B_26_9_POLY_GMD_B8_L1" or c.get("label") == "RS1B_26_9_POLY_GMD_B8_L1"
        )
        scale_q16 = int(rs26_cell.get("llr_scale_q16", 65536))
        if "min_llr_scale_q16" in rs26_cell and "max_llr_scale_q16" in rs26_cell:
            lo_s = int(rs26_cell["min_llr_scale_q16"])
            hi_s = int(rs26_cell["max_llr_scale_q16"])
            if hi_s >= lo_s > 0:
                scale_q16 = min(max(scale_q16, lo_s), hi_s)
        rs_pol_kw = {"llr_scale_q16": scale_q16}
        if "es_n0_q20" in rs26_cell:
            rs_pol_kw["es_n0_q20"] = int(rs26_cell["es_n0_q20"])
        rs_gmd_policy = bobcat.VerifyPolicy(
            tail_mode=bobcat.TailMode.CELL,
            calibration_id=int(rs26_cell["calibration_id"]),
            odds_bits=8,
            **rs_pol_kw,
        )
        ref_holdout = array.array("h", [2048] * 32)

        # 1. QR Version 1-H RS(26, 9) soft GMD-Chase recovery (via compiled immutable Plan)
        rs = bobcat.Rs1b.qr_v1h(ctx, policy=rs_gmd_policy)
        with rs.compile_plan() as rs_plan:
            msg_rs = b"BOBCAT-QR"  # 9 bytes
            cw_rs = rs_plan.encode(msg_rs)
            llrs_rs = _bits_to_llrs_q8(cw_rs, rs.n * 8, mag=1600)
            for sym_idx in (1, 5, 9, 14, 19, 23):
                for b in range(8):
                    pos = sym_idx * 8 + b
                    llrs_rs[pos] = -(llrs_rs[pos] // 8)
            rec_rs, rep_rs = rs_plan.decode_soft(llrs_rs, policy=rs_gmd_policy)
            _require(rec_rs[: rs.k] == msg_rs and bool(rep_rs.accepted), "QR RS(26,9) Plan GMD recovery")  # type: ignore[union-attr]
            print(
                f"[1] QR RS(26,9) Plan GMD    : recovered {rec_rs[:rs.k]!r} "
                f"(accepted={rep_rs.accepted}, log2_odds_q16={rep_rs.log_post_ratio})"  # type: ignore[union-attr]
            )

        # 2. M17 Turyn (24, 12, 8) extended Golay soft ML recovery (4 bit flips > hard radius 3!)
        m17 = bobcat.GolayShort(ctx, bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, policy=policy)
        msg_m17 = bytes([0xA5, 0x70])  # 12 MSB-first data bits (0xA57)
        cw_m17 = m17.encode(msg_m17)
        llrs_m17 = _bits_to_llrs_q8(cw_m17, 24, mag=1600)
        for flip_pos in (0, 5, 11, 19):
            llrs_m17[flip_pos] = -(llrs_m17[flip_pos] // 10)
        rec_m17, rep_m17 = m17.decode_soft(llrs_m17, policy=policy, reference_llrs=ref_holdout)
        _require(rec_m17 == msg_m17 and rep_m17.accepted, "M17 Turyn Golay soft ML recovery")
        print(
            f"[2] M17 Turyn Golay (24,12) : recovered 0x{rec_m17.hex()} across 4 bit flips "
            f"(corrected={rep_m17.corrected}, log2_odds_q16={rep_m17.log_post_ratio})"
        )

        # 3. K=9 tail-biting 4-pass WAVA (64-bit control payload, rate 1/2 -> 128 coded bits)
        wava = bobcat.ViterbiWava.k9_wava(ctx, data_bits=64, policy=policy)
        msg_wava = bytes.fromhex("0123456789abcdef")
        cw_wava = wava.encode(msg_wava)
        llrs_wava = _bits_to_llrs_q8(cw_wava, wava.coded_bits, mag=1600)
        for flip_pos in (4, 21, 53, 88, 117):
            llrs_wava[flip_pos] = -(llrs_wava[flip_pos] // 6)
        rec_wava, rep_wava = wava.decode(llrs_wava, policy=policy, reference_llrs=ref_holdout)
        _require(rec_wava == msg_wava and rep_wava.accepted, "K=9 4-pass WAVA recovery")
        print(
            f"[3] K=9 4-pass WAVA (128,64): recovered 0x{rec_wava.hex()} "
            f"(corrected={rep_wava.corrected}, trials={rep_wava.trials})"
        )

        # 4. eBCH(128, 64, 22) order-3 OSD soft recovery across 11 bit flips (> hard radius t=10!)
        osd = bobcat.Osd.ebch128(ctx, order=3, policy=policy)
        msg_osd = b"EBCH-OSD"
        cw_osd = osd.encode(msg_osd)
        llrs_osd = _bits_to_llrs_q8(cw_osd, osd.n, mag=2560)
        for flip_pos in (1, 7, 15, 29, 38, 51, 66, 79, 93, 108, 127):
            llrs_osd[flip_pos] = -120 if llrs_osd[flip_pos] > 0 else 120
        rec_osd, rep_osd = osd.decode_soft(llrs_osd, policy=policy)
        _require(rec_osd == msg_osd and rep_osd.accepted, "eBCH(128,64) OSD-3 recovery")
        print(
            f"[4] eBCH(128,64) OSD-3      : recovered {rec_osd!r} across 11 bit flips "
            f"(corrected={rep_osd.corrected}, log2_odds_q16={rep_osd.log_post_ratio})"
        )

        # 5. bobcat_verify null-noise rejection + VTC non-mutation + workspace soft_diag inspection
        sentinel = bytearray(b"\xEE" * osd.data_bytes)
        rep_null = bobcat.SoftResult()
        null_llrs = array.array("h", [((i * 73 + 19) % 41) - 20 for i in range(osd.n)])
        with osd.new_workspace() as ws:
            st = osd.try_decode_soft_into(null_llrs, ws, sentinel, rep_null, policy=policy)
            diag = ws.soft_diag()
        _require(st == bobcat.Status.ERR_REJECTED_UNVERIFIED, "null-noise status must be ERR_REJECTED_UNVERIFIED")
        _require(sentinel == b"\xEE" * osd.data_bytes, "sentinel buffer mutated on rejection")
        _require(not rep_null.accepted and not diag.accepted, "rejected report/diag marked accepted")
        print(
            f"[5] bobcat_verify H0 gate   : rejected null noise ({bobcat.status_string(st)}) "
            f"with 0/8 sentinel bytes mutated"
        )

    print("DEMO PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
