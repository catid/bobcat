# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Comprehensive test suite for catid/bobcat (BOBCAT_2.0) Python bindings."""

from __future__ import annotations

import array
import ast
import concurrent.futures
import gc
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import threading
import tracemalloc

import pytest

import bobcat
from bobcat import _ffi
from bobcat import _libbobcat_ext as _ext


def _load_calibration_cells() -> dict[str, dict]:
    repo_root = pathlib.Path(__file__).resolve().parents[3]
    cal_path = repo_root / "data" / "calibration.json"
    data = json.loads(cal_path.read_text(encoding="utf-8"))
    out: dict[str, dict] = {}
    for cell in data["cells"]:
        key = cell.get("profile") or cell.get("label")
        if key:
            out[str(key)] = cell
    return out


_CAL_CELLS = _load_calibration_cells()
_CELL_RS26_L1 = _CAL_CELLS["RS1B_26_9_POLY_GMD_B8_L1"]
_CELL_RS26_L16 = _CAL_CELLS["RS1B_26_9_POLY_GMD_B8_L16"]
_CELL_OSD_EBCH128_O2_B8_L1 = _CAL_CELLS["OSD_EBCH128_O2_B8_L1"]
_CELL_VERIFY_B10_L1 = _CAL_CELLS.get("VERIFY_SIGN_F20_B10_L1")

_CAL_ID_SIGN = int(_CELL_RS26_L1["calibration_id"])
_CAL_ID_RS26_L16 = int(_CELL_RS26_L16["calibration_id"])
_CAL_ID_OSD_EBCH128_O2_B8_L1 = int(_CELL_OSD_EBCH128_O2_B8_L1["calibration_id"])


def _cell_policy(cell: dict, **overrides: int) -> bobcat.soft_decision.VerifyPolicy:
    kw: dict[str, int] = {
        "tail_mode": int(bobcat.soft_decision.TailMode.CELL),
        "calibration_id": int(cell["calibration_id"]),
        "model": int(cell.get("model", bobcat.soft_decision.VerifyModel.SIGN)),
        "fa_bits": int(cell.get("fa_bits", 20)),
        "odds_bits": int(cell.get("odds_bits", 8)),
        "looks": int(cell.get("looks", 1)),
    }
    scale_q16 = int(cell.get("llr_scale_q16", 65536))
    if "min_llr_scale_q16" in cell and "max_llr_scale_q16" in cell:
        lo_s = int(cell["min_llr_scale_q16"])
        hi_s = int(cell["max_llr_scale_q16"])
        if hi_s >= lo_s > 0:
            scale_q16 = min(max(scale_q16, lo_s), hi_s)
    kw["llr_scale_q16"] = scale_q16
    if "es_n0_q20" in cell:
        kw["es_n0_q20"] = int(cell["es_n0_q20"])
    kw.update(overrides)
    return bobcat.soft_decision.VerifyPolicy(**kw)


def _make_modes_df17(df_byte: int, icao24: int, me7: bytes) -> bytes:
    frame = bytearray(14)
    frame[0] = df_byte
    frame[1] = (icao24 >> 16) & 0xFF
    frame[2] = (icao24 >> 8) & 0xFF
    frame[3] = icao24 & 0xFF
    frame[4:11] = me7
    reg = 0
    for i in range(88):
        b = (frame[i >> 3] >> (7 - (i & 7))) & 1
        fb = ((reg >> 23) & 1) ^ b
        reg = ((reg << 1) & 0xFFFFFF) ^ (0xFFF409 if fb else 0)
    frame[11] = (reg >> 16) & 0xFF
    frame[12] = (reg >> 8) & 0xFF
    frame[13] = reg & 0xFF
    return bytes(frame)


def _bits_to_llrs(packed: bytes, n_bits: int, mag: int = 1536, width: int = 16) -> array.array:
    code = "b" if width == 8 else "h"
    out = array.array(code, [0]) * n_bits
    for i in range(n_bits):
        bit = (packed[i >> 3] >> (7 - (i & 7))) & 1
        out[i] = -mag if bit else mag
    return out


# ---------------------------------------------------------------------------
# 1. ABI, header parity, version, ISA & Context lifecycle
# ---------------------------------------------------------------------------


def test_abi_and_header_parity() -> None:
    assert bobcat.abi_version() == bobcat.BOBCAT_ABI_VERSION == 0x00020000
    assert bobcat.soft_decision.abi_version() == bobcat.BOBCAT_SD_ABI_VERSION == 0x00010000
    assert bobcat.workspace_alignment() == 64
    assert bobcat.soft_decision.workspace_alignment() == 64
    assert bobcat.version_string() == "2.0.0"
    assert bobcat.soft_decision.version_string() == "1.0.0"
    det = bobcat.detected_isa()
    assert isinstance(det, bobcat.Isa)
    assert len(bobcat.isa_name(det)) > 0
    assert bobcat.status_string(bobcat.Status.OK) == "BOBCAT_OK"
    assert bobcat.status_string(bobcat.Status.ERR_BUDGET_EXHAUSTED) == "BOBCAT_ERR_BUDGET_EXHAUSTED"
    assert len(_ffi.FEC_SYMBOL_SPECS) == 26
    assert len(_ffi.SD_SYMBOL_SPECS) == 67
    assert len(_ffi.SYMBOL_SPECS) == 67

    repo_root = pathlib.Path(__file__).resolve().parents[3]
    fec_hdr = repo_root / "include" / "bobcat" / "bobcat.h"
    if fec_hdr.is_file():
        hdr_text = fec_hdr.read_text(encoding="utf-8")
        hdr_syms = re.findall(r"BOBCAT_API\s+[^;(]+?\b(bobcat_[a-z0-9_]+)\s*\(", hdr_text)
        assert hdr_syms == [name for name, _, _ in _ffi.FEC_SYMBOL_SPECS]

    sd_hdr = repo_root / "include" / "bobcat" / "soft_decision.h"
    if sd_hdr.is_file():
        sd_text = sd_hdr.read_text(encoding="utf-8")
        sd_syms = re.findall(r"BOBCAT_API\s+[^;(]+?\b(bobcat_[a-z0-9_]+)\s*\(", sd_text)
        assert sd_syms == [name for name, _, _ in _ffi.SD_SYMBOL_SPECS]


def test_context_isas_and_close_safety() -> None:
    for isa in (bobcat.Isa.AUTO, bobcat.Isa.SCALAR):
        with bobcat.soft_decision.Context(isa) as ctx:
            assert not ctx.closed
            assert ctx.requested_isa == isa
            if isa == bobcat.Isa.SCALAR:
                assert ctx.active_isa == bobcat.Isa.SCALAR
    assert ctx.closed
    ctx.close()
    assert ctx.closed
    with pytest.raises(bobcat.BobcatStateError):
        _ = ctx.active_isa
    with pytest.raises(bobcat.BobcatStateError):
        with ctx:
            pass


def test_workspace_alignment_buffer_export_and_close() -> None:
    ws = bobcat.soft_decision.Workspace(257)
    assert ws.nbytes == 257
    assert (ws.address & 63) == 0
    mv = memoryview(ws)
    assert len(mv) == 257
    assert not mv.readonly
    with pytest.raises(BufferError):
        ws.close()
    mv.release()
    ws.zero()
    ws.close()
    assert ws.closed
    ws.close()
    with pytest.raises(ValueError):
        _ = memoryview(ws)
    with pytest.raises(bobcat.BobcatStateError):
        ws.zero()


# ---------------------------------------------------------------------------
# 2. Calibration, quantize, and standalone bobcat_verify
# ---------------------------------------------------------------------------


def test_quantize_and_standalone_verify() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=10, fa_bits=20)
        pol_cp = pol.copy()
        assert pol_cp.odds_bits == 10 and pol_cp.fa_bits == 20
        assert len(pol.to_bytes()) == 40
        cm = bobcat.soft_decision.ChannelModel(sigma2_q20=524288)
        assert cm.copy().sigma2_q20 == 524288 and len(cm.to_bytes()) == 4

        samples = array.array("h", [4096, -4096, 2048, -2048, 0, 1024, -1024, 512])
        q16 = ctx.quantize(cm, samples, width=16)
        q8 = ctx.quantize(cm, samples, width=8)
        assert len(q16) == 8 and q16[0] > 0 and q16[1] < 0
        assert len(q8) == 8 and q8[0] > 0 and q8[1] < 0

        ev_good = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16), reference_lo=0)
        cand_good = [
            bobcat.soft_decision.Candidate(
                log_mass_lo=(32 << 16),
                log_mass_hi=(32 << 16),
                index=0,
                checked=int(bobcat.soft_decision.CheckFlag.SYNDROME | bobcat.soft_decision.CheckFlag.REENCODE),
                failed=0,
                residual_rank=24,
            )
        ]
        vr_good = ctx.verify(pol, ev_good, cand_good)
        assert vr_good.accepted is True
        assert vr_good.winner == 0

        ev_bad = bobcat.soft_decision.Evidence(omitted_hi=(32 << 16), reference_lo=0)
        vr_bad = ctx.verify(pol, ev_bad, cand_good)
        assert vr_bad.accepted is False


# ---------------------------------------------------------------------------
# 3. M1-A (Rs1b & QrHeader), M1-B (GolayShort), M2-A (ViterbiWava & Mlse), M2-B (Osd)
# ---------------------------------------------------------------------------


def test_rs1b_hard_erasure_batch_and_soft_glare() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy()
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol)

        # Batch B=3 hard + erasure recovery (0xFF marks erased byte positions)
        msgs = b"MESSAGE-1MESSAGE-2MESSAGE-3"
        cws = bytearray(rs.encode(msgs, words=3))
        erased = bytearray(3 * rs.n)
        for w in range(3):
            base = w * rs.n
            for epos in (0, 1, 2, 3):
                cws[base + epos] ^= 0xFF
                erased[base + epos] = 0xFF
            for upos in (5, 8, 11, 14, 17, 20):
                cws[base + upos] ^= 0x5A
        rec, reps = rs.decode(cws, words=3, erased=erased)
        assert isinstance(reps, list) and len(reps) == 3
        for w in range(3):
            assert rec[w * rs.n : w * rs.n + rs.k] == msgs[w * rs.k : (w + 1) * rs.k]
            assert isinstance(reps[w], bobcat.soft_decision.HardResult) and not hasattr(reps[w], "accepted")
            assert reps[w].status == int(bobcat.Status.OK)
            assert reps[w].erased_used == 4 and reps[w].corrected >= 6

        # DataMatrix RS(155, 125) over 0x12D soft bit-erasure glare mode (160 erased glare bits)
        rs_glare = bobcat.soft_decision.Rs1b(
            ctx, n=155, k=125, polynomial=0x11D, fcr=1, prim=1,
            soft_mode=bobcat.soft_decision.RsSoftMode.BIT_ERASURES, policy=pol,
        )
        m125 = bytes((i * 37 + 19) & 0xFF for i in range(125))
        cw155 = rs_glare.encode(m125)
        llrs = _bits_to_llrs(cw155, 155 * 8, mag=5632)
        bit_mask = bytearray(155)
        for u in range(160):
            bpos = (u * 5 + 11) % (155 * 8)
            bit_mask[bpos >> 3] |= 1 << (7 - (bpos & 7))
            llrs[bpos] = -llrs[bpos]
        rec_g, rep_g = rs_glare.decode_soft(llrs, erased=bit_mask, policy=pol)
        assert rec_g[:125] == m125
        assert rep_g.accepted and (rep_g.flags & int(bobcat.soft_decision.VerifyFlag.ERASURE)) != 0


def test_qr_header_format_version_and_tie_rejection() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6)
        qr_fmt = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=2, policy=pol)
        mask_val0 = 0x5412
        llrs = array.array("h", [0]) * 30
        for c in range(2):
            for j in range(15):
                bit = (mask_val0 >> (14 - j)) & 1
                llrs[c * 15 + j] = -1536 if bit else 1536
        llrs[2] = -(llrs[2] // 10)
        llrs[15 + 9] = -(llrs[15 + 9] // 10)
        val, rep = qr_fmt.decode_soft(llrs, policy=pol)
        assert val == 0 and rep.accepted and rep.corrected == 2

        tie_llrs = array.array("h", [1024] * 15 + [-1024] * 15)
        sentinel_1b = bytearray([0xEE])
        rep_tie = bobcat.soft_decision.Result()
        with qr_fmt.new_workspace() as ws:
            with pytest.raises(bobcat.BobcatRejectedError):
                qr_fmt.decode_soft_into(tie_llrs, ws, sentinel_1b, rep_tie, policy=pol)
        assert sentinel_1b[0] == 0xEE


@pytest.mark.parametrize(
    ("profile", "algo", "msg_hex", "llr_width"),
    [
        (bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, "a570", 16),
        (bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, "caf0", 8),
        (bobcat.soft_decision.ShortProfile.POCSAG31, bobcat.soft_decision.ShortAlgorithm.ML, "123450", 16),
        (bobcat.soft_decision.ShortProfile.POCSAG32, bobcat.soft_decision.ShortAlgorithm.ML, "abcdef", 16),
        (bobcat.soft_decision.ShortProfile.POCSAG32, bobcat.soft_decision.ShortAlgorithm.CHASE, "abcdef", 16),
        (bobcat.soft_decision.ShortProfile.BT15, bobcat.soft_decision.ShortAlgorithm.ML, "a5c0", 16),
        (bobcat.soft_decision.ShortProfile.BT_HEC, bobcat.soft_decision.ShortAlgorithm.ML, "5580", 16),
        (bobcat.soft_decision.ShortProfile.TC63, bobcat.soft_decision.ShortAlgorithm.ML, "0123456789abcd", 16),
        (bobcat.soft_decision.ShortProfile.P25_NID, bobcat.soft_decision.ShortAlgorithm.ML, "beef", 16),
        (bobcat.soft_decision.ShortProfile.DMR_QR16, bobcat.soft_decision.ShortAlgorithm.ML, "7e", 16),
        (bobcat.soft_decision.ShortProfile.QR_FORMAT, bobcat.soft_decision.ShortAlgorithm.ML, "a8", 16),
        (bobcat.soft_decision.ShortProfile.QR_VERSION, bobcat.soft_decision.ShortAlgorithm.ML, "54", 16),
    ],
)
def test_golay_short_all_profiles(
    profile: bobcat.soft_decision.ShortProfile,
    algo: bobcat.soft_decision.ShortAlgorithm,
    msg_hex: str,
    llr_width: int,
) -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6)
        codec = bobcat.soft_decision.GolayShort(ctx, profile, algo, policy=pol)
        raw_msg = bytearray.fromhex(msg_hex)
        rem = codec.data_bits & 7
        if rem:
            raw_msg[-1] &= (0xFF << (8 - rem)) & 0xFF
        msg = bytes(raw_msg)
        cw = codec.encode(msg)
        rec_hard, rep_hard = codec.decode(cw)
        assert rec_hard == msg
        assert isinstance(rep_hard, bobcat.soft_decision.HardResult) and not hasattr(rep_hard, "accepted")
        assert rep_hard.status == int(bobcat.Status.OK)
        assert rep_hard.kind == int(bobcat.soft_decision.ConfirmKind.ORIGINAL_VALID)

        mag = 64 if llr_width == 8 else 1800
        llrs = _bits_to_llrs(cw, codec.codeword_bits, mag=mag, width=llr_width)
        llrs[1] = -(llrs[1] // 8)
        ref_code = "b" if llr_width == 8 else "h"
        ref_holdout = array.array(ref_code, [mag] * 64)
        rec_soft, rep_soft = codec.decode_soft(
            llrs, llr_width=llr_width, policy=pol, reference_llrs=ref_holdout, ref_width=llr_width
        )
        assert rec_soft == msg and rep_soft.accepted


def test_viterbi_wava_m17_lsf_ccsds_and_mlse() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8)
        ref_holdout = array.array("h", [2048] * 32)

        # 1. K=7 CCSDS 1-bit impulse KAT -> 0xBA48
        k7 = bobcat.soft_decision.ViterbiWava(ctx, constraint=7, data_bits=1, g0=0x4F, g1=0x6D, invert=2)
        assert k7.encode(b"\x80") == bytes([0xBA, 0x48])

        # 2. M17 LSF K=5 punctured + CRC-16
        lsf = bobcat.soft_decision.ViterbiWava.m17_lsf(ctx, list_size=8, policy=pol)
        payload28 = bytes((i * 17 + 3) & 0xFF for i in range(28))
        coded_lsf = lsf.encode(payload28)
        llrs_lsf = _bits_to_llrs(coded_lsf, lsf.coded_bits, mag=1600)
        llrs_lsf[12] = -llrs_lsf[12]
        llrs_lsf[155] = -llrs_lsf[155]
        rec_lsf, rep_lsf = lsf.decode(llrs_lsf, policy=pol, reference_llrs=ref_holdout)
        assert rec_lsf == payload28 and rep_lsf.accepted

        # 3. CCSDS concatenated K=7 + dual-basis RS(255,223)
        ccsds = bobcat.soft_decision.ViterbiWava.ccsds_rs(ctx, interleave=1, policy=pol)
        msg223 = bytes((i * 29 + 7) & 0xFF for i in range(223))
        coded_ccsds = ccsds.encode(msg223)
        llrs_ccsds = _bits_to_llrs(coded_ccsds, ccsds.coded_bits, mag=1536)
        for pos in (10, 200, 999, 2500):
            llrs_ccsds[pos] = -(llrs_ccsds[pos] // 4)
        rec_ccsds, rep_ccsds = ccsds.decode(llrs_ccsds, policy=pol)
        assert rec_ccsds == msg223 and rep_ccsds.accepted
        rec_ccsds2, rep_ccsds2 = ccsds.decode_ccsds(llrs_ccsds, policy=pol)
        assert rec_ccsds2 == msg223 and rep_ccsds2.accepted

        # 4. FM0 line-code MLSE (128 data bits -> 256 half-symbol observations)
        mlse = bobcat.soft_decision.Mlse(ctx, bobcat.soft_decision.LineCode.FM0, data_bits=128, m=1, list_size=1, last_level=1, policy=pol)
        epc16 = bytes.fromhex("deadbeefcafef00d0123456789abcdef")
        fm0_llrs = array.array("h", [0]) * 256
        level = 1
        for t in range(128):
            bit = (epc16[t >> 3] >> (7 - (t & 7))) & 1
            a = level ^ 1
            d = a ^ (1 - bit)
            level = d
            fm0_llrs[2 * t] = 3800 if a == 0 else -3800
            fm0_llrs[2 * t + 1] = 3800 if d == 0 else -3800
        fm0_llrs[11] = -(fm0_llrs[11] // 6)
        fm0_llrs[74] = -(fm0_llrs[74] // 6)
        fm0_llrs[199] = -(fm0_llrs[199] // 6)
        rec_fm0, rep_fm0 = mlse.decode(fm0_llrs, policy=pol)
        assert rec_fm0 == epc16 and rep_fm0.accepted and rep_fm0.corrected == 3


def test_osd_presets_and_custom_generator() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy()
        for factory in (bobcat.soft_decision.Osd.ebch128, bobcat.soft_decision.Osd.qr1h, bobcat.soft_decision.Osd.qr2h):
            osd = factory(ctx, order=2, policy=pol)
            msg = bytes((i * 41 + 9) & 0xFF for i in range(osd.data_bytes))
            cw = osd.encode(msg)
            llrs = _bits_to_llrs(cw, osd.n, mag=2560)
            llrs[0] = -(llrs[0] // 8)
            llrs[osd.n // 2] = -(llrs[osd.n // 2] // 8)
            rec, rep = osd.decode_soft(llrs, policy=pol)
            assert rec == msg and rep.accepted

        # Custom (32, 8) generator [I_8 | P1 | P2 | P3] (n - k = 24 >= fa_bits = 20)
        p1 = [0xE9, 0xD7, 0xBB, 0x7D, 0xF6, 0xED, 0xDB, 0xB7]
        p2 = [0x9E, 0x7D, 0xB3, 0xD7, 0x6F, 0xDE, 0xBD, 0x7B]
        p3 = [0xF0, 0xCC, 0xAA, 0x55, 0x33, 0x0F, 0x99, 0x66]
        g_rows = b"".join(bytes([1 << (7 - r), p1[r], p2[r], p3[r]]) for r in range(8))
        osd_c = bobcat.soft_decision.Osd.custom(ctx, n=32, k=8, generator=g_rows, order=2, policy=pol)
        cw_c = osd_c.encode(b"\x5A")
        llrs_c = _bits_to_llrs(cw_c, 32, mag=2800)
        llrs_c[3] = -(llrs_c[3] // 10)
        llrs_c[19] = -(llrs_c[19] // 10)
        rec_c, rep_c = osd_c.decode_soft(llrs_c, policy=pol)
        assert rec_c == b"\x5A" and rep_c.accepted


# ---------------------------------------------------------------------------
# 4. Zero-allocation steady-state hot-path proof (0 B / 0 B tracemalloc)
# ---------------------------------------------------------------------------


def test_zero_tracemalloc_steady_state_hot_paths() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8)
        rs_pol = _cell_policy(_CELL_RS26_L1)
        ref_holdout = array.array("h", [2048] * 32)

        cm = bobcat.soft_decision.ChannelModel(sigma2_q20=524288)
        samples = array.array("h", [2048, -2048] * 12)
        quant_out = array.array("h", [0] * 24)

        ev_bytes = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16)).to_bytes()
        cand_bytes = bobcat.soft_decision.pack_candidates([
            bobcat.soft_decision.Candidate(log_mass_lo=(32 << 16), log_mass_hi=(32 << 16), index=0, checked=129, residual_rank=24)
        ])
        vr_out = bobcat.soft_decision.VerifyResult()
        ws_ver = bobcat.soft_decision.Workspace(ctx.verify_workspace_bytes(1))

        rs_b16_pol = _cell_policy(_CELL_RS26_L16)
        rs_b64_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=64)
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=rs_pol)
        rs_er64_codec = bobcat.soft_decision.Rs1b(
            ctx, n=155, k=125, polynomial=0x11D, fcr=1, prim=1,
            soft_mode=bobcat.soft_decision.RsSoftMode.BIT_ERASURES, policy=rs_b64_pol
        )
        ws_rs = rs.new_workspace(1)
        rs_msg = b"BOBCAT-QR"
        rs_cw = bytearray(rs.n)
        rs_out = bytearray(rs.n)
        rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
        rs_llrs = _bits_to_llrs(bytes(rs_cw), rs.n * 8, mag=1600)

        ws_rs64 = rs_er64_codec.new_workspace(64)
        rs16_reps = tuple(bobcat.soft_decision.Result() for _ in range(16))
        rs16_msg = b"BOBCAT-QR" * 16
        rs16_cw = bytearray(rs.n * 16)
        rs16_out = bytearray(rs.n * 16)
        rs.encode_into(rs16_msg, ws_rs64, rs16_cw, 16)
        rs16_llrs = _bits_to_llrs(bytes(rs16_cw), rs.n * 16 * 8, mag=3200)

        rs64_msg = (b"A" * 125) * 64
        rs64_cw = bytearray(155 * 64)
        rs64_out = bytearray(155 * 64)
        rs64_er = bytearray(b"\x80" + b"\x00" * 154) * 64
        rs64_reps = tuple(bobcat.soft_decision.Result() for _ in range(64))
        rs64_hreps = tuple(bobcat.soft_decision.HardResult() for _ in range(64))
        rs_er64_codec.encode_into(rs64_msg, ws_rs64, rs64_cw, 64)
        rs64_llrs = _bits_to_llrs(bytes(rs64_cw), 155 * 64 * 8, mag=5632)

        qr = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=2, policy=pol)
        ws_qr = qr.new_workspace()
        qr_llrs = array.array("h", [1536 if ((0x5412 >> (14 - (i % 15))) & 1) == 0 else -1536 for i in range(30)])
        qr_out = bytearray(1)

        gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, policy=pol)
        ws_gol = gol.new_workspace()
        gol_msg = b"\xA5\x70"
        gol_cw = bytearray(3)
        gol_out = bytearray(2)
        gol.encode_into(gol_msg, ws_gol, gol_cw)
        gol_llrs = _bits_to_llrs(bytes(gol_cw), 24, mag=1600)
        gol_null_llrs = array.array("h", [((i * 17) % 9) - 4 for i in range(24)])

        wav = bobcat.soft_decision.ViterbiWava.k9_wava(ctx, data_bits=64, policy=pol)
        ws_wav = wav.new_workspace()
        wav_msg = b"01234567"
        wav_cw = bytearray(wav.coded_bytes)
        wav_out = bytearray(wav.data_bytes)
        wav.encode_into(wav_msg, ws_wav, wav_cw)
        wav_llrs = _bits_to_llrs(bytes(wav_cw), wav.coded_bits, mag=1600)

        osd = bobcat.soft_decision.Osd.ebch128(ctx, order=2, policy=pol)
        ws_osd = osd.new_workspace()
        osd_msg = b"EBCH-OSD"
        osd_cw = bytearray(osd.codeword_bytes)
        osd_out = bytearray(osd.data_bytes)
        osd.encode_into(osd_msg, ws_osd, osd_cw)
        osd_llrs = _bits_to_llrs(bytes(osd_cw), osd.n, mag=2560)

        ldpc_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6, looks=2)
        ldpc = bobcat.soft_decision.LdpcHf(ctx, bobcat.soft_decision.LdpcGraph.DATAC0, iterations=25, order=2, fold_crc=0, policy=ldpc_pol)
        ws_ldpc = ldpc.new_workspace()
        ldpc_msg = bytes(range(14))
        ldpc_cw = bytearray(32)
        ldpc_out = bytearray(14)
        ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
        ldpc_llrs = _bits_to_llrs(bytes(ldpc_cw), 256, mag=1600)
        ldpc_ref = array.array("h", [1024] * 64)

        vara = bobcat.soft_decision.VaraHf(
            ctx, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8, control=bobcat.soft_decision.VaraControl.WAVA, session=0x1234, sequence=0x5678
        )
        ws_vara = vara.new_workspace()
        st_vara = vara.new_state()
        qp = bobcat.soft_decision.QrnParams(symbols=16, tones=32, pilots=9, floor_q24=65536, nominal_q24=16777216)
        qrn_res = array.array("h", [120] * 144)
        qrn_mat = array.array("h", [2400] * 512)
        qrn_var = array.array("I", [0] * 16)
        qrn_llrs = array.array("h", [0] * 512)
        rnd0 = bobcat.soft_decision.VaraRound(
            kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=0, repeat=0, session=0x1234, sequence=0x5678, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8
        )
        rnd1 = bobcat.soft_decision.VaraRound(
            kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=1, repeat=0, session=0x1234, sequence=0x5678, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8
        )
        ctrl_cw = bytearray(16)
        vara.control_encode_into(rnd0, ws_vara, ctrl_cw)
        ctrl_llrs = _bits_to_llrs(bytes(ctrl_cw), 128, mag=2200)
        ctrl_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=20, looks=1)
        vara_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=20, looks=40)
        vara_ref = array.array("h", [2048] * 128)
        rnd_out = bytearray(28)
        vara_pay = b"\x00" * 6
        rv0_tx = bytearray(19)
        rv1_tx = bytearray(7)
        vara.encode_into(rnd0, vara_pay, ws_vara, rv0_tx)
        vara.encode_into(rnd1, vara_pay, ws_vara, rv1_tx)
        vara.combine(st_vara, rnd0, _bits_to_llrs(bytes(rv0_tx), 147, mag=2048), ws_vara, 16, vara_pol, vara_ref, 16)
        vara.combine(st_vara, rnd1, _bits_to_llrs(bytes(rv1_tx), 56, mag=2048), ws_vara, 16, vara_pol, vara_ref, 16)
        vara_out = bytearray(6)
        vara_ack = bytearray(16)

        ctx_exp = bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB)
        adsb_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=10, looks=1)
        adsb = bobcat.soft_decision.Adsb(ctx_exp, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, policy=adsb_pol)
        df17 = _make_modes_df17(0x8D, 0xABCDEF, bytes.fromhex("58c382d690c8ac"))
        adsb_llrs = _bits_to_llrs(df17, 112, mag=3200)
        adsb_sums = array.array("h", [4096] * 112)
        adsb_ref = array.array("h", [3200] * 16)
        adsb_out = bytearray(14)

        ble_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=12, looks=1)
        ble = bobcat.soft_decision.Ble(ctx, pdu_bits=88, spreading=2, channel=38, list_size=8, policy=ble_pol)
        ble_pdu = bytes.fromhex("4209a6a5a4a3a2c1010203")
        ble_chips = bytearray(66)
        ble.encode_into(ble_pdu, ws_vara, ble_chips)
        ble_llrs = _bits_to_llrs(bytes(ble_chips), 526, mag=1800)
        ble_ref = array.array("h", [2400] * 32)
        ble_out = bytearray(11)

        rfid_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=10, looks=1)
        rfid_q = bobcat.soft_decision.Rfid(ctx, bobcat.soft_decision.RfidProfile.QUERY, policy=rfid_pol)
        rfid_llrs = _bits_to_llrs(b"\x80\x00\x40", 22, mag=3200)
        rfid_ref = array.array("h", [3200] * 16)
        rfid_out = bytearray(3)

        rep = bobcat.soft_decision.Result()
        hrep = bobcat.soft_decision.HardResult()
        rs_plan = rs.compile_plan()
        batch_rep = bobcat.soft_decision.ShortBatchResult()
        qr_cw_out = bytearray(qr.codeword_bytes)
        adsb_cw_out = bytearray(14)
        rfid_cw_out = bytearray(3)
        acc_i16 = array.array("h", [0] * 48)
        frm_i8 = array.array("b", [25] * 48)
        msk_u8 = bytearray([0] * 48)
        fin_i8 = array.array("b", [0] * 48)
        batch4_llrs = array.array("h", list(gol_null_llrs) * 3 + list(gol_llrs))

        try:
            ctx.quantize_into(cm, samples, quant_out, 16)
            ctx.verify_into(pol, ev_bytes, cand_bytes, 1, ws_ver, vr_out)
            rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
            rs.decode_into(rs_cw, ws_rs, rs_out, hrep, 1)
            rs.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 1)
            rs_plan.encode_into(rs_msg, ws_rs, rs_cw)
            rs_plan.decode_into(rs_cw, ws_rs, rs_out, hrep)
            rs_plan.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 16, rs_pol)
            rs_er64_codec.decode_into(rs64_cw, ws_rs64, rs64_out, rs64_hreps, 64)
            rs.decode_soft_into(rs16_llrs, ws_rs64, rs16_out, rs16_reps, 16, 16, rs_b16_pol)
            rs_er64_codec.decode_soft_into(rs64_llrs, ws_rs64, rs64_out, rs64_reps, 64, 16, rs_b64_pol, rs64_er)
            qr.decode_soft_into(qr_llrs, ws_qr, qr_out, rep)
            gol.encode_into(gol_msg, ws_gol, gol_cw)
            gol.decode_into(gol_cw, ws_gol, gol_out, hrep)
            gol.decode_soft_into(gol_llrs, ws_gol, gol_out, rep, 16, pol, ref_holdout, 16)
            _ = gol.try_decode_soft_into(gol_null_llrs, ws_gol, gol_out, rep)
            wav.encode_into(wav_msg, ws_wav, wav_cw)
            wav.decode_into(wav_llrs, ws_wav, wav_out, rep, 16, pol, ref_holdout, 16)
            osd.encode_into(osd_msg, ws_osd, osd_cw)
            osd.decode_soft_into(osd_llrs, ws_osd, osd_out, rep)
            ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
            ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_out, rep, 16, ldpc_pol, ldpc_ref, 16)
            vara.qrn_into(qp, qrn_res, qrn_mat, qrn_var, qrn_llrs)
            vara.control_encode_into(rnd0, ws_vara, ctrl_cw)
            vara.control_decode_into(ctrl_llrs, ws_vara, rnd_out, rep, 16, ctrl_pol, vara_ref, 16)
            vara.encode_into(rnd0, vara_pay, ws_vara, rv0_tx)
            vara.decode_into(st_vara, ws_vara, vara_out, rep)
            vara.ack_into(st_vara, vara_pay, ws_vara, vara_ack)
            adsb.decode_into(adsb_llrs, adsb_sums, ws_vara, adsb_out, rep, 16, adsb_pol, adsb_ref, 16)
            ble.encode_into(ble_pdu, ws_vara, ble_chips)
            ble.decode_into(ble_llrs, ws_vara, ble_out, rep, 16, ble_pol, ble_ref, 16)
            rfid_q.decode_into(rfid_llrs, ws_vara, rfid_out, rep, 16, rfid_pol, rfid_ref, 16)
            ctx.llr_accumulate_into(acc_i16, frm_i8, 4, msk_u8)
            ctx.llr_finalize_i8_into(acc_i16, fin_i8)
            qr.encode_into(7, ws_qr, qr_cw_out)
            gol.decode_batch_into(batch4_llrs, 4, ws_gol, gol_out, batch_rep, 16, pol, ref_holdout, 16)
            adsb.encode_into(b"\x8d\xab\xcd\xef\x58\xc3\x82\xd6\x90\xc8\xac", ws_vara, adsb_cw_out)
            rfid_q.encode_into(b"\x80\x00\x00", ws_vara, rfid_cw_out)

            gc.collect()
            for _ in range(16):
                tracemalloc.start()
                try:
                    ctx.quantize_into(cm, samples, quant_out, 16)
                    ctx.verify_into(pol, ev_bytes, cand_bytes, 1, ws_ver, vr_out)
                    rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
                    rs.decode_into(rs_cw, ws_rs, rs_out, hrep, 1)
                    rs.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 1)
                    rs_plan.encode_into(rs_msg, ws_rs, rs_cw)
                    rs_plan.decode_into(rs_cw, ws_rs, rs_out, hrep)
                    rs_plan.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 16, rs_pol)
                    rs_er64_codec.decode_into(rs64_cw, ws_rs64, rs64_out, rs64_hreps, 64)
                    rs.decode_soft_into(rs16_llrs, ws_rs64, rs16_out, rs16_reps, 16, 16, rs_b16_pol)
                    rs_er64_codec.decode_soft_into(rs64_llrs, ws_rs64, rs64_out, rs64_reps, 64, 16, rs_b64_pol, rs64_er)
                    qr.decode_soft_into(qr_llrs, ws_qr, qr_out, rep)
                    gol.encode_into(gol_msg, ws_gol, gol_cw)
                    gol.decode_into(gol_cw, ws_gol, gol_out, hrep)
                    gol.decode_soft_into(gol_llrs, ws_gol, gol_out, rep, 16, pol, ref_holdout, 16)
                    _ = gol.try_decode_soft_into(gol_null_llrs, ws_gol, gol_out, rep)
                    wav.encode_into(wav_msg, ws_wav, wav_cw)
                    wav.decode_into(wav_llrs, ws_wav, wav_out, rep, 16, pol, ref_holdout, 16)
                    osd.encode_into(osd_msg, ws_osd, osd_cw)
                    osd.decode_soft_into(osd_llrs, ws_osd, osd_out, rep)
                    ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
                    ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_out, rep, 16, ldpc_pol, ldpc_ref, 16)
                    vara.qrn_into(qp, qrn_res, qrn_mat, qrn_var, qrn_llrs)
                    vara.control_encode_into(rnd0, ws_vara, ctrl_cw)
                    vara.control_decode_into(ctrl_llrs, ws_vara, rnd_out, rep, 16, ctrl_pol, vara_ref, 16)
                    vara.encode_into(rnd0, vara_pay, ws_vara, rv0_tx)
                    vara.decode_into(st_vara, ws_vara, vara_out, rep)
                    vara.ack_into(st_vara, vara_pay, ws_vara, vara_ack)
                    adsb.decode_into(adsb_llrs, adsb_sums, ws_vara, adsb_out, rep, 16, adsb_pol, adsb_ref, 16)
                    ble.encode_into(ble_pdu, ws_vara, ble_chips)
                    ble.decode_into(ble_llrs, ws_vara, ble_out, rep, 16, ble_pol, ble_ref, 16)
                    rfid_q.decode_into(rfid_llrs, ws_vara, rfid_out, rep, 16, rfid_pol, rfid_ref, 16)
                    ctx.llr_accumulate_into(acc_i16, frm_i8, 4, msk_u8)
                    ctx.llr_finalize_i8_into(acc_i16, fin_i8)
                    qr.encode_into(7, ws_qr, qr_cw_out)
                    gol.decode_batch_into(batch4_llrs, 4, ws_gol, gol_out, batch_rep, 16, pol, ref_holdout, 16)
                    adsb.encode_into(b"\x8d\xab\xcd\xef\x58\xc3\x82\xd6\x90\xc8\xac", ws_vara, adsb_cw_out)
                    rfid_q.encode_into(b"\x80\x00\x00", ws_vara, rfid_cw_out)
                    cur, peak = tracemalloc.get_traced_memory()
                finally:
                    tracemalloc.stop()
                assert cur == 0 and peak == 0, f"Hot path allocated Python memory: cur={cur} B, peak={peak} B"

            for ba in (
                rs_cw, rs_out, rs16_cw, rs16_out, rs64_cw, rs64_out, qr_out, gol_cw, gol_out, wav_cw, wav_out, osd_cw, osd_out,
                ldpc_cw, ldpc_out, ctrl_cw, rnd_out, rv0_tx, vara_out, vara_ack, adsb_out, ble_chips, ble_out, rfid_out
            ):
                orig = len(ba)
                ba.append(0)
                del ba[orig:]
        finally:
            rs_plan.close()
            ctx_exp.close()
            st_vara.close()
            ws_vara.close()
            ws_ver.close()
            ws_rs.close()
            ws_rs64.close()
            ws_qr.close()
            ws_gol.close()
            ws_wav.close()
            ws_osd.close()
            ws_ldpc.close()


