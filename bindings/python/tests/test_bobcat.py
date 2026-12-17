# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Comprehensive test suite for catid/bobcat (BOBCAT_1.0) Python bindings."""

from __future__ import annotations

import array
import concurrent.futures
import gc
import pathlib
import re
import threading
import tracemalloc

import pytest

import bobcat
from bobcat import _ffi

_CAL_ID_SIGN = 0xE5655CB4


def _bits_to_llrs(packed: bytes, n_bits: int, mag: int = 1536, width: int = 16) -> array.array:
    code = "b" if width == 8 else "h"
    out = array.array(code, [0]) * n_bits
    for i in range(n_bits):
        bit = (packed[i >> 3] >> (7 - (i & 7))) & 1
        out[i] = -mag if bit else mag
    return out


# ---------------------------------------------------------------------------
# 1. ABI, 50-symbol header parity, version, ISA & Context lifecycle
# ---------------------------------------------------------------------------


def test_abi_and_50_symbol_header_parity() -> None:
    assert bobcat.abi_version() == bobcat.BOBCAT_ABI_VERSION == 0x00010000
    assert bobcat.workspace_alignment() == 64
    assert bobcat.version_string().startswith("1.0.")
    det = bobcat.detected_isa()
    assert isinstance(det, bobcat.Isa)
    assert len(bobcat.isa_name(det)) > 0
    assert bobcat.status_string(bobcat.Status.OK) == "BOBCAT_OK"
    assert len(_ffi.SYMBOL_SPECS) == 50

    repo_hdr = pathlib.Path(__file__).resolve().parents[3] / "include" / "bobcat" / "bobcat.h"
    if repo_hdr.is_file():
        hdr_text = repo_hdr.read_text(encoding="utf-8")
        hdr_syms = re.findall(r"BOBCAT_API\s+[^;(]+?\b(bobcat_[a-z0-9_]+)\s*\(", hdr_text)
        assert hdr_syms == [name for name, _, _ in _ffi.SYMBOL_SPECS]


def test_context_isas_and_close_safety() -> None:
    for isa in (bobcat.Isa.AUTO, bobcat.Isa.SCALAR):
        with bobcat.Context(isa) as ctx:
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
    ws = bobcat.Workspace(257)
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
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=10, fa_bits=20)
        pol_cp = pol.copy()
        assert pol_cp.odds_bits == 10 and pol_cp.fa_bits == 20
        assert len(pol.to_bytes()) == 64

        samples = array.array("h", [4096, -4096, 2048, -2048, 0, 1024, -1024, 512])
        q16 = ctx.quantize(pol, samples, width=16)
        q8 = ctx.quantize(pol, samples, width=8)
        assert len(q16) == 8 and q16[0] > 0 and q16[1] < 0
        assert len(q8) == 8 and q8[0] > 0 and q8[1] < 0

        ev_good = bobcat.Evidence(omitted_hi=-(40 << 16), reference_lo=0)
        cand_good = [
            bobcat.Candidate(
                log_mass_lo=(32 << 16),
                log_mass_hi=(32 << 16),
                index=0,
                checked=int(bobcat.CheckFlag.SYNDROME | bobcat.CheckFlag.REENCODE),
                failed=0,
                residual_rank=24,
            )
        ]
        vr_good = ctx.verify(pol, ev_good, cand_good)
        assert vr_good.accepted is True
        assert vr_good.winner == 0

        ev_bad = bobcat.Evidence(omitted_hi=(32 << 16), reference_lo=0)
        vr_bad = ctx.verify(pol, ev_bad, cand_good)
        assert vr_bad.accepted is False


# ---------------------------------------------------------------------------
# 3. M1-A (Rs1b & QrHeader), M1-B (GolayShort), M2-A (ViterbiWava & Mlse), M2-B (Osd)
# ---------------------------------------------------------------------------


def test_rs1b_hard_erasure_batch_and_soft_glare() -> None:
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy()
        rs = bobcat.Rs1b.qr_v1h(ctx, policy=pol)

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
            assert not reps[w].accepted
            assert reps[w].corrected >= 6

        # DataMatrix RS(155, 125) over 0x12D soft bit-erasure glare mode (160 erased glare bits)
        rs_glare = bobcat.Rs1b(
            ctx, n=155, k=125, polynomial=0x11D, fcr=1, prim=1,
            soft_mode=bobcat.RsSoftMode.BIT_ERASURES, policy=pol,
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
        assert rep_g.accepted and (rep_g.flags & int(bobcat.VerifyFlag.ERASURE)) != 0


def test_qr_header_format_version_and_tie_rejection() -> None:
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=6)
        qr_fmt = bobcat.QrHeader(ctx, bobcat.QrProfile.FORMAT, copies=2, policy=pol)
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
        rep_tie = bobcat.Result()
        with qr_fmt.new_workspace() as ws:
            with pytest.raises(bobcat.BobcatRejectedError):
                qr_fmt.decode_soft_into(tie_llrs, ws, sentinel_1b, rep_tie, policy=pol)
        assert sentinel_1b[0] == 0xEE