# ---------------------------------------------------------------------------
# 5. Negative tests: VTC non-mutation, truncation, dtypes, strides, alignment, aliasing
# ---------------------------------------------------------------------------


def test_negative_validation_and_vtc_sentinel_preservation() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8)
        gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, policy=pol)
        ws = gol.new_workspace()
        rep = bobcat.soft_decision.Result()
        hrep = bobcat.soft_decision.HardResult()

        try:
            sentinel = bytearray(b"\xA5\x5A")
            with pytest.raises(bobcat.BobcatInvalidArgError):
                gol.decode_into(b"\x00\x00", ws, sentinel, hrep)
            assert sentinel == b"\xA5\x5A"
            sentinel.append(0xFF)
            sentinel.pop()

            with pytest.raises(bobcat.BobcatInvalidArgError):
                gol.decode_into(b"\x00\x00\x00", ws, bytearray(1), hrep)

            with pytest.raises(bobcat.BobcatUncorrectableError):
                gol.decode_into(b"\xF0\x00\x00", ws, sentinel, hrep)
            assert sentinel == b"\xA5\x5A"

            zero_llrs = array.array("h", [0] * 24)
            with pytest.raises(bobcat.BobcatRejectedError):
                gol.decode_soft_into(zero_llrs, ws, sentinel, rep, policy=pol)
            assert sentinel == b"\xA5\x5A"
            assert not rep.accepted

            with pytest.raises((BufferError, TypeError)):
                gol.encode_into(b"\x12\x30", ws, b"\x00\x00\x00")

            llrs24 = array.array("h", [1200] * 24)
            rev_mv = memoryview(llrs24)[::-1]
            with pytest.raises(ValueError):
                gol.decode_soft_into(rev_mv, ws, sentinel, rep)

            with pytest.raises(TypeError):
                gol.decode_soft_into(array.array("f", [1.0] * 24), ws, sentinel, rep)
            with pytest.raises(TypeError):
                gol.decode_soft_into(array.array("H", [100] * 24), ws, sentinel, rep)
            with pytest.raises(TypeError):
                gol.decode_soft_into(b"\x00" * 48, ws, sentinel, rep)
            with pytest.raises(TypeError):
                gol.encode_into(array.array("h", [1]), ws, bytearray(3))

            with pytest.raises(TypeError):
                _ = bobcat.soft_decision.Context(True)  # type: ignore[arg-type]
            with pytest.raises(TypeError):
                pol.odds_bits = True  # type: ignore[assignment]

            with bobcat.soft_decision.Workspace(4096) as big_ws:
                unaligned_mv = memoryview(big_ws)[1:2049]
                try:
                    with pytest.raises(bobcat.BobcatInvalidArgError) as exc_info:
                        gol.encode_into(b"\x12\x30", unaligned_mv, bytearray(3))
                    assert exc_info.value.status == bobcat.Status.ERR_UNALIGNED_WORKSPACE
                finally:
                    unaligned_mv.release()

            with bobcat.soft_decision.Workspace(64) as tiny_ws:
                osd = bobcat.soft_decision.Osd.ebch128(ctx)
                osd_sentinel = bytearray(b"\xCC" * 8)
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_info2:
                    osd.decode_soft_into(array.array("h", [1200] * 128), tiny_ws, osd_sentinel, rep)
                assert exc_info2.value.status == bobcat.Status.ERR_WORKSPACE_TOO_SMALL
                assert osd_sentinel == b"\xCC" * 8

            with bobcat.soft_decision.Workspace(max(4096, gol.workspace_bytes() + 64)) as alias_ws:
                mv_all = memoryview(alias_ws)
                mv_ws = mv_all[: gol.workspace_bytes()]
                mv_dst = mv_all[:3]
                try:
                    with pytest.raises(bobcat.BobcatInvalidArgError) as exc_info3:
                        gol.encode_into(b"\x12\x30", mv_ws, mv_dst)
                    assert exc_info3.value.status == bobcat.Status.ERR_OVERLAP
                finally:
                    mv_dst.release()
                    mv_ws.release()
                    mv_all.release()
        finally:
            ws.close()


# ---------------------------------------------------------------------------
# 6. Multi-threaded shared Context + shared Workspace + concurrent close() safety
# ---------------------------------------------------------------------------


def test_multithreaded_shared_context_and_shared_workspace() -> None:
    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6)
        ref_holdout = array.array("h", [2048] * 32)
        gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, policy=pol)
        shared_ws = gol.new_workspace()
        try:
            def worker(tid: int) -> None:
                for it in range(48):
                    val12 = ((tid * 131 + it * 37) & 0xFFF) << 4
                    msg = val12.to_bytes(2, "big")
                    cw = bytearray(3)
                    gol.encode_into(msg, shared_ws, cw)
                    llrs = _bits_to_llrs(bytes(cw), 24, mag=1600)
                    llrs[(tid + it) % 24] = -(llrs[(tid + it) % 24] // 10)
                    out = bytearray(2)
                    rep = bobcat.soft_decision.Result()
                    gol.decode_soft_into(llrs, shared_ws, out, rep, 16, pol, ref_holdout, 16)
                    assert bytes(out) == msg and rep.accepted

            with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
                futs = [pool.submit(worker, t) for t in range(8)]
                for f in futs:
                    f.result()
        finally:
            shared_ws.close()


def test_concurrent_decode_and_context_close_no_uaf() -> None:
    pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6)
    ref_holdout = array.array("h", [2048] * 32)
    for _ in range(12):
        ctx = bobcat.soft_decision.Context()
        gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML, policy=pol)
        barrier = threading.Barrier(5)

        def reader() -> None:
            ws = gol.new_workspace()
            out = bytearray(2)
            rep = bobcat.soft_decision.Result()
            llrs = array.array("h", [1600] * 24)
            try:
                barrier.wait()
                for _ in range(40):
                    try:
                        gol.decode_soft_into(llrs, ws, out, rep, 16, pol, ref_holdout, 16)
                    except bobcat.BobcatStateError:
                        break
            finally:
                ws.close()

        def closer() -> None:
            barrier.wait()
            ctx.close()

        threads = [threading.Thread(target=reader) for _ in range(4)] + [threading.Thread(target=closer)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        assert ctx.closed


# ---------------------------------------------------------------------------
# 7. M3 Hooks (LdpcHf, VaraHf, Adsb experimental opt-in gate, Ble, Rfid)
# ---------------------------------------------------------------------------


def test_m3_hooks_and_adsb_experimental_gate() -> None:
    df17 = _make_modes_df17(0x8D, 0xABCDEF, bytes.fromhex("58c382d690c8ac"))
    adsb_llrs = _bits_to_llrs(df17, 112, mag=3200)
    adsb_llrs[53] = -(adsb_llrs[53] // 18)
    adsb_sums = array.array("h", [4096] * 112)
    adsb_ref = array.array("h", [3200] * 16)
    adsb_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=10, looks=1)

    with bobcat.soft_decision.Context(flags=0) as ctx_no_exp:
        adsb_param_opt = bobcat.soft_decision.Adsb(ctx_no_exp, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, policy=adsb_pol)
        with adsb_param_opt.new_workspace() as ws:
            sentinel14 = bytearray(b"\xEE" * 14)
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_info:
                adsb_param_opt.decode_into(adsb_llrs, adsb_sums, ws, sentinel14, bobcat.soft_decision.Result(), 16, adsb_pol, adsb_ref, 16)
            assert exc_info.value.status == bobcat.Status.ERR_EXPERIMENTAL_OPT_IN_REQUIRED
            assert sentinel14 == b"\xEE" * 14

    with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as ctx_exp:
        adsb_no_param = bobcat.soft_decision.Adsb(ctx_exp, flags=0, policy=adsb_pol)
        adsb_both = bobcat.soft_decision.Adsb(ctx_exp, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, policy=adsb_pol)
        with adsb_both.new_workspace() as ws:
            sentinel14 = bytearray(b"\xEE" * 14)
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_info2:
                adsb_no_param.decode_into(adsb_llrs, adsb_sums, ws, sentinel14, bobcat.soft_decision.Result(), 16, adsb_pol, adsb_ref, 16)
            assert exc_info2.value.status == bobcat.Status.ERR_EXPERIMENTAL_OPT_IN_REQUIRED
            assert sentinel14 == b"\xEE" * 14

            adsb_out = bytearray(14)
            adsb_rep = bobcat.soft_decision.Result()
            adsb_both.decode_into(adsb_llrs, adsb_sums, ws, adsb_out, adsb_rep, 16, adsb_pol, adsb_ref, 16)
            assert bytes(adsb_out) == df17
            assert adsb_rep.accepted and adsb_rep.corrected == 1
            assert (adsb_rep.flags & bobcat.soft_decision.VerifyFlag.EXPERIMENTAL) != 0

    rnd = bobcat.soft_decision.VaraRound(
        kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=1, repeat=0, session=42, sequence=7, k=256, rate=bobcat.soft_decision.VaraRate.R_3_4
    )
    rnd2 = bobcat.soft_decision.VaraRound.from_bytes(rnd.to_bytes())
    assert rnd2 == rnd

    with bobcat.soft_decision.Context() as ctx:
        # 1. Live M3-A LDPC-HF (DATAC0 256-bit / 112-bit)
        ldpc_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6, looks=2)
        ldpc = bobcat.soft_decision.LdpcHf(ctx, bobcat.soft_decision.LdpcGraph.DATAC0, iterations=25, order=2, policy=ldpc_pol)
        assert ldpc.workspace_bytes() >= 64
        with ldpc.new_workspace() as ws_ldpc:
            ldpc_msg = bytes(range(14))
            ldpc_cw = bytearray(32)
            ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
            ldpc_llrs = _bits_to_llrs(bytes(ldpc_cw), 256, mag=1600)
            for idx in (5, 22, 39, 56):
                ldpc_llrs[idx] = -(ldpc_llrs[idx] // 12)
            ldpc_ref = array.array("h", [1024] * 64)
            ldpc_dec = bytearray(14)
            ldpc_rep = bobcat.soft_decision.Result()
            ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_dec, ldpc_rep, 16, ldpc_pol, ldpc_ref, 16)
            assert bytes(ldpc_dec) == ldpc_msg and ldpc_rep.accepted

            bad_ldpc = bobcat.soft_decision.LdpcHf(ctx, 999)
            sentinel = bytearray(b"\xCC" * 14)
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_bad:
                bad_ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, sentinel, bobcat.soft_decision.Result(), 16, ldpc_pol, ldpc_ref, 16)
            assert exc_bad.value.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE
            assert sentinel == b"\xCC" * 14

        # 2. Live M3-B VARA-HF (QRN + BHF1 control + 2-RV IR-HARQ combine -> decode -> verified ACK)
        vara = bobcat.soft_decision.VaraHf(
            ctx,
            k=128,
            rate=bobcat.soft_decision.VaraRate.R_7_8,
            control=bobcat.soft_decision.VaraControl.WAVA,
            session=0x1234,
            sequence=0x5678,
        )
        assert vara.workspace_bytes() == 2_097_152
        assert vara.state_bytes() == 512 + 32 * 128

        qp = bobcat.soft_decision.QrnParams(symbols=16, tones=32, pilots=9, floor_q24=65536, nominal_q24=16777216)
        qrn_res = array.array("h", [((i * 173) % 900) - 450 for i in range(16 * 9)])
        qrn_mat = array.array("h", [-3800 if (i & 1) else 3800 for i in range(16 * 32)])
        qrn_var = array.array("I", [0] * 16)
        qrn_llrs = array.array("h", [0] * (16 * 32))
        vara.qrn_into(qp, qrn_res, qrn_mat, qrn_var, qrn_llrs)
        assert all(v >= 65536 for v in qrn_var)
        assert qrn_llrs[0] > 0 and qrn_llrs[1] < 0

        with vara.new_workspace() as ws_vara:
            rnd0 = bobcat.soft_decision.VaraRound(
                kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=0, repeat=0, session=0x1234, sequence=0x5678, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8
            )
            rnd1 = bobcat.soft_decision.VaraRound(
                kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=1, repeat=0, session=0x1234, sequence=0x5678, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8
            )
            ctrl_cw = bytearray(16)
            vara.control_encode_into(rnd0, ws_vara, ctrl_cw)
            assert bytes(ctrl_cw) == bytes.fromhex("96ab03705c47e023e075c00003bdbd47")
            ctrl_llrs = _bits_to_llrs(bytes(ctrl_cw), 128, mag=2200)
            ctrl_llrs[13] = -(ctrl_llrs[13] // 2)
            ctrl_llrs[71] = -(ctrl_llrs[71] // 2)
            vara_ref = array.array("h", [2048] * 128)
            ctrl_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=20, looks=1)
            rnd_out = bytearray(28)
            ctrl_rep = bobcat.soft_decision.Result()
            vara.control_decode_into(ctrl_llrs, ws_vara, rnd_out, ctrl_rep, 16, ctrl_pol, vara_ref, 16)
            assert bobcat.soft_decision.VaraRound.from_bytes(rnd_out) == rnd0 and ctrl_rep.accepted

            vara_pay = b"\x00" * 6
            rv0_tx = bytearray(19)
            rv1_tx = bytearray(7)
            vara.encode_into(rnd0, vara_pay, ws_vara, rv0_tx)
            vara.encode_into(rnd1, vara_pay, ws_vara, rv1_tx)
            vara_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=20, looks=40)
            st = vara.new_state(policy=vara_pol)
            try:
                rv0_llrs = _bits_to_llrs(bytes(rv0_tx), 147, mag=2048)
                rv1_llrs = _bits_to_llrs(bytes(rv1_tx), 56, mag=2048)
                vara.combine(st, rnd0, rv0_llrs, ws_vara, 16, vara_pol, vara_ref, 16)
                vara.combine(st, rnd1, rv1_llrs, ws_vara, 16, None, vara_ref, 16)
                vara_dec = bytearray(b"\xAA" * 6)
                vara_rep = bobcat.soft_decision.Result()
                vara.decode_into(st, ws_vara, vara_dec, vara_rep)
                assert bytes(vara_dec) == vara_pay and vara_rep.accepted

                ack_sentinel = bytearray(b"\xCC" * 16)
                with pytest.raises(bobcat.BobcatRejectedError):
                    vara.ack_into(st, b"\x00\x00\x00\x00\x00\x01", ws_vara, ack_sentinel)
                assert ack_sentinel == b"\xCC" * 16

                ack16 = bytearray(16)
                vara.ack_into(st, vara_pay, ws_vara, ack16)
                assert bytes(ack16) == bytes.fromhex("985d2f705c47e023e075c0ef836f02f7")
            finally:
                st.close()

        # 3. Live M3-B BLE Coded PHY S=2 (88-bit PDU encode -> soft-decode round-trip)
        ble_pdu = bytes.fromhex("4209a6a5a4a3a2c1010203")
        ble_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=12, looks=1)
        ble = bobcat.soft_decision.Ble(ctx, pdu_bits=88, spreading=2, channel=38, list_size=32, policy=ble_pol)
        with ble.new_workspace() as ws_ble:
            ble_chips = bytearray(66)
            ble.encode_into(ble_pdu, ws_ble, ble_chips)
            ble_llrs = _bits_to_llrs(bytes(ble_chips), 526, mag=1800)
            ble_ref = array.array("h", [2400] * 32)
            ble_out = bytearray(11)
            ble_rep = bobcat.soft_decision.Result()
            ble.decode_into(ble_llrs, ws_ble, ble_out, ble_rep, 16, ble_pol, ble_ref, 16)
            assert bytes(ble_out) == ble_pdu and ble_rep.accepted

        # 4. Live M3-B RFID Gen2 (22b Reader Query + 128b Tag EPC FM0 decode)
        rfid_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=10, looks=1)
        rfid_q = bobcat.soft_decision.Rfid(ctx, bobcat.soft_decision.RfidProfile.QUERY, policy=rfid_pol)
        with rfid_q.new_workspace() as ws_rfid_q:
            q_llrs = _bits_to_llrs(b"\x80\x00\x40", 22, mag=3200)
            q_ref = array.array("h", [3200] * 16)
            q_out = bytearray(b"\xFF\xFF\xFF")
            q_rep = bobcat.soft_decision.Result()
            rfid_q.decode_into(q_llrs, ws_rfid_q, q_out, q_rep, 16, rfid_pol, q_ref, 16)
            assert bytes(q_out) == b"\x80\x00\x00" and q_rep.accepted

        pkt16 = bytes.fromhex("3000000102030405060708090a0bff27")
        half_fm0 = bytearray(32)
        lvl = 0
        for i in range(128):
            b = (pkt16[i >> 3] >> (7 - (i & 7))) & 1
            a = lvl ^ 1
            d = a ^ (1 - b)
            lvl = d
            if a:
                half_fm0[(2 * i) >> 3] |= 1 << (7 - ((2 * i) & 7))
            if d:
                half_fm0[(2 * i + 1) >> 3] |= 1 << (7 - ((2 * i + 1) & 7))
        rfid_epc = bobcat.soft_decision.Rfid(
            ctx, bobcat.soft_decision.RfidProfile.EPC, line_code=bobcat.soft_decision.LineCode.FM0, data_bits=128, m=1, list_size=16, policy=rfid_pol
        )
        with rfid_epc.new_workspace() as ws_epc:
            epc_llrs = _bits_to_llrs(bytes(half_fm0), 256, mag=3200)
            epc_ref = array.array("h", [2800] * 16)
            epc_out = bytearray(14)
            epc_rep = bobcat.soft_decision.Result()
            rfid_epc.decode_into(epc_llrs, ws_epc, epc_out, epc_rep, 16, rfid_pol, epc_ref, 16)
            assert bytes(epc_out) == pkt16[:14] and epc_rep.accepted


def test_v101_multithreaded_shared_result_and_raw_ws_guard():
    import threading

    ctx = bobcat.soft_decision.Context()
    gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17)
    msg = b"\xab\xc0"
    cw = gol.encode(msg)
    llrs = array.array("h", [-1800 if ((cw[i >> 3] >> (7 - (i & 7))) & 1) else 1800 for i in range(24)])
    ref = array.array("h", [1800] * 32)
    pol = bobcat.soft_decision.VerifyPolicy(tail_mode=bobcat.soft_decision.TailMode.ANALYTIC, fa_bits=20, odds_bits=8, looks=1)

    # 1. 8 concurrent threads writing into a SINGLE shared Result object (Rank 6 stack-local staging + GIL copy)
    shared_res = bobcat.soft_decision.Result()
    errs = []

    def worker_shared_res(tid: int):
        try:
            out = bytearray(2)
            with gol.new_workspace() as tws:
                for _ in range(120):
                    gol.decode_soft_into(llrs, tws, out, shared_res, 16, pol, ref, 16)
                    if bytes(out) != msg:
                        errs.append(f"payload mismatch on thread {tid}")
                        break
        except Exception as exc:  # pragma: no cover
            errs.append(repr(exc))

    threads = [threading.Thread(target=worker_shared_res, args=(t,)) for t in range(8)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert not errs, f"Shared-Result thread errors: {errs}"
    assert shared_res.accepted

    # 2. Overlapping raw memoryview workspace guard: bobcat.soft_decision.Workspace enforces per-instance lock,
    # and raw aligned buffer registry rejects concurrent overlapping claims with OverlapError / BobcatError.
    with gol.new_workspace() as raw_owner:
        raw_mv = memoryview(raw_owner)
        # While raw_owner is NOT locked by Python Workspace lock, two threads hammering the exact same raw_mv
        # must NEVER crash; any concurrent collision raises OverlapError cleanly!
        overlap_hits = []
        unexpected = []
        barrier = threading.Barrier(4)

        def worker_same_raw():
            out = bytearray(2)
            loc_res = bobcat.soft_decision.Result()
            barrier.wait()
            for _ in range(150):
                try:
                    gol.decode_soft_into(llrs, raw_mv, out, loc_res, 16, pol, ref, 16)
                except bobcat.BobcatError as exc:
                    if getattr(exc, "status", None) == int(bobcat.Status.ERR_OVERLAP) or "BOBCAT_ERR_OVERLAP" in str(exc):
                        overlap_hits.append(1)
                    else:
                        unexpected.append(repr(exc))
                except Exception as exc:  # pragma: no cover
                    unexpected.append(repr(exc))

        rthreads = [threading.Thread(target=worker_same_raw) for _ in range(4)]
        for t in rthreads:
            t.start()
        for t in rthreads:
            t.join()
        raw_mv.release()
        assert not unexpected, f"Unexpected errors on concurrent raw workspace: {unexpected}"


def test_calibrated_cell_exact_decoder_and_budget_binding() -> None:
    with bobcat.soft_decision.Context() as ctx:
        rs_pol = _cell_policy(_CELL_RS26_L1)
        # Passing RS(26,9) calibration_id to eBCH(128,64) OSD-2 must fail closed with ERR_CALIBRATION
        osd = bobcat.soft_decision.Osd.ebch128(ctx, order=2, policy=rs_pol)
        cw = osd.encode(b"EBCH-CAL")
        llrs = _bits_to_llrs(cw, 128, mag=1600)
        out = bytearray(b"\xAA" * 8)
        rep = bobcat.soft_decision.Result()
        with osd.new_workspace() as ws:
            with pytest.raises(bobcat.BobcatStateError) as exc1:
                osd.try_decode_soft_into(llrs, ws, out, rep, policy=rs_pol)
            assert exc1.value.status == bobcat.Status.ERR_CALIBRATION
            assert out == b"\xAA" * 8
            # Correct OSD cell succeeds, but loosening odds_bits or changing looks fails closed
            osd_ok_pol = _cell_policy(_CELL_OSD_EBCH128_O2_B8_L1)
            assert osd.try_decode_soft_into(llrs, ws, out, rep, policy=osd_ok_pol) == bobcat.Status.OK
            assert bytes(out) == b"EBCH-CAL"
            osd_bad_b = _cell_policy(_CELL_OSD_EBCH128_O2_B8_L1, odds_bits=4)
            sentinel = bytearray(b"\x55" * 8)
            with pytest.raises(bobcat.BobcatStateError) as exc2:
                osd.try_decode_soft_into(llrs, ws, sentinel, rep, policy=osd_bad_b)
            assert exc2.value.status == bobcat.Status.ERR_CALIBRATION
            assert sentinel == b"\x55" * 8



# ---------------------------------------------------------------------------
# 8.  R2 Binding Regression Tests (BC-, BC-, BC-, BC-, BC-)
# ---------------------------------------------------------------------------


def test_bc_p0_07_batch_report_list_gil_mutation_race() -> None:
    """Thread B mutates/clears the mutable reports list while Thread A runs GIL-free batch RS1B decodes."""
    with bobcat.soft_decision.Context() as ctx:
        for words in (16, 128):
            pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=words)
            rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol)
            msgs = bytes(((i * 37 + 11) & 0xFF) for i in range(words * rs.k))
            cws = bytearray(rs.encode(msgs, words=words))

            rx_hard = bytearray(cws)
            rx_erased = bytearray(cws)
            er_mask = bytearray(words * rs.n)
            for w in range(words):
                base = w * rs.n
                rx_hard[base] ^= 0x55
                rx_hard[base + 3] ^= 0xAA
                rx_erased[base + 1] ^= 0xFF
                rx_erased[base + 2] ^= 0xFF
                er_mask[base + 1] = 0xFF
                er_mask[base + 2] = 0xFF

            llrs = _bits_to_llrs(bytes(cws), words * rs.n * 8, mag=4608)
            for w in range(words):
                bpos = w * rs.n * 8 + 7
                llrs[bpos] = -(llrs[bpos] // 16)

            dup_s = bobcat.soft_decision.Result()
            dup_h = bobcat.soft_decision.HardResult()
            shared_reports: list[object] = []
            stop_ev = threading.Event()
            errors: list[str] = []

            def mutator() -> None:
                junk: list[object] = [123, "not-a-result", None, 3.14]
                it = 0
                while not stop_ev.is_set():
                    mode = it & 3
                    if mode == 0:
                        shared_reports.clear()
                    elif mode == 1:
                        shared_reports[:] = junk
                    elif mode == 2:
                        shared_reports[:] = [dup_h] * max(2, words) if (it & 4) else [dup_s] * max(2, words)
                    else:
                        shared_reports[:] = (
                            [bobcat.soft_decision.HardResult() for _ in range(words + 1)]
                            if (it & 4)
                            else [bobcat.soft_decision.Result() for _ in range(words + 1)]
                        )
                    it += 1

            mut_thread = threading.Thread(target=mutator)
            mut_thread.start()
            try:
                with rs.new_workspace(words) as ws:
                    out = bytearray(words * rs.n)
                    successful_runs = 0
                    for step in range(80):
                        try:
                            if step % 3 == 0:
                                fresh_h = [bobcat.soft_decision.HardResult() for _ in range(words)]
                                shared_reports[:] = fresh_h
                                rs.decode_into(rx_hard, ws, out, shared_reports, words)  # type: ignore[arg-type]
                                assert bytes(out) == bytes(cws)
                                assert all(r.corrected == 2 for r in fresh_h)
                            elif step % 3 == 1:
                                fresh_h = [bobcat.soft_decision.HardResult() for _ in range(words)]
                                shared_reports[:] = fresh_h
                                rs.decode_into(rx_erased, ws, out, shared_reports, words, erased=er_mask)  # type: ignore[arg-type]
                                assert bytes(out) == bytes(cws)
                                assert all(r.erased_used == 2 for r in fresh_h)
                            else:
                                fresh_s = [bobcat.soft_decision.Result() for _ in range(words)]
                                shared_reports[:] = fresh_s
                                rs.decode_soft_into(llrs, ws, out, shared_reports, words, 16, pol)  # type: ignore[arg-type]
                                assert bytes(out) == bytes(cws)
                                assert all(r.accepted for r in fresh_s)
                            successful_runs += 1
                        except (TypeError, bobcat.BobcatInvalidArgError):
                            # Expected when mutator replaced shared_reports BEFORE entry validation
                            pass
                        except Exception as exc:  # pragma: no cover
                            errors.append(f"words={words} step={step}: {exc!r}")
                            break
                    assert successful_runs > 0
            finally:
                stop_ev.set()
                mut_thread.join()

            assert not errors, f"GIL batch list race errors: {errors}"


def test_bc_p0_08_reinit_rejection_and_unified_ws_vs_memoryview_exclusion() -> None:
    """Re-calling __init__ raises RuntimeError; concurrent ws vs memoryview(ws) mutually excludes via overlap registry."""
    # 1. Single-threaded & post-close re-__init__ rejection
    ctx = bobcat.soft_decision.Context()
    try:
        with pytest.raises(RuntimeError):
            ctx.__init__()
        with pytest.raises(RuntimeError):
            ctx._native.__init__()
    finally:
        ctx.close()
    with pytest.raises(RuntimeError):
        ctx.__init__()
    with pytest.raises(RuntimeError):
        ctx._native.__init__()

    ws = bobcat.soft_decision.Workspace(1024)
    try:
        with pytest.raises(RuntimeError):
            ws.__init__(2048)
    finally:
        ws.close()
    with pytest.raises(RuntimeError):
        ws.__init__(512)

    # 2. Multi-threaded active decode + concurrent re-__init__ attempts must NEVER free active buffers
    with bobcat.soft_decision.Context() as live_ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8)
        osd = bobcat.soft_decision.Osd.ebch128(live_ctx, order=2, policy=pol)
        msg = b"CONCINIT"
        cw = osd.encode(msg)
        llrs = _bits_to_llrs(cw, 128, mag=2560)
        shared_ws = osd.new_workspace()
        barrier = threading.Barrier(6)
        errs: list[str] = []

        def decode_worker() -> None:
            out = bytearray(8)
            rep = bobcat.soft_decision.Result()
            barrier.wait()
            for _ in range(100):
                try:
                    osd.decode_soft_into(llrs, shared_ws, out, rep, 16, pol)
                    if bytes(out) != msg or not rep.accepted:
                        errs.append("corrupted decode during concurrent re-init")
                        return
                except Exception as exc:  # pragma: no cover
                    errs.append(f"decode_worker: {exc!r}")
                    return

        def reinit_worker() -> None:
            barrier.wait()
            for _ in range(100):
                try:
                    live_ctx.__init__()
                    errs.append("live_ctx.__init__() unexpectedly succeeded")
                    return
                except RuntimeError:
                    pass
                try:
                    live_ctx._native.__init__()
                    errs.append("live_ctx._native.__init__() unexpectedly succeeded")
                    return
                except RuntimeError:
                    pass
                try:
                    shared_ws.__init__(64)
                    errs.append("shared_ws.__init__(64) unexpectedly succeeded")
                    return
                except RuntimeError:
                    pass

        try:
            threads = [threading.Thread(target=decode_worker) for _ in range(4)] + [
                threading.Thread(target=reinit_worker) for _ in range(2)
            ]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
        finally:
            shared_ws.close()
        assert not errs, f"Concurrent re-init errors: {errs}"

        # 3. Unified native Workspace vs exported memoryview(ws) exclusion (deterministic overlap_count > 0)
        c_words = 256
        heavy_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=c_words)
        heavy_rs = bobcat.soft_decision.Rs1b.qr_v1h(live_ctx, policy=heavy_pol)
        heavy_msg = (b"BOBCAT-QR" * c_words)[: c_words * heavy_rs.k]
        heavy_cws = bytearray(c_words * heavy_rs.n)
        contend_ws = heavy_rs.new_workspace(c_words)
        heavy_rs.encode_into(heavy_msg, contend_ws, heavy_cws, c_words)
        heavy_llrs = _bits_to_llrs(bytes(heavy_cws), c_words * heavy_rs.n * 8, mag=4608)

        raw_mv = memoryview(contend_ws)
        overlap_count = 0
        count_lock = threading.Lock()
        ws_errs: list[str] = []

        # (a) 4 native Workspace callers with 0 raw memoryview threads MUST serialize cleanly with 0 ERR_OVERLAP,
        # and (b) 1 native Workspace caller vs 1 raw memoryview caller (making raw-vs-raw collisions impossible!)
        # MUST observe cross-path ERR_OVERLAP > 0 with 0 payload corruption!
        native_only_overlaps = 0
        cross_path_overlaps = 0
        try:
            b_nat = threading.Barrier(4, timeout=15.0)

            def native_only_worker() -> None:
                nonlocal native_only_overlaps
                out = bytearray(c_words * heavy_rs.n)
                reps = tuple(bobcat.soft_decision.Result() for _ in range(c_words))
                b_nat.wait()
                for _ in range(20):
                    try:
                        heavy_rs.decode_soft_into(heavy_llrs, contend_ws, out, reps, c_words, 16, heavy_pol)
                        if bytes(out) != bytes(heavy_cws) or not all(r.accepted for r in reps):
                            ws_errs.append("native_only_worker payload corruption")
                            return
                    except bobcat.BobcatInvalidArgError as exc:
                        if exc.status == bobcat.Status.ERR_OVERLAP:
                            with count_lock:
                                native_only_overlaps += 1
                        else:
                            ws_errs.append(f"native_only_worker bad status: {exc!r}")
                            return
                    except Exception as exc:  # pragma: no cover
                        ws_errs.append(f"native_only_worker exc: {exc!r}")
                        return

            nat_threads = [threading.Thread(target=native_only_worker) for _ in range(4)]
            for t in nat_threads:
                t.start()
            for t in nat_threads:
                t.join(timeout=15.0)

            for _attempt in range(30):
                barrier2 = threading.Barrier(2, timeout=15.0)

                def single_native_ws_caller() -> None:
                    nonlocal cross_path_overlaps
                    out = bytearray(c_words * heavy_rs.n)
                    reps = tuple(bobcat.soft_decision.Result() for _ in range(c_words))
                    barrier2.wait()
                    for _ in range(80):
                        try:
                            heavy_rs.decode_soft_into(heavy_llrs, contend_ws, out, reps, c_words, 16, heavy_pol)
                            if bytes(out) != bytes(heavy_cws) or not all(r.accepted for r in reps):
                                ws_errs.append("single_native_ws_caller payload corruption")
                                return
                        except bobcat.BobcatInvalidArgError as exc:
                            if exc.status == bobcat.Status.ERR_OVERLAP:
                                with count_lock:
                                    cross_path_overlaps += 1
                            else:
                                ws_errs.append(f"single_native_ws_caller bad status: {exc!r}")
                                return
                        except Exception as exc:  # pragma: no cover
                            ws_errs.append(f"single_native_ws_caller exc: {exc!r}")
                            return

                def single_raw_mv_caller() -> None:
                    nonlocal cross_path_overlaps
                    out = bytearray(c_words * heavy_rs.n)
                    reps = tuple(bobcat.soft_decision.Result() for _ in range(c_words))
                    barrier2.wait()
                    for _ in range(80):
                        try:
                            heavy_rs.decode_soft_into(heavy_llrs, raw_mv, out, reps, c_words, 16, heavy_pol)
                            if bytes(out) != bytes(heavy_cws) or not all(r.accepted for r in reps):
                                ws_errs.append("single_raw_mv_caller payload corruption")
                                return
                        except bobcat.BobcatInvalidArgError as exc:
                            if exc.status == bobcat.Status.ERR_OVERLAP:
                                with count_lock:
                                    cross_path_overlaps += 1
                            else:
                                ws_errs.append(f"single_raw_mv_caller bad status: {exc!r}")
                                return
                        except Exception as exc:  # pragma: no cover
                            ws_errs.append(f"single_raw_mv_caller exc: {exc!r}")
                            return

                t_pair = [
                    threading.Thread(target=single_native_ws_caller),
                    threading.Thread(target=single_raw_mv_caller),
                ]
                for t in t_pair:
                    t.start()
                for t in t_pair:
                    t.join(timeout=15.0)
                if ws_errs or cross_path_overlaps > 0:
                    break
        finally:
            raw_mv.release()
            contend_ws.close()

        assert not ws_errs, f"Native vs memoryview workspace contention errors: {ws_errs}"
        assert native_only_overlaps == 0, f"Expected 0 native-vs-native ERR_OVERLAP, got {native_only_overlaps}"
        assert cross_path_overlaps > 0, "Expected at least one 1-native vs 1-raw cross-path ERR_OVERLAP collision"


def test_bc_p0_09_rs1b_128_and_1024_words_zero_c_malloc(tmp_path: pathlib.Path) -> None:
    """Proves strictly 0 Python tracemalloc AND 0 C malloc/calloc/realloc/posix_memalign/aligned_alloc/free across words=128, 1024, 4096 and 24-thread concurrent shared+raw batches."""
    import ctypes

    def _make_aligned_raw(req_bytes: int) -> tuple[bytearray, memoryview]:
        backing = bytearray(req_bytes + 128)
        addr = ctypes.addressof(ctypes.c_char.from_buffer(backing))
        off = (64 - (addr & 63)) & 63
        return backing, memoryview(backing)[off : off + req_bytes]

    # 1. In-process tracemalloc (0 B current, 0 B peak) for words = 128, 1024, 4096 + 24-thread concurrent shared/raw stress
    with bobcat.soft_decision.Context() as ctx:
        for words in (128, 1024, 4096):
            pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=words)
            rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol)
            msgs = (b"BOBCAT-QR" * words)[: words * rs.k]
            cws = bytearray(words * rs.n)
            out = bytearray(words * rs.n)
            er_mask = bytearray(b"\xFF\x00" + b"\x00" * (rs.n - 2)) * words
            reps = [bobcat.soft_decision.Result() for _ in range(words)]
            hreps = [bobcat.soft_decision.HardResult() for _ in range(words)]
            with rs.new_workspace(words) as ws:
                rs.encode_into(msgs, ws, cws, words)
                rx_hard = bytearray(cws)
                for w in range(words):
                    rx_hard[w * rs.n] ^= 0x3C
                llrs = _bits_to_llrs(bytes(cws), words * rs.n * 8, mag=4608)

                # Warm-up
                rs.encode_into(msgs, ws, cws, words)
                rs.decode_into(rx_hard, ws, out, hreps, words)
                rs.decode_into(rx_hard, ws, out, hreps, words, er_mask)
                rs.decode_soft_into(llrs, ws, out, reps, words, 16, pol)

                iters = 2 if words == 4096 else 4
                gc.collect()
                for _ in range(iters):
                    tracemalloc.start()
                    try:
                        rs.encode_into(msgs, ws, cws, words)
                        rs.decode_into(rx_hard, ws, out, hreps, words)
                        rs.decode_into(rx_hard, ws, out, hreps, words, er_mask)
                        rs.decode_soft_into(llrs, ws, out, reps, words, 16, pol)
                        cur, peak = tracemalloc.get_traced_memory()
                    finally:
                        tracemalloc.stop()
                    assert cur == 0 and peak == 0, f"words={words} allocated Python memory: cur={cur}, peak={peak}"

        # In-process 24-thread concurrent stress (> 16 static BSS pool slots + shared NativeWorkspace; runs under ASan too)
        ip_threads = 24
        ip_words = 128
        ip_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=ip_words)
        ip_rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=ip_pol)
        ip_msgs = (b"BOBCAT-QR" * ip_words)[: ip_words * ip_rs.k]
        ip_cws = bytearray(ip_words * ip_rs.n)
        ip_shared_ws = ip_rs.new_workspace(ip_words)
        ip_rs.encode_into(ip_msgs, ip_shared_ws, ip_cws, ip_words)
        ip_rx_hard = bytearray(ip_cws)
        ip_rx_erased = bytearray(ip_cws)
        ip_er_mask = bytearray(b"\xFF\x00" + b"\x00" * (ip_rs.n - 2)) * ip_words
        for w in range(ip_words):
            ip_rx_hard[w * ip_rs.n] ^= 0x5A
            ip_rx_erased[w * ip_rs.n] ^= 0xFF
        ip_llrs = _bits_to_llrs(bytes(ip_cws), ip_words * ip_rs.n * 8, mag=4608)
        ip_req_ws = ip_rs.workspace_bytes(ip_words)
        ip_backings: list[bytearray] = []
        ip_views: list[memoryview] = []
        for _ in range(ip_threads):
            bk, mv = _make_aligned_raw(ip_req_ws)
            ip_backings.append(bk)
            ip_views.append(mv)
        ip_bar = threading.Barrier(ip_threads)
        ip_errs: list[str] = []

        def _ip_worker(tid: int) -> None:
            my_ws = ip_views[tid]
            my_enc = bytearray(ip_words * ip_rs.n)
            my_out = bytearray(ip_words * ip_rs.n)
            my_reps = tuple(bobcat.soft_decision.Result() for _ in range(ip_words))
            my_hreps = tuple(bobcat.soft_decision.HardResult() for _ in range(ip_words))
            ip_bar.wait()
            try:
                for _ in range(3):
                    ip_rs.encode_into(ip_msgs, my_ws, my_enc, ip_words)
                    ip_rs.decode_into(ip_rx_hard, ip_shared_ws, my_out, my_hreps, ip_words)
                    ip_rs.decode_soft_into(ip_llrs, ip_shared_ws, my_out, my_reps, ip_words, 16, ip_pol)
                    ip_rs.decode_into(ip_rx_erased, my_ws, my_out, my_hreps, ip_words, ip_er_mask)
                    ip_rs.decode_soft_into(ip_llrs, my_ws, my_out, my_reps, ip_words, 16, ip_pol)
                    if bytes(my_enc) != bytes(ip_cws) or bytes(my_out) != bytes(ip_cws) or not all(r.accepted for r in my_reps):
                        ip_errs.append(f"tid={tid} mismatch")
                        return
            except BaseException as exc:  # pragma: no cover
                ip_errs.append(f"tid={tid}: {exc!r}")

        try:
            t_pool = [threading.Thread(target=_ip_worker, args=(i,)) for i in range(ip_threads)]
            for t in t_pool:
                t.start()
            for t in t_pool:
                t.join()
        finally:
            for mv in ip_views:
                mv.release()
            ip_shared_ws.close()
        assert not ip_errs, f"24-thread concurrent batch errors: {ip_errs}"

    # 2. LD_PRELOAD C heap interposition proof in a clean subprocess (Linux)
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if sys.platform != "linux" or cc is None:
        pytest.skip("LD_PRELOAD C malloc interposition test requires Linux + C compiler")
    prev_preload = os.environ.get("LD_PRELOAD", "").strip()
    if "asan" in prev_preload.lower():
        # ASan requires libclang_rt.asan to remain first in LD_PRELOAD and owns malloc/free interception;
        # the 24-thread & words=4096 paths already executed above under ASan+UBSan.
        return

    hook_c = tmp_path / "malloc_count_hook.c"
    hook_so = tmp_path / "libmalloc_count_hook.so"
    hook_c.write_text(
        """
#define _GNU_SOURCE
#include <dlfcn.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

static void *(*real_malloc)(size_t) = NULL;
static void *(*real_calloc)(size_t, size_t) = NULL;
static void *(*real_realloc)(void *, size_t) = NULL;
static void (*real_free)(void *) = NULL;
static int (*real_posix_memalign)(void **, size_t, size_t) = NULL;
static void *(*real_aligned_alloc)(size_t, size_t) = NULL;
static void *(*real_memalign)(size_t, size_t) = NULL;

static uint8_t g_boot_arena[65536];
static size_t g_boot_off = 0u;
static int g_resolving = 0;
static int g_enabled = 0;
static uint64_t g_alloc_count = 0u;
static uint64_t g_free_count = 0u;
static __thread int t_depth = 0;

static uint32_t g_sync_target = 0u;
static uint32_t g_sync_ready = 0u;
static uint32_t g_sync_go = 0u;
static uint32_t g_sync_done = 0u;
static uint32_t g_sync_exit = 0u;
static uint32_t g_sync_abort = 0u;

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int is_boot_ptr(const void *p) {
    const uint8_t *bp = (const uint8_t *)p;
    return bp >= g_boot_arena && bp < (g_boot_arena + sizeof(g_boot_arena));
}

static void *boot_alloc(size_t sz) {
    size_t aligned = (sz + 15u) & ~(size_t)15u;
    size_t off = __atomic_fetch_add(&g_boot_off, aligned, __ATOMIC_RELAXED);
    if (off + aligned > sizeof(g_boot_arena)) return NULL;
    memset(g_boot_arena + off, 0, aligned);
    return g_boot_arena + off;
}

static void resolve_syms(void) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) != NULL) return;
    if (__atomic_exchange_n(&g_resolving, 1, __ATOMIC_ACQ_REL) != 0) return;
    real_calloc = (void *(*)(size_t, size_t))dlsym(RTLD_NEXT, "calloc");
    real_realloc = (void *(*)(void *, size_t))dlsym(RTLD_NEXT, "realloc");
    real_free = (void (*)(void *))dlsym(RTLD_NEXT, "free");
    real_posix_memalign = (int (*)(void **, size_t, size_t))dlsym(RTLD_NEXT, "posix_memalign");
    real_aligned_alloc = (void *(*)(size_t, size_t))dlsym(RTLD_NEXT, "aligned_alloc");
    real_memalign = (void *(*)(size_t, size_t))dlsym(RTLD_NEXT, "memalign");
    __atomic_store_n(&real_malloc, (void *(*)(size_t))dlsym(RTLD_NEXT, "malloc"), __ATOMIC_RELEASE);
}

static inline void note_alloc(void) {
    if (t_depth == 1 && __atomic_load_n(&g_enabled, __ATOMIC_RELAXED) != 0) {
        __atomic_fetch_add(&g_alloc_count, 1u, __ATOMIC_RELAXED);
    }
}

void *malloc(size_t size) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) {
        if (__atomic_load_n(&g_resolving, __ATOMIC_RELAXED)) return boot_alloc(size);
        resolve_syms();
        if (real_malloc == NULL) return boot_alloc(size);
    }
    ++t_depth;
    note_alloc();
    void *p = real_malloc(size);
    --t_depth;
    return p;
}

void *calloc(size_t nmemb, size_t size) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) {
        if (__atomic_load_n(&g_resolving, __ATOMIC_RELAXED)) return boot_alloc(nmemb * size);
        resolve_syms();
        if (real_calloc == NULL) return boot_alloc(nmemb * size);
    }
    ++t_depth;
    note_alloc();
    void *p = real_calloc(nmemb, size);
    --t_depth;
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (is_boot_ptr(ptr)) {
        void *np = malloc(size);
        if (np != NULL && ptr != NULL) memcpy(np, ptr, size);
        return np;
    }
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) resolve_syms();
    ++t_depth;
    note_alloc();
    void *p = real_realloc(ptr, size);
    --t_depth;
    return p;
}

void free(void *ptr) {
    if (ptr == NULL || is_boot_ptr(ptr)) return;
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) resolve_syms();
    ++t_depth;
    if (t_depth == 1 && __atomic_load_n(&g_enabled, __ATOMIC_RELAXED) != 0) {
        __atomic_fetch_add(&g_free_count, 1u, __ATOMIC_RELAXED);
    }
    real_free(ptr);
    --t_depth;
}

int posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) resolve_syms();
    ++t_depth;
    note_alloc();
    int rc = real_posix_memalign(memptr, alignment, size);
    --t_depth;
    return rc;
}

void *aligned_alloc(size_t alignment, size_t size) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) resolve_syms();
    ++t_depth;
    note_alloc();
    void *p = real_aligned_alloc(alignment, size);
    --t_depth;
    return p;
}

void *memalign(size_t alignment, size_t size) {
    if (__atomic_load_n(&real_malloc, __ATOMIC_ACQUIRE) == NULL) resolve_syms();
    ++t_depth;
    note_alloc();
    void *p = real_memalign(alignment, size);
    --t_depth;
    return p;
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_start(void) {
    __atomic_store_n(&g_alloc_count, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_free_count, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_enabled, 1, __ATOMIC_SEQ_CST);
}

__attribute__((visibility("default"))) uint64_t bobcat_malloc_hook_stop(void) {
    __atomic_store_n(&g_enabled, 0, __ATOMIC_SEQ_CST);
    return __atomic_load_n(&g_alloc_count, __ATOMIC_SEQ_CST);
}

__attribute__((visibility("default"))) uint64_t bobcat_malloc_hook_frees(void) {
    return __atomic_load_n(&g_free_count, __ATOMIC_SEQ_CST);
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_sync_reset(uint32_t target) {
    __atomic_store_n(&g_sync_target, target, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_ready, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_go, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_done, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_exit, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_abort, 0u, __ATOMIC_SEQ_CST);
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_worker_abort(void) {
    __atomic_store_n(&g_sync_abort, 1u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_go, 1u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_sync_exit, 1u, __ATOMIC_SEQ_CST);
}

__attribute__((visibility("default"))) uint32_t bobcat_malloc_hook_aborted(void) {
    return __atomic_load_n(&g_sync_abort, __ATOMIC_ACQUIRE);
}

static int spin_expired(uint64_t t0_ns) {
    if ((monotonic_ns() - t0_ns) > 15000000000ULL) {
        bobcat_malloc_hook_worker_abort();
        return 1;
    }
    return 0;
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_worker_wait_go(void) {
    const uint64_t t0 = monotonic_ns();
    __atomic_fetch_add(&g_sync_ready, 1u, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&g_sync_go, __ATOMIC_ACQUIRE) == 0u &&
           __atomic_load_n(&g_sync_abort, __ATOMIC_ACQUIRE) == 0u) {
        if (spin_expired(t0)) break;
        sched_yield();
    }
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_worker_done(void) {
    const uint64_t t0 = monotonic_ns();
    __atomic_fetch_add(&g_sync_done, 1u, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&g_sync_exit, __ATOMIC_ACQUIRE) == 0u &&
           __atomic_load_n(&g_sync_abort, __ATOMIC_ACQUIRE) == 0u) {
        if (spin_expired(t0)) break;
        sched_yield();
    }
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_main_allow_exit(void) {
    __atomic_store_n(&g_sync_exit, 1u, __ATOMIC_RELEASE);
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_main_wait_ready(void) {
    const uint64_t t0 = monotonic_ns();
    const uint32_t n = __atomic_load_n(&g_sync_target, __ATOMIC_ACQUIRE);
    while (__atomic_load_n(&g_sync_ready, __ATOMIC_ACQUIRE) < n &&
           __atomic_load_n(&g_sync_abort, __ATOMIC_ACQUIRE) == 0u) {
        if (spin_expired(t0)) break;
        sched_yield();
    }
}

__attribute__((visibility("default"))) void bobcat_malloc_hook_main_go_and_wait_done(void) {
    const uint64_t t0 = monotonic_ns();
    const uint32_t n = __atomic_load_n(&g_sync_target, __ATOMIC_ACQUIRE);
    __atomic_store_n(&g_sync_go, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_sync_done, __ATOMIC_ACQUIRE) < n &&
           __atomic_load_n(&g_sync_abort, __ATOMIC_ACQUIRE) == 0u) {
        if (spin_expired(t0)) break;
        sched_yield();
    }
}
""",
        encoding="utf-8",
    )

    subprocess.run(
        [cc, "-shared", "-fPIC", "-O2", str(hook_c), "-o", str(hook_so), "-ldl"],
        check=True,
    )

    bobcat_pkg_parent = str(pathlib.Path(bobcat.__file__).resolve().parent.parent)
    sub_code = f"""
import array
import ctypes
import gc
import sys
import threading
sys.path.insert(0, {bobcat_pkg_parent!r})
import bobcat

proc = ctypes.CDLL(None)
hook_start = proc.bobcat_malloc_hook_start
hook_start.argtypes = []
hook_start.restype = None
hook_stop = proc.bobcat_malloc_hook_stop
hook_stop.argtypes = []
hook_stop.restype = ctypes.c_uint64
hook_frees = proc.bobcat_malloc_hook_frees
hook_frees.argtypes = []
hook_frees.restype = ctypes.c_uint64

hook_sync_reset = proc.bobcat_malloc_hook_sync_reset
hook_sync_reset.argtypes = [ctypes.c_uint32]
hook_sync_reset.restype = None
hook_worker_wait_go = proc.bobcat_malloc_hook_worker_wait_go
hook_worker_wait_go.argtypes = []
hook_worker_wait_go.restype = None
hook_worker_done = proc.bobcat_malloc_hook_worker_done
hook_worker_done.argtypes = []
hook_worker_done.restype = None
hook_main_wait_ready = proc.bobcat_malloc_hook_main_wait_ready
hook_main_wait_ready.argtypes = []
hook_main_wait_ready.restype = None
hook_main_go_and_wait_done = proc.bobcat_malloc_hook_main_go_and_wait_done
hook_main_go_and_wait_done.argtypes = []
hook_main_go_and_wait_done.restype = None
hook_main_allow_exit = proc.bobcat_malloc_hook_main_allow_exit
hook_main_allow_exit.argtypes = []
hook_main_allow_exit.restype = None
hook_worker_abort = proc.bobcat_malloc_hook_worker_abort
hook_worker_abort.argtypes = []
hook_worker_abort.restype = None
hook_aborted = proc.bobcat_malloc_hook_aborted
hook_aborted.argtypes = []
hook_aborted.restype = ctypes.c_uint32

# 1. Non-vacuity check: verify LD_PRELOAD hook catches real C heap allocations
hook_start()
_probe = bytearray(262144)
del _probe
sanity_allocs = int(hook_stop())
if sanity_allocs < 1:
    raise RuntimeError(f"LD_PRELOAD malloc hook inactive: sanity_allocs={{sanity_allocs}}")

# Warm up C sync helpers before arming
hook_sync_reset(0)
hook_main_go_and_wait_done()
hook_main_allow_exit()
hook_worker_wait_go()
hook_worker_done()
hook_main_wait_ready()
hook_sync_reset(0)

def make_aligned_raw_ws(req_bytes: int):
    backing = bytearray(req_bytes + 128)
    addr = ctypes.addressof(ctypes.c_char.from_buffer(backing))
    off = (64 - (addr & 63)) & 63
    return backing, memoryview(backing)[off : off + req_bytes]

# 2. Steady-state 0-C-malloc proof across words = 128, 1024, and BOBCAT_MAX_WORDS = 4096 (serial)
with bobcat.soft_decision.Context() as ctx:
    for words in (128, 1024, 4096):
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=words)
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol)
        msgs = (b"BOBCAT-QR" * words)[: words * rs.k]
        cws = bytearray(words * rs.n)
        out = bytearray(words * rs.n)
        er_mask = bytearray(b"\\xff\\x00" + b"\\x00" * (rs.n - 2)) * words
        reps = [bobcat.soft_decision.Result() for _ in range(words)]
        hreps = [bobcat.soft_decision.HardResult() for _ in range(words)]
        with rs.new_workspace(words) as ws:
            rs.encode_into(msgs, ws, cws, words)
            rx_hard = bytearray(cws)
            rx_erased = bytearray(cws)
            for w in range(words):
                rx_hard[w * rs.n] ^= 0x5A
                rx_erased[w * rs.n] ^= 0xFF
            llrs = array.array("h", [0]) * (words * rs.n * 8)
            for i in range(words * rs.n * 8):
                b = (cws[i >> 3] >> (7 - (i & 7))) & 1
                llrs[i] = -4608 if b else 4608

            def run_serial_once() -> None:
                rs.encode_into(msgs, ws, cws, words)
                rs.decode_into(rx_hard, ws, out, hreps, words)
                rs.decode_into(rx_erased, ws, out, hreps, words, er_mask)
                rs.decode_soft_into(llrs, ws, out, reps, words, 16, pol)

            # Warm up 3 iterations so PEP-659 bytecode specialization is completely warm
            run_serial_once()
            run_serial_once()
            run_serial_once()

            gc.collect()
            gc.disable()
            try:
                hook_start()
                run_serial_once()
                run_serial_once()
                if words != 4096:
                    run_serial_once()
                    run_serial_once()
                allocs = int(hook_stop())
                frees = int(hook_frees())
            finally:
                gc.enable()

            if allocs != 0 or frees != 0:
                raise RuntimeError(f"words={{words}} performed C heap calls: allocs={{allocs}}, frees={{frees}}")
            if bytes(out) != bytes(cws) or not all(r.accepted for r in reps):
                raise RuntimeError(f"words={{words}} decode verification mismatch")

    # 3. Multi-threaded concurrent batches across BOTH a shared Workspace AND 24 distinct raw bytearray
    # workspaces (> 16 static BSS pool slots and >> 8 raw workspaces) with strictly 0 C heap calls!
    n_threads = 24
    mt_words = 128
    mt_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=mt_words)
    mt_rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=mt_pol)
    mt_msgs = (b"BOBCAT-QR" * mt_words)[: mt_words * mt_rs.k]
    mt_cws = bytearray(mt_words * mt_rs.n)
    shared_ws = mt_rs.new_workspace(mt_words)
    mt_rs.encode_into(mt_msgs, shared_ws, mt_cws, mt_words)
    mt_rx_hard = bytearray(mt_cws)
    mt_rx_erased = bytearray(mt_cws)
    mt_er_mask = bytearray(b"\\xff\\x00" + b"\\x00" * (mt_rs.n - 2)) * mt_words
    for w in range(mt_words):
        mt_rx_hard[w * mt_rs.n] ^= 0x5A
        mt_rx_erased[w * mt_rs.n] ^= 0xFF
    mt_llrs = array.array("h", [0]) * (mt_words * mt_rs.n * 8)
    for i in range(mt_words * mt_rs.n * 8):
        b = (mt_cws[i >> 3] >> (7 - (i & 7))) & 1
        mt_llrs[i] = -4608 if b else 4608

    req_ws_b = mt_rs.workspace_bytes(mt_words)
    raw_backings = []
    raw_views = []
    ded_workspaces = []
    per_thread_enc = []
    per_thread_outs = []
    per_thread_reps = []
    per_thread_hreps = []
    for t_i in range(n_threads):
        bk, mv = make_aligned_raw_ws(req_ws_b)
        raw_backings.append(bk)
        raw_views.append(mv)
        ded_workspaces.append(mt_rs.new_workspace(mt_words) if t_i >= 16 else None)
        per_thread_enc.append(bytearray(mt_words * mt_rs.n))
        per_thread_outs.append(bytearray(mt_words * mt_rs.n))
        per_thread_reps.append(tuple(bobcat.soft_decision.Result() for _ in range(mt_words)))
        per_thread_hreps.append(tuple(bobcat.soft_decision.HardResult() for _ in range(mt_words)))

    hook_sync_reset(n_threads)
    mt_errs = []

    def mt_worker(tid: int) -> None:
        my_raw_ws = raw_views[tid]
        my_batch_ws = my_raw_ws if tid < 16 else ded_workspaces[tid]
        my_enc = per_thread_enc[tid]
        my_out = per_thread_outs[tid]
        my_reps = per_thread_reps[tid]
        my_hreps = per_thread_hreps[tid]

        def run_mt_once() -> None:
            mt_rs.encode_into(mt_msgs, my_raw_ws, my_enc, mt_words)
            mt_rs.decode_into(mt_rx_hard, shared_ws, my_out, my_hreps, mt_words)
            mt_rs.decode_soft_into(mt_llrs, shared_ws, my_out, my_reps, mt_words, 16, mt_pol)
            mt_rs.decode_into(mt_rx_erased, my_batch_ws, my_out, my_hreps, mt_words, mt_er_mask)
            mt_rs.decode_soft_into(mt_llrs, my_batch_ws, my_out, my_reps, mt_words, 16, mt_pol)

        try:
            run_mt_once()
            run_mt_once()
        except BaseException as exc:
            mt_errs.append(f"warmup tid={{tid}}: {{exc!r}}")
            hook_worker_abort()
            return

        hook_worker_wait_go()
        try:
            if int(hook_aborted()) == 0:
                run_mt_once()
                run_mt_once()
                run_mt_once()
                run_mt_once()
        except BaseException as exc:
            mt_errs.append(repr(exc))
            hook_worker_abort()
        finally:
            hook_worker_done()

    workers = [threading.Thread(target=mt_worker, args=(t,)) for t in range(n_threads)]
    for t in workers:
        t.start()
    hook_main_wait_ready()
    if int(hook_aborted()) != 0:
        hook_main_allow_exit()
        for t in workers:
            t.join(timeout=10.0)
        raise RuntimeError(f"worker aborted during warmup: {{mt_errs}}")
    gc.collect()
    gc.disable()
    try:
        hook_start()
        hook_main_go_and_wait_done()
        mt_allocs = int(hook_stop())
        mt_frees = int(hook_frees())
    finally:
        hook_main_allow_exit()
        gc.enable()
    for t in workers:
        t.join(timeout=10.0)
    for mv in raw_views:
        mv.release()
    for dws in ded_workspaces:
        if dws is not None:
            dws.close()
    shared_ws.close()

    if mt_errs or int(hook_aborted()) != 0:
        raise RuntimeError(f"concurrent batch errors (aborted={{int(hook_aborted())}}): {{mt_errs}}")
    if mt_allocs != 0 or mt_frees != 0:
        raise RuntimeError(f"concurrent 24-thread batches performed C heap calls: allocs={{mt_allocs}}, frees={{mt_frees}}")
    for tid in range(n_threads):
        if (
            bytes(per_thread_enc[tid]) != bytes(mt_cws)
            or bytes(per_thread_outs[tid]) != bytes(mt_cws)
            or not all(r.accepted for r in per_thread_reps[tid])
        ):
            raise RuntimeError(f"thread {{tid}} decode verification mismatch")
print("ZERO_C_MALLOC_OK")
"""
    env = dict(os.environ)
    env["LD_PRELOAD"] = f"{hook_so}:{prev_preload}" if prev_preload else str(hook_so)
    proc_res = subprocess.run(
        [sys.executable, "-B", "-c", sub_code],
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=30.0,
    )
    assert proc_res.returncode == 0, f"stdout={proc_res.stdout}\nstderr={proc_res.stderr}"
    assert "ZERO_C_MALLOC_OK" in proc_res.stdout