@pytest.mark.parametrize(
    ("profile", "algo", "msg_hex", "llr_width"),
    [
        (bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, "a570", 16),
        (bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, "caf0", 8),
        (bobcat.ShortProfile.POCSAG31, bobcat.ShortAlgorithm.ML, "123450", 16),
        (bobcat.ShortProfile.POCSAG32, bobcat.ShortAlgorithm.ML, "abcdef", 16),
        (bobcat.ShortProfile.POCSAG32, bobcat.ShortAlgorithm.CHASE, "abcdef", 16),
        (bobcat.ShortProfile.BT15, bobcat.ShortAlgorithm.ML, "a5c0", 16),
        (bobcat.ShortProfile.BT_HEC, bobcat.ShortAlgorithm.ML, "5580", 16),
        (bobcat.ShortProfile.TC63, bobcat.ShortAlgorithm.ML, "0123456789abcd", 16),
        (bobcat.ShortProfile.P25_NID, bobcat.ShortAlgorithm.ML, "beef", 16),
        (bobcat.ShortProfile.DMR_QR16, bobcat.ShortAlgorithm.ML, "7e", 16),
    ],
)
def test_golay_short_all_profiles(
    profile: bobcat.ShortProfile,
    algo: bobcat.ShortAlgorithm,
    msg_hex: str,
    llr_width: int,
) -> None:
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=6)
        codec = bobcat.GolayShort(ctx, profile, algo, policy=pol)
        raw_msg = bytearray.fromhex(msg_hex)
        rem = codec.data_bits & 7
        if rem:
            raw_msg[-1] &= (0xFF << (8 - rem)) & 0xFF
        msg = bytes(raw_msg)
        cw = codec.encode(msg)
        rec_hard, rep_hard = codec.decode(cw)
        assert rec_hard == msg
        assert not rep_hard.accepted
        assert rep_hard.kind == int(bobcat.ConfirmKind.ORIGINAL_VALID)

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
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=8)
        ref_holdout = array.array("h", [2048] * 32)

        # 1. K=7 CCSDS 1-bit impulse KAT -> 0xBA48
        k7 = bobcat.ViterbiWava(ctx, constraint=7, data_bits=1, g0=0x4F, g1=0x6D, invert=2)
        assert k7.encode(b"\x80") == bytes([0xBA, 0x48])

        # 2. M17 LSF K=5 punctured + CRC-16
        lsf = bobcat.ViterbiWava.m17_lsf(ctx, list_size=8, policy=pol)
        payload28 = bytes((i * 17 + 3) & 0xFF for i in range(28))
        coded_lsf = lsf.encode(payload28)
        llrs_lsf = _bits_to_llrs(coded_lsf, lsf.coded_bits, mag=1600)
        llrs_lsf[12] = -llrs_lsf[12]
        llrs_lsf[155] = -llrs_lsf[155]
        rec_lsf, rep_lsf = lsf.decode(llrs_lsf, policy=pol, reference_llrs=ref_holdout)
        assert rec_lsf == payload28 and rep_lsf.accepted

        # 3. CCSDS concatenated K=7 + dual-basis RS(255,223)
        ccsds = bobcat.ViterbiWava.ccsds_rs(ctx, interleave=1, policy=pol)
        msg223 = bytes((i * 29 + 7) & 0xFF for i in range(223))
        coded_ccsds = ccsds.encode(msg223)
        llrs_ccsds = _bits_to_llrs(coded_ccsds, ccsds.coded_bits, mag=1536)
        for pos in (10, 200, 999, 2500):
            llrs_ccsds[pos] = -(llrs_ccsds[pos] // 4)
        rec_ccsds, rep_ccsds = ccsds.decode_ccsds(llrs_ccsds, policy=pol)
        assert rec_ccsds == msg223 and rep_ccsds.accepted

        # 4. FM0 line-code MLSE (128 data bits -> 256 half-symbol observations)
        mlse = bobcat.Mlse(ctx, bobcat.LineCode.FM0, data_bits=128, m=1, list_size=1, last_level=1, policy=pol)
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
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy()
        for factory in (bobcat.Osd.ebch128, bobcat.Osd.qr1h, bobcat.Osd.qr2h):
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
        osd_c = bobcat.Osd.custom(ctx, n=32, k=8, generator=g_rows, order=2, policy=pol)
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
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=8)
        rs_pol = bobcat.VerifyPolicy(tail_mode=bobcat.TailMode.CELL, calibration_id=_CAL_ID_SIGN, odds_bits=8)
        ref_holdout = array.array("h", [2048] * 32)

        samples = array.array("h", [2048, -2048] * 12)
        quant_out = array.array("h", [0] * 24)

        ev_bytes = bobcat.Evidence(omitted_hi=-(40 << 16)).to_bytes()
        cand_bytes = bobcat.pack_candidates([
            bobcat.Candidate(log_mass_lo=(32 << 16), log_mass_hi=(32 << 16), index=0, checked=129, residual_rank=24)
        ])
        vr_out = bobcat.VerifyResult()
        ws_ver = bobcat.Workspace(ctx.verify_workspace_bytes(1))

        rs = bobcat.Rs1b.qr_v1h(ctx, policy=rs_pol)
        ws_rs = rs.new_workspace(1)
        rs_msg = b"BOBCAT-QR"
        rs_cw = bytearray(rs.n)
        rs_out = bytearray(rs.n)
        rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
        rs_llrs = _bits_to_llrs(bytes(rs_cw), rs.n * 8, mag=1600)

        qr = bobcat.QrHeader(ctx, bobcat.QrProfile.FORMAT, copies=2, policy=pol)
        ws_qr = qr.new_workspace()
        qr_llrs = array.array("h", [1536 if ((0x5412 >> (14 - (i % 15))) & 1) == 0 else -1536 for i in range(30)])
        qr_out = bytearray(1)

        gol = bobcat.GolayShort(ctx, bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, policy=pol)
        ws_gol = gol.new_workspace()
        gol_msg = b"\xA5\x70"
        gol_cw = bytearray(3)
        gol_out = bytearray(2)
        gol.encode_into(gol_msg, ws_gol, gol_cw)
        gol_llrs = _bits_to_llrs(bytes(gol_cw), 24, mag=1600)
        gol_null_llrs = array.array("h", [((i * 17) % 9) - 4 for i in range(24)])

        wav = bobcat.ViterbiWava.k9_wava(ctx, data_bits=64, policy=pol)
        ws_wav = wav.new_workspace()
        wav_msg = b"01234567"
        wav_cw = bytearray(wav.coded_bytes)
        wav_out = bytearray(wav.data_bytes)
        wav.encode_into(wav_msg, ws_wav, wav_cw)
        wav_llrs = _bits_to_llrs(bytes(wav_cw), wav.coded_bits, mag=1600)

        osd = bobcat.Osd.ebch128(ctx, order=2, policy=pol)
        ws_osd = osd.new_workspace()
        osd_msg = b"EBCH-OSD"
        osd_cw = bytearray(osd.codeword_bytes)
        osd_out = bytearray(osd.data_bytes)
        osd.encode_into(osd_msg, ws_osd, osd_cw)
        osd_llrs = _bits_to_llrs(bytes(osd_cw), osd.n, mag=2560)

        ldpc_pol = bobcat.VerifyPolicy(odds_bits=6, looks=2)
        ldpc = bobcat.LdpcHf(ctx, bobcat.LdpcGraph.DATAC0, iterations=25, order=2, fold_crc=0, policy=ldpc_pol)
        ws_ldpc = ldpc.new_workspace()
        ldpc_msg = bytes(range(14))
        ldpc_cw = bytearray(32)
        ldpc_out = bytearray(14)
        ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
        ldpc_llrs = _bits_to_llrs(bytes(ldpc_cw), 256, mag=1600)
        ldpc_ref = array.array("h", [1024] * 64)

        rep = bobcat.Result()

        try:
            ctx.quantize_into(pol, samples, quant_out, 16)
            ctx.verify_into(pol, ev_bytes, cand_bytes, 1, ws_ver, vr_out)
            rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
            rs.decode_into(rs_cw, ws_rs, rs_out, rep, 1)
            rs.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 1)
            qr.decode_soft_into(qr_llrs, ws_qr, qr_out, rep)
            gol.encode_into(gol_msg, ws_gol, gol_cw)
            gol.decode_into(gol_cw, ws_gol, gol_out, rep)
            gol.decode_soft_into(gol_llrs, ws_gol, gol_out, rep, 16, pol, ref_holdout, 16)
            _ = gol.try_decode_soft_into(gol_null_llrs, ws_gol, gol_out, rep)
            wav.encode_into(wav_msg, ws_wav, wav_cw)
            wav.decode_into(wav_llrs, ws_wav, wav_out, rep, 16, pol, ref_holdout, 16)
            osd.encode_into(osd_msg, ws_osd, osd_cw)
            osd.decode_soft_into(osd_llrs, ws_osd, osd_out, rep)
            ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
            ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_out, rep, 16, ldpc_pol, ldpc_ref, 16)

            gc.collect()
            for _ in range(16):
                tracemalloc.start()
                try:
                    ctx.quantize_into(pol, samples, quant_out, 16)
                    ctx.verify_into(pol, ev_bytes, cand_bytes, 1, ws_ver, vr_out)
                    rs.encode_into(rs_msg, ws_rs, rs_cw, 1)
                    rs.decode_into(rs_cw, ws_rs, rs_out, rep, 1)
                    rs.decode_soft_into(rs_llrs, ws_rs, rs_out, rep, 1)
                    qr.decode_soft_into(qr_llrs, ws_qr, qr_out, rep)
                    gol.encode_into(gol_msg, ws_gol, gol_cw)
                    gol.decode_into(gol_cw, ws_gol, gol_out, rep)
                    gol.decode_soft_into(gol_llrs, ws_gol, gol_out, rep, 16, pol, ref_holdout, 16)
                    _ = gol.try_decode_soft_into(gol_null_llrs, ws_gol, gol_out, rep)
                    wav.encode_into(wav_msg, ws_wav, wav_cw)
                    wav.decode_into(wav_llrs, ws_wav, wav_out, rep, 16, pol, ref_holdout, 16)
                    osd.encode_into(osd_msg, ws_osd, osd_cw)
                    osd.decode_soft_into(osd_llrs, ws_osd, osd_out, rep)
                    ldpc.encode_into(ldpc_msg, ws_ldpc, ldpc_cw)
                    ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_out, rep, 16, ldpc_pol, ldpc_ref, 16)
                    cur, peak = tracemalloc.get_traced_memory()
                finally:
                    tracemalloc.stop()
                assert cur == 0 and peak == 0, f"Hot path allocated Python memory: cur={cur} B, peak={peak} B"

            for ba in (rs_cw, rs_out, qr_out, gol_cw, gol_out, wav_cw, wav_out, osd_cw, osd_out, ldpc_cw, ldpc_out):
                orig = len(ba)
                ba.append(0)
                del ba[orig:]
        finally:
            ws_ver.close()
            ws_rs.close()
            ws_qr.close()
            ws_gol.close()
            ws_wav.close()
            ws_osd.close()
            ws_ldpc.close()


# ---------------------------------------------------------------------------
# 5. Negative tests: VTC non-mutation, truncation, dtypes, strides, alignment, aliasing
# ---------------------------------------------------------------------------


def test_negative_validation_and_vtc_sentinel_preservation() -> None:
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=8)
        gol = bobcat.GolayShort(ctx, bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, policy=pol)
        ws = gol.new_workspace()
        rep = bobcat.Result()

        try:
            sentinel = bytearray(b"\xA5\x5A")
            with pytest.raises(bobcat.BobcatInvalidArgError):
                gol.decode_into(b"\x00\x00", ws, sentinel, rep)
            assert sentinel == b"\xA5\x5A"
            sentinel.append(0xFF)
            sentinel.pop()

            with pytest.raises(bobcat.BobcatInvalidArgError):
                gol.decode_into(b"\x00\x00\x00", ws, bytearray(1), rep)

            with pytest.raises(bobcat.BobcatUncorrectableError):
                gol.decode_into(b"\xF0\x00\x00", ws, sentinel, rep)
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
                _ = bobcat.Context(True)  # type: ignore[arg-type]
            with pytest.raises(TypeError):
                pol.odds_bits = True  # type: ignore[assignment]

            with bobcat.Workspace(4096) as big_ws:
                unaligned_mv = memoryview(big_ws)[1:2049]
                try:
                    with pytest.raises(bobcat.BobcatInvalidArgError) as exc_info:
                        gol.encode_into(b"\x12\x30", unaligned_mv, bytearray(3))
                    assert exc_info.value.status == bobcat.Status.ERR_UNALIGNED_WORKSPACE
                finally:
                    unaligned_mv.release()

            with bobcat.Workspace(64) as tiny_ws:
                osd = bobcat.Osd.ebch128(ctx)
                osd_sentinel = bytearray(b"\xCC" * 8)
                with pytest.raises(bobcat.BobcatInvalidArgError) as exc_info2:
                    osd.decode_soft_into(array.array("h", [1200] * 128), tiny_ws, osd_sentinel, rep)
                assert exc_info2.value.status == bobcat.Status.ERR_WORKSPACE_TOO_SMALL
                assert osd_sentinel == b"\xCC" * 8

            with bobcat.Workspace(max(4096, gol.workspace_bytes() + 64)) as alias_ws:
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
    with bobcat.Context() as ctx:
        pol = bobcat.VerifyPolicy(odds_bits=6)
        ref_holdout = array.array("h", [2048] * 32)
        gol = bobcat.GolayShort(ctx, bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, policy=pol)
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
                    rep = bobcat.Result()
                    gol.decode_soft_into(llrs, shared_ws, out, rep, 16, pol, ref_holdout, 16)
                    assert bytes(out) == msg and rep.accepted

            with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
                futs = [pool.submit(worker, t) for t in range(8)]
                for f in futs:
                    f.result()
        finally:
            shared_ws.close()