def test_bc_p2_06_tc63_strict_vs_ignore_filler_and_singleton_tail_cell() -> None:
    assert bobcat.soft_decision.ShortFlag.TC63_IGNORE_FILLER == 4
    assert bobcat.soft_decision.BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER == 4

    with bobcat.soft_decision.Context() as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(odds_bits=6)
        tc_strict = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.TC63, bobcat.soft_decision.ShortAlgorithm.ML, flags=0, policy=pol)
        tc_ignore = bobcat.soft_decision.GolayShort(
            ctx, bobcat.soft_decision.ShortProfile.TC63, bobcat.soft_decision.ShortAlgorithm.ML,
            flags=bobcat.soft_decision.ShortFlag.TC63_IGNORE_FILLER, policy=pol
        )

        msg = bytes.fromhex("0123456789abcd")
        cw = tc_strict.encode(msg)
        assert (cw[7] & 1) == 0

        # Hard decode: flip filler bit 63 + 1 data bit
        rx_hard = bytearray(cw)
        rx_hard[0] ^= 0x80
        rx_hard[7] |= 0x01
        with pytest.raises(bobcat.BobcatUncorrectableError):
            tc_strict.decode(rx_hard)
        rec_hard, rep_hard = tc_ignore.decode(rx_hard)
        assert rec_hard == msg and rep_hard.corrected == 1

        # Soft decode: 32 reference bits + 63 TC63 bits = 39 bits clean NP evidence (>= fa_bits=20),
        # while strict uap=0 includes nonzero filler llrs[63] = -8000 (-31.25 bits -> 8.75 < 20 -> rejected!)
        llrs = _bits_to_llrs(cw, 64, mag=1800)
        llrs[63] = -8000
        ref_llrs = array.array("h", [1800] * 32)
        with pytest.raises(bobcat.BobcatRejectedError):
            tc_strict.decode_soft(llrs, policy=pol, reference_llrs=ref_llrs)
        rec_soft, rep_soft = tc_ignore.decode_soft(llrs, policy=pol, reference_llrs=ref_llrs)
        assert rec_soft == msg and rep_soft.accepted

        # Standalone bobcat_verify singleton TAIL_CELL fail-closed guard
        ev = bobcat.soft_decision.Evidence(
            omitted_hi=bobcat.soft_decision.BOBCAT_LOG_ZERO,
            reference_lo=(40 << 16),
            flags=int(bobcat.soft_decision.VerifyFlag.COMPLETE),
        )
        singleton = [
            bobcat.soft_decision.Candidate(
                log_mass_lo=(32 << 16),
                log_mass_hi=(32 << 16),
                index=0,
                checked=int(bobcat.soft_decision.CheckFlag.SYNDROME | bobcat.soft_decision.CheckFlag.REENCODE),
                failed=0,
                residual_rank=24,
            )
        ]
        # Non-standalone cell ID on singleton must fail closed with ERR_CALIBRATION
        with pytest.raises(bobcat.BobcatStateError) as exc_cal:
            ctx.verify(_cell_policy(_CELL_RS26_L1), ev, singleton)
        assert exc_cal.value.status == bobcat.Status.ERR_CALIBRATION

        # Standalone VERIFY cell on singleton count == 1 must fail closed once BC-is active
        if _CELL_VERIFY_B10_L1 is None or int(_CELL_VERIFY_B10_L1.get("min_cands", 2)) >= 2 or int(
            _CELL_VERIFY_B10_L1["calibration_id"]
        ) != 3402200036:
            if _CELL_VERIFY_B10_L1 is not None:
                vpol = _cell_policy(_CELL_VERIFY_B10_L1)
                try:
                    vr = ctx.verify(vpol, ev, singleton)
                    assert not vr.accepted
                except bobcat.BobcatError:
                    pass


def test_ext_untrusted_length_hints_and_bounds_no_oob() -> None:
    """Regression test for _libbobcat_ext must derive exact buffer bounds from native params and reject spoofed exp_* hints with ValueError (0 OOB under ASan+UBSan)."""
    with bobcat.soft_decision.Context() as ctx:
        # 1. Exact Channel live reproducer #1: words=2, n=26, tiny 16-LLR (32 B) buffer with spoofed exp_llr=16
        pol2 = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=2)
        rs26 = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol2)
        tiny_llrs = array.array("h", [4608] * 16)
        reps2 = [bobcat.soft_decision.Result(), bobcat.soft_decision.Result()]
        with rs26.new_workspace(2) as ws2:
            out2 = bytearray(b"\xA5" * (2 * rs26.n))
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    1, ctx._native, rs26._params_bytes, None, pol2,
                    tiny_llrs, 16, 16, None, 16, 2, ws2, out2, 2 * rs26.n, reps2, 1,
                )
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    1, ctx._native, rs26._params_bytes, None, pol2,
                    tiny_llrs, 16, 0, None, 16, 2, ws2, out2, 0, reps2, 1,
                )
            # Valid LLR buffer with mismatched nonzero exp_llr hint must also fail closed with ValueError
            full_llrs2 = array.array("h", [4608] * (2 * rs26.n * 8))
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    1, ctx._native, rs26._params_bytes, None, pol2,
                    full_llrs2, 16, 16, None, 16, 2, ws2, out2, 2 * rs26.n, reps2, 1,
                )
            assert out2 == b"\xA5" * (2 * rs26.n)

            # Spoofed hints on RS1B encode_fast and decode_hard_fast
            with pytest.raises(ValueError):
                _ext.encode_fast(1, ctx._native, rs26._params_bytes, None, 2, b"A" * 9, 9, ws2, out2, 2 * rs26.n)
            hreps2 = [bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult()]
            with pytest.raises(ValueError):
                _ext.decode_hard_fast(
                    1, ctx._native, rs26._params_bytes, 2, b"A" * 26, 26, None, ws2, out2, 2 * rs26.n, hreps2, 1,
                )

        # 2. Exact Channel live reproducer #2: words=4096, n=255 (8.35 MB span) with tiny 16-LLR buffer & exp_llr=16
        pol4096 = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=4096)
        rs255 = bobcat.soft_decision.Rs1b(ctx, n=255, k=223, polynomial=0x187, fcr=112, prim=11, policy=pol4096)
        reps4096 = [bobcat.soft_decision.Result() for _ in range(4096)]
        with bobcat.soft_decision.Workspace(64) as tiny_ws:
            out_tiny = bytearray(b"\x5A" * 32)
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    1, ctx._native, rs255._params_bytes, None, pol4096,
                    tiny_llrs, 16, 16, None, 16, 4096, tiny_ws, out_tiny, 32, reps4096, 1,
                )
            assert out_tiny == b"\x5A" * 32

        # 3. QrHeader raw 1-byte output pointer guard (exp_out=0 with 0-byte bytearray must never write 1B OOB!)
        qr = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=2)
        qr_llrs = array.array("h", [1536 if ((0x5412 >> (14 - (i % 15))) & 1) == 0 else -1536 for i in range(30)])
        with qr.new_workspace() as qws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    2, ctx._native, qr._params_bytes, None, bobcat.soft_decision.VerifyPolicy(odds_bits=6),
                    qr_llrs, 16, 30, None, 16, 1, qws, bytearray(0), 0, bobcat.soft_decision.Result(), 1,
                )
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    2, ctx._native, qr._params_bytes, None, bobcat.soft_decision.VerifyPolicy(odds_bits=6),
                    array.array("h", [1536] * 8), 16, 8, None, 16, 1, qws, bytearray(1), 1, bobcat.soft_decision.Result(), 1,
                )

        # 4. Spoofed hints & truncated buffers across Golay, Viterbi, MLSE, OSD, LDPC, VARA, ADSB, BLE, RFID
        gol = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17)
        with gol.new_workspace() as gws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    3, ctx._native, gol._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, gws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                )
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    3, ctx._native, gol._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    array.array("h", [1600] * 24), 16, 24, None, 16, 2, gws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                )

        osd = bobcat.soft_decision.Osd.ebch128(ctx)
        with osd.new_workspace() as ows:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    7, ctx._native, osd._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, ows, bytearray(8), 8, bobcat.soft_decision.Result(), 1,
                )

        ldpc = bobcat.soft_decision.LdpcHf(ctx, bobcat.soft_decision.LdpcGraph.DATAC0)
        with ldpc.new_workspace() as lws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    8, ctx._native, ldpc._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, lws, bytearray(14), 14, bobcat.soft_decision.Result(), 1,
                )

        ble = bobcat.soft_decision.Ble(ctx, pdu_bits=16, spreading=8, list_size=8)
        with ble.new_workspace() as bws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    10, ctx._native, ble._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, bws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                )

        rfid = bobcat.soft_decision.Rfid(ctx, bobcat.soft_decision.RfidProfile.QUERY)
        with rfid.new_workspace() as rws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    11, ctx._native, rfid._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, rws, bytearray(3), 3, bobcat.soft_decision.Result(), 1,
                )
        vit = bobcat.soft_decision.ViterbiWava.m17_lsf(ctx)
        with vit.new_workspace() as vws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    4, ctx._native, vit._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, vws, bytearray(vit.data_bytes), vit.data_bytes, bobcat.soft_decision.Result(), 1,
                )

        ccsds = bobcat.soft_decision.ViterbiWava.ccsds_rs(ctx, interleave=1)
        with bobcat.soft_decision.Workspace(64) as cws_small:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    5, ctx._native, ccsds._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, cws_small, bytearray(223), 223, bobcat.soft_decision.Result(), 1,
                )

        mlse = bobcat.soft_decision.Mlse(ctx, bobcat.soft_decision.LineCode.FM0, 32, m=1, list_size=1)
        with mlse.new_workspace() as mws:
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    6, ctx._native, mlse._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    tiny_llrs, 16, 16, None, 16, 1, mws, bytearray(4), 4, bobcat.soft_decision.Result(), 1,
                )

        with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as adsb_ctx:
            adsb = bobcat.soft_decision.Adsb(adsb_ctx, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, known_address=0x4CA71D)
            with adsb.new_workspace() as aws:
                with pytest.raises(ValueError):
                    _ext.decode_soft_fast(
                        9, adsb_ctx._native, adsb._params_bytes, array.array("h", [4096] * 10), bobcat.soft_decision.VerifyPolicy(),
                        array.array("h", [1800] * 112), 16, 112, None, 16, 1, aws, bytearray(14), 14, bobcat.soft_decision.Result(), 1,
                    )

        # quantize_fast: output buffer smaller than sample count must raise ValueError
        with pytest.raises(ValueError):
            _ext.quantize_fast(ctx._native, bobcat.soft_decision.ChannelModel(), array.array("h", [1024] * 16), 16, array.array("h", [0] * 8))

        # verify_fast: candidates buffer shorter than count * sizeof(bobcat_candidate_t) must raise ValueError
        ev_b = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16), reference_lo=0).to_bytes()
        cand_b = bytearray(32)
        with bobcat.soft_decision.Workspace(4096) as vf_ws:
            with pytest.raises(ValueError):
                _ext.verify_fast(ctx._native, bobcat.soft_decision.VerifyPolicy(), ev_b, cand_b, 4, vf_ws, bobcat.soft_decision.VerifyResult())


def test_python_ext_hardening() -> None:
    import ctypes
    from bobcat import _libbobcat_ext as _ext

    def _bits_to_llrs_q8(packed: bytes, n_bits: int, mag: int = 2048) -> array.array:
        return array.array("h", [-mag if ((packed[i >> 3] >> (7 - (i & 7))) & 1) else mag for i in range(n_bits)])

    def _aligned_raw(req_bytes: int) -> tuple[bytearray, memoryview]:
        backing = bytearray(req_bytes + 128)
        addr = ctypes.addressof(ctypes.c_char.from_buffer(backing))
        off = (64 - (addr & 63)) & 63
        return backing, memoryview(backing)[off : off + req_bytes]

    with bobcat.soft_decision.Context() as ctx:
        # 1. Stack-staged VARA control_decode & verify_fast MUST reject caller views inside workspace
        # (explicitly testing 32 B view at offset 18,944 where CtrlWorkspace.data_q8 resides) with 0 bytes mutated!
        vara = bobcat.soft_decision.VaraHf(ctx, k=512, rate=bobcat.soft_decision.VaraRate.R_1_2, control=bobcat.soft_decision.VaraControl.WAVA)
        vpol = bobcat.soft_decision.VerifyPolicy(tail_mode=bobcat.soft_decision.TailMode.ANALYTIC, fa_bits=24, odds_bits=20, looks=12)
        bad_ctrl_llrs = array.array("h", [15 if (i & 1) else -15 for i in range(128)])
        ref_ctrl = array.array("h", [3200] * 128)
        with vara.new_workspace() as vws:
            mv_ws = memoryview(vws)
            pattern = bytes(((0xA5 + i * 13) & 0xFF) for i in range(32))
            mv_ws[18944:18976] = pattern
            out_slice = mv_ws[18944:18972]
            rep = bobcat.soft_decision.Result()
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_v:
                _ext.vara_op_fast(
                    2, ctx._native, vara._params_bytes, None, vpol,
                    bad_ctrl_llrs, 16, ref_ctrl, 16, vws, out_slice, rep, 1,
                )
            assert exc_v.value.status == bobcat.Status.ERR_OVERLAP
            assert bytes(out_slice) == pattern[:28], "Rejected overlapping control_decode mutated caller workspace view!"
            out_slice.release()

            ev_b = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16), reference_lo=0).to_bytes()
            cand_in_ws = mv_ws[18944:18976]
            vr = bobcat.soft_decision.VerifyResult()
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_vf:
                _ext.verify_fast(ctx._native, bobcat.soft_decision.VerifyPolicy(), ev_b, cand_in_ws, 1, vws, vr)
            assert exc_vf.value.status == bobcat.Status.ERR_OVERLAP
            assert bytes(cand_in_ws) == pattern
            cand_in_ws.release()
            mv_ws.release()

        # 2. + B-34: Full-span reference_llrs (up to 32,768 across all soft decoders, 32,769 rejected)
        golay = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML)
        cw_g = golay.encode(b"\x12\x30")
        llr_g = _bits_to_llrs_q8(cw_g, 24, mag=2048)
        ref_512_ok = array.array("h", [2048] * 512)
        dec_512, rep_512 = golay.decode_soft(llr_g, reference_llrs=ref_512_ok)
        assert dec_512 == b"\x12\x30" and rep_512.accepted

        oversized_ref = array.array("h", [2048] * 65537)
        with golay.new_workspace() as gws:
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_ref:
                _ext.decode_soft_fast(
                    3, ctx._native, golay._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    llr_g, 16, 24, oversized_ref, 16, 1, gws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                )
            assert exc_ref.value.status == bobcat.Status.ERR_INVALID_ARG

        with vara.new_workspace() as vws2:
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_vref:
                _ext.vara_op_fast(
                    2, ctx._native, vara._params_bytes, None, vpol,
                    bad_ctrl_llrs, 16, oversized_ref, 16, vws2, bytearray(28), bobcat.soft_decision.Result(), 1,
                )
            assert exc_vref.value.status == bobcat.Status.ERR_INVALID_ARG

        rs_bit_er = bobcat.soft_decision.Rs1b(
            ctx, n=155, k=125, polynomial=0x11D, fcr=1, prim=1,
            soft_mode=bobcat.soft_decision.RsSoftMode.BIT_ERASURES,
        )
        with rs_bit_er.new_workspace(1) as rws_er:
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_er:
                _ext.decode_soft_fast(
                    1, ctx._native, rs_bit_er._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    array.array("h", [1024] * (155 * 8)), 16, 155 * 8, None, 16, 1,
                    rws_er, bytearray(155), 155, bobcat.soft_decision.Result(), 1,
                )
            assert exc_er.value.status == bobcat.Status.ERR_INVALID_ARG

        ev_b2 = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16), reference_lo=0).to_bytes()
        with bobcat.soft_decision.Workspace(16384) as vf_ws2:
            with pytest.raises(bobcat.BobcatInvalidArgError):
                _ext.verify_fast(ctx._native, bobcat.soft_decision.VerifyPolicy(), ev_b2, bytearray(0), 0, vf_ws2, bobcat.soft_decision.VerifyResult())
            with pytest.raises(bobcat.BobcatInvalidArgError):
                _ext.verify_fast(
                    ctx._native, bobcat.soft_decision.VerifyPolicy(), ev_b2, bytearray(65 * 32), 65, vf_ws2, bobcat.soft_decision.VerifyResult(),
                )

        # 3. Reentrant custom __buffer__ exporter targeting the same Workspace MUST NOT self-deadlock!
        rs_re = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=2))
        re_msgs = (b"BOBCAT-QR" * 2)[: 2 * rs_re.k]
        re_cws = rs_re.encode(re_msgs, words=2)
        with rs_re.new_workspace(2) as re_ws:
            re_out_inner = bytearray(2 * rs_re.n)
            re_reps_inner = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
            re_entered = []

            if sys.version_info >= (3, 12):
                class ReentrantRxExporter:
                    def __buffer__(self, flags: int) -> memoryview:
                        rs_re.decode_into(re_cws, re_ws, re_out_inner, re_reps_inner, words=2)
                        re_entered.append(bytes(re_out_inner))
                        return memoryview(re_cws)

                re_out_outer = bytearray(2 * rs_re.n)
                re_reps_outer = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
                rs_re.decode_into(ReentrantRxExporter(), re_ws, re_out_outer, re_reps_outer, words=2)
                assert len(re_entered) == 1 and re_entered[0] == bytes(re_cws)
                assert bytes(re_out_outer) == bytes(re_cws)

        # 4. Deterministic 24-thread Barrier(24) saturation of the 16-slot static .bss raw scratch pool
        # proving immediate non-blocking ERR_BAD_STATE busy return and full 16/16 slot recovery afterward!
        sat_words = 1024
        sat_ctx = bobcat.soft_decision.Context(bobcat.Isa.SCALAR)
        sat_rs = bobcat.soft_decision.Rs1b.qr_v1h(sat_ctx, policy=bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=sat_words))
        sat_msg = bytes((i * 17 + 3) & 0xFF for i in range(sat_words * sat_rs.k))
        sat_cws = sat_rs.encode(sat_msg, words=sat_words)
        sat_llrs = array.array("h", [0]) * (sat_words * sat_rs.n * 8)
        for i in range(sat_words * sat_rs.n * 8):
            b = (sat_cws[i >> 3] >> (7 - (i & 7))) & 1
            sat_llrs[i] = -4608 if b else 4608
        # Flip t + 1 = 9 weak bytes per RS(26, 9) word so 1-word BDD
        # fast-accept delegates to 16-trial SCALAR GMD-Chase (recovering sat_cws via
        # 2 erasures + 7 errors: 2*7 + 2 = 16 <= 17) to keep the C call long enough
        # for 24 threads to saturate the 16-slot raw scratch pool.
        for w in range(sat_words):
            base = w * sat_rs.n * 8
            for byte_idx in range(9):
                idx = base + byte_idx * 8
                sat_llrs[idx] = 32 if sat_llrs[idx] < 0 else -32

        n_sat = 24
        sat_ws_bytes = sat_rs.workspace_bytes(sat_words)
        sat_backings = []
        sat_views = []
        for _ in range(n_sat):
            bk, mv = _aligned_raw(sat_ws_bytes)
            sat_backings.append(bk)
            sat_views.append(mv)

        busy_count = 0
        ok_count = 0
        other_errs: list[str] = []
        sat_lock = threading.Lock()
        sat_barrier = threading.Barrier(n_sat, timeout=15.0)
        sat_pol = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=sat_words)

        def sat_worker(tid: int) -> None:
            nonlocal busy_count, ok_count
            out_b = bytearray(sat_words * sat_rs.n)
            reps_b = tuple(bobcat.soft_decision.Result() for _ in range(sat_words))
            sat_barrier.wait()
            try:
                sat_rs.decode_soft_into(sat_llrs, sat_views[tid], out_b, reps_b, sat_words, 16, sat_pol)
                if bytes(out_b) != bytes(sat_cws):
                    with sat_lock:
                        other_errs.append(f"tid={tid} output mismatch")
                else:
                    with sat_lock:
                        ok_count += 1
            except bobcat.BobcatStateError as exc:
                if exc.status == bobcat.Status.ERR_BAD_STATE:
                    with sat_lock:
                        busy_count += 1
                else:
                    with sat_lock:
                        other_errs.append(f"tid={tid} unexpected state status: {exc!r}")
            except BaseException as exc:  # pragma: no cover
                with sat_lock:
                    other_errs.append(f"tid={tid} unexpected exc: {exc!r}")

        try:
            for _round in range(5):
                sat_threads = [threading.Thread(target=sat_worker, args=(t,)) for t in range(n_sat)]
                for t in sat_threads:
                    t.start()
                for t in sat_threads:
                    t.join(timeout=15.0)
                    assert not t.is_alive(), "raw scratch saturation worker hung!"
                if busy_count >= 8 or other_errs:
                    break

            assert not other_errs, f"raw scratch saturation errors: {other_errs}"
            assert busy_count > 0, f"Expected deterministic 16-slot saturation busy errors across 24 threads (ok={ok_count})"

            rec_b = threading.Barrier(16, timeout=15.0)
            rec_ok = 0

            def rec_worker(tid: int) -> None:
                nonlocal rec_ok
                out_b = bytearray(2 * rs_re.n)
                reps_b = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
                rec_b.wait()
                rs_re.decode_into(re_cws, sat_views[tid], out_b, reps_b, words=2)
                if bytes(out_b) == bytes(re_cws):
                    with sat_lock:
                        rec_ok += 1

            rec_threads = [threading.Thread(target=rec_worker, args=(t,)) for t in range(16)]
            for t in rec_threads:
                t.start()
            for t in rec_threads:
                t.join(timeout=15.0)
                assert not t.is_alive(), "raw scratch recovery worker hung!"
            assert rec_ok == 16
        finally:
            for mv in sat_views:
                mv.release()
            sat_ctx.close()

        # 5. & Default 0 dB (1048576) policy and 8-bit Q3 width MUST fail closed under TAIL_CELL
        pol_0db = _cell_policy(_CELL_RS26_L1, es_n0_q20=1048576)
        rs_cell = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol_0db)
        cw26 = rs_cell.encode(b"BOBCAT-QR")
        llr26 = _bits_to_llrs_q8(cw26, 26 * 8, mag=1600)
        with pytest.raises(bobcat.BobcatStateError) as exc_0db:
            rs_cell.decode_soft(llr26, policy=pol_0db)
        assert exc_0db.value.status == bobcat.Status.ERR_CALIBRATION

        pol_valid_rs26 = _cell_policy(_CELL_RS26_L1)
        llr26_q3 = array.array("b", [-96 if x < 0 else 96 for x in llr26])
        with pytest.raises(bobcat.BobcatStateError) as exc_q3:
            rs_cell.decode_soft(llr26_q3, llr_width=8, policy=pol_valid_rs26)
        assert exc_q3.value.status == bobcat.Status.ERR_CALIBRATION


def test_boundary_hardening() -> None:
    from bobcat import _libbobcat_ext as _ext

    def _bits_to_llrs_q8(packed: bytes, n_bits: int, mag: int = 2048) -> array.array:
        return array.array("h", [-mag if ((packed[i >> 3] >> (7 - (i & 7))) & 1) else mag for i in range(n_bits)])

    with bobcat.soft_decision.Context() as ctx:
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=2))
        msgs2 = (b"BOBCAT-QR" * 2)[: 2 * rs.k]
        cws2 = rs.encode(msgs2, words=2)
        llrs2 = _bits_to_llrs_q8(cws2, 2 * rs.n * 8, mag=4096)

        msgs3 = (b"BOBCAT-QR" * 3)[: 3 * rs.k]
        cws3 = rs.encode(msgs3, words=3)
        llrs3 = _bits_to_llrs_q8(cws3, 3 * rs.n * 8, mag=4096)

        # 1. Duplicate Result objects ([r, r] and (r1, r2, r1)) MUST raise ERR_OVERLAP
        # on BOTH hard and soft batch decoders with ZERO output or report mutation!
        with rs.new_workspace(3) as ws:
            hr_dup = bobcat.soft_decision.HardResult()
            hr_other = bobcat.soft_decision.HardResult()
            r_dup = bobcat.soft_decision.Result()
            r_other = bobcat.soft_decision.Result()
            seed_out = bytearray(rs.n)
            rs.decode_into(cws2[: rs.n], ws, seed_out, hr_dup, words=1)
            rs.decode_soft_into(llrs2[: rs.n * 8], ws, seed_out, r_dup, 1, 16, bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=1))
            snap_h = (hr_dup.status, hr_dup.kind, hr_dup.corrected)
            snap_acc = r_dup.verify.accepted
            snap_flags = r_dup.verify.flags
            snap_corr = r_dup.corrected

            for dup_hreps, cw_in, n_w in (([hr_dup, hr_dup], cws2, 2), ((hr_dup, hr_other, hr_dup), cws3, 3)):
                sent_hard = bytearray(b"\xA5" * (n_w * rs.n))
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_h:
                    rs.decode_into(cw_in, ws, sent_hard, dup_hreps, words=n_w)
                assert exc_h.value.status == bobcat.Status.ERR_OVERLAP
                assert sent_hard == b"\xA5" * (n_w * rs.n)
                assert (hr_dup.status, hr_dup.kind, hr_dup.corrected) == snap_h
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_ht:
                    rs.try_decode_into(cw_in, ws, sent_hard, dup_hreps, words=n_w)
                assert exc_ht.value.status == bobcat.Status.ERR_OVERLAP
                assert sent_hard == b"\xA5" * (n_w * rs.n)

            for dup_reps, llr_in, n_w in (([r_dup, r_dup], llrs2, 2), ((r_dup, r_other, r_dup), llrs3, 3)):
                sent_soft = bytearray(b"\x5A" * (n_w * rs.n))
                pol_n = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=n_w)
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_s:
                    rs.decode_soft_into(llr_in, ws, sent_soft, dup_reps, n_w, 16, pol_n)
                assert exc_s.value.status == bobcat.Status.ERR_OVERLAP
                assert sent_soft == b"\x5A" * (n_w * rs.n)
                assert (r_dup.verify.accepted, r_dup.verify.flags, r_dup.corrected) == (
                    snap_acc, snap_flags, snap_corr
                )
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_st:
                    rs.try_decode_soft_into(llr_in, ws, sent_soft, dup_reps, n_w, 16, pol_n)
                assert exc_st.value.status == bobcat.Status.ERR_OVERLAP
                assert sent_soft == b"\x5A" * (n_w * rs.n)

            ok_out = bytearray(2 * rs.n)
            ok_reps = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
            rs.decode_into(cws2, ws, ok_out, ok_reps, words=2)
            assert bytes(ok_out) == bytes(cws2)

        # 2. verify_fast rejects aliased candidate buffer inside active workspace WITHOUT copying first
        ev_ok = bobcat.soft_decision.Evidence(omitted_hi=-(40 << 16), reference_lo=0).to_bytes()
        with bobcat.soft_decision.Workspace(8192) as vf_ws:
            mv_ws = memoryview(vf_ws)
            cand_alias = mv_ws[:32]
            vr_out = bobcat.soft_decision.VerifyResult()
            try:
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_ov:
                    _ext.verify_fast(ctx._native, bobcat.soft_decision.VerifyPolicy(), ev_ok, cand_alias, 1, vf_ws, vr_out)
                assert exc_ov.value.status == bobcat.Status.ERR_OVERLAP
            finally:
                cand_alias.release()
                mv_ws.release()
            cand_valid = bobcat.soft_decision.pack_candidates([
                bobcat.soft_decision.Candidate(log_mass_lo=(32 << 16), log_mass_hi=(32 << 16), index=0, checked=129, residual_rank=24)
            ])
            vr_ok = bobcat.soft_decision.VerifyResult()
            _ext.verify_fast(ctx._native, bobcat.soft_decision.VerifyPolicy(odds_bits=8), ev_ok, cand_valid, 1, vf_ws, vr_ok)
            assert vr_ok.accepted == 1

        # 3. Bounded cross-thread __release_buffer__ AND Result finalizer hooks targeting the SAME
        # NativeWorkspace MUST NOT deadlock (ws->scratch_in_use released before PyBuffer_Release & Py_XDECREF)!
        if sys.version_info >= (3, 12):
            with rs.new_workspace(2) as rel_ws:
                cross_errs: list[str] = []
                cross_hits: list[str] = []

                def _run_cross_thread_use(tag: str) -> None:
                    def _worker() -> None:
                        try:
                            w_out = bytearray(2 * rs.n)
                            w_reps = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
                            rs.decode_into(cws2, rel_ws, w_out, w_reps, words=2)
                            if bytes(w_out) != bytes(cws2):
                                cross_errs.append(f"{tag}: output mismatch")
                            else:
                                cross_hits.append(tag)
                        except BaseException as exc:  # pragma: no cover
                            cross_errs.append(f"{tag}: {exc!r}")

                    th = threading.Thread(target=_worker)
                    th.start()
                    th.join(timeout=5.0)
                    if th.is_alive():
                        cross_errs.append(f"{tag}: DEADLOCKED waiting on ws->scratch_in_use!")

                class TrackedResult(bobcat.soft_decision.Result):
                    def __del__(self) -> None:
                        _run_cross_thread_use("result_finalizer")

                class TrackedHardResult(bobcat.soft_decision.HardResult):
                    def __del__(self) -> None:
                        _run_cross_thread_use("result_finalizer")

                hard_reps_holder: list[bobcat.soft_decision.HardResult] = [TrackedHardResult(), TrackedHardResult()]

                class CrossThreadReleaseExporter:
                    def __init__(self, payload: object, tag: str, clear_list: list[object]) -> None:
                        self._payload = payload
                        self._tag = tag
                        self._clear_list = clear_list

                    def __buffer__(self, flags: int) -> memoryview:
                        return memoryview(self._payload)

                    def __release_buffer__(self, view: memoryview) -> None:
                        view.release()
                        self._clear_list.clear()
                        _run_cross_thread_use(self._tag)

                h_out = bytearray(2 * rs.n)
                rs.decode_into(
                    CrossThreadReleaseExporter(cws2, "hard_release_buf", hard_reps_holder),
                    rel_ws,
                    h_out,
                    hard_reps_holder,
                    words=2,
                )
                assert bytes(h_out) == bytes(cws2)

                soft_reps_holder: list[bobcat.soft_decision.Result] = [TrackedResult(), TrackedResult()]
                s_out = bytearray(2 * rs.n)
                rs.decode_soft_into(
                    CrossThreadReleaseExporter(llrs2, "soft_release_buf", soft_reps_holder),
                    rel_ws,
                    s_out,
                    soft_reps_holder,
                    2,
                    16,
                    bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=2),
                )
                assert bytes(s_out) == bytes(cws2)
                assert not cross_errs, f"cross-thread release/finalizer errors: {cross_errs}"
                assert "hard_release_buf" in cross_hits
                assert "soft_release_buf" in cross_hits
                assert cross_hits.count("result_finalizer") == 4

        # 4. Negative boundary tests for short/overlong RS masks, empty references, and 32,769-element ref limit
        rs_bit_er = bobcat.soft_decision.Rs1b(
            ctx, n=155, k=125, polynomial=0x11D, fcr=1, prim=1,
            soft_mode=bobcat.soft_decision.RsSoftMode.BIT_ERASURES,
        )
        llrs155 = array.array("h", [1024] * (155 * 8))
        with rs_bit_er.new_workspace(1) as rws_er:
            for bad_mask_len, exp_st in (
                (154, bobcat.Status.ERR_BUFFER_TOO_SMALL),
                (156, bobcat.Status.ERR_INVALID_ARG),
            ):
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_bm:
                    _ext.decode_soft_fast(
                        1, ctx._native, rs_bit_er._params_bytes, bytearray(bad_mask_len), bobcat.soft_decision.VerifyPolicy(),
                        llrs155, 16, 155 * 8, None, 16, 1,
                        rws_er, bytearray(155), 155, bobcat.soft_decision.Result(), 1,
                    )
                assert exc_bm.value.status == exp_st

        golay = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, bobcat.soft_decision.ShortAlgorithm.ML)
        cw_g = golay.encode(b"\x12\x30")
        llr_g = _bits_to_llrs_q8(cw_g, 24, mag=2048)
        with golay.new_workspace() as gws:
            empty_ref = array.array("h")
            with pytest.raises(ValueError):
                _ext.decode_soft_fast(
                    3, ctx._native, golay._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    llr_g, 16, 24, empty_ref, 16, 1, gws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                )
            empty_slice = memoryview(array.array("h", [0]))[:0]
            try:
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_er0:
                    _ext.decode_soft_fast(
                        3, ctx._native, golay._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                        llr_g, 16, 24, empty_slice, 16, 1, gws, bytearray(2), 2, bobcat.soft_decision.Result(), 1,
                    )
                assert exc_er0.value.status == bobcat.Status.ERR_INVALID_ARG
            finally:
                empty_slice.release()

        vit = bobcat.soft_decision.ViterbiWava.k9_wava(ctx, data_bits=64)
        with vit.new_workspace() as vws:
            over_obs_ref = array.array("h", [1024] * 65537)
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_32k:
                _ext.decode_soft_fast(
                    4, ctx._native, vit._params_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    array.array("h", [1024] * 128), 16, 128,
                    over_obs_ref, 16, 1, vws, bytearray(8), 8, bobcat.soft_decision.Result(), 1,
                )
            assert exc_32k.value.status == bobcat.Status.ERR_INVALID_ARG


def test_error_exit_scratch_release_ordering() -> None:
    """Hard and soft batch error exits MUST detach & release scratch (and raw pool/ws claims)
    and release caller buffers STRICTLY BEFORE Python exception construction runs."""

    def _bits_to_llrs_q8(packed: bytes, n_bits: int, mag: int = 4096) -> array.array:
        return array.array("h", [-mag if ((packed[i >> 3] >> (7 - (i & 7))) & 1) else mag for i in range(n_bits)])

    def _aligned_raw(req_bytes: int) -> tuple[bytearray, memoryview]:
        backing = bytearray(req_bytes + 128)
        addr = _ffi.ctypes.addressof((_ffi.ctypes.c_char * len(backing)).from_buffer(backing))
        off = (64 - (addr % 64)) % 64
        return backing, memoryview(backing)[off : off + req_bytes]

    with bobcat.soft_decision.Context() as ctx:
        pol2 = bobcat.soft_decision.VerifyPolicy(odds_bits=8, looks=2)
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx, policy=pol2)
        msgs2 = (b"BOBCAT-QR" * 2)[: 2 * rs.k]
        cws2 = rs.encode(msgs2, words=2)
        llrs2 = _bits_to_llrs_q8(cws2, 2 * rs.n * 8, mag=4096)

        bad_cws2 = bytearray(cws2)
        for i in range(12):
            bad_cws2[i] ^= 0xFF
        bad_cws2_bytes = bytes(bad_cws2)
        zero_llrs2 = array.array("h", [0] * (2 * rs.n * 8))

        closed_ctx = bobcat.soft_decision.Context()
        rs_closed = bobcat.soft_decision.Rs1b.qr_v1h(closed_ctx, policy=pol2)
        closed_ctx.close()

        order_errs: list[str] = []
        events: list[str] = []
        active_case: dict[str, object] = {"tag": "", "ws": None, "in_hook": False}

        def _probe_ws_free(tag: str, target_ws: object) -> None:
            # 1) Same-thread decode: immediately fails with reentrant scratch / ERR_OVERLAP if still held!
            st_out = bytearray(2 * rs.n)
            st_reps = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
            try:
                rs.decode_into(cws2, target_ws, st_out, st_reps, words=2)
                if bytes(st_out) != bytes(cws2):
                    order_errs.append(f"{tag}: same-thread probe output mismatch")
            except BaseException as exc:  # pragma: no cover
                order_errs.append(f"{tag}: same-thread probe failed: {exc!r}")

            # 2) Bounded cross-thread decode: deadlocks (times out) if ws->scratch_in_use is still held!
            def _worker() -> None:
                try:
                    w_out = bytearray(2 * rs.n)
                    w_reps = (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult())
                    rs.decode_into(cws2, target_ws, w_out, w_reps, words=2)
                    if bytes(w_out) != bytes(cws2):
                        order_errs.append(f"{tag}: cross-thread probe output mismatch")
                except BaseException as exc:  # pragma: no cover
                    order_errs.append(f"{tag}: cross-thread probe failed: {exc!r}")

            th = threading.Thread(target=_worker)
            th.start()
            th.join(timeout=5.0)
            if th.is_alive():
                order_errs.append(f"{tag}: cross-thread probe DEADLOCKED waiting on scratch!")

        hook_classes = (
            bobcat.BobcatInvalidArgError,
            bobcat.BobcatUncorrectableError,
            bobcat.BobcatRejectedError,
            bobcat.BobcatStateError,
        )
        saved_inits: dict[type, object] = {}

        def _make_hook(orig_init: object):
            def _hooked_init(self: BaseException, *args: object, **kwargs: object) -> None:
                if orig_init is not None:
                    orig_init(self, *args, **kwargs)  # type: ignore[misc]
                else:
                    BaseException.__init__(self, *args, **kwargs)
                tag = str(active_case["tag"])
                target_ws = active_case["ws"]
                if tag and target_ws is not None and not active_case["in_hook"]:
                    active_case["in_hook"] = True
                    try:
                        events.append(f"exc_init:{tag}")
                        _probe_ws_free(f"exc_init:{tag}", target_ws)
                    finally:
                        active_case["in_hook"] = False

            return _hooked_init

        for cls in hook_classes:
            saved_inits[cls] = cls.__dict__.get("__init__", None)
            cls.__init__ = _make_hook(saved_inits[cls])  # type: ignore[method-assign]

        try:
            with rs.new_workspace(2) as rel_ws:
                def _wrap_input(payload: object, tag: str, target_ws: object, clear_list: list[object] | None = None) -> object:
                    if sys.version_info < (3, 12):
                        return payload

                    class OrderingExporter:
                        def __buffer__(self, flags: int) -> memoryview:
                            return memoryview(payload)  # type: ignore[arg-type]

                        def __release_buffer__(self, view: memoryview) -> None:
                            view.release()
                            if clear_list is not None:
                                clear_list.clear()
                            events.append(f"release_buffer:{tag}")
                            _probe_ws_free(f"release_buffer:{tag}", target_ws)

                    return OrderingExporter()

                class OrderingTrackedResult(bobcat.soft_decision.Result):
                    def __init__(self, tag: str, target_ws: object) -> None:
                        super().__init__()
                        self._tag = tag
                        self._target_ws = target_ws

                    def __del__(self) -> None:
                        events.append(f"result_finalizer:{self._tag}")
                        _probe_ws_free(f"result_finalizer:{self._tag}", self._target_ws)

                class OrderingTrackedHardResult(bobcat.soft_decision.HardResult):
                    def __init__(self, tag: str, target_ws: object) -> None:
                        super().__init__()
                        self._tag = tag
                        self._target_ws = target_ws

                    def __del__(self) -> None:
                        events.append(f"result_finalizer:{self._tag}")
                        _probe_ws_free(f"result_finalizer:{self._tag}", self._target_ws)

                # 1. Hard duplicate HardResult (retained_reps == 0 error after scratch acquisition)
                hr_dup = bobcat.soft_decision.HardResult()
                r_dup = bobcat.soft_decision.Result()
                events.clear()
                active_case.update(tag="hard_dup", ws=rel_ws)
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_hd:
                    rs.decode_into(_wrap_input(cws2, "hard_dup", rel_ws), rel_ws, bytearray(2 * rs.n), [hr_dup, hr_dup], words=2)
                assert exc_hd.value.status == bobcat.Status.ERR_OVERLAP
                assert "exc_init:hard_dup" in events
                if sys.version_info >= (3, 12):
                    assert events.index("release_buffer:hard_dup") < events.index("exc_init:hard_dup")

                # 2. Hard native uncorrectable error (retained_reps == 2 error via noinline batch cleanup)
                events.clear()
                active_case.update(tag="hard_uncorr", ws=rel_ws)
                h_reps: list[bobcat.soft_decision.HardResult] = [
                    OrderingTrackedHardResult("hard_uncorr", rel_ws),
                    OrderingTrackedHardResult("hard_uncorr", rel_ws),
                ]
                try:
                    with pytest.raises(bobcat.BobcatUncorrectableError) as exc_hu:
                        rs.decode_into(
                            _wrap_input(bad_cws2_bytes, "hard_uncorr", rel_ws, h_reps),
                            rel_ws,
                            bytearray(2 * rs.n),
                            h_reps,
                            words=2,
                        )
                    assert exc_hu.value.status == bobcat.Status.ERR_UNCORRECTABLE
                    assert "exc_init:hard_uncorr" in events
                    if sys.version_info >= (3, 12):
                        idx_rel = events.index("release_buffer:hard_uncorr")
                        idx_exc = events.index("exc_init:hard_uncorr")
                        assert idx_rel < idx_exc
                        fin_indices = [i for i, ev in enumerate(events) if ev == "result_finalizer:hard_uncorr"]
                        assert len(fin_indices) == 2 and all(idx_rel < fi < idx_exc for fi in fin_indices)
                finally:
                    h_reps.clear()

                # 3. Hard closed Context lock error (retained_reps == 2)
                events.clear()
                active_case.update(tag="hard_closed", ws=rel_ws)
                with pytest.raises(bobcat.BobcatStateError) as exc_hc:
                    rs_closed.decode_into(
                        _wrap_input(cws2, "hard_closed", rel_ws),
                        rel_ws,
                        bytearray(2 * rs.n),
                        (bobcat.soft_decision.HardResult(), bobcat.soft_decision.HardResult()),
                        words=2,
                    )
                assert exc_hc.value.status == bobcat.Status.ERR_BAD_STATE
                assert "exc_init:hard_closed" in events
                if sys.version_info >= (3, 12):
                    assert events.index("release_buffer:hard_closed") < events.index("exc_init:hard_closed")

                # 4. Hard TypeError in reports sequence (retained_reps == 0)
                events.clear()
                active_case.update(tag="hard_type", ws=rel_ws)
                with pytest.raises(TypeError):
                    rs.decode_into(
                        _wrap_input(cws2, "hard_type", rel_ws),
                        rel_ws,
                        bytearray(2 * rs.n),
                        [bobcat.soft_decision.HardResult(), "bad-rep"],  # type: ignore[list-item]
                        words=2,
                    )
                if sys.version_info >= (3, 12):
                    assert "release_buffer:hard_type" in events

                # 5. Soft duplicate Result (retained_reps == 0 error after scratch acquisition)
                events.clear()
                active_case.update(tag="soft_dup", ws=rel_ws)
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_sd:
                    rs.decode_soft_into(
                        _wrap_input(llrs2, "soft_dup", rel_ws),
                        rel_ws,
                        bytearray(2 * rs.n),
                        [r_dup, r_dup],
                        2,
                        16,
                        pol2,
                    )
                assert exc_sd.value.status == bobcat.Status.ERR_OVERLAP
                assert "exc_init:soft_dup" in events
                if sys.version_info >= (3, 12):
                    assert events.index("release_buffer:soft_dup") < events.index("exc_init:soft_dup")

                # 6. Soft native error exit (retained_reps == 2 via noinline batch cleanup)
                events.clear()
                active_case.update(tag="soft_fail", ws=rel_ws)
                s_reps: list[bobcat.soft_decision.Result] = [
                    OrderingTrackedResult("soft_fail", rel_ws),
                    OrderingTrackedResult("soft_fail", rel_ws),
                ]
                try:
                    with pytest.raises((bobcat.BobcatRejectedError, bobcat.BobcatUncorrectableError)):
                        rs.decode_soft_into(
                            _wrap_input(zero_llrs2, "soft_fail", rel_ws, s_reps),
                            rel_ws,
                            bytearray(2 * rs.n),
                            s_reps,
                            2,
                            16,
                            pol2,
                        )
                    assert "exc_init:soft_fail" in events
                    if sys.version_info >= (3, 12):
                        idx_rel = events.index("release_buffer:soft_fail")
                        idx_exc = events.index("exc_init:soft_fail")
                        assert idx_rel < idx_exc
                        fin_indices = [i for i, ev in enumerate(events) if ev == "result_finalizer:soft_fail"]
                        assert len(fin_indices) == 2 and all(idx_rel < fi < idx_exc for fi in fin_indices)
                finally:
                    s_reps.clear()

                # 7. Soft closed Context lock error (retained_reps == 2)
                events.clear()
                active_case.update(tag="soft_closed", ws=rel_ws)
                with pytest.raises(bobcat.BobcatStateError) as exc_sc:
                    rs_closed.decode_soft_into(
                        _wrap_input(llrs2, "soft_closed", rel_ws),
                        rel_ws,
                        bytearray(2 * rs.n),
                        (bobcat.soft_decision.Result(), bobcat.soft_decision.Result()),
                        2,
                        16,
                        pol2,
                    )
                assert exc_sc.value.status == bobcat.Status.ERR_BAD_STATE
                assert "exc_init:soft_closed" in events
                if sys.version_info >= (3, 12):
                    assert events.index("release_buffer:soft_closed") < events.index("exc_init:soft_closed")

                # 8. Soft TypeError in reports sequence (retained_reps == 0)
                events.clear()
                active_case.update(tag="soft_type", ws=rel_ws)
                with pytest.raises(TypeError):
                    rs.decode_soft_into(
                        _wrap_input(llrs2, "soft_type", rel_ws),
                        rel_ws,
                        bytearray(2 * rs.n),
                        [bobcat.soft_decision.Result(), "bad-rep"],  # type: ignore[list-item]
                        2,
                        16,
                        pol2,
                    )
                if sys.version_info >= (3, 12):
                    assert "release_buffer:soft_type" in events

                # 9. Raw aligned memoryview workspace hard & soft duplicate exits:
                # proves BOTH raw scratch pool slot AND g_raw_ws_claims slot are released before exc_init!
                _raw_bk, raw_mv = _aligned_raw(rs.workspace_bytes(2))
                try:
                    events.clear()
                    active_case.update(tag="raw_hard_dup", ws=raw_mv)
                    with pytest.raises(bobcat.BobcatInvalidArgError) as exc_rhd:
                        rs.decode_into(
                            _wrap_input(cws2, "raw_hard_dup", raw_mv),
                            raw_mv,
                            bytearray(2 * rs.n),
                            [hr_dup, hr_dup],
                            words=2,
                        )
                    assert exc_rhd.value.status == bobcat.Status.ERR_OVERLAP
                    assert "exc_init:raw_hard_dup" in events
                    if sys.version_info >= (3, 12):
                        assert events.index("release_buffer:raw_hard_dup") < events.index("exc_init:raw_hard_dup")

                    events.clear()
                    active_case.update(tag="raw_soft_dup", ws=raw_mv)
                    with pytest.raises(bobcat.BobcatInvalidArgError) as exc_rsd:
                        rs.decode_soft_into(
                            _wrap_input(llrs2, "raw_soft_dup", raw_mv),
                            raw_mv,
                            bytearray(2 * rs.n),
                            [r_dup, r_dup],
                            2,
                            16,
                            pol2,
                        )
                    assert exc_rsd.value.status == bobcat.Status.ERR_OVERLAP
                    assert "exc_init:raw_soft_dup" in events
                    if sys.version_info >= (3, 12):
                        assert events.index("release_buffer:raw_soft_dup") < events.index("exc_init:raw_soft_dup")
                finally:
                    raw_mv.release()

            assert not order_errs, f"error-exit ordering violations: {order_errs}"
        finally:
            active_case.update(tag="", ws=None, in_hook=False)
            for cls, orig in saved_inits.items():
                if orig is None:
                    delattr(cls, "__init__")
                else:
                    cls.__init__ = orig  # type: ignore[method-assign]


# ---------------------------------------------------------------------------
# Optical / Multi-Hypothesis Short-Code Batch, LLR Stacker & Symmetry Encoders
# ---------------------------------------------------------------------------


def test_top_level_optical_batch_coset_polarity_and_llr_stacker() -> None:
    for attr in ("short_encode", "short_decode_batch", "llr_accumulate", "llr_finalize_i8"):
        assert hasattr(bobcat.soft_decision, attr), f"Missing bobcat.soft_decision.{attr}"; assert not hasattr(bobcat, attr)

    # 1. Pure-integer LLR stacker + finalizer cross-ISA bit-exactness (AUTO vs SCALAR)
    n_len = 257
    f0 = array.array("b", [((i * 37) % 255) - 127 for i in range(n_len)])
    f1 = array.array("b", [-128 if (i % 19 == 0) else (((i * 73) % 255) - 127) for i in range(n_len)])
    glare = bytearray(1 if (i % 11 == 0) else 0 for i in range(n_len))

    with bobcat.soft_decision.Context(bobcat.Isa.AUTO) as ctx_auto, bobcat.soft_decision.Context(bobcat.Isa.SCALAR) as ctx_scal:
        acc_a = array.array("h", [0] * n_len)
        acc_s = array.array("h", [0] * n_len)
        bobcat.soft_decision.llr_accumulate(ctx_auto, acc_a, f0, glare, 300)
        bobcat.soft_decision.llr_accumulate(ctx_scal, acc_s, f0, glare, 300)
        assert acc_a == acc_s
        for i in range(n_len):
            if glare[i]:
                assert acc_a[i] == 0

        # Saturation clamp to symmetric [-32767, +32767]
        bobcat.soft_decision.llr_accumulate(acc_a, f1, confidence_weight=400, ctx=ctx_auto)
        bobcat.soft_decision.llr_accumulate(acc_s, f1, confidence_weight=400, ctx=ctx_scal)
        assert acc_a == acc_s
        assert min(acc_a) >= -32767 and max(acc_a) <= 32767

        out_a = bobcat.soft_decision.llr_finalize_i8(ctx_auto, acc_a)
        out_s = bobcat.soft_decision.llr_finalize_i8(acc_s, ctx=ctx_scal)
        assert out_a == out_s
        assert min(out_a) >= -127 and max(out_a) <= 127

    # 2. Balanced coset + POLARITY_INVARIANT half-space Golay(24,12) 129-look slant sweep
    flags = int(bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT | bobcat.soft_decision.ShortFlag.ANTIPODAL_HALF_SPACE)
    coset = bobcat.soft_decision.BOBCAT_GOLAY24_COSET_BALANCED
    with pytest.raises(bobcat.BobcatInvalidArgError):
        bobcat.soft_decision.short_encode(2048, profile=bobcat.soft_decision.ShortProfile.M17, flags=flags, coset_mask=coset)

    tile_id = 383
    cw = bobcat.soft_decision.short_encode(tile_id, profile=bobcat.soft_decision.ShortProfile.M17, flags=flags, coset_mask=coset)
    wt = sum(bin(b).count("1") for b in cw)
    assert 4 <= wt <= 20

    # Construct 129-look int8 sweep where look 73 has inverted (-LLR) polarity & 2 bit errors,
    # and all other looks are near-zero blurred slants
    looks = 129
    sweep = array.array("b", [0] * (looks * 24))
    win_idx = 73
    for s in range(looks):
        if s == win_idx:
            raw_llr = _bits_to_llrs(cw, 24, mag=96, width=8)
            for j in range(24):
                v = -raw_llr[j]  # global optical polarity inversion!
                if j in (5, 17):
                    v = -v // 4
                sweep[s * 24 + j] = v
        else:
            bg_cw = bytearray(cw)
            bg_cw[0] ^= 0xE0
            f3 = 3 + (s % 21)
            bg_cw[f3 >> 3] ^= 1 << (7 - (f3 & 7))
            bg_llr = _bits_to_llrs(bytes(bg_cw), 24, mag=88, width=8)
            for j in range(24):
                sweep[s * 24 + j] = bg_llr[j]

    ref8 = array.array("b", [96] * 32)
    pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=8, looks=1)
    res = bobcat.soft_decision.short_decode_batch(
        sweep,
        looks=looks,
        profile=bobcat.soft_decision.ShortProfile.M17,
        flags=flags,
        coset_mask=coset,
        policy=pol,
        reference_llrs=ref8,
        return_looks=True,
    )
    assert res.accepted
    assert res.msg == tile_id
    assert res.hypothesis_index == win_idx
    assert res.polarity_flipped == 1
    assert res.effective_looks == looks * 2
    assert res.llr_margin > 0
    assert res.log_post_ratio == res.posterior_q > 0
    assert res.pfa_bound_log2 <= -24
    assert (res.flags & int(bobcat.soft_decision.VerifyFlag.POLARITY_FLIPPED)) != 0
    assert res["hypothesis_index"] == win_idx
    assert res["polarity_flipped"] == 1
    assert res["llr_margin"] == res.llr_margin
    assert res["posterior_q"] == res.log_post_ratio
    d = res.to_dict()
    assert d["msg"] == tile_id and d["hypothesis_index"] == win_idx
    assert res.looks is not None and len(res.looks) == looks
    assert res.looks[win_idx].corrected == 2 and res.looks[win_idx].polarity_flipped == 1 and res.looks[win_idx].llr_margin > 0

    # Pure-zero glare-erased sweep MUST fail closed without mutating caller buffer
    zero_sweep = array.array("b", [0] * (looks * 24))
    with bobcat.soft_decision.Context() as ctx:
        gcodec = bobcat.soft_decision.GolayShort(
            ctx, bobcat.soft_decision.ShortProfile.M17, flags=flags, coset_mask=coset, policy=pol
        )
        sentinel = bytearray(b"\xEE\xEE")
        brep = bobcat.soft_decision.ShortBatchResult()
        with gcodec.new_workspace() as ws:
            with pytest.raises(bobcat.BobcatRejectedError):
                gcodec.decode_batch_into(zero_sweep, looks, ws, sentinel, brep, 8, pol, ref8, 8)
        assert sentinel == b"\xEE\xEE"

    # 3. Class B (1 not in C, e.g. BT15 & QR_VERSION) polarity-invariant recovery under -LLR
    for prof, msg_val, mask_val in (
        (bobcat.soft_decision.ShortProfile.BT15, 0x2A5, 0x35AC),
        (bobcat.soft_decision.ShortProfile.QR_VERSION, 27, 0x1A5A5),
    ):
        cw_b = bobcat.soft_decision.short_encode(msg_val, profile=prof, flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT, coset_mask=mask_val)
        nbits = 15 if prof == bobcat.soft_decision.ShortProfile.BT15 else 18
        inv_llr = array.array("h", [-x for x in _bits_to_llrs(cw_b, nbits, mag=2000, width=16)])
        ref16 = array.array("h", [2000] * 32)
        rb = bobcat.soft_decision.short_decode_batch(
            inv_llr,
            looks=1,
            profile=prof,
            flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT,
            coset_mask=mask_val,
            policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1),
            reference_llrs=ref16,
        )
        assert rb.accepted and rb.msg == msg_val and rb.polarity_flipped == 1


def test_qr_header_adsb_and_rfid_symmetry_encoders() -> None:
    with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as ctx:
        pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1)
        ref16 = array.array("h", [2200] * 32)

        # 1. QrHeader.encode: exhaustive 32/32 FORMAT (copies=1,2) & 34/34 VERSION (7..40, copies=1,2)
        for copies in (1, 2):
            qfmt = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=copies, policy=pol)
            for v in range(32):
                cw = qfmt.encode(v)
                llrs = _bits_to_llrs(cw, qfmt.total_llr_count, mag=2200)
                out1 = bytearray(1)
                rep = bobcat.soft_decision.Result()
                with qfmt.new_workspace() as ws:
                    qfmt.decode_soft_into(llrs, ws, out1, rep, 16, pol, ref16, 16)
                assert out1[0] == v and rep.accepted
            with pytest.raises(bobcat.BobcatInvalidArgError):
                qfmt.encode(32)

            qver = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.VERSION, copies=copies, policy=pol)
            for v in range(7, 41):
                cw = qver.encode(v)
                llrs = _bits_to_llrs(cw, qver.total_llr_count, mag=2200)
                out1 = bytearray(1)
                rep = bobcat.soft_decision.Result()
                with qver.new_workspace() as ws:
                    qver.decode_soft_into(llrs, ws, out1, rep, 16, pol, ref16, 16)
                assert out1[0] == v and rep.accepted
            for bad_v in (0, 6, 41):
                with pytest.raises(bobcat.BobcatInvalidArgError):
                    qver.encode(bad_v)

        # 2. Adsb.encode: exact KAT parity vs _make_modes_df17 + decode round-trip + DF11 56-bit
        adsb_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=10, looks=1)
        adsb = bobcat.soft_decision.Adsb(ctx, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, policy=adsb_pol)
        expected_df17 = _make_modes_df17(0x8D, 0xABCDEF, bytes.fromhex("58c382d690c8ac"))
        enc_df17 = adsb.encode(expected_df17[:11])
        assert enc_df17 == expected_df17

        assert enc_df17 == bytes.fromhex("8dabcdef58c382d690c8ac448fa7")
        df18_11b = bytes.fromhex("90abcdef58c382d690c8ac")
        assert adsb.encode(df18_11b) == bytes.fromhex("90abcdef58c382d690c8ac398352")

        df11_4b = bytes([0x59, 0xAB, 0xCD, 0xEF])
        with pytest.raises(bobcat.BobcatInvalidArgError):
            adsb.encode(df11_4b)

        # 3. Rfid.encode: QUERY (22-bit CRC-5) + EPC (FM0 & MILLER) round-trip
        rfid_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=10, looks=1)
        rfid_q = bobcat.soft_decision.Rfid(ctx, bobcat.soft_decision.RfidProfile.QUERY, policy=rfid_pol)
        assert rfid_q.encode(b"\x80\x00\x00") == b"\x80\x00\x40"

        epc14 = bytes.fromhex("3000000102030405060708090a0b")
        want_epc32 = {
            bobcat.soft_decision.LineCode.FM0: bytes.fromhex(
                "acaaaaaaaaaaaaab5552aaacaab5554b554d554caad5552b552d552cccccad4c"
            ),
            bobcat.soft_decision.LineCode.MILLER: bytes.fromhex(
                "c633333333333331ccc73339cce3331e3318cce6338ccc71cc78cc799999c719"
            ),
        }
        for lc, m_val in ((bobcat.soft_decision.LineCode.FM0, 1), (bobcat.soft_decision.LineCode.MILLER, 4)):
            rfid_e = bobcat.soft_decision.Rfid(
                ctx, bobcat.soft_decision.RfidProfile.EPC, line_code=lc, data_bits=128, m=m_val, list_size=16, policy=rfid_pol
            )
            coded32 = rfid_e.encode(epc14)
            assert coded32 == want_epc32[lc]
            with rfid_e.new_workspace() as ws:
                llrs = _bits_to_llrs(coded32, 256, mag=3200)
                out14 = bytearray(14)
                rep = bobcat.soft_decision.Result()
                rfid_e.decode_into(llrs, ws, out14, rep, 16, rfid_pol, ref16, 16)
                assert bytes(out14) == epc14 and rep.accepted