def test_concurrent_decode_and_context_close_no_uaf() -> None:
    pol = bobcat.VerifyPolicy(odds_bits=6)
    ref_holdout = array.array("h", [2048] * 32)
    for _ in range(12):
        ctx = bobcat.Context()
        gol = bobcat.GolayShort(ctx, bobcat.ShortProfile.M17, bobcat.ShortAlgorithm.ML, policy=pol)
        barrier = threading.Barrier(5)

        def reader() -> None:
            ws = gol.new_workspace()
            out = bytearray(2)
            rep = bobcat.Result()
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
    with bobcat.Context(flags=0) as ctx_no_exp:
        adsb_no_opt = bobcat.Adsb(ctx_no_exp, flags=0)
        with bobcat.Workspace(4096) as ws:
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_info:
                adsb_no_opt.decode_into(
                    array.array("h", [1000] * 112),
                    array.array("h", [1000] * 112),
                    ws,
                    bytearray(14),
                    bobcat.Result(),
                )
            assert exc_info.value.status == bobcat.Status.ERR_EXPERIMENTAL_OPT_IN_REQUIRED

    rnd = bobcat.VaraRound(
        kind=bobcat.VaraRoundKind.DATA, rv=1, repeat=0, session=42, sequence=7, k=256, rate=bobcat.VaraRate.R_3_4
    )
    rnd2 = bobcat.VaraRound.from_bytes(rnd.to_bytes())
    assert rnd2 == rnd

    with bobcat.Context() as ctx:
        ldpc_pol = bobcat.VerifyPolicy(odds_bits=6, looks=2)
        ldpc = bobcat.LdpcHf(ctx, bobcat.LdpcGraph.DATAC0, iterations=25, order=2, policy=ldpc_pol)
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
            ldpc_rep = bobcat.Result()
            ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, ldpc_dec, ldpc_rep, 16, ldpc_pol, ldpc_ref, 16)
            assert bytes(ldpc_dec) == ldpc_msg and ldpc_rep.accepted

            bad_ldpc = bobcat.LdpcHf(ctx, 999)
            sentinel = bytearray(b"\xCC" * 14)
            with pytest.raises(bobcat.BobcatUnsupportedError) as exc_bad:
                bad_ldpc.decode_soft_into(ldpc_llrs, ws_ldpc, sentinel, bobcat.Result(), 16, ldpc_pol, ldpc_ref, 16)
            assert exc_bad.value.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE
            assert sentinel == b"\xCC" * 14

        vara = bobcat.VaraHf(ctx, k=128)
        ble = bobcat.Ble(ctx, pdu_bits=128)
        rfid = bobcat.Rfid(ctx, bobcat.RfidProfile.EPC)
        for obj in (vara, ble, rfid):
            try:
                nb = obj.workspace_bytes()
                assert nb >= 64
            except bobcat.BobcatUnsupportedError as e:
                assert e.status == bobcat.Status.ERR_UNSUPPORTED_PROFILE