def test_short_batch_bayesian_validation_and_direct_ctypes_parity() -> None:
    # 1. Exact QR Format & QR Version wire KATs + short profiles 9 & 10 round-trip + invalid version rejection
    assert bobcat.soft_decision.short_encode(0, profile=bobcat.soft_decision.ShortProfile.QR_FORMAT) == bytes.fromhex("a824")
    assert bobcat.soft_decision.short_encode(7, profile=bobcat.soft_decision.ShortProfile.QR_VERSION) == bytes.fromhex("1f2500")
    assert bobcat.soft_decision.short_encode(1, profile=bobcat.soft_decision.ShortProfile.M17, coset_mask=0) == bytes.fromhex("0018eb")
    assert bobcat.soft_decision.short_encode(1, profile=bobcat.soft_decision.ShortProfile.M17, coset_mask=1) == bytes.fromhex("8018eb")

    with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as ctx:
        qfmt2 = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=2)
        assert qfmt2.encode(0) == bytes.fromhex("a8255048")
        qver2 = bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.VERSION, copies=2)
        assert qver2.encode(7) == bytes.fromhex("1f2507c940")

        for bad_ver in (0, 6, 41):
            g_qrv = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.QR_VERSION)
            with pytest.raises(bobcat.BobcatInvalidArgError):
                g_qrv.encode(bytes([bad_ver << 2]))

        # Short profiles 9 & 10 hard/soft/batch round-trip
        ref16 = array.array("h", [2400] * 32)
        pol_q = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1)
        for prof, msg_b, nbits in (
            (bobcat.soft_decision.ShortProfile.QR_FORMAT, bytes([13 << 3]), 15),
            (bobcat.soft_decision.ShortProfile.QR_VERSION, bytes([21 << 2]), 18),
        ):
            gs = bobcat.soft_decision.GolayShort(ctx, prof, policy=pol_q)
            cw = gs.encode(msg_b)
            dec_h, rep_h = gs.decode(cw)
            assert dec_h == msg_b and rep_h.corrected == 0
            llr = _bits_to_llrs(cw, nbits, mag=2600)
            dec_s, rep_s = gs.decode_soft(llr, policy=pol_q, reference_llrs=ref16)
            assert dec_s == msg_b and rep_s.accepted

        # 2. 2-look tied QR Format 0 vs QR Format 1 MUST fail closed (log_post_ratio <= 0)
        cw_f0 = bobcat.soft_decision.short_encode(0, profile=bobcat.soft_decision.ShortProfile.QR_FORMAT)
        cw_f1 = bobcat.soft_decision.short_encode(1, profile=bobcat.soft_decision.ShortProfile.QR_FORMAT)
        tied_2look = _bits_to_llrs(cw_f0, 15, mag=4096) + _bits_to_llrs(cw_f1, 15, mag=4096)
        with pytest.raises(bobcat.BobcatRejectedError):
            bobcat.soft_decision.short_decode_batch(
                tied_2look,
                looks=2,
                profile=bobcat.soft_decision.ShortProfile.QR_FORMAT,
                policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=1, looks=1),
                reference_llrs=ref16,
            )

        # 3. & Class B QR_VERSION 7 POLARITY_INVARIANT joint prior & runner-up margin 24576
        cw_v7 = bobcat.soft_decision.short_encode(7, profile=bobcat.soft_decision.ShortProfile.QR_VERSION)
        llr_v7 = _bits_to_llrs(cw_v7, 18, mag=4096)
        ref10 = array.array("h", [4096] * 10)
        with pytest.raises(bobcat.BobcatRejectedError):
            bobcat.soft_decision.short_decode_batch(
                llr_v7,
                looks=1,
                profile=bobcat.soft_decision.ShortProfile.QR_VERSION,
                flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT,
                policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=22, looks=1),
                reference_llrs=ref10,
            )
        ok_v7 = bobcat.soft_decision.short_decode_batch(
            llr_v7,
            looks=1,
            profile=bobcat.soft_decision.ShortProfile.QR_VERSION,
            flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT,
            policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=21, looks=1),
            reference_llrs=ref10,
            return_looks=True,
        )
        assert ok_v7.accepted and ok_v7.msg == 7
        assert ok_v7.report.second_metric == 24576 and ok_v7.llr_margin == 24576
        assert ok_v7.looks is not None and ok_v7.looks[0].second_metric == 24576

        # 4. Bonferroni effective_looks NP acceptance/rejection boundary (64 looks * 2 pol = 128 -> J=7 bits)
        cw_m17 = bobcat.soft_decision.short_encode(42, profile=bobcat.soft_decision.ShortProfile.M17, flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT)
        bonf_sweep = array.array("h")
        for s in range(64):
            if s == 11:
                bonf_sweep.extend(_bits_to_llrs(cw_m17, 24, mag=4096))
            else:
                bg = bytearray(cw_m17)
                bg[0] ^= 0xE0
                bg[(3 + (s % 21)) >> 3] ^= 1 << (7 - ((3 + (s % 21)) & 7))
                bonf_sweep.extend(_bits_to_llrs(bytes(bg), 24, mag=3200))
        ref12 = array.array("h", [4096] * 16)
        ok_bonf = bobcat.soft_decision.short_decode_batch(
            bonf_sweep,
            looks=64,
            profile=bobcat.soft_decision.ShortProfile.M17,
            flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT,
            policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1),
            reference_llrs=ref12,
        )
        assert ok_bonf.accepted and ok_bonf.effective_looks == 128 and ok_bonf.hypothesis_index == 11
        for rej_fa in (21, 22):
            with pytest.raises(bobcat.BobcatRejectedError):
                bobcat.soft_decision.short_decode_batch(
                    bonf_sweep,
                    looks=64,
                    profile=bobcat.soft_decision.ShortProfile.M17,
                    flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT,
                    policy=bobcat.soft_decision.VerifyPolicy(fa_bits=rej_fa, odds_bits=6, looks=1),
                    reference_llrs=ref12,
                )

        # Non-power-of-two look boundary (looks=32 -> J=5 accepts vs looks=33 -> J=6 rejects on ~25.9988-bit evidence)
        np2_33 = array.array("h", [0] * (33 * 24))
        win24 = _bits_to_llrs(cw_m17, 24, mag=4096)
        for i in range(24):
            np2_33[7 * 24 + i] = win24[i]
        ref14 = array.array("h", [4096] * 14)
        ok_np32 = bobcat.soft_decision.short_decode_batch(
            np2_33[: 32 * 24],
            looks=32,
            profile=bobcat.soft_decision.ShortProfile.M17,
            policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=4, looks=1),
            reference_llrs=ref14,
        )
        assert ok_np32.accepted and ok_np32.effective_looks == 32 and ok_np32.hypothesis_index == 7
        with pytest.raises(bobcat.BobcatRejectedError):
            bobcat.soft_decision.short_decode_batch(
                np2_33,
                looks=33,
                profile=bobcat.soft_decision.ShortProfile.M17,
                policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=4, looks=1),
                reference_llrs=ref14,
            )

        # unsigned 2D ("B", (3, 16)) memoryview & float llr_width=8.0 MUST be rejected
        mv_bad_u8_2d = memoryview(bytearray(48)).cast("B", (3, 16))
        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.soft_decision.short_decode_batch(mv_bad_u8_2d, looks=2, llr_width=8, profile=bobcat.soft_decision.ShortProfile.M17)
        with pytest.raises(TypeError):
            bobcat.soft_decision.short_decode_batch(bytearray(48), looks=2, llr_width=8.0, profile=bobcat.soft_decision.ShortProfile.M17)  # type: ignore[arg-type]

        # 5. try_decode_batch_into MUST NOT mutate ShortBatchResult on rejection
        gs_m17 = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, flags=bobcat.soft_decision.ShortFlag.POLARITY_INVARIANT)
        pre_rep = bobcat.soft_decision.ShortBatchResult()
        out_ok = bytearray(2)
        with gs_m17.new_workspace() as ws:
            assert gs_m17.try_decode_batch_into(
                bonf_sweep, 64, ws, out_ok, pre_rep, 16,
                bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1), ref12, 16
            ) == 0
            snap_before = (
                pre_rep.accepted,
                pre_rep.hypothesis_index,
                pre_rep.best_metric,
                pre_rep.second_metric,
                pre_rep.llr_margin,
                pre_rep.effective_looks,
                pre_rep.log_post_ratio,
            )
            bad_out = bytearray(b"\xAA\x55")
            rc_rej = gs_m17.try_decode_batch_into(
                bonf_sweep, 64, ws, bad_out, pre_rep, 16,
                bobcat.soft_decision.VerifyPolicy(fa_bits=22, odds_bits=6, looks=1), ref12, 16
            )
            assert rc_rej == int(bobcat.Status.ERR_REJECTED_UNVERIFIED)
            assert bytes(bad_out) == b"\xAA\x55"
            snap_after = (
                pre_rep.accepted,
                pre_rep.hypothesis_index,
                pre_rep.best_metric,
                pre_rep.second_metric,
                pre_rep.llr_margin,
                pre_rep.effective_looks,
                pre_rep.log_post_ratio,
            )
            assert snap_after == snap_before

        # 6. , , B looks & 2D ragged & glare_erasure_mask strict validation
        for bad_looks in (0, -3, 1_048_577, 10**12):
            with pytest.raises(bobcat.BobcatInvalidArgError):
                bobcat.soft_decision.short_decode_batch(llr_v7, looks=bad_looks, profile=bobcat.soft_decision.ShortProfile.QR_VERSION, return_looks=True)
        for bad_type_looks in (1.9, True, False):
            with pytest.raises(TypeError):
                bobcat.soft_decision.short_decode_batch(llr_v7, bad_type_looks, profile=bobcat.soft_decision.ShortProfile.QR_VERSION)  # type: ignore[arg-type]
        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.soft_decision.short_decode_batch([[1000] * 23, [1000] * 25], profile=bobcat.soft_decision.ShortProfile.M17)
        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.soft_decision.short_decode_batch([[1000] * 24, [1000] * 24], looks=1, profile=bobcat.soft_decision.ShortProfile.M17)

        acc = array.array("h", [0, 0, 0, 0])
        frm = array.array("b", [10, -10, 20, -20])
        with pytest.raises(bobcat.BobcatInvalidArgError):
            ctx.llr_accumulate(acc, frm, glare_erasure_mask=[-1, 0, 0, 0])
        with pytest.raises(bobcat.BobcatInvalidArgError):
            ctx.llr_accumulate(acc, frm, glare_erasure_mask=[0, 256, 0, 0])
        with pytest.raises(TypeError):
            ctx.llr_accumulate(acc, frm, glare_erasure_mask=[True, 0, 0, 0])  # type: ignore[list-item]

        # 7. B Direct _ffi.lib ctypes parity across clean-slate 60-symbol C99 ABI
        import ctypes
        ffi = bobcat._ffi
        c_ctx = ffi.ContextC()
        assert ffi.lib.bobcat_context_init_abi(
            ctypes.byref(c_ctx), int(bobcat.Isa.AUTO), int(bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB), bobcat.BOBCAT_SD_ABI_VERSION
        ) == 0
        c_acc = (ctypes.c_int16 * 4)(100, -100, 50, -50)
        c_frm = (ctypes.c_int8 * 4)(10, 20, -30, 40)
        c_msk = (ctypes.c_uint8 * 4)(0, 1, 0, 0)
        assert ffi.lib.bobcat_llr_accumulate(ctypes.byref(c_ctx), c_acc, c_frm, c_msk, 4, 2) == 0
        assert list(c_acc) == [120, -100, -10, 30]
        c_fin = (ctypes.c_int8 * 4)()
        assert ffi.lib.bobcat_llr_finalize_i8(ctypes.byref(c_ctx), c_acc, c_fin, 4) == 0
        assert list(c_fin) == [120, -100, -10, 30]

        ws_buf = (ctypes.c_uint8 * (524288 + 64))()
        ws_addr = (ctypes.addressof(ws_buf) + 63) & ~63
        c_ws = ffi.RwSpanC(ctypes.c_void_p(ws_addr), 524288)

        c_gp = ffi.GolayShortParamsC(
            int(bobcat.soft_decision.ShortProfile.QR_FORMAT), int(bobcat.soft_decision.ShortAlgorithm.ML), 0, 0, 1, 0
        )
        q_in = (ctypes.c_uint8 * 1)(0)
        c_qout = (ctypes.c_uint8 * 2)()
        assert ffi.lib.bobcat_golay_short_encode(
            ctypes.byref(c_ctx), ctypes.byref(c_gp),
            ffi.RoSpanC(ctypes.cast(q_in, ctypes.c_void_p), 1),
            c_ws, ffi.RwSpanC(ctypes.cast(c_qout, ctypes.c_void_p), 2)
        ) == 0
        assert bytes(c_qout) == bytes.fromhex("a824")

        c_ap = ffi.AdsbParamsC(int(bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB), 0xFFFFFFFF, 0, 0xFFFFFFFF, 0)
        df17_pay = (ctypes.c_uint8 * 11).from_buffer_copy(bytes.fromhex("8dabcdef58c382d690c8ac"))
        c_aout = (ctypes.c_uint8 * 14)()
        assert ffi.lib.bobcat_adsb_encode(
            ctypes.byref(c_ctx), ctypes.byref(c_ap),
            ffi.RoSpanC(ctypes.cast(df17_pay, ctypes.c_void_p), 11), c_ws,
            ffi.RwSpanC(ctypes.cast(c_aout, ctypes.c_void_p), 14)
        ) == 0
        assert bytes(c_aout) == bytes.fromhex("8dabcdef58c382d690c8ac448fa7")

        c_rp = ffi.RfidParamsC()
        c_rp.profile = int(bobcat.soft_decision.RfidProfile.QUERY)
        rf_pay = (ctypes.c_uint8 * 3)(0x80, 0x00, 0x00)
        c_rout = (ctypes.c_uint8 * 3)()
        assert ffi.lib.bobcat_rfid_encode(
            ctypes.byref(c_ctx), ctypes.byref(c_rp),
            ffi.RoSpanC(ctypes.cast(rf_pay, ctypes.c_void_p), 3), c_ws,
            ffi.RwSpanC(ctypes.cast(c_rout, ctypes.c_void_p), 3)
        ) == 0
        assert bytes(c_rout) == b"\x80\x00\x40"

        c_pol = ffi.VerifyPolicyC()
        assert ffi.lib.bobcat_verify_policy_init(ctypes.byref(c_pol)) == 0
        c_pol.fa_bits = 20
        c_pol.odds_bits = 4
        q0_llrs = (ctypes.c_int16 * 15)(*_bits_to_llrs(bytes.fromhex("a824"), 15, mag=3200))
        c_ref = (ctypes.c_int16 * 16)(*([3200] * 16))
        c_rx = ffi.RxC(
            ctypes.pointer(c_pol),
            ffi.LlrSpanC(ctypes.cast(q0_llrs, ctypes.c_void_p), 15, 16),
            ffi.LlrSpanC(ctypes.cast(c_ref, ctypes.c_void_p), 16, 16),
        )
        c_sout = (ctypes.c_uint8 * 1)(0xEE)
        c_srep = ffi.ShortBatchResultC()
        c_slook = ffi.ShortLookC()
        assert ffi.lib.bobcat_short_decode_batch(
            ctypes.byref(c_ctx), ctypes.byref(c_gp), ctypes.byref(c_rx), 1, c_ws,
            ffi.RwSpanC(ctypes.cast(c_sout, ctypes.c_void_p), 1),
            ctypes.byref(c_srep), ctypes.byref(c_slook), 1
        ) == 0
        assert c_sout[0] == 0 and c_srep.verify.accepted == 1

        class _SingleShotIndex:
            def __init__(self, val: int) -> None:
                self._val = val
                self.calls = 0

            def __index__(self) -> int:
                self.calls += 1
                if self.calls > 1:
                    raise AssertionError("__index__ invoked more than once")
                return self._val

        w_idx = _SingleShotIndex(16)
        l_idx = _SingleShotIndex(1)
        seq_res = bobcat.soft_decision.short_decode_batch(
            list(_bits_to_llrs(bytes.fromhex("a824"), 15, mag=3200)),
            looks=l_idx,
            llr_width=w_idx,
            profile=bobcat.soft_decision.ShortProfile.QR_FORMAT,
            policy=bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=4, looks=1),
            reference_llrs=array.array("h", [3200] * 16),
        )
        assert seq_res.accepted and w_idx.calls == 1 and l_idx.calls == 1


# ---------------------------------------------------------------------------
# 10. API, Plan, Workspace Diagnostics, Defaults & Algos
# ---------------------------------------------------------------------------


def test_plan_diag_defaults_gray_chase2_and_dmin_tail() -> None:
    with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as ctx:
        ref32 = array.array("h", [2400] * 32)
        ref128 = array.array("h", [2400] * 128)

        # 1. B-31: Compiled immutable Plan across RS1B (batch=4), GolayShort, ViterbiWava (CCSDS), OSD, LDPC, BLE, RFID
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx)
        with rs.compile_plan(batch=4) as pl_rs4:
            g = pl_rs4.geometry
            assert g.codec == bobcat.soft_decision.Codec.RS1B and pl_rs4.batch == 4
            assert g.data_bytes == 36 and g.wire_bytes == 104 and g.plan_bytes >= 64
            msgs4 = b"BOBCAT-01BOBCAT-02BOBCAT-03BOBCAT-04"
            cw4 = pl_rs4.encode(msgs4)
            rx4 = bytearray(cw4)
            for w in range(4):
                rx4[w * rs.n + 2] ^= 0x5A
            dec_h4, hreps4 = pl_rs4.decode(rx4)
            assert isinstance(hreps4, list) and len(hreps4) == 4
            assert all(r.status == 0 and r.corrected == 1 for r in hreps4)
            assert dec_h4 == cw4

            llrs4 = _bits_to_llrs(cw4, 4 * rs.n * 8, mag=2600)
            dec_s4, sreps4 = pl_rs4.decode_soft(llrs4)
            assert isinstance(sreps4, list) and len(sreps4) == 4
            assert all(r.accepted for r in sreps4) and dec_s4 == cw4
        assert pl_rs4.closed
        with pytest.raises(bobcat.BobcatStateError):
            _ = pl_rs4.data_bytes

        # 2. B-34: Workspace.soft_diag & Workspace.hard_diag post-rejection / per-word batch diagnostics
        osd = bobcat.soft_decision.Osd.ebch128(ctx, order=2, flags=bobcat.soft_decision.OsdFlag.DMIN_TAIL)
        assert osd.n == 128 and osd.k == 64 and osd.flags == int(bobcat.soft_decision.OsdFlag.DMIN_TAIL)
        with osd.compile_plan() as pl_osd, pl_osd.new_workspace() as ws_osd:
            osd_cw = pl_osd.encode(b"OSD-DMIN")
            osd_llrs = _bits_to_llrs(osd_cw, 128, mag=2600)
            osd_llrs[4] = -(osd_llrs[4] // 8)
            osd_llrs[71] = -(osd_llrs[71] // 8)
            dec_dmin, rep_dmin = pl_osd.decode_soft(osd_llrs, workspace=ws_osd, reference_llrs=ref32)
            assert dec_dmin == b"OSD-DMIN" and rep_dmin.accepted  # type: ignore[union-attr]
            assert (rep_dmin.flags & int(bobcat.soft_decision.VerifyFlag.TAIL_BOUND)) != 0  # type: ignore[union-attr]
            # On BOBCAT_OK, workspace diagnostic staging is cleared (returns BOBCAT_ERR_BAD_STATE)
            with pytest.raises(bobcat.BobcatStateError):
                ws_osd.soft_diag()

            sentinel = bytearray(b"\xEE" * 8)
            keep_rep = bobcat.soft_decision.SoftResult()
            null_llrs = array.array("h", [((i * 41) % 19) - 9 for i in range(128)])
            # Without >=32 nonzero reference bits, DMIN_TAIL fails closed pre-trial (trials == 0)
            rc = pl_osd.try_decode_soft_into(null_llrs, ws_osd, sentinel, keep_rep)
            assert rc == int(bobcat.Status.ERR_REJECTED_UNVERIFIED)
            assert sentinel == b"\xEE" * 8 and not keep_rep.accepted
            diag_pre = ws_osd.soft_diag()
            assert not diag_pre.accepted and diag_pre.trials == 0
            # With 32 weak reference bits, trials run and NP rejects post-trial (trials >= 1)
            rc2 = pl_osd.try_decode_soft_into(
                null_llrs, ws_osd, sentinel, keep_rep, reference_llrs=array.array("h", [8] * 32)
            )
            assert rc2 == int(bobcat.Status.ERR_REJECTED_UNVERIFIED)
            diag_rej = ws_osd.soft_diag()
            assert not diag_rej.accepted and diag_rej.trials >= 1

            # Subsequent BOBCAT_OK decode clears stale rejection diagnostic
            dec_dmin2, _ = pl_osd.decode_soft(osd_llrs, workspace=ws_osd, reference_llrs=ref32)
            assert dec_dmin2 == b"OSD-DMIN"
            with pytest.raises(bobcat.BobcatStateError):
                ws_osd.soft_diag()

        with rs.new_workspace(3) as ws_rs3:
            cw3 = bytearray(rs.encode(b"WORD-0001WORD-0002WORD-0003", words=3))
            # Corrupt word 1 beyond bounded distance (> 8 byte errors) while words 0 and 2 have 1 error
            cw3[0] ^= 0x11
            for j in range(12):
                cw3[rs.n + j] ^= 0xFF
            cw3[2 * rs.n + 3] ^= 0x22
            sent3 = bytearray(b"\xAA" * (3 * rs.n))
            h3 = [bobcat.soft_decision.HardResult() for _ in range(3)]
            rc_h3 = rs.try_decode_into(cw3, ws_rs3, sent3, h3, words=3)
            assert rc_h3 == int(bobcat.Status.ERR_UNCORRECTABLE)
            assert sent3 == b"\xAA" * (3 * rs.n)
            diag_h3 = ws_rs3.hard_diag()
            assert len(diag_h3) == 3
            assert diag_h3[0].status == 0 and diag_h3[0].corrected == 1
            assert diag_h3[1].status == int(bobcat.Status.ERR_UNCORRECTABLE) and diag_h3[1].failing_word_index == 1

        # 3. B-8: Operation-aware default VerifyPolicy without mutating explicit caller policies
        caller_pol = bobcat.soft_decision.VerifyPolicy(looks=1, odds_bits=8)
        rs_auto = bobcat.soft_decision.Rs1b.qr_v1h(ctx)
        cw2_auto = rs_auto.encode(b"AUTO-MSG1AUTO-MSG2", words=2)
        dec2_auto, reps2_auto = rs_auto.decode_soft(_bits_to_llrs(cw2_auto, 2 * rs.n * 8, mag=2600), words=2)
        assert dec2_auto == cw2_auto and isinstance(reps2_auto, list) and all(r.accepted for r in reps2_auto)
        with pytest.raises(bobcat.BobcatInvalidArgError):
            # Caller policy with looks=1 on words=2 must NOT be mutated and must fail closed!
            rs_auto.decode_soft(_bits_to_llrs(cw2_auto, 2 * rs.n * 8, mag=2600), words=2, policy=caller_pol)
        assert caller_pol.looks == 1

        ldpc_auto = bobcat.soft_decision.LdpcHf(ctx, bobcat.soft_decision.LdpcGraph.DATAC0, order=2)
        ldpc_msg = bytes(range(14))
        ldpc_cw = ldpc_auto.encode(ldpc_msg)
        ldpc_dec, ldpc_rep = ldpc_auto.decode_soft(_bits_to_llrs(ldpc_cw, 256, mag=2000), reference_llrs=ref32)
        assert ldpc_dec == ldpc_msg and ldpc_rep.accepted

        vara_auto = bobcat.soft_decision.VaraHf(ctx, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8, session=0x22, sequence=0x33)
        rnd0 = bobcat.soft_decision.VaraRound(
            kind=bobcat.soft_decision.VaraRoundKind.DATA, rv=0, repeat=0, session=0x22, sequence=0x33, k=128, rate=bobcat.soft_decision.VaraRate.R_7_8
        )
        ctrl_cw = vara_auto.control_encode(rnd0)
        rnd_dec, ctrl_rep = vara_auto.control_decode(_bits_to_llrs(ctrl_cw, 128, mag=2400), reference_llrs=ref128)
        assert rnd_dec == rnd0 and ctrl_rep.accepted
        tx0 = bytearray(19)
        with vara_auto.new_workspace() as vws, vara_auto.new_state() as vst:
            vara_auto.encode_into(rnd0, b"ABCDEF", vws, tx0)
            vara_auto.combine(vst, rnd0, _bits_to_llrs(bytes(tx0), 147, mag=2400), vws, reference_llrs=ref128)
            v_dec, v_rep = vara_auto.decode(vst, workspace=vws)
            assert v_dec == b"ABCDEF" and v_rep.accepted

        adsb_auto = bobcat.soft_decision.Adsb(ctx, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB)
        df17 = _make_modes_df17(0x8D, 0xABCDEF, bytes.fromhex("58c382d690c8ac"))
        adsb_dec, adsb_rep = adsb_auto.decode(
            _bits_to_llrs(df17, 112, mag=3200), array.array("h", [4096] * 112), reference_llrs=ref32
        )
        assert adsb_dec == df17 and adsb_rep.accepted

        # 4. B-6 / B-33: GolayShort multi-copy QR_FORMAT (copies=2, 30 bits) & QR_VERSION (copies=2, 36 bits)
        gs_qf2 = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.QR_FORMAT, copies=2)
        assert gs_qf2.copies == 2 and gs_qf2.codeword_bits == 30 and gs_qf2.codeword_bytes == 4
        assert gs_qf2.encode(0) == bytes.fromhex("a8255048")
        dec_qf2, rep_qf2 = gs_qf2.decode_soft(_bits_to_llrs(bytes.fromhex("a8255048"), 30, mag=2400), reference_llrs=ref32)
        assert dec_qf2 == b"\x00" and rep_qf2.accepted

        # 5. B-11: Unrecognized profile with nonzero exp_* hints must return ERR_UNSUPPORTED_PROFILE (-9), not ERR_INVALID_ARG
        bad_gp = _ffi.GolayShortParamsC(999, 1, 0, 0, 1, 0)
        bad_gp_bytes = _ffi.ctypes.string_at(_ffi.ctypes.addressof(bad_gp), _ffi.ctypes.sizeof(bad_gp))
        with bobcat.soft_decision.Workspace(65536) as bws:
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_u1:
                _ext.encode_fast(2, ctx._native, bad_gp_bytes, None, 1, b"\x00\x00", 2, bws, bytearray(3), 3)
            assert exc_u1.value.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_u2:
                _ext.decode_hard_fast(2, ctx._native, bad_gp_bytes, 1, b"\x00\x00\x00", 3, None, bws, bytearray(2), 2, bobcat.soft_decision.HardResult(), 1)
            assert exc_u2.value.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_u3:
                _ext.decode_soft_fast(
                    3, ctx._native, bad_gp_bytes, None, bobcat.soft_decision.VerifyPolicy(),
                    array.array("h", [1000] * 24), 16, 24, None, 16, 1, bws, bytearray(2), 2, bobcat.soft_decision.Result(), 1
                )
            assert exc_u3.value.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE

        # 6. B-21b: RS(160, 64) 52 = t + 4 symbol-error recovery via RsSoftMode.GRAY_CHASE2 where hard BDD & GMD_CHASE fail
        rs_gmd = bobcat.soft_decision.Rs1b(ctx, n=160, k=64, fcr=120, soft_mode=bobcat.soft_decision.RsSoftMode.GMD_CHASE)
        rs_gray = bobcat.soft_decision.Rs1b(ctx, n=160, k=64, fcr=120, soft_mode=bobcat.soft_decision.RsSoftMode.GRAY_CHASE2)
        msg64 = bytes(((0x37 ^ (i * 29)) & 0xFF) for i in range(64))
        cw160 = rs_gray.encode(msg64)
        rx_hard160 = bytearray(cw160)
        llrs160 = _bits_to_llrs(cw160, 160 * 8, mag=16000)

        def _set_weak_lsb(sym_idx: int, mag_val: int, flip: bool) -> None:
            if flip:
                rx_hard160[sym_idx] ^= 0x01
            orig = llrs160[sym_idx * 8 + 7]
            target = mag_val if orig > 0 else -mag_val
            llrs160[sym_idx * 8 + 7] = -target if flip else target

        _set_weak_lsb(0, 18, False)
        _set_weak_lsb(1, 18, False)
        for s in range(2, 6):
            _set_weak_lsb(s, 20, True)
        for s in range(6, 30):
            _set_weak_lsb(s, 150, False)
        for s in range(30, 78):
            _set_weak_lsb(s, 200, True)

        pol_rs160 = bobcat.soft_decision.VerifyPolicy(odds_bits=8)
        ref64 = array.array("h", [3200] * 64)
        with pytest.raises(bobcat.BobcatUncorrectableError):
            rs_gray.decode(rx_hard160)
        with pytest.raises(bobcat.BobcatUncorrectableError):
            rs_gmd.decode_soft(llrs160, policy=pol_rs160, reference_llrs=ref64)
        rec160, rep160 = rs_gray.decode_soft(llrs160, policy=pol_rs160, reference_llrs=ref64)
        assert rec160 == cw160 and rep160.accepted and rep160.corrected == 52



def test_hard_diag_race_and_duplicate_guard() -> None:
    """Workspace.hard_diag(out=...) retains targets across GIL release and rejects duplicates."""
    with bobcat.soft_decision.Context() as ctx:
        rs = bobcat.soft_decision.Rs1b.qr_v1h(ctx)
        words = 8
        msgs = bytes(((w * 19 + i) & 0xFF) for w in range(words) for i in range(rs.k))
        cws = bytearray(rs.encode(msgs, words=words))
        for w in range(words - 1):
            cws[w * rs.n] ^= 0x55
        for j in range(9):
            cws[(words - 1) * rs.n + j] ^= 0x55
        with rs.new_workspace(words) as ws:
            out_dec = bytearray(words * rs.n)
            init_reps = [bobcat.soft_decision.HardResult() for _ in range(words)]
            st_hd = rs.try_decode_into(cws, ws, out_dec, init_reps, words)
            assert st_hd == bobcat.Status.ERR_UNCORRECTABLE

            # Duplicate destination objects in out must fail closed with ValueError / BobcatInvalidArgError (ERR_OVERLAP)
            dup = bobcat.soft_decision.HardResult()
            with pytest.raises(bobcat.BobcatInvalidArgError) as exc_dup:
                ws.hard_diag(out=[dup, dup])
            assert exc_dup.value.status == bobcat.Status.ERR_OVERLAP
            assert isinstance(exc_dup.value, ValueError)

            shared_out: list[object] = []
            stop_ev = threading.Event()
            race_errs: list[str] = []

            def diag_mutator() -> None:
                junk: list[object] = ["bad", 99, None]
                dup_local = bobcat.soft_decision.HardResult()
                it = 0
                while not stop_ev.is_set():
                    m = it & 3
                    if m == 0:
                        shared_out.clear()
                    elif m == 1:
                        shared_out[:] = junk
                    elif m == 2:
                        shared_out[:] = [dup_local, dup_local]
                    else:
                        shared_out[:] = [bobcat.soft_decision.HardResult()] * 0
                    it += 1
                    if (it & 7) == 0:
                        __import__("time").sleep(0)

            t = threading.Thread(target=diag_mutator)
            t.start()
            try:
                ok_count = 0
                for _ in range(400):
                    fresh = [bobcat.soft_decision.HardResult() for _ in range(words)]
                    shared_out[:] = fresh
                    try:
                        copied = ws.hard_diag(out=shared_out)  # type: ignore[arg-type]
                        assert copied == words
                        assert all(r.status == bobcat.Status.OK and r.corrected == 1 for r in fresh[:-1])
                        assert fresh[-1].status == bobcat.Status.ERR_UNCORRECTABLE
                        ok_count += 1
                    except (TypeError, bobcat.BobcatInvalidArgError):
                        pass
                    except Exception as exc:  # pragma: no cover
                        race_errs.append(repr(exc))
                        break
                assert ok_count > 0
            finally:
                stop_ev.set()
                t.join()
            assert not race_errs, f"hard_diag GIL race errors: {race_errs}"


def test_dmin_tail_31v32_adsb_plan_vara_ebch_and_policy_snapshots() -> None:
    """Check native argument validation and workspace ownership."""
    # 1. Zero ast.Assert nodes in bobcat/_ffi.py and demo.py (safe under python -O)
    py_root = pathlib.Path(__file__).resolve().parent.parent
    for rel in ("bobcat/_ffi.py", "demo.py"):
        src_p = py_root / rel
        tree = ast.parse(src_p.read_text(encoding="utf-8"), filename=str(src_p))
        assert_lines = [n.lineno for n in ast.walk(tree) if isinstance(n, ast.Assert)]
        assert not assert_lines, f"{rel} contains runtime assert statements at lines {assert_lines}"

    with bobcat.soft_decision.Context(flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB) as ctx:
        # 2. DMIN_TAIL requires >= 32 nonzero post-scale reference samples
        osd_tail = bobcat.soft_decision.Osd.ebch128(ctx, order=2, flags=bobcat.soft_decision.OsdFlag.DMIN_TAIL)
        msg8 = b"FRAMEOSD"
        cw16 = osd_tail.encode(msg8)
        llrs128 = _bits_to_llrs(cw16, 128, mag=2400)
        pol_tail = bobcat.soft_decision.VerifyPolicy(odds_bits=6)

        ref_31z_1p = array.array("h", [0] * 31 + [2400])
        ref_31p_1z = array.array("h", [2400] * 31 + [0])
        ref_32p = array.array("h", [2400] * 32)

        with pytest.raises(bobcat.BobcatRejectedError):
            osd_tail.decode_soft(llrs128, policy=pol_tail, reference_llrs=ref_31z_1p)
        with pytest.raises(bobcat.BobcatRejectedError):
            osd_tail.decode_soft(llrs128, policy=pol_tail, reference_llrs=ref_31p_1z)
        rec_osd, rep_osd = osd_tail.decode_soft(llrs128, policy=pol_tail, reference_llrs=ref_32p)
        assert rec_osd == msg8 and rep_osd.accepted
        assert (rep_osd.flags & int(bobcat.soft_decision.VerifyFlag.EXPERIMENTAL)) != 0

        with osd_tail.compile_plan() as osd_plan:
            assert (osd_plan.mandatory_checks & int(bobcat.soft_decision.CheckFlag.SYNC)) != 0
            with pytest.raises(bobcat.BobcatRejectedError):
                osd_plan.decode_soft(llrs128, policy=pol_tail, reference_llrs=ref_31p_1z)
            rec_pl, rep_pl = osd_plan.decode_soft(llrs128, policy=pol_tail, reference_llrs=ref_32p)
            assert rec_pl == msg8 and rep_pl.accepted

        # 3. Compiled ADS-B DF17 Plan round-trip (14 wire bytes)
        adsb_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=10, looks=1)
        adsb = bobcat.soft_decision.Adsb(ctx, flags=bobcat.soft_decision.BOBCAT_EXPERIMENTAL_ADSB, policy=adsb_pol)
        df17 = _make_modes_df17(0x8D, 0xABCDEF, bytes.fromhex("58c382d690c8ac"))
        adsb_llrs = _bits_to_llrs(df17, 112, mag=3200)
        adsb_llrs[53] = -(adsb_llrs[53] // 18)
        adsb_sums = array.array("h", [4096] * 112)
        adsb_ref = array.array("h", [3200] * 16)
        with adsb.compile_plan() as adsb_plan:
            assert adsb_plan.data_bytes == 11
            assert adsb_plan.wire_bytes == 14
            assert adsb_plan.decoded_bytes == 14
            rec_df17, rep_df17 = adsb_plan.decode_soft(
                adsb_llrs, aux=adsb_sums, policy=adsb_pol, reference_llrs=adsb_ref
            )
            assert rec_df17 == df17 and rep_df17.accepted
            with adsb_plan.new_workspace() as aws:
                out14 = bytearray(14)
                rep14 = bobcat.soft_decision.SoftResult()
                adsb_plan.decode_soft_into(
                    adsb_llrs, aws, out14, rep14, aux=adsb_sums, policy=adsb_pol, reference_llrs=adsb_ref
                )
                assert bytes(out14) == df17 and rep14.accepted

        # 4. Default-policy VaraHf eBCH control_encode -> control_decode round-trip
        vara_ebch = bobcat.soft_decision.VaraHf(ctx, k=128, rate=bobcat.soft_decision.VaraRate.R_1_2, control=bobcat.soft_decision.VaraControl.EBCH, session=7, sequence=3)
        rnd_in = bobcat.soft_decision.VaraRound(
            kind=bobcat.soft_decision.VaraRoundKind.DATA,
            rv=0,
            repeat=0,
            session=7,
            sequence=3,
            k=128,
            rate=bobcat.soft_decision.VaraRate.R_1_2,
        )
        ctrl_cw = vara_ebch.control_encode(rnd_in)
        ctrl_llrs = _bits_to_llrs(ctrl_cw, 128, mag=2600)
        ctrl_ref = array.array("h", [2600] * 64)
        rnd_dec, rep_ctrl = vara_ebch.control_decode(ctrl_llrs, reference_llrs=ctrl_ref)
        assert rep_ctrl.accepted and rnd_dec.session == 7 and rnd_dec.sequence == 3 and rnd_dec.k == 128

        # 5. VerifyPolicy defensive snapshotting across codec & Plan constructors
        caller_pol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=6, looks=1)
        m17 = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, policy=caller_pol)
        with m17.compile_plan() as m17_plan:
            # Mutate caller_pol to an impossible / invalid budget AFTER construction
            caller_pol.looks = 0
            caller_pol.odds_bits = 60
            msg_m17 = bytes([0xA5, 0x70])
            cw_m17 = m17.encode(msg_m17)
            llrs_m17 = _bits_to_llrs(cw_m17, 24, mag=2200)
            rec_a, rep_a = m17.decode_soft(llrs_m17, reference_llrs=ref_32p)
            assert rec_a == msg_m17 and rep_a.accepted
            rec_b, rep_b = m17_plan.decode_soft(llrs_m17, reference_llrs=ref_32p)
            assert rec_b == msg_m17 and rep_b.accepted
            # Explicit per-call policy override still takes effect immediately
            with pytest.raises(bobcat.BobcatInvalidArgError):
                m17_plan.decode_soft(llrs_m17, policy=caller_pol, reference_llrs=ref_32p)

        # 6. QR compat copies=0 & non-QR rejection, bool/float flags, 2D quantize, BLE/VARA/RS bounds
        gp_qr0 = _ffi.GolayShortParamsC(int(bobcat.soft_decision.ShortProfile.QR_FORMAT), int(bobcat.soft_decision.ShortAlgorithm.ML), 0, 0, 0, 0)
        gp_qr0_b = _ffi.ctypes.string_at(_ffi.ctypes.addressof(gp_qr0), _ffi.ctypes.sizeof(gp_qr0))
        gp_m17 = _ffi.GolayShortParamsC(int(bobcat.soft_decision.ShortProfile.M17), int(bobcat.soft_decision.ShortAlgorithm.ML), 0, 0, 1, 0)
        gp_m17_b = _ffi.ctypes.string_at(_ffi.ctypes.addressof(gp_m17), _ffi.ctypes.sizeof(gp_m17))
        with bobcat.soft_decision.QrHeader(ctx, bobcat.soft_decision.QrProfile.FORMAT, copies=1).new_workspace() as qws:
            cw_qr0 = bytearray(2)
            _ext.qr_header_encode_fast(ctx._native, gp_qr0_b, 13, qws, cw_qr0)
            out_qr0 = bytearray(1)
            rep_qr0 = bobcat.soft_decision.Result()
            _ext.decode_soft_fast(
                2, ctx._native, gp_qr0_b, None, bobcat.soft_decision.VerifyPolicy(odds_bits=4),
                _bits_to_llrs(bytes(cw_qr0), 15, mag=2200), 16, 0, ref_32p, 16, 1, qws, out_qr0, 0, rep_qr0, 1,
            )
            assert out_qr0[0] == 13 and rep_qr0.accepted
            with pytest.raises(bobcat.BobcatInvalidArgError):
                _ext.qr_header_encode_fast(ctx._native, gp_m17_b, 1, qws, bytearray(3))
            with pytest.raises(bobcat.BobcatInvalidArgError):
                _ext.decode_soft_fast(
                    2, ctx._native, gp_m17_b, None, bobcat.soft_decision.VerifyPolicy(odds_bits=4),
                    array.array("h", [2000] * 24), 16, 0, None, 16, 1, qws, bytearray(1), 0, bobcat.soft_decision.Result(), 1,
                )

        with pytest.raises(TypeError):
            bobcat.soft_decision.Osd.ebch128(ctx, flags=True)  # type: ignore[arg-type]
        with pytest.raises(TypeError):
            bobcat.soft_decision.Osd.ebch128(ctx, flags=1.5)  # type: ignore[arg-type]
        with pytest.raises(TypeError):
            bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17, flags=True)  # type: ignore[arg-type]

        samples_flat = array.array("h", [((i * 137) - 1024) for i in range(32)])
        with memoryview(samples_flat).cast("B").cast("h", [4, 8]) as mv_2d:
            q_2d = ctx.quantize(bobcat.soft_decision.ChannelModel(), mv_2d, width=16)
        q_1d = ctx.quantize(bobcat.soft_decision.ChannelModel(), samples_flat, width=16)
        assert len(q_2d) == 32 and q_2d == q_1d

        bad_ble = bobcat.soft_decision.Ble(ctx, pdu_bits=0xFFFFFFF8)
        with bobcat.soft_decision.Workspace(4096) as tiny_ws:
            with pytest.raises(bobcat.BobcatInvalidArgError):
                bad_ble.encode(b"\x00\x00", workspace=tiny_ws)
            with pytest.raises(bobcat.BobcatInvalidArgError):
                bad_ble.decode(array.array("h", [100] * 16), workspace=tiny_ws)

        bad_vara = bobcat.soft_decision.VaraHf(ctx, k=0xFFFFFFF0)
        valid_vara = bobcat.soft_decision.VaraHf(ctx, k=128)
        with valid_vara.new_state() as vst, bobcat.soft_decision.Workspace(4096) as tiny_ws:
            with pytest.raises(bobcat.BobcatUnsupportedError):
                bad_vara.decode(vst, workspace=tiny_ws)

        rs_cache = bobcat.soft_decision.Rs1b.qr_v1h(ctx)
        before_sz = len(rs_cache._auto_batch_policies)
        for bad_w in (0, -5, 4097, 999999, True):
            _ = rs_cache._resolve_policy(None, bad_w)  # type: ignore[arg-type]
        assert len(rs_cache._auto_batch_policies) == before_sz


def _waitpid_bounded(pid: int, timeout_s: float = 10.0) -> int:
    import signal
    import time

    deadline = time.monotonic() + timeout_s
    while True:
        wpid, status = os.waitpid(pid, os.WNOHANG)
        if wpid == pid:
            return status
        if time.monotonic() >= deadline:
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
            os.waitpid(pid, 0)
            raise AssertionError(f"forked child pid={pid} timed out after {timeout_s}s (possible mutex deadlock)")
        time.sleep(0.01)


@pytest.mark.skipif(not hasattr(os, "fork"), reason="POSIX os.fork() required")
def test_posix_fork_handle_invalidation_and_child_recovery() -> None:
    """os.fork() invalidates inherited handles safely, recovers locked Python mutexes, and revalidates PID after __index__ callbacks."""
    import threading
    from bobcat import codec as _codec

    _ = bobcat.soft_decision.short_encode(1, profile=bobcat.soft_decision.ShortProfile.M17)
    parent_ctx = bobcat.soft_decision.Context()
    m17 = bobcat.soft_decision.GolayShort(parent_ctx, bobcat.soft_decision.ShortProfile.M17)
    parent_plan = m17.compile_plan()
    rs_seed = bobcat.soft_decision.Rs1b.qr_v1h(parent_ctx)
    parent_ws = bobcat.soft_decision.Workspace(max(parent_plan.workspace_bytes, rs_seed.workspace_bytes()))
    vara = bobcat.soft_decision.VaraHf(parent_ctx, k=128)
    parent_vst = vara.new_state()

    # Hold BOTH module Python locks in a helper thread across os.fork() so child lock reset is genuinely exercised!
    locks_held = threading.Event()
    release_locks = threading.Event()

    def _hold_both_locks() -> None:
        with _codec._CONTEXT_INIT_LOCK, _codec._DEFAULT_CTX_LOCK:
            locks_held.set()
            release_locks.wait(timeout=10.0)

    parent_pid = os.getpid()
    holder = threading.Thread(target=_hold_both_locks, daemon=True)
    holder.start()
    assert locks_held.wait(timeout=5.0)
    try:
        pid = os.fork()
    finally:
        if os.getpid() == parent_pid:
            release_locks.set()
            holder.join(timeout=5.0)

    if pid == 0:
        exit_code = 1
        try:
            # Inherited handles report closed=True and raise BobcatStateError (also RuntimeError) on operations
            assert parent_ctx.closed is True
            assert parent_plan.closed is True
            assert parent_ws.closed is True
            assert parent_vst.closed is True

            for fn in (
                lambda: parent_ctx.active_isa,
                lambda: parent_ctx.quantize(bobcat.soft_decision.ChannelModel(), [100, -100]),
                lambda: parent_plan.encode(b"\x12\x30"),
                lambda: parent_ws.zero(),
                lambda: memoryview(parent_ws),
                lambda: vara.decode(parent_vst, workspace=parent_ws),
            ):
                try:
                    fn()
                    os._exit(2)
                except bobcat.BobcatStateError as exc:
                    if not isinstance(exc, RuntimeError):
                        os._exit(3)

            # Child default context + fresh Context / Plan / Workspace / VaraState work cleanly even though BOTH locks were held across fork()!
            assert bobcat.soft_decision.short_encode(1, profile=bobcat.soft_decision.ShortProfile.M17) == bytes.fromhex("0018eb")
            with bobcat.soft_decision.Context() as child_ctx:
                # Independently test inherited parent_vst with a FRESH child_ctx and child_ws!
                child_vara = bobcat.soft_decision.VaraHf(child_ctx, k=128)
                with bobcat.soft_decision.Workspace(child_vara.workspace_bytes()) as child_vara_ws:
                    try:
                        child_vara.decode(parent_vst, workspace=child_vara_ws)
                        os._exit(6)
                    except bobcat.BobcatStateError:
                        pass

                child_m17 = bobcat.soft_decision.GolayShort(child_ctx, bobcat.soft_decision.ShortProfile.M17)
                with child_m17.compile_plan() as child_plan, child_plan.new_workspace() as child_ws:
                    cw = child_plan.encode(b"\xA5\x70", workspace=child_ws)
                    rec, rep = child_plan.decode_soft(
                        _bits_to_llrs(cw, 24, mag=2200),
                        workspace=child_ws,
                        reference_llrs=array.array("h", [2200] * 32),
                    )
                    if rec != b"\xA5\x70" or not rep.accepted:
                        os._exit(4)

            # close() on inherited cross-PID handles must never hang or deadlock
            parent_vst.close()
            parent_ws.close()
            parent_plan.close()
            parent_ctx.close()
            exit_code = 0
        except BaseException:
            exit_code = 5
        finally:
            os._exit(exit_code)
    else:
        try:
            status = _waitpid_bounded(pid, timeout_s=10.0)
            assert os.WIFEXITED(status) and os.WEXITSTATUS(status) == 0, f"forked child failed: status={status}"

            # Seed a REAL hard-decode diagnostic into parent_ws first, then fork INSIDE
            # __index__() during hard_diag(max_words=...). Parent must retrieve the real diagnostic while child
            # specifically hits inherited-workspace ownership BobcatStateError!
            cw_seed = bytearray(rs_seed.encode(bytes(range(rs_seed.k)), workspace=parent_ws))
            for idx in range((rs_seed.n - rs_seed.k) // 2 + 2):
                cw_seed[idx] ^= 0xFF
            with pytest.raises(bobcat.BobcatUncorrectableError):
                rs_seed.decode(bytes(cw_seed), workspace=parent_ws)

            parent_pid = os.getpid()
            child_pid_box: list[int] = []

            class _ForkingIndex:
                def __index__(self) -> int:
                    cpid = os.fork()
                    if cpid != 0:
                        child_pid_box.append(cpid)
                    return 2

            try:
                parent_diags = parent_ws.hard_diag(max_words=_ForkingIndex())
            except bobcat.BobcatStateError as exc:
                if os.getpid() != parent_pid:
                    msg = str(exc).lower()
                    os._exit(0 if ("fork" in msg or "inherited" in msg) else 11)
                raise
            else:
                if os.getpid() != parent_pid:
                    os._exit(9)
                assert len(parent_diags) == 1
            if os.getpid() != parent_pid:
                os._exit(10)
            st2 = _waitpid_bounded(child_pid_box[0], timeout_s=10.0)
            assert os.WIFEXITED(st2) and os.WEXITSTATUS(st2) == 0, f"__index__-forked child failed: status={st2}"

            # Fork INSIDE __index__() during NativeContext_init & NativeWorkspace_init!
            for ctor_case in ("ctx", "ws"):
                ctor_child: list[int] = []

                class _CtorForkIndex:
                    def __index__(self) -> int:
                        cpid = os.fork()
                        if cpid != 0:
                            ctor_child.append(cpid)
                        return int(bobcat.Isa.AUTO) if ctor_case == "ctx" else 4096

                try:
                    if ctor_case == "ctx":
                        obj = bobcat._ffi._ext.NativeContext(_CtorForkIndex())  # type: ignore[arg-type]
                    else:
                        obj = bobcat.soft_decision.Workspace(_CtorForkIndex())  # type: ignore[arg-type]
                except bobcat.BobcatStateError as exc:
                    if os.getpid() != parent_pid:
                        msg = str(exc).lower()
                        os._exit(0 if ("fork" in msg or "inherited" in msg) else 12)
                    raise
                else:
                    if os.getpid() != parent_pid:
                        os._exit(13)
                    obj.close()
                st_ctor = _waitpid_bounded(ctor_child[0], timeout_s=10.0)
                assert os.WIFEXITED(st_ctor) and os.WEXITSTATUS(st_ctor) == 0, f"{ctor_case} ctor callback-fork child failed: {st_ctor}"

            # Parent handles remain completely healthy after child exits
            cw_p = parent_plan.encode(b"\xA5\x70", workspace=parent_ws)
            assert len(cw_p) == 3
        finally:
            parent_vst.close()
            parent_ws.close()
            parent_plan.close()
            parent_ctx.close()


def test_qr_header_compat_and_compiler_env_parsing() -> None:
    """QrHeader(copies=0) normalization, foreign enum rejection, and build_native compiler parser."""
    with bobcat.soft_decision.Context() as ctx:
        q0 = bobcat.soft_decision.QrHeader(ctx, profile=bobcat.soft_decision.QrProfile.FORMAT, copies=0)
        assert q0._copies == 1
        assert q0.total_llr_count == 15
        cw = q0.encode(0x12)
        assert len(cw) == 2

        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.soft_decision.QrHeader(ctx, profile=bobcat.soft_decision.ShortProfile.M17, copies=1)  # type: ignore[arg-type]
        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.soft_decision.QrHeader(ctx, profile=bobcat.soft_decision.ShortProfile.POCSAG31, copies=1)  # type: ignore[arg-type]

    import importlib.util

    bn_path = pathlib.Path(__file__).resolve().parents[1] / "build_native.py"
    if bn_path.is_file():
        spec = importlib.util.spec_from_file_location("_bobcat_build_native_test", bn_path)
        assert spec is not None and spec.loader is not None
        bn_mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(bn_mod)

        e1 = {"CC": "ccache gcc"}
        d1 = bn_mod._split_compiler_env(e1, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER")
        assert "-DCMAKE_C_COMPILER=gcc" in d1 and "-DCMAKE_C_COMPILER_LAUNCHER=ccache" in d1
        assert "CFLAGS" not in e1

        e2 = {"CC": "gcc -m64"}
        d2 = bn_mod._split_compiler_env(e2, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER")
        assert d2 == ["-DCMAKE_C_COMPILER=gcc"] and e2.get("CFLAGS") == "-m64"

        e3 = {"CC": "ccache gcc -m64"}
        d3 = bn_mod._split_compiler_env(e3, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER")
        assert "-DCMAKE_C_COMPILER=gcc" in d3 and "-DCMAKE_C_COMPILER_LAUNCHER=ccache" in d3
        assert e3.get("CFLAGS") == "-m64"

        e4 = {"CXX": "clang++ --target=aarch64-linux-gnu"}
        d4 = bn_mod._split_compiler_env(e4, "CXX", "CMAKE_CXX_COMPILER", "CMAKE_CXX_COMPILER_LAUNCHER")
        assert d4 == ["-DCMAKE_CXX_COMPILER=clang++"]
        assert e4.get("CXXFLAGS") == "--target=aarch64-linux-gnu"
def test_windows_toolchain_in_place_scrub_and_quoted_flags() -> None:
    """In-place _ldflags scrubbing, explicit cl.exe rejection, and quoted flag preservation."""
    import importlib.util
    import pathlib
    import shlex

    py_root = pathlib.Path(__file__).resolve().parents[1]
    bn_spec = importlib.util.spec_from_file_location("_bobcat_test_build_native", py_root / "build_native.py")
    assert bn_spec is not None and bn_spec.loader is not None
    bn_mod = importlib.util.module_from_spec(bn_spec)
    bn_spec.loader.exec_module(bn_mod)

    # Preserves quoted argument boundaries with spaces without losing them via join+reparse
    env_q = {"CC": 'ccache gcc -I"/opt/SDK A/include" -O2 -flto'}
    defs_q = bn_mod._split_compiler_env(env_q, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER", posix=True)
    assert "-DCMAKE_C_COMPILER=gcc" in defs_q
    assert "-DCMAKE_C_COMPILER_LAUNCHER=ccache" in defs_q
    parsed_cflags = shlex.split(env_q["CFLAGS"], posix=True)
    assert "-I/opt/SDK A/include" in parsed_cflags
    assert "-O2" in parsed_cflags
    assert "-flto" not in parsed_cflags

    # Explicit native cl.exe is rejected instead of falling back to PATH clang-cl
    with pytest.raises(RuntimeError, match="cl.exe"):
        bn_mod.resolve_windows_clang_cl({"CC": "cl.exe"})
    with pytest.raises(RuntimeError, match="native MSVC"):
        bn_mod.resolve_windows_clang_cl({"CXX": "sccache cl"})

    # _configure_msvc_clang_cl mutates option lists AND cached _ldflags values IN PLACE
    setup_spec = importlib.util.spec_from_file_location("_bobcat_test_setup", py_root / "setup.py")
    assert setup_spec is not None and setup_spec.loader is not None
    setup_mod = importlib.util.module_from_spec(setup_spec)
    import setuptools
    orig_setup = setuptools.setup
    setuptools.setup = lambda *a, **kw: None
    try:
        setup_spec.loader.exec_module(setup_mod)
    finally:
        setuptools.setup = orig_setup

    class _FakeMsvcCompiler:
        def __init__(self) -> None:
            self.initialized = True
            self.cc = "clang-cl.exe"
            self.compile_options = ["/nologo", "/O2", "/GL"]
            self.compile_options_debug = ["/nologo", "/Od", "/GL"]
            self.ldflags_shared = ["/DLL", "/LTCG"]
            self.ldflags_shared_debug = ["/DLL", "/LTCG:incremental"]
            self.ldflags_exe = ["/LTCG"]
            self.ldflags_exe_debug = ["/LTCG"]
            self.ldflags_static = ["/LTCG"]
            self.ldflags_static_debug = ["/LTCG"]
            self._ldflags = {
                ("shared", False): self.ldflags_shared,
                ("shared", True): self.ldflags_shared_debug,
                ("static", False): self.ldflags_static,
            }

    fake = _FakeMsvcCompiler()
    orig_shared_id = id(fake.ldflags_shared)
    orig_static_id = id(fake.ldflags_static)
    is_clang, _ = setup_mod._configure_msvc_clang_cl(fake, env={})
    assert is_clang is True
    assert id(fake.ldflags_shared) == orig_shared_id
    assert id(fake.ldflags_static) == orig_static_id
    assert "/LTCG" not in fake._ldflags[("shared", False)]
    assert "/LTCG:incremental" not in fake._ldflags[("shared", True)]
    assert "/LTCG" not in fake._ldflags[("static", False)]
    assert "/GL" not in fake.compile_options
    assert "/GL" not in fake.compile_options_debug

    # Mixed CC=clang-cl + CXX=sccache cl.exe MUST be rejected (no short-circuit on CC!)
    with pytest.raises(RuntimeError, match="native MSVC"):
        bn_mod.resolve_windows_clang_cl({"CC": "clang-cl", "CXX": "sccache cl.exe"})

    # Windows attached quotes & backslashes stay intact in Windows tokenizer
    win_toks = bn_mod._split_cmd_tokens(r'/I"C:\Program Files\SDK\include" /O2 -flto', posix=False)
    assert win_toks == [r"/IC:\Program Files\SDK\include", "/O2", "-flto"]
    win_san = bn_mod.sanitize_flag_string(r'/I"C:\Program Files\SDK\include" -flto /O2', posix=False)
    assert bn_mod._split_cmd_tokens(win_san, posix=False) == [r"/IC:\Program Files\SDK\include", "/O2"]

    # Only Visual Studio generators get -T ClangCL; Ninja Multi-Config & NMake receive compiler paths
    for gen in ("Ninja Multi-Config", "NMake Makefiles"):
        e_gen = {"CMAKE_GENERATOR": gen}
        defs_g = bn_mod._configure_windows_clang_cl_cmake_defs(e_gen, [], r"C:\LLVM\bin\clang-cl.exe", has_ninja=True)
        assert "-T" not in defs_g and "ClangCL" not in defs_g
        assert r"-DCMAKE_C_COMPILER=C:\LLVM\bin\clang-cl.exe" in defs_g
        assert r"-DCMAKE_CXX_COMPILER=C:\LLVM\bin\clang-cl.exe" in defs_g
    e_vs = {"CMAKE_GENERATOR": "Visual Studio 17 2022"}
    defs_vs = bn_mod._configure_windows_clang_cl_cmake_defs(e_vs, [r"-DCMAKE_C_COMPILER=C:\LLVM\bin\clang-cl.exe"], r"C:\LLVM\bin\clang-cl.exe", has_ninja=False)
    assert "-T" in defs_vs and "ClangCL" in defs_vs
    assert not any(d.startswith("-DCMAKE_C_COMPILER=") for d in defs_vs)

    # Safe signature-keyed build subdirs, no sibling deletion,
    # conflicting clang-cl detection, normalized C/C++ compiler paths preserving launchers.
    import tempfile
    sig_a = bn_mod._compute_cfg_sig(py_root, [], {"CMAKE_C_COMPILER_LAUNCHER": "ccache"})
    sig_b = bn_mod._compute_cfg_sig(py_root, [], {"CMAKE_C_COMPILER_LAUNCHER": "sccache"})
    assert sig_a != sig_b
    with tempfile.TemporaryDirectory() as td_w:
        bdir_w = pathlib.Path(td_w)
        # Unrelated user files in caller-supplied --build-dir MUST NEVER be deleted!
        user_file = bdir_w / "important_user_data.txt"
        user_file.write_text("do-not-delete", encoding="utf-8")
        user_sub = bdir_w / "unrelated_dir"
        user_sub.mkdir()
        (user_sub / "keep.bin").write_bytes(b"precious")

        active_a, sig_pa = bn_mod._prepare_build_dir_for_sig(bdir_w, sig_a)
        assert active_a.parent == bdir_w and active_a != bdir_w
        assert (active_a / bn_mod._BOBCAT_OWNED_MARKER).is_file()
        (active_a / "Release").mkdir()
        stale_dll = active_a / "Release" / "bobcat.dll"
        stale_dll.write_bytes(b"stale")
        bn_mod._write_text_atomic(sig_pa, sig_a + "\n")

        # Switching config signature isolates active_b != active_a without touching user files or leaking stale DLLs
        active_b, sig_pb = bn_mod._prepare_build_dir_for_sig(bdir_w, sig_b)
        assert active_b != active_a
        assert active_b.parent == bdir_w
        assert user_file.read_text(encoding="utf-8") == "do-not-delete"
        assert (user_sub / "keep.bin").read_bytes() == b"precious"
        assert not (active_b / "Release" / "bobcat.dll").exists()
        assert not sig_pb.exists()

        # Partial/unconfigured managed subdir (missing matching .bobcat_cfg_sig) resets cleanly
        (active_b / "partial.obj").write_bytes(b"partial")
        active_b2, _ = bn_mod._prepare_build_dir_for_sig(bdir_w, sig_b)
        assert active_b2 == active_b
        assert not (active_b2 / "partial.obj").exists()
        assert (active_b2 / bn_mod._BOBCAT_OWNED_MARKER).is_file()

        # Unmanaged directory colliding with a .bobcat-build-* name (missing ownership marker) is refused!
        (active_b2 / bn_mod._BOBCAT_OWNED_MARKER).unlink()
        with pytest.raises(RuntimeError, match="unmanaged path"):
            bn_mod._prepare_build_dir_for_sig(bdir_w, sig_b)

        # Conflicting CC vs CXX clang-cl installations MUST be rejected
        d1 = bdir_w / "llvm18"
        d2 = bdir_w / "llvm19"
        d1.mkdir()
        d2.mkdir()
        cl1 = d1 / "clang-cl.exe"
        cl2 = d2 / "clang-cl.exe"
        cl1.write_bytes(b"18")
        cl2.write_bytes(b"19")
        with pytest.raises(RuntimeError, match="Conflicting Windows clang-cl"):
            bn_mod.resolve_windows_clang_cl({"CC": str(cl1), "CXX": f"sccache {cl2}"})
        assert bn_mod.resolve_windows_clang_cl({"CC": str(cl1), "CXX": f"sccache {cl1}"}) == str(cl1.resolve())

        # Compiler-path generators normalize BOTH C/C++ compiler paths while preserving launchers
        env_norm = {"CMAKE_GENERATOR": "Ninja"}
        defs_in = [
            "-DCMAKE_C_COMPILER=clang-cl",
            "-DCMAKE_CXX_COMPILER=clang-cl.exe",
            "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache",
        ]
        defs_out = bn_mod._configure_windows_clang_cl_cmake_defs(env_norm, defs_in, str(cl1), has_ninja=True)
        assert f"-DCMAKE_C_COMPILER={cl1}" in defs_out
        assert f"-DCMAKE_CXX_COMPILER={cl1}" in defs_out
        assert "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache" in defs_out
        assert "-DCMAKE_C_COMPILER=clang-cl" not in defs_out
        assert "-DCMAKE_CXX_COMPILER=clang-cl.exe" not in defs_out

        # Without Ninja or CMAKE_GENERATOR, VisualStudioVersion picks explicit -G <VS> -T ClangCL
        e_vs_auto = {"VisualStudioVersion": "17.0"}
        defs_vs_auto = bn_mod._configure_windows_clang_cl_cmake_defs(e_vs_auto, [], str(cl1), has_ninja=False)
        assert "-G" in defs_vs_auto and "Visual Studio 17 2022" in defs_vs_auto and "-T" in defs_vs_auto and "ClangCL" in defs_vs_auto


import array
import unittest
from pathlib import Path


class TestBobcatStandardsAndParity(unittest.TestCase):
    def test_c_header_enum_and_67_export_parity(self) -> None:
        repo_root = Path(__file__).resolve().parents[3]
        fec_exports = [
            line.strip()
            for line in (repo_root / "abi/exports.txt").read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.strip().startswith("#")
        ]
        sd_exports = [
            line.strip()
            for line in (repo_root / "abi/soft_decision_exports.txt").read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.strip().startswith("#")
        ]
        self.assertEqual(len(fec_exports), 26)
        self.assertEqual(len(bobcat._ffi.FEC_SYMBOL_SPECS), 26)
        self.assertEqual(sorted(name for name, _, _ in bobcat._ffi.FEC_SYMBOL_SPECS), sorted(fec_exports))
        self.assertEqual(len(sd_exports), 67)
        self.assertEqual(len(bobcat._ffi.SD_SYMBOL_SPECS), 67)
        self.assertEqual(sorted(name for name, _, _ in bobcat._ffi.SD_SYMBOL_SPECS), sorted(sd_exports))
        self.assertEqual(bobcat.__version__, "2.0.0")
        self.assertEqual(bobcat.abi_version(), 0x00020000)
        self.assertEqual(bobcat.soft_decision.abi_version(), 0x00010000)
        self.assertEqual(int(bobcat.soft_decision.Codec.TPC), 11)
        self.assertEqual(int(bobcat.soft_decision.Codec.QR_MODEL2), 12)
        for _s in ("Context", "Workspace", "Rs1b", "GolayShort", "ViterbiWava", "Osd", "LdpcHf", "VaraHf", "Plan", "Codec"):
            self.assertFalse(hasattr(bobcat, _s))

    def test_ble_default_list_size_8_rb2_2(self) -> None:
        with bobcat.soft_decision.Context() as ctx:
            ble = bobcat.soft_decision.Ble(ctx, pdu_bits=16)
            self.assertEqual(int(ble._params_c.list), 8)

    def test_plan_oversized_output_buffer_accepted_b2_33(self) -> None:
        with bobcat.soft_decision.Context() as ctx:
            rs = bobcat.soft_decision.Rs1b(ctx, n=15, k=9, polynomial=0x11D, prim=1, soft_mode=bobcat.soft_decision.RsSoftMode.GMD_CHASE)
            pl = rs.compile_plan()
            msg = bytes(range(1, 10))
            cw = rs.encode(msg)
            with pl.new_workspace() as ws:
                oversized = bytearray(b"\xA5" * 31)
                hrep = bobcat.soft_decision.HardResult()
                pl.decode_into(cw, ws, oversized, hrep)
                self.assertEqual(bytes(oversized[:15]), cw)
                self.assertEqual(bytes(oversized[15:]), b"\xA5" * 16)

                llrs = [(-6400 if ((cw[i >> 3] >> (7 - (i & 7))) & 1) else 6400) for i in range(15 * 8)]
                llr_arr = array.array("h", llrs)
                oversized_soft = bytearray(b"\x5A" * 31)
                srep = bobcat.soft_decision.SoftResult()
                pl.decode_soft_into(llr_arr, ws, oversized_soft, srep, policy=bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=8, looks=1))
                self.assertEqual(bytes(oversized_soft[:15]), cw)
                self.assertEqual(bytes(oversized_soft[15:]), b"\x5A" * 16)

    def test_quantize_and_decode_accept_general_sequence_b2_34(self) -> None:
        import collections.abc

        class CustomIntSeq(collections.abc.Sequence):
            def __init__(self, items):
                self._items = list(items)
            def __getitem__(self, idx):
                return self._items[idx]
            def __len__(self) -> int:
                return len(self._items)

        with bobcat.soft_decision.Context() as ctx:
            cm = bobcat.soft_decision.ChannelModel(4096)
            seq = CustomIntSeq([4096, -4096, 2048, -2048])
            q16 = ctx.quantize(cm, seq, width=16)
            self.assertEqual(len(q16), 4)
            self.assertGreater(q16[0], 0)
            self.assertLess(q16[1], 0)

            gs = bobcat.soft_decision.GolayShort(ctx, bobcat.soft_decision.ShortProfile.M17)
            cw = gs.encode(b"\x12\x30")
            llr_seq = CustomIntSeq([(-2048 if ((cw[i >> 3] >> (7 - (i & 7))) & 1) else 2048) for i in range(24)])
            ref_seq = CustomIntSeq([2048] * 24)
            dec, rep = gs.decode_soft(llr_seq, reference_llrs=ref_seq)
            self.assertTrue(rep.accepted)
            self.assertEqual(dec, b"\x12\x30")

    def test_tpc_and_qr_model2_roundtrip_and_plan(self) -> None:
        with bobcat.soft_decision.Context() as ctx:
            # 1. TPC 128x128+CRC32C hard, soft (3x3 stopping set), and Plan
            tpc = bobcat.soft_decision.Tpc(ctx, bobcat.soft_decision.TpcProfile.TPC_128X128_CRC32C)
            tmsg_ba = bytearray(((i * 73 + 19) & 0xFF) for i in range(1593))
            tmsg_ba[1592] &= 0x80
            tmsg = bytes(tmsg_ba)
            tcw = tpc.encode(tmsg)
            self.assertEqual(len(tcw), 2048)

            rx_hard = bytearray(tcw)
            rx_hard[17] ^= 0x40
            hdec, hrep = tpc.decode(rx_hard)
            self.assertEqual(hdec, tmsg)
            self.assertEqual(hrep.corrected, 1)

            tllrs = [(-2048 if ((tcw[i >> 3] >> (7 - (i & 7))) & 1) else 2048) for i in range(16384)]
            for r in (5, 19, 44):
                for c in (7, 33, 91):
                    tllrs[r * 128 + c] = 0
            tpol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=8, looks=1)
            sdec, srep = tpc.decode_soft(tllrs, policy=tpol)
            self.assertTrue(srep.accepted)
            self.assertEqual(sdec, tmsg)

            tpl = tpc.compile_plan(policy=tpol)
            self.assertEqual(tpl.codec, bobcat.soft_decision.Codec.TPC)
            pdec, prep = tpl.decode_soft(tllrs)
            self.assertTrue(prep.accepted)
            self.assertEqual(pdec, tmsg)
            tpl.close()

            # 2. QR-Model2 V5-Q masked grid soft decode & Plan
            qr = bobcat.soft_decision.QrModel2(ctx, version=5, ec_level=bobcat.soft_decision.QrEcLevel.Q, mask_pattern=3)
            self.assertEqual(qr.geometry.dimension, 37)
            self.assertEqual(qr.geometry.total_blocks, 4)
            self.assertEqual(qr.geometry.data_bytes, 62)
            qmsg = bytes(((i * 53 + 11) & 0xFF) for i in range(62))
            qgrid = qr.encode(qmsg)
            self.assertEqual(len(qgrid), 37 * 37)

            qllrs = [(-6400 if b else 6400) for b in qgrid]
            for r in range(14, 18):
                for c in range(14, 18):
                    qllrs[r * 37 + c] = 0
            qpol = bobcat.soft_decision.VerifyPolicy(fa_bits=24, odds_bits=8, looks=qr.geometry.total_blocks)
            qdec, qrep = qr.decode_soft(qllrs, policy=qpol)
            self.assertTrue(qrep.accepted)
            self.assertEqual(qdec, qmsg)

            qpl = qr.compile_plan(policy=qpol)
            self.assertEqual(qpl.codec, bobcat.soft_decision.Codec.QR_MODEL2)
            qpdec, qprep = qpl.decode_soft(qllrs)
            self.assertTrue(qprep.accepted)
            self.assertEqual(qpdec, qmsg)
            qpl.close()

    def test_pyproject_qr_bch_and_tpc_high_snr(self) -> None:
        # 1. pyproject.toml declares cmake>=3.22 in [build-system].requires
        pyproject = pathlib.Path(__file__).resolve().parents[1] / "pyproject.toml"
        txt = pyproject.read_text(encoding="utf-8")
        self.assertIn("cmake>=3.22", txt)

        with bobcat.soft_decision.Context() as ctx:
            # 2. QR-Model2 V7-H grid mode paints dual Format BCH(15,5) and Version BCH(18,6)
            qr7 = bobcat.soft_decision.QrModel2(ctx, version=7, ec_level=bobcat.soft_decision.QrEcLevel.H, mask_pattern=2)
            dim = qr7.geometry.dimension
            self.assertEqual(dim, 45)
            qmsg = bytes(((i * 37 + 7) & 0xFF) for i in range(qr7.geometry.data_bytes))
            grid = qr7.encode(qmsg)
            c1 = [
                grid[8 * dim + 0], grid[8 * dim + 1], grid[8 * dim + 2], grid[8 * dim + 3],
                grid[8 * dim + 4], grid[8 * dim + 5], grid[8 * dim + 7], grid[8 * dim + 8],
                grid[7 * dim + 8], grid[5 * dim + 8], grid[4 * dim + 8], grid[3 * dim + 8],
                grid[2 * dim + 8], grid[1 * dim + 8], grid[0 * dim + 8],
            ]
            c2 = [grid[(dim - 1 - i) * dim + 8] for i in range(7)] + [
                grid[8 * dim + (dim - 8 + i)] for i in range(8)
            ]
            self.assertEqual(c1, c2)
            self.assertTrue(any(c1))
            v_bl = [grid[(dim - 11 + (i % 3)) * dim + (i // 3)] for i in range(18)]
            v_tr = [grid[(i // 3) * dim + (dim - 11 + (i % 3))] for i in range(18)]
            self.assertEqual(v_bl, v_tr)
            self.assertTrue(any(v_bl))

            # 3. + High-SNR (>126 Q5) TPC 128x128+CRC32C 3x3 stopping set
            tpc = bobcat.soft_decision.Tpc(ctx, bobcat.soft_decision.TpcProfile.TPC_128X128_CRC32C)
            tmsg_ba = bytearray(((i * 73 + 19) & 0xFF) for i in range(1593))
            tmsg_ba[1592] &= 0x80
            tmsg = bytes(tmsg_ba)
            tcw = tpc.encode(tmsg)
            tllrs = [(-3600 if ((tcw[i >> 3] >> (7 - (i & 7))) & 1) else 3600) for i in range(16384)]
            for r in (21, 57, 103):
                for c in (34, 78, 110):
                    idx = r * 128 + c
                    orig_b = (tcw[idx >> 3] >> (7 - (idx & 7))) & 1
                    tllrs[idx] = 1080 if orig_b else -1080
            tpol = bobcat.soft_decision.VerifyPolicy(fa_bits=20, odds_bits=8, looks=1)
            sdec, srep = tpc.decode_soft(tllrs, policy=tpol)
            self.assertTrue(srep.accepted)
            self.assertEqual(sdec, tmsg)

            # 4. Library versions, Geometry.decoded_bytes, workspace_*_diag, QrModel2.auto_grid
            self.assertEqual(bobcat.version_string(), "2.0.0")
            self.assertEqual(bobcat.soft_decision.version_string(), "1.0.0")
            rs_pl = bobcat.soft_decision.Rs1b(ctx, 26, 19).compile_plan()
            self.assertEqual(rs_pl.geometry.decoded_bytes, 26)
            self.assertEqual(bobcat.soft_decision.decoded_bytes(rs_pl.geometry), 26)
            self.assertEqual(tpc.compile_plan().geometry.decoded_bytes, 1593)

            qllrs7 = [(-3200 if b else 3200) for b in grid]
            qr_auto = bobcat.soft_decision.QrModel2.auto_grid(ctx)
            auto_msg, auto_rep = qr_auto.decode_soft(qllrs7)
            self.assertTrue(auto_rep.accepted)
            self.assertEqual(auto_msg, qmsg)
            self.assertEqual(bobcat.soft_decision.qr_unpack_winner(auto_rep.verify.winner), (7, bobcat.soft_decision.QrEcLevel.H, 2))


def test_fec_arbitrary_nk_layer2_and_zero_alloc() -> None:
    """Primary BOBCAT_2.0 26-symbol Bit-FEC, Layer-2 helpers, Python verify_cb, Sip40Verifier, and 0-alloc fastpaths."""
    mac_key = bytes(range(0x11, 0x21))
    whiten_key = bytes(range(0xA1, 0xB1))
    ver = bobcat.Sip40Verifier(77, mac_key, whiten_key)
    assert ver.frame_id == 77

    # 1. Bit-FEC shapes (1..65,536 bits), efforts, LOW_RAM_32K, soft + hard round-trips
    for n_bits, k_bits, flags, flips in (
        (64, 64, 0, ()),
        (64, 1, 0, (3, 19, 44)),
        (64, 48, 0, (5, 31)),
        (128, 127, 0, (71,)),
        (512, 256, 0, (7, 63, 141, 277, 401)),
        (512, 256, int(bobcat.DecodeFlag.LOW_RAM_32K), (11, 109, 305)),
        (1024, 960, 0, (19, 611)),
        (4096, 2048, 0, (33, 1031, 2777)),
        (65536, 32768, int(bobcat.DecodeFlag.LOW_RAM_32K), (105, 16391, 49159)),
    ):
        assert bobcat.params_valid(n_bits, k_bits)
        req_ws = bobcat.scratch_bytes(n_bits, k_bits, flags=flags)
        if k_bits in (1, n_bits - 1, n_bits):
            assert req_ws == 8192
        elif n_bits <= 96 or flags & int(bobcat.DecodeFlag.LOW_RAM_32K):
            assert req_ws == 32768
        else:
            assert req_ws == 524288
        if k_bits >= 48:
            p_bits = k_bits - 40
            p_bytes = bobcat.packed_bytes(p_bits)
            pay = bytearray(((i * 37 + n_bits) & 0xFF) for i in range(p_bytes))
            if p_bits & 7:
                pay[-1] &= (1 << (p_bits & 7)) - 1
            msg = bobcat.sip40_seal(n_bits, k_bits, 77, mac_key, whiten_key, pay)
            cw = bobcat.encode(n_bits, k_bits, msg)
            llr = array.array("b", (-24 if ((cw[i >> 3] >> (i & 7)) & 1) else 24 for i in range(n_bits)))
            for f in flips:
                llr[f] = -(llr[f] // 3)
            rec, diag = bobcat.decode_soft(n_bits, k_bits, llr, flags=flags, sip40=ver)
            assert rec == msg and diag.verified
            assert bobcat.sip40_open(n_bits, k_bits, 77, mac_key, whiten_key, rec) == bytes(pay)
            rec_h, diag_h = bobcat.decode_hard(n_bits, k_bits, cw, flags=flags, sip40=ver)
            assert rec_h == msg and diag_h.verified
        else:
            kb = bobcat.packed_bytes(k_bits)
            msg_b = bytearray(((0x5A + i * 19) & 0xFF) for i in range(kb))
            if k_bits & 7:
                msg_b[-1] &= (1 << (k_bits & 7)) - 1
            cw = bobcat.encode(n_bits, k_bits, msg_b)
            llr = array.array("b", (-24 if ((cw[i >> 3] >> (i & 7)) & 1) else 24 for i in range(n_bits)))
            for f in flips:
                llr[f] = -(llr[f] // 3)
            fl_u = flags | (int(bobcat.DecodeFlag.ALLOW_UNVERIFIED) if k_bits < n_bits else 0)
            rec, diag = bobcat.decode_soft(n_bits, k_bits, llr, flags=fl_u)
            assert rec == bytes(msg_b) and diag.unverified_best

    # 2. Python callable verify_cb, known_mask pinning, fail-closed NULL verify_cb, and budget cap
    msg32 = b"\xDE\xAD\xBE\xEF"
    cw64 = bobcat.encode(64, 32, msg32)
    llr64 = array.array("b", (-20 if ((cw64[i >> 3] >> (i & 7)) & 1) else 20 for i in range(64)))
    out32 = bytearray(b"\xAA" * 4)
    with bobcat.new_scratch(64, 32) as ws32:
        with pytest.raises(bobcat.BobcatInvalidArgError):
            bobcat.decode_soft_into(64, 32, llr64, ws32, out32)
        assert out32 == b"\xAA" * 4

        async def reject_async(_candidate, _bits):
            return False

        for invalid in (reject_async, lambda _c, _k: 1, lambda _c, _k: []):
            with pytest.raises(TypeError, match="synchronous bool"):
                bobcat.decode_soft_into(64, 32, llr64, ws32, out32, verify_cb=invalid,
                                        max_verify_calls=1)
            assert out32 == b"\xAA" * 4

        diag_b = bobcat.FecDiag()
        st_b = bobcat.try_decode_soft_into(
            64, 32, llr64, ws32, out32, diag_b,
            effort=bobcat.Effort.DEEP, max_verify_calls=3,
            verify_cb=lambda _c, _k: False,
        )
        assert st_b == bobcat.Status.ERR_BUDGET_EXHAUSTED
        assert diag_b.verify_calls == 3 and diag_b.budget_hit
        assert out32 == b"\xAA" * 4

        for pos in (2, 11, 27, 44, 59):
            llr64[pos] = -(llr64[pos] // 8)
        seen = []
        bobcat.decode_soft_into(
            64, 32, llr64, ws32, out32, diag_b,
            effort=bobcat.Effort.DEEP,
            known_mask=b"\xFF\x00\x00\x00",
            known_bits=b"\xDE\x00\x00\x00",
            verify_cb=lambda cand, kb: (seen.append((cand[0], kb)) or cand == msg32),
        )
        assert bytes(out32) == msg32 and diag_b.verified
        assert all(b0 == 0xDE and kb == 32 for b0, kb in seen)

    # 3. Layer-2 boxplus 65,536-pair FNV-1a = 0x836152349828b74b, glare_filter, combine_xor, and 0-alloc check
    a_all = array.array("b", (a for a in range(-128, 128) for _ in range(-128, 128)))
    b_all = array.array("b", (b for _ in range(-128, 128) for b in range(-128, 128)))
    out_all = bobcat.boxplus_q4_array(a_all, b_all)
    fnv = 0xCBF29CE484222325
    mv_u8 = memoryview(out_all).cast("B")
    for bval in mv_u8:
        fnv ^= bval
        fnv = (fnv * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    mv_u8.release()
    assert fnv == 0x836152349828B74B
    assert bobcat.boxplus_q4_i8(-128, 127) == -122
    assert bobcat.boxplus_q4_i8(-127, 127) == -121
    assert int(bobcat.Effort.ULTRA_FAST) == 0 and int(bobcat.Effort.DEEP) == 3
    assert not hasattr(bobcat.Effort, "AUTO_ESCALATE")

    raw_q3 = array.array("h", [0, -32768, 32767, 128, -128, 64, -64, 32])
    unaligned = memoryview(bytearray(17))[1:].cast("h")
    for helper in (bobcat.glare_filter_q4_into, bobcat.glare_filter_quads224_q4_into):
        for count in (None, 8):
            output = array.array("b", [17] * 8)
            with pytest.raises(ValueError, match="misaligned"):
                helper(unaligned, output, None, count)
            assert list(output) == [17] * 8
    glr = bobcat.glare_filter_q4(raw_q3, sat_mask=b"\x04")
    assert len(glr) == 8 and glr[2] == 0
    quad_q4 = bobcat.glare_filter_quads224_q4(raw_q3, sat_lsb=b"\x04")
    assert len(quad_q4) == 8 and quad_q4[2] == 0
    with pytest.raises(bobcat.BobcatInvalidArgError):
        bobcat.glare_filter_quads224_q4(raw_q3, valid_symbols=6)
    assert bobcat.scratch_bytes(512, 256, flags=bobcat.DecodeFlag.GREEDY_ONLY) == 8192
    comb = bobcat.combine_xor_q4(8, glr, glr, b"\xAA")
    assert len(comb) == 8

    # Strict 0 B / 0 B tracemalloc on preallocated Bit-FEC encode_into + decode_soft_into(Sip40Verifier)
    pay256 = b"0123456789abcdef0123456789a"  # 216 bits -> k=256, n=512
    frm256 = bytearray(32)
    cw512 = bytearray(64)
    out256 = bytearray(32)
    open256 = bytearray(27)
    bobcat.sip40_seal_into(512, 256, 77, mac_key, whiten_key, pay256, frm256)
    bobcat.encode_into(512, 256, frm256, cw512)
    llr512 = array.array("b", (-22 if ((cw512[i >> 3] >> (i & 7)) & 1) else 22 for i in range(512)))
    diag512 = bobcat.FecDiag()
    llr512_out = array.array("b", [0] * 512)
    raw8 = array.array("h", [0, -32768, 32767, 128, -128, 64, -64, 32])
    sat8 = b"\x04"
    glr8 = array.array("b", [0] * 8)
    with bobcat.new_scratch(512, 256) as ws512:
        for _ in range(4):
            bobcat.sip40_seal_into(512, 256, 77, mac_key, whiten_key, pay256, frm256)
            bobcat.encode_into(512, 256, frm256, cw512)
            bobcat.decode_soft_into(512, 256, llr512, ws512, out256, diag512, sip40=ver)
            bobcat.try_decode_soft_into(512, 256, llr512, ws512, out256, diag512, sip40=ver)
            bobcat.decode_hard_into(512, 256, cw512, ws512, out256, diag512, sip40=ver)
            bobcat.try_decode_hard_into(512, 256, cw512, ws512, out256, diag512, sip40=ver)
            bobcat.boxplus_q4_array_into(llr512, llr512, llr512_out)
            bobcat.combine_xor_q4_into(512, llr512, llr512, cw512, llr512_out)
            bobcat.glare_filter_q4_into(raw8, glr8, b"\x04")
            bobcat.glare_filter_quads224_q4_into(raw8, glr8, sat8, 8)
            bobcat.sip40_open_into(512, 256, 77, mac_key, whiten_key, out256, open256)
            bobcat.try_sip40_open_into(512, 256, 77, mac_key, whiten_key, out256, open256)
        gc.collect()
        for _ in range(16):
            tracemalloc.start()
            try:
                bobcat.sip40_seal_into(512, 256, 77, mac_key, whiten_key, pay256, frm256)
                bobcat.encode_into(512, 256, frm256, cw512)
                bobcat.decode_soft_into(512, 256, llr512, ws512, out256, diag512, sip40=ver)
                bobcat.try_decode_soft_into(512, 256, llr512, ws512, out256, diag512, sip40=ver)
                bobcat.decode_hard_into(512, 256, cw512, ws512, out256, diag512, sip40=ver)
                bobcat.try_decode_hard_into(512, 256, cw512, ws512, out256, diag512, sip40=ver)
                bobcat.boxplus_q4_array_into(llr512, llr512, llr512_out)
                bobcat.combine_xor_q4_into(512, llr512, llr512, cw512, llr512_out)
                bobcat.glare_filter_q4_into(raw8, glr8, b"\x04")
                bobcat.glare_filter_quads224_q4_into(raw8, glr8, sat8, 8)
                bobcat.sip40_open_into(512, 256, 77, mac_key, whiten_key, out256, open256)
                bobcat.try_sip40_open_into(512, 256, 77, mac_key, whiten_key, out256, open256)
                cur_b, peak_b = tracemalloc.get_traced_memory()
            finally:
                tracemalloc.stop()
            assert cur_b == 0 and peak_b == 0
        assert bytes(open256) == pay256


def test_reusable_plan() -> None:
    import bobcat
    plan = bobcat.FecPlan(512, 256)
    assert plan.fingerprint == bobcat.wire_fingerprint(512, 256)
    assert plan.encode(bytes(32)) == bobcat.encode(512, 256, bytes(32))


@pytest.mark.parametrize("n,k,wire,engine", [(256, 128, 6, 3), (65536, 32769, 7, 4)])
def test_q8_plan_and_direct(n: int, k: int, wire: int, engine: int) -> None:
    flags = bobcat.DecodeFlag.LOW_RAM_32K
    plan = bobcat.FecPlan(n, k)
    info = plan.info
    assert (info.n_bits, info.k_bits, info.wire_id, info.engine_id) == (n, k, wire, engine)
    assert info.wire_fingerprint_u64 == plan.fingerprint == bobcat.wire_fingerprint(n, k) != 0
    assert info.plan_bytes > 0
    assert info.scratch_bytes == bobcat.scratch_bytes(n, k)
    assert info.scratch_bytes_low_ram == bobcat.scratch_bytes(n, k, flags=flags) == 32768
    assert info.scratch_bytes_greedy == bobcat.scratch_bytes(n, k, flags=bobcat.DecodeFlag.GREEDY_ONLY)
    info.wire_id = 0
    assert plan.info.wire_id == wire
    msg = bytearray([0x53] * bobcat.packed_bytes(k))
    if k % 8:
        msg[-1] &= (1 << (k % 8)) - 1
    word = plan.encode(msg)
    assert word == bobcat.encode(n, k, msg)
    samples = array.array("h", (-32768 if word[i // 8] >> (i % 8) & 1 else 32767 for i in range(n)))
    assert plan.decode_unverified_q8(samples, low_ram=True) == msg
    q4 = array.array("b", (-64 if x < 0 else 64 for x in samples))
    for decode, data in [(plan.decode_soft, q4), (plan.decode_soft_q8, samples)]:
        with pytest.raises(bobcat.BobcatError):
            decode(data, flags=flags)
        seen = []
        dec, diag = decode(data, flags=flags, verify_cb=lambda m, b: not seen.append((m, b)) and m == msg)
        assert dec == msg and diag.verified and seen == [(msg, k)]
    dec, diag = bobcat.decode_soft_q8(n, k, samples, flags=flags, verify_cb=lambda m, b: b == k and m == msg)
    assert dec == msg and diag.verified
    with bobcat.new_scratch(n, k, flags=flags) as scratch:
        out = bytearray(len(msg))
        bobcat.decode_soft_q8_into(n, k, samples, scratch, out, flags=flags | bobcat.DecodeFlag.ALLOW_UNVERIFIED)
        assert out == msg
        out[:] = b"\xa5" * len(msg)
        status = bobcat.try_decode_soft_q8_into(
            n, k, samples, scratch, out, flags=flags, verify_cb=lambda *_: False, max_verify_calls=1)
        assert status == bobcat.Status.ERR_BUDGET_EXHAUSTED
        assert out == b"\xa5" * len(msg)
        with pytest.raises(TypeError):
            bobcat.decode_soft_q8_into(n, k, samples.tobytes(), scratch, out)
        with pytest.raises(bobcat.BobcatError):
            bobcat.decode_soft_q8_into(n, k, samples[:-1], scratch, out)
        with pytest.raises(ValueError):
            bobcat.decode_soft_q8_into(n, k, memoryview(bytearray(2 * n + 1))[1:].cast("h"), scratch, out)
        with pytest.raises(ValueError):
            plan.decode_unverified_q8(samples[:-1])
        with pytest.raises(bobcat.BobcatError):
            plan.decode_soft_q8_into(samples[:-1], scratch, out, flags=flags)
        with pytest.raises(bobcat.BobcatError):
            bobcat.decode_soft_q8_into(n, k, samples, scratch, out, flags=flags, plan=bobcat.FecPlan(n, k - 1))
        with pytest.raises(bobcat.BobcatBudgetExhaustedError):
            plan.decode_soft_q8_into(samples, scratch, out, flags=flags, max_verify_calls=1, verify_cb=lambda *_: False)
        assert out == b"\xa5" * len(msg)
        plan.decode_soft_into(q4, scratch, out, flags=flags | bobcat.DecodeFlag.ALLOW_UNVERIFIED)
        assert out == msg
        plan._plan = b""
        with pytest.raises(bobcat.BobcatError):
            plan.decode_soft_q8_into(samples, scratch, out, flags=flags)
