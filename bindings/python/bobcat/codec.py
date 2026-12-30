# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Safe Pythonic & zero-hot-allocation codec wrappers for BOBCAT_SOFT_DECISION_1.0."""

from __future__ import annotations

import array
import ctypes
import enum
import operator
import os
import sys
import threading
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence, Tuple, Union

from . import _ffi
from . import _libbobcat_ext as _ext
from ._ffi import (
    BOBCAT_GOLAY24_COSET_BALANCED,
    BOBCAT_LOG_ZERO,
    BOBCAT_NO_INDEX,
    BobcatInvalidArgError,
    Codec,
    Isa,
    LdpcGraph,
    LineCode,
    OsdFlag,
    OsdProfile,
    QrProfile,
    BOBCAT_QR_FLAG_AUTO_FORMAT,
    BOBCAT_QR_MAX_DATA_BYTES,
    BOBCAT_QR_MAX_WORKSPACE_BYTES,
    QrEcLevel,
    QrFlag,
    QrInputKind,
    RfidProfile,
    TpcProfile,
    RsBasis,
    RsSoftMode,
    ShortAlgorithm,
    ShortFlag,
    ShortProfile,
    Status,
    Termination,
    TrellisProfile,
    VaraControl,
    VaraRate,
    VaraRoundKind,
    raise_for_status,
)

Workspace = _ext.Workspace
ChannelModel = _ext.ChannelModel
VerifyPolicy = _ext.VerifyPolicy
VerifyResult = _ext.VerifyResult
HardResult = _ext.HardResult
SoftResult = _ext.SoftResult
Result = _ext.Result
ShortBatchResult = _ext.ShortBatchResult
VaraState = _ext.NativeVaraState

BufferLike = Union[bytes, bytearray, memoryview, "array.array[int]", Workspace]


def _norm_pep3118_fmt(fmt: str) -> str:
    if not fmt:
        return ""
    if fmt[0] in ("@", "="):
        return fmt[1:]
    if len(fmt) == 2 and fmt[1] in ("b", "B", "c") and fmt[0] in ("<", ">", "!"):
        return fmt[1:]
    if sys.byteorder == "little" and fmt[0] == "<":
        return fmt[1:]
    if sys.byteorder == "big" and fmt[0] in (">", "!"):
        return fmt[1:]
    return fmt


def _u32(val: int, name: str) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise TypeError(f"{name} must be int, not {type(val).__name__}")
    if val < 0 or val > 0xFFFFFFFF:
        raise ValueError(f"{name} out of uint32 range: {val}")
    return val


def _snapshot_policy(policy: Optional[VerifyPolicy]) -> Optional[VerifyPolicy]:
    if policy is None:
        return None
    if not isinstance(policy, VerifyPolicy):
        raise TypeError(f"policy must be VerifyPolicy or None, not {type(policy).__name__}")
    return policy.copy()


def _u64(val: int, name: str) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise TypeError(f"{name} must be int, not {type(val).__name__}")
    if val < 0 or val > 0xFFFFFFFFFFFFFFFF:
        raise ValueError(f"{name} out of uint64 range: {val}")
    return val


def _i64(val: int, name: str) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise TypeError(f"{name} must be int, not {type(val).__name__}")
    if val < -(1 << 63) or val > (1 << 63) - 1:
        raise ValueError(f"{name} out of int64 range: {val}")
    return val


def _popcount64(x: int) -> int:
    return bin(x & 0xFFFFFFFFFFFFFFFF).count("1")


def _count_kept_coded_bits(total_steps: int, period: int, puncture: int) -> int:
    raw_bits = 2 * total_steps
    full_periods = raw_bits // period
    rem_bits = raw_bits % period
    period_mask = 0xFFFFFFFFFFFFFFFF if period == 64 else ((1 << period) - 1)
    ones_per = _popcount64(puncture & period_mask)
    rem_mask = 0 if rem_bits == 0 else (puncture & ((1 << rem_bits) - 1))
    return full_periods * ones_per + _popcount64(rem_mask)


def _coerce_llr_buffer(llrs: Union[BufferLike, Sequence[int]], width: int) -> BufferLike:
    code = "b" if width == 8 else "h"
    if isinstance(llrs, (list, tuple)):
        return array.array(code, llrs)
    try:
        mv = memoryview(llrs)  # type: ignore[arg-type]
    except TypeError:
        if isinstance(llrs, Sequence):
            return array.array(code, llrs)
        return llrs  # type: ignore[return-value]
    else:
        mv.release()
        return llrs  # type: ignore[return-value]


@dataclass(frozen=True)
class Evidence:
    """24-byte bobcat_evidence_t hypothesis-test evidence record."""

    omitted_hi: int = BOBCAT_LOG_ZERO
    reference_lo: int = 0
    flags: int = 0

    def to_bytes(self) -> bytes:
        raw = _ffi.EvidenceC()
        raw.flags = _u32(self.flags, "flags")
        raw.omitted_hi = _i64(self.omitted_hi, "omitted_hi")
        raw.reference_lo = _i64(self.reference_lo, "reference_lo")
        return ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))


@dataclass(frozen=True)
class Candidate:
    """32-byte bobcat_candidate_t hypothesis-test candidate entry."""

    log_mass_lo: int
    log_mass_hi: int
    index: int = 0
    checked: int = 0
    failed: int = 0
    residual_rank: int = 0

    def to_c(self) -> _ffi.CandidateC:
        raw = _ffi.CandidateC()
        raw.log_mass_lo = _i64(self.log_mass_lo, "log_mass_lo")
        raw.log_mass_hi = _i64(self.log_mass_hi, "log_mass_hi")
        raw.index = _u32(self.index, "index")
        raw.checked = _u32(self.checked, "checked")
        raw.failed = _u32(self.failed, "failed")
        raw.residual_rank = _u32(self.residual_rank, "residual_rank")
        return raw


def pack_candidates(candidates: Sequence[Candidate]) -> bytes:
    n = len(candidates)
    if n == 0:
        return b""
    arr_ty = _ffi.CandidateC * n
    arr = arr_ty(*(c.to_c() for c in candidates))
    return ctypes.string_at(ctypes.addressof(arr), ctypes.sizeof(arr))


@dataclass(frozen=True)
class Geometry:
    """40-byte bobcat_geometry_t compiled codec geometry summary."""

    codec: Codec
    min_looks: int
    mandatory_checks: int
    max_batch: int
    data_bits: int
    wire_bits: int
    data_bytes: int
    wire_bytes: int
    workspace_bytes: int
    plan_bytes: int

    @property
    def decoded_bytes(self) -> int:
        """Expected decoded output span bytes (`wire_bytes` for RS1B and ADSB, `data_bytes` otherwise)."""
        return self.wire_bytes if self.codec in (Codec.RS1B, Codec.ADSB) else self.data_bytes


def decoded_bytes(geom: Geometry) -> int:
    """Return expected decoded output span bytes for a compiled `Geometry`."""
    if not isinstance(geom, Geometry):
        raise TypeError("geom must be a Geometry")
    return geom.decoded_bytes


def qr_unpack_winner(winner: int) -> Tuple[int, QrEcLevel, int]:
    """Unpack `(version, ec_level, mask_pattern)` from a self-describing `QrModel2` `VerifyResult.winner`."""
    w = _u32(winner, "winner")
    if w >= 1280:
        raise ValueError(f"winner {w} is out of self-describing QR Model 2 range [0, 1280)")
    return ((w >> 5) + 1, QrEcLevel((w >> 3) & 3), w & 7)


def workspace_soft_diag(workspace: Workspace) -> Optional[SoftResult]:
    """Read last staged soft-decision diagnostic record from a `Workspace`, or `None` if absent."""
    if not isinstance(workspace, Workspace):
        raise TypeError("workspace must be a Workspace")
    return workspace.soft_diag()


def workspace_hard_diag(workspace: Workspace) -> List[HardResult]:
    """Read last staged per-word hard-decision diagnostic records from a `Workspace`."""
    if not isinstance(workspace, Workspace):
        raise TypeError("workspace must be a Workspace")
    res = workspace.hard_diag()
    return list(res) if res is not None else []


_CONTEXT_INIT_LOCK = threading.Lock()


class Context:
    """Immutable thread-safe BOBCAT_SOFT_DECISION_1.0 execution context."""

    __slots__ = ("_native",)

    def __init__(self, requested_isa: Union[Isa, int] = Isa.AUTO, flags: int = 0) -> None:
        with _CONTEXT_INIT_LOCK:
            if hasattr(self, "_native"):
                raise RuntimeError("Context is already initialized")
            self._native = _ext.NativeContext(
                _u32(requested_isa, "requested_isa"),
                _u32(flags, "flags"),
            )

    @property
    def requested_isa(self) -> Isa:
        return Isa(int(self._native.requested_isa))

    @property
    def active_isa(self) -> Isa:
        return Isa(int(self._native.active_isa))

    @property
    def flags(self) -> int:
        return int(self._native.flags)

    @property
    def closed(self) -> bool:
        return bool(self._native.closed)

    def close(self) -> None:
        self._native.close()

    def __enter__(self) -> "Context":
        self._native.__enter__()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self._native.close()

    def quantize_into(
        self,
        channel: Union[ChannelModel, int],
        samples_q12: BufferLike,
        llrs_out: BufferLike,
        width: int = 16,
    ) -> None:
        _ext.quantize_fast(self._native, channel, samples_q12, width, llrs_out)

    def quantize(
        self,
        channel: Union[ChannelModel, int],
        samples_q12: Union[BufferLike, Sequence[int]],
        width: int = 16,
    ) -> "array.array[int]":
        if isinstance(samples_q12, (list, tuple)):
            src: BufferLike = array.array("h", samples_q12)
        else:
            try:
                _probe_mv = memoryview(samples_q12)  # type: ignore[arg-type]
            except TypeError:
                if isinstance(samples_q12, Sequence):
                    src = array.array("h", samples_q12)
                else:
                    raise TypeError("samples_q12 must be an int16 (h) buffer or sequence of int") from None
            else:
                _probe_mv.release()
                src = samples_q12  # type: ignore[assignment]
        with memoryview(src) as mv:
            if _norm_pep3118_fmt(mv.format) != "h" or mv.itemsize != 2:
                raise TypeError("samples_q12 must be an int16 (h) buffer or sequence of int")
            if not mv.c_contiguous:
                raise ValueError("samples_q12 must be C-contiguous with non-negative strides")
            count = mv.nbytes // mv.itemsize
        out_code = "b" if width == 8 else "h"
        out = array.array(out_code, [0]) * count
        _ext.quantize_fast(self._native, channel, src, width, out)
        return out

    @staticmethod
    def verify_workspace_bytes(count: int) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_verify_workspace_bytes(_u32(count, "count"), ctypes.byref(out)))
        raise_for_status(st, "bobcat_verify_workspace_bytes")
        return int(out.value)

    def verify_into(
        self,
        policy: VerifyPolicy,
        evidence_bytes: bytes,
        candidates_bytes: BufferLike,
        count: int,
        workspace: BufferLike,
        out_result: VerifyResult,
    ) -> None:
        _ext.verify_fast(
            self._native,
            policy,
            evidence_bytes,
            candidates_bytes,
            count,
            workspace,
            out_result,
        )

    def verify(
        self,
        policy: VerifyPolicy,
        evidence: Evidence,
        candidates: Sequence[Candidate],
        workspace: Optional[BufferLike] = None,
    ) -> VerifyResult:
        ev_b = evidence.to_bytes()
        cand_b = pack_candidates(candidates)
        cnt = len(candidates)
        vr = VerifyResult()
        if workspace is None:
            with Workspace(self.verify_workspace_bytes(cnt)) as ws:
                self.verify_into(policy, ev_b, cand_b, cnt, ws, vr)
        else:
            self.verify_into(policy, ev_b, cand_b, cnt, workspace, vr)
        return vr

    def llr_accumulate_into(
        self,
        accum: BufferLike,
        frame_llr: BufferLike,
        confidence_weight: int = 1,
        glare_erasure_mask: Optional[BufferLike] = None,
    ) -> None:
        _ext.llr_accumulate_fast(self._native, accum, frame_llr, glare_erasure_mask, confidence_weight)

    def llr_accumulate(
        self,
        accum: BufferLike,
        frame_llr: Union[BufferLike, Sequence[int]],
        glare_erasure_mask: Optional[Union[BufferLike, Sequence[int]]] = None,
        confidence_weight: int = 1,
    ) -> BufferLike:
        frm_buf = _coerce_llr_buffer(frame_llr, 8)
        msk_buf: Optional[BufferLike]
        if glare_erasure_mask is None:
            msk_buf = None
        elif isinstance(glare_erasure_mask, (list, tuple)):
            validated_mask = bytearray(len(glare_erasure_mask))
            for idx_m, x in enumerate(glare_erasure_mask):
                if isinstance(x, bool):
                    raise TypeError("glare_erasure_mask elements must be int in 0..255, not bool")
                iv = operator.index(x)
                if iv < 0 or iv > 255:
                    raise BobcatInvalidArgError(
                        f"glare_erasure_mask[{idx_m}]={iv} out of valid uint8 range 0..255"
                    )
                validated_mask[idx_m] = iv
            msk_buf = bytes(validated_mask)
        else:
            msk_buf = glare_erasure_mask
        self.llr_accumulate_into(accum, frm_buf, confidence_weight, msk_buf)
        return accum

    def llr_finalize_i8_into(self, accum: BufferLike, out_llr: BufferLike) -> None:
        _ext.llr_finalize_i8_fast(self._native, accum, out_llr)

    def llr_finalize_i8(
        self,
        accum: Union[BufferLike, Sequence[int]],
        out_llr: Optional[BufferLike] = None,
    ) -> BufferLike:
        src = array.array("h", accum) if isinstance(accum, (list, tuple)) else accum
        if out_llr is None:
            with memoryview(src) as mv:
                if _norm_pep3118_fmt(mv.format) != "h" or mv.itemsize != 2:
                    raise TypeError("accum must be an int16 (h) buffer or sequence of int")
                if not mv.c_contiguous:
                    raise ValueError("accum must be C-contiguous with non-negative strides")
                cnt = mv.nbytes // mv.itemsize
            dst: BufferLike = array.array("b", [0]) * cnt
        else:
            dst = out_llr
        self.llr_finalize_i8_into(src, dst)
        return dst


class Plan:
    """Thread-safe immutable precompiled BOBCAT_SOFT_DECISION_1.0 codec plan (exports 10..15)."""

    __slots__ = ("_native", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        codec: Union[Codec, int],
        params_bytes: bytes,
        *,
        batch: int = 1,
        flags: int = 0,
        generator: Optional[BufferLike] = None,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        self._native = _ext.plan_create(
            ctx._native,
            _u32(codec, "codec"),
            _u32(flags, "flags"),
            _u32(batch, "batch"),
            params_bytes,
            generator,
        )
        if pol_snap is not None:
            self._default_policy = pol_snap
        else:
            ml = int(self._native.min_looks)
            c_id = int(self._native.codec)
            b_sz = int(self._native.batch)
            eff_looks = max(ml, b_sz) if c_id == int(Codec.RS1B) else ml
            if c_id == int(Codec.VARA_HF):
                self._default_policy = VerifyPolicy(fa_bits=24, odds_bits=20, looks=eff_looks)
            elif c_id == int(Codec.ADSB):
                self._default_policy = VerifyPolicy(fa_bits=24, odds_bits=10, looks=eff_looks)
            else:
                self._default_policy = VerifyPolicy(looks=eff_looks)

    @classmethod
    def from_codec(
        cls,
        codec_obj: object,
        *,
        batch: int = 1,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Plan":
        if hasattr(codec_obj, "compile_plan"):
            return codec_obj.compile_plan(batch=batch, policy=policy)  # type: ignore[no-any-return]
        raise TypeError(f"{type(codec_obj).__name__} does not support Plan compilation")

    @property
    def closed(self) -> bool:
        return bool(self._native.closed)

    @property
    def codec(self) -> Codec:
        return Codec(int(self._native.codec))

    @property
    def batch(self) -> int:
        return int(self._native.batch)

    @property
    def min_looks(self) -> int:
        return int(self._native.min_looks)

    @property
    def mandatory_checks(self) -> int:
        return int(self._native.mandatory_checks)

    @property
    def max_batch(self) -> int:
        return int(self._native.max_batch)

    @property
    def data_bits(self) -> int:
        return int(self._native.data_bits)

    @property
    def wire_bits(self) -> int:
        return int(self._native.wire_bits)

    @property
    def data_bytes(self) -> int:
        return int(self._native.data_bytes)

    @property
    def wire_bytes(self) -> int:
        return int(self._native.wire_bytes)

    @property
    def decoded_bytes(self) -> int:
        return (
            self.wire_bytes
            if int(self._native.codec) in (int(Codec.RS1B), int(Codec.ADSB))
            else self.data_bytes
        )

    @property
    def workspace_bytes(self) -> int:
        return int(self._native.workspace_bytes)

    @property
    def plan_bytes(self) -> int:
        return int(self._native.plan_bytes)

    @property
    def geometry(self) -> Geometry:
        return Geometry(
            codec=self.codec,
            min_looks=self.min_looks,
            mandatory_checks=self.mandatory_checks,
            max_batch=self.max_batch,
            data_bits=self.data_bits,
            wire_bits=self.wire_bits,
            data_bytes=self.data_bytes,
            wire_bytes=self.wire_bytes,
            workspace_bytes=self.workspace_bytes,
            plan_bytes=self.plan_bytes,
        )

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes)

    def close(self) -> None:
        self._native.close()

    def __enter__(self) -> "Plan":
        self._native.__enter__()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self._native.close()

    def encode_into(self, data: BufferLike, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.plan_encode_fast(self._native, data, workspace, coded_out)

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self.wire_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        decoded_out: BufferLike,
        report: Union[HardResult, Sequence[HardResult]],
        erased: Optional[BufferLike] = None,
    ) -> None:
        _ext.plan_decode_fast(self._native, received, erased, workspace, decoded_out, report, 1)

    def try_decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        decoded_out: BufferLike,
        report: Union[HardResult, Sequence[HardResult]],
        erased: Optional[BufferLike] = None,
    ) -> int:
        return _ext.plan_decode_fast(  # type: ignore[no-any-return]
            self._native, received, erased, workspace, decoded_out, report, 0
        )

    def decode(
        self,
        received: BufferLike,
        workspace: Optional[BufferLike] = None,
        erased: Optional[BufferLike] = None,
    ) -> Tuple[bytes, Union[HardResult, List[HardResult]]]:
        b = self.batch
        out = bytearray(self.decoded_bytes)
        rep: Union[HardResult, List[HardResult]] = HardResult() if b == 1 else [HardResult() for _ in range(b)]
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(received, ws, out, rep, erased)
        else:
            self.decode_into(received, workspace, out, rep, erased)
        return bytes(out), rep

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        decoded_out: BufferLike,
        report: Union[SoftResult, Sequence[SoftResult]],
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
        aux: Optional[BufferLike] = None,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.plan_decode_soft_fast(
            self._native, pol, llrs, llr_width, reference_llrs, ref_width, aux, workspace, decoded_out, report, 1
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        decoded_out: BufferLike,
        report: Union[SoftResult, Sequence[SoftResult]],
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
        aux: Optional[BufferLike] = None,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return _ext.plan_decode_soft_fast(  # type: ignore[no-any-return]
            self._native, pol, llrs, llr_width, reference_llrs, ref_width, aux, workspace, decoded_out, report, 0
        )

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
        aux: Optional[BufferLike] = None,
    ) -> Tuple[bytes, Union[SoftResult, List[SoftResult]]]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        b = self.batch
        out = bytearray(self.decoded_bytes)
        rep: Union[SoftResult, List[SoftResult]] = SoftResult() if b == 1 else [SoftResult() for _ in range(b)]
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width, aux)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width, aux)
        return bytes(out), rep


# ---------------------------------------------------------------------------
# M1-A: Rs1b & QrHeader
# ---------------------------------------------------------------------------


class Rs1b:
    """S=1B GF(2^8) Reed-Solomon hard, erasure, and soft GMD/Gray-Chase-II/glare codec."""

    __slots__ = (
        "_ctx",
        "_n",
        "_k",
        "_wk_bytes",
        "_wn_bytes",
        "_wn_bits",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
        "_auto_batch_policies",
    )

    def __init__(
        self,
        ctx: Context,
        n: int,
        k: int,
        *,
        polynomial: int = 0x11D,
        fcr: int = 0,
        prim: int = 1,
        basis: Union[RsBasis, int] = RsBasis.POLY,
        soft_mode: Union[RsSoftMode, int] = RsSoftMode.GMD_CHASE,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.Rs1bParamsC()
        raw.n = _u32(n, "n")
        raw.k = _u32(k, "k")
        raw.polynomial = _u32(polynomial, "polynomial")
        raw.fcr = _u32(fcr, "fcr")
        raw.prim = _u32(prim, "prim")
        pol_snap = _snapshot_policy(policy)
        raw.basis = _u32(basis, "basis")
        raw.soft_mode = _u32(soft_mode, "soft_mode")
        self._ctx = ctx
        self._n = int(raw.n)
        self._k = int(raw.k)
        self._wk_bytes = tuple(w * self._k for w in range(65))
        self._wn_bytes = tuple(w * self._n for w in range(65))
        self._wn_bits = tuple(w * self._n * 8 for w in range(65))
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        self._auto_batch_policies: Dict[int, VerifyPolicy] = {1: self._default_policy}
        _ = self.workspace_bytes(1)

    @classmethod
    def qr_v1h(
        cls,
        ctx: Context,
        *,
        soft_mode: Union[RsSoftMode, int] = RsSoftMode.GMD_CHASE,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Rs1b":
        """QR Version 1-H RS(26, 9) over 0x11D with FCR=0, prim=1."""
        return cls(
            ctx,
            n=26,
            k=9,
            polynomial=0x11D,
            fcr=0,
            prim=1,
            basis=RsBasis.POLY,
            soft_mode=soft_mode,
            policy=policy,
        )

    def _resolve_policy(self, policy: Optional[VerifyPolicy], words: int) -> VerifyPolicy:
        if policy is not None:
            return policy
        if (
            self._user_policy is not None
            or isinstance(words, bool)
            or not isinstance(words, int)
            or words <= 1
            or words > _ffi.BOBCAT_MAX_WORDS
        ):
            return self._default_policy
        pol = self._auto_batch_policies.get(words)
        if pol is None:
            pol = VerifyPolicy(looks=words)
            self._auto_batch_policies[words] = pol
        return pol

    @property
    def n(self) -> int:
        return self._n

    @property
    def k(self) -> int:
        return self._k

    def workspace_bytes(self, words: int = 1) -> int:
        w = _u32(words, "words")
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_rs1b_workspace_bytes(ctypes.byref(self._params_c), w, ctypes.byref(out)))
        raise_for_status(st, "bobcat_rs1b_workspace_bytes")
        return int(out.value)

    def new_workspace(self, words: int = 1) -> Workspace:
        return Workspace(self.workspace_bytes(words))

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.RS1B, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, messages: BufferLike, workspace: BufferLike, codewords_out: BufferLike, words: int = 1) -> None:
        kb = self._wk_bytes[words] if 1 <= words <= 64 else 0
        nb = self._wn_bytes[words] if 1 <= words <= 64 else 0
        _ext.encode_fast(
            1,
            self._ctx._native,
            self._params_bytes,
            None,
            words,
            messages,
            kb,
            workspace,
            codewords_out,
            nb,
        )

    def encode(self, messages: BufferLike, workspace: Optional[BufferLike] = None, words: int = 1) -> bytes:
        req_ws = self.workspace_bytes(words)
        out = bytearray(words * self._n)
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.encode_into(messages, ws, out, words)
        else:
            self.encode_into(messages, workspace, out, words)
        return bytes(out)

    def decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[HardResult, Sequence[HardResult]],
        words: int = 1,
        erased: Optional[BufferLike] = None,
    ) -> None:
        nb = self._wn_bytes[words] if 1 <= words <= 64 else 0
        _ext.decode_hard_fast(
            1,
            self._ctx._native,
            self._params_bytes,
            words,
            received,
            nb,
            erased,
            workspace,
            corrected_out,
            nb,
            report,
            1,
        )

    def try_decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[HardResult, Sequence[HardResult]],
        words: int = 1,
        erased: Optional[BufferLike] = None,
    ) -> int:
        nb = self._wn_bytes[words] if 1 <= words <= 64 else 0
        return (
            _ext.decode_hard_fast(
                1,
                self._ctx._native,
                self._params_bytes,
                words,
                received,
                nb,
                erased,
                workspace,
                corrected_out,
                nb,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode(
        self,
        received: BufferLike,
        workspace: Optional[BufferLike] = None,
        words: int = 1,
        erased: Optional[BufferLike] = None,
    ) -> Tuple[bytes, Union[HardResult, List[HardResult]]]:
        req_ws = self.workspace_bytes(words)
        out = bytearray(words * self._n)
        rep: Union[HardResult, List[HardResult]] = HardResult() if words == 1 else [HardResult() for _ in range(words)]
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.decode_into(received, ws, out, rep, words, erased)
        else:
            self.decode_into(received, workspace, out, rep, words, erased)
        return bytes(out), rep

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[SoftResult, Sequence[SoftResult]],
        words: int = 1,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        erased: Optional[BufferLike] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = self._resolve_policy(policy, words)
        nbits = self._wn_bits[words] if 1 <= words <= 64 else 0
        nb = self._wn_bytes[words] if 1 <= words <= 64 else 0
        _ext.decode_soft_fast(
            1,
            self._ctx._native,
            self._params_bytes,
            erased,
            pol,
            llrs,
            llr_width,
            nbits,
            reference_llrs,
            ref_width,
            words,
            workspace,
            corrected_out,
            nb,
            report,
            1,
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[SoftResult, Sequence[SoftResult]],
        words: int = 1,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        erased: Optional[BufferLike] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = self._resolve_policy(policy, words)
        nbits = self._wn_bits[words] if 1 <= words <= 64 else 0
        nb = self._wn_bytes[words] if 1 <= words <= 64 else 0
        return (
            _ext.decode_soft_fast(
                1,
                self._ctx._native,
                self._params_bytes,
                erased,
                pol,
                llrs,
                llr_width,
                nbits,
                reference_llrs,
                ref_width,
                words,
                workspace,
                corrected_out,
                nb,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        words: int = 1,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        erased: Optional[BufferLike] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, Union[SoftResult, List[SoftResult]]]:
        req_ws = self.workspace_bytes(words)
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        out = bytearray(words * self._n)
        rep: Union[SoftResult, List[SoftResult]] = SoftResult() if words == 1 else [SoftResult() for _ in range(words)]
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, words, llr_width, policy, erased, reference_llrs, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, words, llr_width, policy, erased, reference_llrs, ref_width)
        return bytes(out), rep


class QrHeader:
    """QR Format (15,5,7) and Version (18,6,6) soft ML header wrapper over GolayShort."""

    __slots__ = ("_ctx", "_profile", "_copies", "_codeword_bits", "_params_c", "_params_bytes", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        profile: Union[QrProfile, int] = QrProfile.FORMAT,
        copies: int = 2,
        *,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        if isinstance(profile, enum.Enum) and not isinstance(profile, QrProfile):
            raise BobcatInvalidArgError(
                f"QrHeader profile must be QrProfile or int, got {type(profile).__name__}"
            )
        prof_in = _u32(profile, "profile")
        cop_u32 = _u32(copies, "copies")
        if cop_u32 == 0:
            cop_u32 = 1
        elif cop_u32 not in (1, 2):
            raise BobcatInvalidArgError("QrHeader copies must be 0, 1, or 2")
        if prof_in == int(QrProfile.FORMAT):
            short_prof = int(ShortProfile.QR_FORMAT)
            cw_bits = 15
        elif prof_in == int(QrProfile.VERSION):
            short_prof = int(ShortProfile.QR_VERSION)
            cw_bits = 18
        else:
            short_prof = 999
            cw_bits = 15

        raw = _ffi.GolayShortParamsC()
        raw.profile = short_prof
        raw.algorithm = int(ShortAlgorithm.ML)
        raw.uap = 0
        raw.flags = 0
        raw.copies = cop_u32
        raw.coset_mask = 0
        self._ctx = ctx
        self._profile = prof_in
        self._copies = int(cop_u32)
        self._codeword_bits = cw_bits
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        _ = self.workspace_bytes()

    @property
    def total_llr_count(self) -> int:
        return self._copies * self._codeword_bits

    @property
    def codeword_bytes(self) -> int:
        return (self.total_llr_count + 7) // 8

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_golay_short_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_golay_short_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def encode_into(self, value: int, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.qr_header_encode_fast(self._ctx._native, self._params_bytes, _u32(value, "value"), workspace, codeword_out)

    def encode(self, value: int, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self.codeword_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(value, ws, out)
        else:
            self.encode_into(value, workspace, out)
        return bytes(out)

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        value_out_1b: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            2,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            self.total_llr_count,
            reference_llrs,
            ref_width,
            1,
            workspace,
            value_out_1b,
            1,
            report,
            1,
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        value_out_1b: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                2,
                self._ctx._native,
                self._params_bytes,
                None,
                pol,
                llrs,
                llr_width,
                self.total_llr_count,
                reference_llrs,
                ref_width,
                1,
                workspace,
                value_out_1b,
                1,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[int, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        out = bytearray(1)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, reference_llrs, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, reference_llrs, ref_width)
        return int(out[0]), rep


# ---------------------------------------------------------------------------
# M1-B: GolayShort
# ---------------------------------------------------------------------------

_SHORT_GEOM = {
    int(ShortProfile.M17): (12, 24),
    int(ShortProfile.POCSAG31): (21, 31),
    int(ShortProfile.POCSAG32): (21, 32),
    int(ShortProfile.BT15): (10, 15),
    int(ShortProfile.BT_HEC): (10, 54),
    int(ShortProfile.TC63): (56, 64),
    int(ShortProfile.P25_NID): (16, 64),
    int(ShortProfile.DMR_QR16): (7, 16),
    int(ShortProfile.QR_FORMAT): (5, 15),
    int(ShortProfile.QR_VERSION): (6, 18),
}


def _pack_short_msg_bytes(data: Union[BufferLike, int], data_bits: int, data_bytes: int) -> BufferLike:
    if isinstance(data, bool):
        raise TypeError("data must be bytes-like or int, not bool")
    if isinstance(data, int):
        if data < 0 or data >= (1 << data_bits):
            raise BobcatInvalidArgError(f"integer message {data} out of {data_bits}-bit range")
        shift = data_bytes * 8 - data_bits
        return (data << shift).to_bytes(data_bytes, "big")
    return data


def _unpack_short_msg_int(data_bytes_val: bytes, data_bits: int, data_bytes: int) -> int:
    shift = data_bytes * 8 - data_bits
    return int.from_bytes(data_bytes_val, "big") >> shift


@dataclass(frozen=True)
class ShortLook:
    """24-byte bobcat_short_look_t per-hypothesis diagnostic summary."""

    best_metric: int
    second_metric: int
    corrected: int
    polarity_flipped: int

    @property
    def llr_margin(self) -> int:
        return (1 << 63) - 1 if self.second_metric == (1 << 63) - 1 else (self.second_metric - self.best_metric)

    @classmethod
    def from_c(cls, raw: _ffi.ShortLookC) -> "ShortLook":
        return cls(
            best_metric=int(raw.best_metric),
            second_metric=int(raw.second_metric),
            corrected=int(raw.corrected),
            polarity_flipped=int(raw.polarity_flipped),
        )


class ShortBatchDecoded:
    """Verified multi-hypothesis short-code batch output with attribute & dict access."""

    _DICT_KEYS = (
        "data",
        "payload",
        "msg",
        "hypothesis_index",
        "polarity_flipped",
        "llr_margin",
        "best_metric",
        "second_metric",
        "corrected",
        "effective_looks",
        "kind",
        "accepted",
        "accepted_raw",
        "log_post_ratio",
        "posterior_q",
        "pfa_bound_log2",
        "flags",
        "candidate_count",
        "winner",
        "residual_rank",
        "verify",
        "looks",
    )

    __slots__ = ("data", "msg", "report", "looks")

    def __init__(
        self,
        data: bytes,
        msg: int,
        report: ShortBatchResult,
        looks: Optional[Tuple[ShortLook, ...]] = None,
    ) -> None:
        self.data = data
        self.msg = msg
        self.report = report
        self.looks = looks

    @property
    def payload(self) -> bytes:
        return self.data

    @property
    def hypothesis_index(self) -> int:
        return int(self.report.hypothesis_index)

    @property
    def polarity_flipped(self) -> int:
        return int(self.report.polarity_flipped)

    @property
    def llr_margin(self) -> int:
        return int(self.report.llr_margin)

    @property
    def best_metric(self) -> int:
        return int(self.report.best_metric)

    @property
    def second_metric(self) -> int:
        return int(self.report.second_metric)

    @property
    def corrected(self) -> int:
        return int(self.report.corrected)

    @property
    def effective_looks(self) -> int:
        return int(self.report.effective_looks)

    @property
    def kind(self) -> int:
        return int(self.report.kind)

    @property
    def verify(self) -> VerifyResult:
        return self.report.verify

    @property
    def accepted(self) -> bool:
        return bool(self.report.accepted)

    @property
    def accepted_raw(self) -> int:
        return int(self.report.accepted_raw)

    @property
    def log_post_ratio(self) -> int:
        return int(self.report.log_post_ratio)

    @property
    def posterior_q(self) -> int:
        return int(self.report.posterior_q)

    @property
    def pfa_bound_log2(self) -> int:
        return int(self.report.pfa_bound_log2)

    @property
    def flags(self) -> int:
        return int(self.report.flags)

    @property
    def candidate_count(self) -> int:
        return int(self.report.candidate_count)

    @property
    def winner(self) -> int:
        return int(self.report.winner)

    @property
    def residual_rank(self) -> int:
        return int(self.report.residual_rank)

    def __iter__(self):
        yield self.data
        yield self.report

    def __contains__(self, key: object) -> bool:
        return isinstance(key, str) and key in self._DICT_KEYS

    def __getitem__(self, key: str) -> object:
        if not isinstance(key, str) or key not in self._DICT_KEYS:
            raise KeyError(key)
        return getattr(self, key)

    def get(self, key: str, default: object = None) -> object:
        if isinstance(key, str) and key in self._DICT_KEYS:
            return getattr(self, key)
        return default

    def keys(self) -> Tuple[str, ...]:
        return self._DICT_KEYS

    def values(self) -> Tuple[object, ...]:
        return tuple(getattr(self, k) for k in self._DICT_KEYS)

    def items(self) -> Tuple[Tuple[str, object], ...]:
        return tuple((k, getattr(self, k)) for k in self._DICT_KEYS)

    def to_dict(self) -> dict[str, object]:
        return {k: getattr(self, k) for k in self._DICT_KEYS}


_MAX_SHORT_BATCH_LOOKS = 1_048_576


def _coerce_looks_int(looks: object) -> int:
    if isinstance(looks, bool):
        raise TypeError("looks must be an integer, not bool")
    n = operator.index(looks)  # type: ignore[arg-type]
    if n < 1 or n > _MAX_SHORT_BATCH_LOOKS:
        raise BobcatInvalidArgError(f"looks={n} must be in 1..{_MAX_SHORT_BATCH_LOOKS}")
    return n


def _prepare_batch_llrs(
    llrs: Union[BufferLike, Sequence[int], Sequence[Sequence[int]]],
    codeword_bits: int,
    llr_width: Optional[int],
    looks: Optional[int],
) -> Tuple[BufferLike, int, int]:
    req_looks: Optional[int] = None if looks is None else _coerce_looks_int(looks)

    req_w: Optional[int] = None
    if llr_width is not None:
        if isinstance(llr_width, bool):
            raise TypeError("llr_width must be 8 or 16, not bool")
        req_w = operator.index(llr_width)
        if req_w not in (8, 16):
            raise BobcatInvalidArgError(f"llr_width must be 8 or 16, got {req_w}")

    if not isinstance(llrs, (list, tuple)):
        convert_u8 = False
        raw_u8_bytes = b""
        with memoryview(llrs) as mv:
            if mv.ndim > 2:
                raise BobcatInvalidArgError(f"llrs buffer ndim={mv.ndim} exceeds 2D")
            fmt = _norm_pep3118_fmt(mv.format)
            if fmt == "b":
                inferred_w = 8
            elif fmt == "h":
                inferred_w = 16
            elif fmt in ("B", "c") and req_w == 8:
                convert_u8 = True
                inferred_w = 8
            else:
                raise TypeError(f"llrs buffer format must be int8 ('b') or int16 ('h'), got {mv.format!r}")
            w = inferred_w if req_w is None else req_w
            if w != inferred_w:
                raise TypeError(f"llr_width={w} mismatches buffer dtype format {mv.format!r}")
            item_b = 1 if w == 8 else 2
            total_elems = mv.nbytes // item_b
            if mv.ndim == 2:
                if mv.shape[1] != codeword_bits:
                    raise BobcatInvalidArgError(
                        f"2D llrs second dimension {mv.shape[1]} != codeword_bits {codeword_bits}"
                    )
                rows_2d = int(mv.shape[0])
                if req_looks is not None and rows_2d != req_looks:
                    raise BobcatInvalidArgError(
                        f"2D llrs row count {rows_2d} != requested looks {req_looks}"
                    )
                n_looks = rows_2d
            elif req_looks is None:
                if total_elems == 0 or (total_elems % codeword_bits) != 0:
                    raise BobcatInvalidArgError(
                        f"llrs element count {total_elems} is not a positive multiple of codeword_bits {codeword_bits}"
                    )
                n_looks = total_elems // codeword_bits
            else:
                n_looks = req_looks
            if n_looks < 1 or n_looks > _MAX_SHORT_BATCH_LOOKS:
                raise BobcatInvalidArgError(f"looks={n_looks} must be in 1..{_MAX_SHORT_BATCH_LOOKS}")
            if total_elems != n_looks * codeword_bits:
                raise BobcatInvalidArgError(
                    f"llrs element count {total_elems} != looks * codeword_bits ({n_looks * codeword_bits})"
                )
            if convert_u8:
                raw_u8_bytes = mv.tobytes()
        if convert_u8:
            arr8 = array.array("b")
            arr8.frombytes(raw_u8_bytes)
            return arr8, 8, n_looks
        return llrs, w, n_looks

    w = 16 if req_w is None else req_w
    code = "b" if w == 8 else "h"
    if len(llrs) > 0 and isinstance(llrs[0], (list, tuple, array.array, bytes, bytearray, memoryview)):
        n_rows = len(llrs)
        if n_rows < 1 or n_rows > _MAX_SHORT_BATCH_LOOKS:
            raise BobcatInvalidArgError(f"2D llrs row count {n_rows} must be in 1..{_MAX_SHORT_BATCH_LOOKS}")
        if req_looks is not None and n_rows != req_looks:
            raise BobcatInvalidArgError(f"2D llrs row count {n_rows} != requested looks {req_looks}")
        flat = array.array(code)
        for r_idx, row in enumerate(llrs):
            if not isinstance(row, (list, tuple, array.array, bytes, bytearray, memoryview)):
                raise TypeError(f"2D llrs row {r_idx} is not a sequence or buffer")
            if len(row) != codeword_bits:
                raise BobcatInvalidArgError(
                    f"ragged 2D llrs row {r_idx} has length {len(row)} != codeword_bits {codeword_bits}"
                )
            flat.extend(row)  # type: ignore[arg-type]
        return flat, w, n_rows
    flat1d = array.array(code, llrs)  # type: ignore[arg-type]
    if req_looks is None:
        if len(flat1d) == 0 or (len(flat1d) % codeword_bits) != 0:
            raise BobcatInvalidArgError(
                f"llrs length {len(flat1d)} is not a positive multiple of codeword_bits {codeword_bits}"
            )
        n_looks = len(flat1d) // codeword_bits
    else:
        n_looks = req_looks
    if n_looks < 1 or n_looks > _MAX_SHORT_BATCH_LOOKS:
        raise BobcatInvalidArgError(f"looks={n_looks} must be in 1..{_MAX_SHORT_BATCH_LOOKS}")
    if len(flat1d) != n_looks * codeword_bits:
        raise BobcatInvalidArgError(
            f"llrs length {len(flat1d)} != looks * codeword_bits ({n_looks * codeword_bits})"
        )
    return flat1d, w, n_looks


class GolayShort:
    """Turyn (24,12,8) Golay & short wireless/optical block codecs (all 10 BOBCAT_SHORT_* profiles)."""

    __slots__ = (
        "_ctx",
        "_profile",
        "_algorithm",
        "_flags",
        "_copies",
        "_coset_mask",
        "_data_bits",
        "_codeword_bits",
        "_data_bytes",
        "_codeword_bytes",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        profile: Union[ShortProfile, int] = ShortProfile.M17,
        algorithm: Union[ShortAlgorithm, int] = ShortAlgorithm.ML,
        *,
        uap: int = 0,
        flags: Union[ShortFlag, int] = 0,
        copies: int = 1,
        coset_mask: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        raw = _ffi.GolayShortParamsC()
        raw.profile = _u32(profile, "profile")
        raw.algorithm = _u32(algorithm, "algorithm")
        raw.uap = _u32(uap, "uap")
        raw.flags = _u32(flags, "flags")
        raw.copies = _u32(copies, "copies")
        mask64 = _u64(coset_mask, "coset_mask")
        raw.coset_mask = mask64
        self._ctx = ctx
        self._profile = int(raw.profile)
        self._algorithm = int(raw.algorithm)
        self._flags = int(raw.flags)
        self._copies = 1 if int(raw.copies) == 0 else int(raw.copies)
        self._coset_mask = mask64
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        _ = self.workspace_bytes()
        k_bits, base_n_bits = _SHORT_GEOM[self._profile]
        n_bits = (
            base_n_bits * self._copies
            if self._profile in (int(ShortProfile.QR_FORMAT), int(ShortProfile.QR_VERSION))
            else base_n_bits
        )
        self._data_bits = k_bits
        self._codeword_bits = n_bits
        self._data_bytes = (k_bits + 7) // 8
        self._codeword_bytes = (n_bits + 7) // 8

    @property
    def data_bits(self) -> int:
        return self._data_bits

    @property
    def codeword_bits(self) -> int:
        return self._codeword_bits

    @property
    def data_bytes(self) -> int:
        return self._data_bytes

    @property
    def codeword_bytes(self) -> int:
        return self._codeword_bytes

    @property
    def flags(self) -> int:
        return self._flags

    @property
    def copies(self) -> int:
        return self._copies

    @property
    def coset_mask(self) -> int:
        return self._coset_mask

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_golay_short_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_golay_short_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.GOLAY_SHORT, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.encode_fast(
            2,
            self._ctx._native,
            self._params_bytes,
            None,
            1,
            data,
            self._data_bytes,
            workspace,
            codeword_out,
            self._codeword_bytes,
        )

    def encode(self, data: Union[BufferLike, int], workspace: Optional[BufferLike] = None) -> bytes:
        packed = _pack_short_msg_bytes(data, self._data_bits, self._data_bytes)
        out = bytearray(self._codeword_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(packed, ws, out)
        else:
            self.encode_into(packed, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: HardResult,
    ) -> None:
        _ext.decode_hard_fast(
            2,
            self._ctx._native,
            self._params_bytes,
            1,
            received,
            self._codeword_bytes,
            None,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: HardResult,
    ) -> int:
        return (
            _ext.decode_hard_fast(
                2,
                self._ctx._native,
                self._params_bytes,
                1,
                received,
                self._codeword_bytes,
                None,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode(self, received: BufferLike, workspace: Optional[BufferLike] = None) -> Tuple[bytes, HardResult]:
        out = bytearray(self._data_bytes)
        rep = HardResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(received, ws, out, rep)
        else:
            self.decode_into(received, workspace, out, rep)
        return bytes(out), rep

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            3,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            self._codeword_bits,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                3,
                self._ctx._native,
                self._params_bytes,
                None,
                pol,
                llrs,
                llr_width,
                self._codeword_bits,
                reference_llrs,
                ref_width,
                1,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep

    def decode_batch_into(
        self,
        llrs: BufferLike,
        looks: int,
        workspace: BufferLike,
        data_out: BufferLike,
        report: ShortBatchResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
        look_reports_buf: Optional[BufferLike] = None,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.short_decode_batch_fast(
            self._ctx._native,
            self._params_bytes,
            pol,
            llrs,
            llr_width,
            reference_llrs,
            ref_width,
            looks,
            workspace,
            data_out,
            report,
            look_reports_buf,
            1,
        )

    def try_decode_batch_into(
        self,
        llrs: BufferLike,
        looks: int,
        workspace: BufferLike,
        data_out: BufferLike,
        report: ShortBatchResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
        look_reports_buf: Optional[BufferLike] = None,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.short_decode_batch_fast(
                self._ctx._native,
                self._params_bytes,
                pol,
                llrs,
                llr_width,
                reference_llrs,
                ref_width,
                looks,
                workspace,
                data_out,
                report,
                look_reports_buf,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_batch(
        self,
        llrs: Union[BufferLike, Sequence[int], Sequence[Sequence[int]]],
        looks: Optional[int] = None,
        *,
        workspace: Optional[BufferLike] = None,
        llr_width: Optional[int] = None,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: Optional[int] = None,
        return_looks: bool = False,
    ) -> ShortBatchDecoded:
        llr_buf, eff_w, n_looks = _prepare_batch_llrs(llrs, self._codeword_bits, llr_width, looks)
        eff_ref_w = eff_w if ref_width is None else int(ref_width)
        ref_buf: Optional[BufferLike]
        if reference_llrs is None:
            ref_buf = None
        elif isinstance(reference_llrs, (list, tuple)):
            ref_buf = _coerce_llr_buffer(reference_llrs, eff_ref_w)
        else:
            rmv = memoryview(reference_llrs)
            rfmt = _norm_pep3118_fmt(rmv.format)
            if rfmt == "b" and ref_width is None:
                eff_ref_w = 8
            elif rfmt == "h" and ref_width is None:
                eff_ref_w = 16
            rmv.release()
            ref_buf = reference_llrs

        out = bytearray(self._data_bytes)
        rep = ShortBatchResult()
        look_arr = (_ffi.ShortLookC * n_looks)() if return_looks else None
        look_view = memoryview(look_arr).cast("B") if look_arr is not None else None
        try:
            if workspace is None:
                with self.new_workspace() as ws:
                    self.decode_batch_into(
                        llr_buf, n_looks, ws, out, rep, eff_w, policy, ref_buf, eff_ref_w, look_view
                    )
            else:
                self.decode_batch_into(
                    llr_buf, n_looks, workspace, out, rep, eff_w, policy, ref_buf, eff_ref_w, look_view
                )
        finally:
            if look_view is not None:
                look_view.release()
        out_b = bytes(out)
        msg_int = _unpack_short_msg_int(out_b, self._data_bits, self._data_bytes)
        looks_tup = tuple(ShortLook.from_c(look_arr[i]) for i in range(n_looks)) if look_arr is not None else None
        return ShortBatchDecoded(data=out_b, msg=msg_int, report=rep, looks=looks_tup)


# ---------------------------------------------------------------------------
# M2-A: ViterbiWava & Mlse
# ---------------------------------------------------------------------------

_M17_LSF_PUNCTURE = 0x1BBBBBBBBBBBBBBB


class ViterbiWava:
    """Convolutional Viterbi, list-Viterbi, 4-pass tail-biting WAVA, M17 LSF & CCSDS concatenated codec."""

    __slots__ = (
        "_ctx",
        "_profile",
        "_data_bytes",
        "_coded_bits",
        "_coded_bytes",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        constraint: int,
        data_bits: int,
        g0: int,
        g1: int,
        *,
        invert: int = 0,
        termination: Union[Termination, int] = Termination.ZERO_TAIL,
        puncture: int = 1,
        period: int = 1,
        list_size: int = 1,
        profile: Union[TrellisProfile, int] = TrellisProfile.RAW,
        interleave: int = 0,
        start_state: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.ViterbiWavaParamsC()
        raw.constraint = _u32(constraint, "constraint")
        raw.data_bits = _u32(data_bits, "data_bits")
        raw.g0 = _u32(g0, "g0")
        raw.g1 = _u32(g1, "g1")
        pol_snap = _snapshot_policy(policy)
        raw.invert = _u32(invert, "invert")
        raw.termination = _u32(termination, "termination")
        raw.puncture = _u64(puncture, "puncture")
        raw.period = _u32(period, "period")
        raw.list = _u32(list_size, "list_size")
        raw.profile = _u32(profile, "profile")
        raw.interleave = _u32(interleave, "interleave")
        raw.start_state = _u32(start_state, "start_state")
        self._ctx = ctx
        self._profile = int(raw.profile)
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        _ = self.workspace_bytes()

        if self._profile == int(TrellisProfile.M17_LSF):
            self._data_bytes = 28
        elif self._profile == int(TrellisProfile.CCSDS_RS):
            self._data_bytes = 223 * int(raw.interleave)
        else:
            self._data_bytes = (int(raw.data_bits) + 7) // 8

        total_steps = (
            int(raw.data_bits) + (int(raw.constraint) - 1)
            if int(raw.termination) == int(Termination.ZERO_TAIL)
            else int(raw.data_bits)
        )
        self._coded_bits = _count_kept_coded_bits(total_steps, int(raw.period), int(raw.puncture))
        self._coded_bytes = (self._coded_bits + 7) // 8

    @classmethod
    def k9_wava(cls, ctx: Context, data_bits: int = 64, *, policy: Optional[VerifyPolicy] = None) -> "ViterbiWava":
        """HF-control K=9 tail-biting 4-pass WAVA (g0=0x1AF, g1=0x11D)."""
        return cls(
            ctx,
            constraint=9,
            data_bits=data_bits,
            g0=0x1AF,
            g1=0x11D,
            invert=0,
            termination=Termination.TAIL_BITING,
            puncture=1,
            period=1,
            list_size=1,
            profile=TrellisProfile.RAW,
            policy=policy,
        )

    @classmethod
    def m17_lsf(cls, ctx: Context, *, list_size: int = 8, policy: Optional[VerifyPolicy] = None) -> "ViterbiWava":
        """M17 Link Setup Frame K=5 punctured zero-tail + CRC-16 preset (28-byte payload, 368 coded bits)."""
        return cls(
            ctx,
            constraint=5,
            data_bits=240,
            g0=0x19,
            g1=0x17,
            invert=0,
            termination=Termination.ZERO_TAIL,
            puncture=_M17_LSF_PUNCTURE,
            period=61,
            list_size=list_size,
            profile=TrellisProfile.M17_LSF,
            policy=policy,
        )

    @classmethod
    def ccsds_rs(
        cls,
        ctx: Context,
        interleave: int = 1,
        *,
        termination: Union[Termination, int] = Termination.ZERO_TAIL,
        policy: Optional[VerifyPolicy] = None,
    ) -> "ViterbiWava":
        """CCSDS K=7 (0x4F, 0x6D, invert=2) + dual-basis RS(255,223) concatenated profile."""
        return cls(
            ctx,
            constraint=7,
            data_bits=2040 * interleave,
            g0=0x4F,
            g1=0x6D,
            invert=2,
            termination=termination,
            puncture=1,
            period=1,
            list_size=32,
            profile=TrellisProfile.CCSDS_RS,
            interleave=interleave,
            policy=policy,
        )

    @property
    def data_bytes(self) -> int:
        return self._data_bytes

    @property
    def coded_bits(self) -> int:
        return self._coded_bits

    @property
    def coded_bytes(self) -> int:
        return self._coded_bytes

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_viterbi_wava_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_viterbi_wava_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.VITERBI_WAVA, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.encode_fast(
            3,
            self._ctx._native,
            self._params_bytes,
            None,
            1,
            data,
            self._data_bytes,
            workspace,
            coded_out,
            self._coded_bytes,
        )

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self._coded_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            4,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            self._coded_bits,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                4,
                self._ctx._native,
                self._params_bytes,
                None,
                pol,
                llrs,
                llr_width,
                self._coded_bits,
                reference_llrs,
                ref_width,
                1,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep

    def decode_ccsds_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            5,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            self._coded_bits,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_ccsds_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                5,
                self._ctx._native,
                self._params_bytes,
                None,
                pol,
                llrs,
                llr_width,
                self._coded_bits,
                reference_llrs,
                ref_width,
                1,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_ccsds(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_ccsds_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_ccsds_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


class Mlse:
    """FM0 and Miller (m=2,4,8) line-code sequence MLSE decoder."""

    __slots__ = (
        "_ctx",
        "_data_bits",
        "_data_bytes",
        "_coded_obs",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        line_code: Union[LineCode, int],
        data_bits: int,
        *,
        m: int = 1,
        list_size: int = 4,
        last_level: int = 0,
        last_bit: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        raw = _ffi.MlseParamsC()
        raw.line_code = _u32(line_code, "line_code")
        raw.data_bits = _u32(data_bits, "data_bits")
        raw.m = _u32(m, "m")
        raw.list = _u32(list_size, "list_size")
        raw.last_level = _u32(last_level, "last_level")
        raw.last_bit = _u32(last_bit, "last_bit")
        self._ctx = ctx
        self._data_bits = int(raw.data_bits)
        self._data_bytes = (self._data_bits + 7) // 8
        self._coded_obs = 2 * self._data_bits
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        _ = self.workspace_bytes()

    @property
    def data_bytes(self) -> int:
        return self._data_bytes

    @property
    def coded_observations(self) -> int:
        return self._coded_obs

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_mlse_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_mlse_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.MLSE, self._params_bytes, batch=batch, policy=pol)

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            6,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            self._coded_obs,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                6,
                self._ctx._native,
                self._params_bytes,
                None,
                pol,
                llrs,
                llr_width,
                self._coded_obs,
                reference_llrs,
                ref_width,
                1,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


# ---------------------------------------------------------------------------
# M2-B: Osd (Ordered Statistics Decoding order 0..3 & wireless presets)
# ---------------------------------------------------------------------------

_OSD_PRESET_DIMS = {
    int(OsdProfile.QR1H): (208, 72),
    int(OsdProfile.QR2H): (352, 128),
    int(OsdProfile.EBCH128): (128, 64),
    int(OsdProfile.IL2P15): (120, 104),
}


class Osd:
    """Binary Ordered Statistics Decoder (orders 0..3) & wireless presets."""

    __slots__ = (
        "_ctx",
        "_n",
        "_k",
        "_order",
        "_flags",
        "_data_bytes",
        "_codeword_bytes",
        "_gen_bytes",
        "_gen_c_buf",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        profile: Union[OsdProfile, int],
        n: int = 0,
        k: int = 0,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        generator: Optional[BufferLike] = None,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        raw = _ffi.OsdParamsC()
        raw.profile = _u32(profile, "profile")
        raw.order = _u32(order, "order")
        raw.n = _u32(n, "n")
        raw.k = _u32(k, "k")
        raw.flags = _u32(flags, "flags")
        if generator is not None:
            gb = bytes(generator)
            c_arr = (ctypes.c_uint8 * len(gb)).from_buffer_copy(gb)
            raw.generator.data = ctypes.addressof(c_arr)
            raw.generator.bytes = len(gb)
            self._gen_bytes: Optional[bytes] = gb
            self._gen_c_buf = c_arr
        else:
            raw.generator.data = None
            raw.generator.bytes = 0
            self._gen_bytes = None
            self._gen_c_buf = None

        eff_n, eff_k = int(raw.n), int(raw.k)
        if eff_n == 0 and eff_k == 0 and int(raw.profile) in _OSD_PRESET_DIMS:
            eff_n, eff_k = _OSD_PRESET_DIMS[int(raw.profile)]

        self._ctx = ctx
        self._n = eff_n
        self._k = eff_k
        self._order = int(raw.order)
        self._flags = int(raw.flags)
        self._data_bytes = (self._k + 7) // 8
        self._codeword_bytes = (self._n + 7) // 8
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()
        _ = self.workspace_bytes()

    @classmethod
    def ebch128(
        cls,
        ctx: Context,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """eBCH(128, 64, 22) preset."""
        return cls(ctx, OsdProfile.EBCH128, n=0, k=0, order=order, flags=flags, policy=policy)

    @classmethod
    def qr1h(
        cls,
        ctx: Context,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """QR Version 1-H binary image (208, 72) preset."""
        return cls(ctx, OsdProfile.QR1H, n=0, k=0, order=order, flags=flags, policy=policy)

    @classmethod
    def qr2h(
        cls,
        ctx: Context,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """QR Version 2-H binary image (352, 128) preset."""
        return cls(ctx, OsdProfile.QR2H, n=0, k=0, order=order, flags=flags, policy=policy)

    @classmethod
    def il2p15(
        cls,
        ctx: Context,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """Dire Wolf IL2P header binary image (120, 104) preset."""
        return cls(ctx, OsdProfile.IL2P15, n=0, k=0, order=order, flags=flags, policy=policy)

    @classmethod
    def custom(
        cls,
        ctx: Context,
        n: int,
        k: int,
        generator: BufferLike,
        *,
        order: int = 2,
        flags: Union[OsdFlag, int] = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """Custom binary linear block code defined by k row-major packed MSB-first generator rows."""
        return cls(ctx, OsdProfile.CUSTOM, n=n, k=k, order=order, flags=flags, generator=generator, policy=policy)

    @property
    def n(self) -> int:
        return self._n

    @property
    def k(self) -> int:
        return self._k

    @property
    def flags(self) -> int:
        return self._flags

    @property
    def data_bytes(self) -> int:
        return self._data_bytes

    @property
    def codeword_bytes(self) -> int:
        return self._codeword_bytes

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_osd_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_osd_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.OSD, self._params_bytes, batch=batch, generator=self._gen_bytes, policy=pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.encode_fast(
            4,
            self._ctx._native,
            self._params_bytes,
            self._gen_bytes,
            1,
            data,
            self._data_bytes,
            workspace,
            codeword_out,
            self._codeword_bytes,
        )

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self._codeword_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            7,
            self._ctx._native,
            self._params_bytes,
            self._gen_bytes,
            pol,
            llrs,
            llr_width,
            self._n,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            self._data_bytes,
            report,
            1,
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return (
            _ext.decode_soft_fast(
                7,
                self._ctx._native,
                self._params_bytes,
                self._gen_bytes,
                pol,
                llrs,
                llr_width,
                self._n,
                reference_llrs,
                ref_width,
                1,
                workspace,
                data_out,
                self._data_bytes,
                report,
                0,
            )
        )  # type: ignore[no-any-return]

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


# ---------------------------------------------------------------------------
# M3-A & M3-B Surfaces (LdpcHf, VaraHf, Adsb, Ble, Rfid)
# ---------------------------------------------------------------------------

_LDPC_GEOM = {
    1: (77, 174),
    2: (72, 128),
    3: (77, 128),
    4: (77, 240),
    5: (50, 240),
    6: (64, 128),
    7: (128, 256),
    8: (256, 512),
    9: (56, 112),
    10: (112, 224),
    11: (128, 256),
    12: (256, 512),
    13: (396, 504),
    14: (2064, 2580),
    15: (1024, 2048),
    16: (4096, 8192),
    17: (112, 256),
    18: (4080, 8192),
    19: (1008, 2048),
    20: (432, 1472),
    21: (112, 384),
    22: (312, 420),
}


class LdpcHf:
    """HF & satellite sparse parity-graph LDPC + OSD hybrid codec (exports 39..41)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_data_bits", "_wire_bits", "_user_policy", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        graph: Union[LdpcGraph, int] = LdpcGraph.FT8,
        *,
        iterations: int = 25,
        order: int = 0,
        fold_crc: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        raw = _ffi.LdpcHfParamsC()
        raw.graph = _u32(graph, "graph")
        raw.iterations = _u32(iterations, "iterations")
        raw.order = _u32(order, "order")
        raw.fold_crc = _u32(fold_crc, "fold_crc")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        u_b, n_w = _LDPC_GEOM.get(int(raw.graph), (0, 0))
        self._data_bits = u_b
        self._wire_bits = n_w
        self._user_policy = pol_snap
        # B-8: Operation-aware default VerifyPolicy (looks=2 when OSD order >= 1)
        self._default_policy = (
            pol_snap if pol_snap is not None else VerifyPolicy(looks=2 if int(raw.order) >= 1 else 1)
        )

    @property
    def data_bits(self) -> int:
        return self._data_bits

    @property
    def wire_bits(self) -> int:
        return self._wire_bits

    @property
    def data_bytes(self) -> int:
        return (self._data_bits + 7) // 8

    @property
    def codeword_bytes(self) -> int:
        return (self._wire_bits + 7) // 8

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_ldpc_hf_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_ldpc_hf_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.LDPC_HF, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.encode_fast(5, self._ctx._native, self._params_bytes, None, 1, data, 0, workspace, codeword_out, 0)

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self.codeword_bytes or 1024)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            8,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            0,
            report,
            1,
        )

    def try_decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
        return _ext.decode_soft_fast(  # type: ignore[no-any-return]
            8,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            0,
            report,
            0,
        )

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self.data_bytes or 512)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


@dataclass(frozen=True)
class VaraRound:
    """28-byte bobcat_round_t incremental redundancy descriptor."""

    kind: Union[VaraRoundKind, int] = VaraRoundKind.DATA
    rv: int = 0
    repeat: int = 0
    session: int = 0
    sequence: int = 0
    k: int = 0
    rate: Union[VaraRate, int] = VaraRate.R_1_2
    _raw_bytes: bytes = b""

    def __post_init__(self) -> None:
        raw = _ffi.RoundC()
        raw.kind = _u32(self.kind, "kind")
        raw.rv = _u32(self.rv, "rv")
        raw.repeat = _u32(self.repeat, "repeat")
        raw.session = _u32(self.session, "session")
        raw.sequence = _u32(self.sequence, "sequence")
        raw.k = _u32(self.k, "k")
        raw.rate = _u32(self.rate, "rate")
        object.__setattr__(self, "_raw_bytes", ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw)))

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, VaraRound):
            return NotImplemented
        return self._raw_bytes == other._raw_bytes

    def to_bytes(self) -> bytes:
        return self._raw_bytes

    @classmethod
    def from_bytes(cls, raw_bytes: BufferLike) -> "VaraRound":
        b = bytes(raw_bytes)
        if len(b) != ctypes.sizeof(_ffi.RoundC):
            raise BobcatInvalidArgError(f"VaraRound requires {ctypes.sizeof(_ffi.RoundC)} bytes")
        raw = _ffi.RoundC.from_buffer_copy(b)
        return cls(
            kind=VaraRoundKind(int(raw.kind)),
            rv=int(raw.rv),
            repeat=int(raw.repeat),
            session=int(raw.session),
            sequence=int(raw.sequence),
            k=int(raw.k),
            rate=VaraRate(int(raw.rate)),
        )


@dataclass(frozen=True)
class QrnParams:
    """20-byte bobcat_qrn_params_t impulsive HF noise whitening parameters."""

    symbols: int
    tones: int
    pilots: int = 0
    floor_q24: int = 0
    nominal_q24: int = 0
    _raw_bytes: bytes = b""

    def __post_init__(self) -> None:
        raw = _ffi.QrnParamsC()
        raw.symbols = _u32(self.symbols, "symbols")
        raw.tones = _u32(self.tones, "tones")
        raw.pilots = _u32(self.pilots, "pilots")
        raw.floor_q24 = _u32(self.floor_q24, "floor_q24")
        raw.nominal_q24 = _u32(self.nominal_q24, "nominal_q24")
        object.__setattr__(self, "_raw_bytes", ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw)))

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, QrnParams):
            return NotImplemented
        return self._raw_bytes == other._raw_bytes

    def to_bytes(self) -> bytes:
        return self._raw_bytes


class VaraHf:
    """Open HF control & incremental-redundancy ARQ codec (exports 42..51)."""

    __slots__ = (
        "_ctx",
        "_params_c",
        "_params_bytes",
        "_user_policy",
        "_default_policy",
        "_default_control_policy",
    )

    def __init__(
        self,
        ctx: Context,
        k: int,
        *,
        rate: Union[VaraRate, int] = VaraRate.R_1_2,
        control: Union[VaraControl, int] = VaraControl.WAVA,
        session: int = 0,
        sequence: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        raw = _ffi.VaraHfParamsC()
        raw.k = _u32(k, "k")
        raw.rate = _u32(rate, "rate")
        raw.control = _u32(control, "control")
        raw.session = _u32(session, "session")
        raw.sequence = _u32(sequence, "sequence")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        if pol_snap is not None:
            self._default_policy = pol_snap
            self._default_control_policy = pol_snap.copy()
        else:
            r_u32 = int(raw.rate)
            min_looks = (8 if int(raw.k) == 128 else 4) * (5 - r_u32) if r_u32 <= 4 else 40
            ctrl_looks = 2 if int(raw.control) == int(VaraControl.EBCH) else 1
            self._default_policy = VerifyPolicy(fa_bits=24, odds_bits=20, looks=min_looks)
            self._default_control_policy = VerifyPolicy(fa_bits=24, odds_bits=20, looks=ctrl_looks)

    @property
    def k(self) -> int:
        return int(self._params_c.k)

    @property
    def payload_bytes(self) -> int:
        return (int(self._params_c.k) - 80) >> 3 if int(self._params_c.k) >= 128 else 0

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_vara_hf_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_vara_hf_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def state_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_vara_hf_state_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_vara_hf_state_bytes")
        return int(out.value)

    def new_state(self, policy: Optional[VerifyPolicy] = None) -> VaraState:
        pol = policy if policy is not None else self._default_policy
        return _ext.vara_state_create(self._ctx._native, self._params_bytes, pol)

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.VARA_HF, self._params_bytes, batch=batch, policy=pol)

    def qrn_into(
        self,
        qrn_params: QrnParams,
        residuals_q12: BufferLike,
        matched_q12: BufferLike,
        variance_q24_out: BufferLike,
        llrs_q8_out: BufferLike,
    ) -> None:
        _ext.vara_qrn_fast(
            self._ctx._native, qrn_params._raw_bytes, residuals_q12, matched_q12, variance_q24_out, llrs_q8_out
        )

    def control_encode_into(self, round_desc: VaraRound, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.vara_op_fast(
            1,
            self._ctx._native,
            self._params_bytes,
            round_desc._raw_bytes,
            None,
            None,
            16,
            None,
            16,
            workspace,
            coded_out,
            None,
            1,
        )

    def control_encode(self, round_desc: VaraRound, workspace: Optional[BufferLike] = None) -> bytes:
        req_ws = self.workspace_bytes()
        out = bytearray(16)
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.control_encode_into(round_desc, ws, out)
        else:
            self.control_encode_into(round_desc, workspace, out)
        return bytes(out)

    def control_decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        round_out_28b: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_control_policy
        _ext.vara_op_fast(
            2,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            reference_llrs,
            ref_width,
            workspace,
            round_out_28b,
            report,
            1,
        )

    def control_decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[VaraRound, SoftResult]:
        req_ws = self.workspace_bytes()
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(ctypes.sizeof(_ffi.RoundC))
        rep = SoftResult()
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.control_decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.control_decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return VaraRound.from_bytes(out), rep

    def encode_into(
        self,
        round_desc: VaraRound,
        data: BufferLike,
        workspace: BufferLike,
        transmitted_out: BufferLike,
    ) -> None:
        _ext.vara_op_fast(
            3,
            self._ctx._native,
            self._params_bytes,
            round_desc._raw_bytes,
            None,
            data,
            16,
            None,
            16,
            workspace,
            transmitted_out,
            None,
            1,
        )

    def combine(
        self,
        state: VaraState,
        round_desc: VaraRound,
        llrs: BufferLike,
        workspace: BufferLike,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        _ext.vara_op_fast(
            4,
            self._ctx._native,
            state,
            round_desc._raw_bytes,
            policy,
            llrs,
            llr_width,
            reference_llrs,
            ref_width,
            workspace,
            None,
            None,
            1,
        )

    def decode_into(self, state: VaraState, workspace: BufferLike, data_out: BufferLike, report: SoftResult) -> None:
        _ext.vara_op_fast(
            5,
            self._ctx._native,
            state,
            None,
            None,
            None,
            16,
            None,
            16,
            workspace,
            data_out,
            report,
            1,
        )

    def decode(self, state: VaraState, workspace: Optional[BufferLike] = None) -> Tuple[bytes, SoftResult]:
        req_ws = self.workspace_bytes()
        out = bytearray(self.payload_bytes)
        rep = SoftResult()
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.decode_into(state, ws, out, rep)
        else:
            self.decode_into(state, workspace, out, rep)
        return bytes(out), rep

    def ack_into(self, state: VaraState, trusted_payload: BufferLike, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.vara_op_fast(
            6,
            self._ctx._native,
            state,
            None,
            None,
            trusted_payload,
            16,
            None,
            16,
            workspace,
            coded_out,
            None,
            1,
        )

    def ack(self, state: VaraState, trusted_payload: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        req_ws = self.workspace_bytes()
        out = bytearray(16)
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.ack_into(state, trusted_payload, ws, out)
        else:
            self.ack_into(state, trusted_payload, workspace, out)
        return bytes(out)


class Adsb:
    """Experimental ADS-B Mode-S codec (exports 52..54; requires explicit opt-in)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_user_policy", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        *,
        flags: int = 0,
        known_address: int = BOBCAT_NO_INDEX,
        track_confirmed: int = 0,
        burst_start: int = BOBCAT_NO_INDEX,
        burst_bits: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.AdsbParamsC()
        raw.flags = _u32(flags, "flags")
        raw.known_address = _u32(known_address, "known_address")
        raw.track_confirmed = _u32(track_confirmed, "track_confirmed")
        raw.burst_start = _u32(burst_start, "burst_start")
        raw.burst_bits = _u32(burst_bits, "burst_bits")
        pol_snap = _snapshot_policy(policy)
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy(fa_bits=24, odds_bits=10)

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_adsb_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_adsb_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.ADSB, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, payload: BufferLike, workspace: BufferLike, frame_out: BufferLike) -> None:
        _ext.encode_fast(7, self._ctx._native, self._params_bytes, None, 1, payload, 0, workspace, frame_out, 0)

    def encode(self, payload: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        with memoryview(payload) as mv:
            plen = mv.nbytes
        out = bytearray(7 if plen == 4 else 14)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(payload, ws, out)
        else:
            self.encode_into(payload, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        llrs: BufferLike,
        sums_q12: BufferLike,
        workspace: BufferLike,
        frame_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            9,
            self._ctx._native,
            self._params_bytes,
            sums_q12,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            frame_out,
            0,
            report,
            1,
        )

    def decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        sums_q12: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        sum_buf = array.array("h", sums_q12) if isinstance(sums_q12, (list, tuple)) else sums_q12
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(14)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(llr_buf, sum_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, sum_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


class Ble:
    """BLE Coded PHY (S=2, S=8) receiver adapter (exports 55..57)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_user_policy", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        pdu_bits: int,
        *,
        spreading: int = 8,
        access_address: int = 0x8E89BED6,
        crc_init: int = 0x555555,
        channel: int = 37,
        list_size: int = 8,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.BleParamsC()
        raw.spreading = _u32(spreading, "spreading")
        raw.pdu_bits = _u32(pdu_bits, "pdu_bits")
        raw.access_address = _u32(access_address, "access_address")
        raw.crc_init = _u32(crc_init, "crc_init")
        pol_snap = _snapshot_policy(policy)
        raw.channel = _u32(channel, "channel")
        raw.list = _u32(list_size, "list_size")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()

    @property
    def pdu_bytes(self) -> int:
        return int(self._params_c.pdu_bits) >> 3

    @property
    def total_chips(self) -> int:
        return 296 + int(self._params_c.spreading) * (int(self._params_c.pdu_bits) + 27)

    @property
    def chip_bytes(self) -> int:
        return (self.total_chips + 7) // 8

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_ble_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_ble_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.BLE, self._params_bytes, batch=batch, policy=pol)

    def encode_into(self, pdu: BufferLike, workspace: BufferLike, chips_out: BufferLike) -> None:
        _ext.encode_fast(6, self._ctx._native, self._params_bytes, None, 1, pdu, 0, workspace, chips_out, 0)

    def encode(self, pdu: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        req_ws = self.workspace_bytes()
        out = bytearray(self.chip_bytes)
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.encode_into(pdu, ws, out)
        else:
            self.encode_into(pdu, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        pdu_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            10,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            pdu_out,
            0,
            report,
            1,
        )

    def decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        req_ws = self.workspace_bytes()
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self.pdu_bytes)
        rep = SoftResult()
        if workspace is None:
            with Workspace(req_ws) as ws:
                self.decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


class Rfid:
    """EPC Gen2 UHF RFID FM0/Miller receiver adapter (exports 58..60)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_user_policy", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        profile: Union[RfidProfile, int] = RfidProfile.EPC,
        *,
        line_code: Optional[Union[LineCode, int]] = None,
        data_bits: Optional[int] = None,
        m: Optional[int] = None,
        list_size: Optional[int] = None,
        last_level: int = 0,
        last_bit: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        pol_snap = _snapshot_policy(policy)
        prof_u32 = _u32(profile, "profile")
        raw = _ffi.RfidParamsC()
        raw.profile = prof_u32
        if prof_u32 != int(RfidProfile.QUERY) or any(x is not None for x in (line_code, data_bits, m, list_size)):
            raw.line.line_code = _u32(LineCode.FM0 if line_code is None else line_code, "line_code")
            raw.line.data_bits = _u32(128 if data_bits is None else data_bits, "data_bits")
            raw.line.m = _u32(1 if m is None else m, "m")
            raw.line.list = _u32(4 if list_size is None else list_size, "list_size")
            raw.line.last_level = _u32(last_level, "last_level")
            raw.line.last_bit = _u32(last_bit, "last_bit")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._user_policy = pol_snap
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy()

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_rfid_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_rfid_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, batch: int = 1, *, policy: Optional[VerifyPolicy] = None) -> Plan:
        pol = policy if policy is not None else self._user_policy
        return Plan(self._ctx, Codec.RFID, self._params_bytes, batch=batch, policy=pol)

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            11,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            0,
            report,
            1,
        )

    def decode(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out_len = 3 if int(self._params_c.profile) == int(RfidProfile.QUERY) else 14
        out = bytearray(out_len)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep

    def encode_into(self, payload: BufferLike, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.encode_fast(8, self._ctx._native, self._params_bytes, None, 1, payload, 0, workspace, coded_out, 0)

    def encode(self, payload: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out_len = 3 if int(self._params_c.profile) == int(RfidProfile.QUERY) else 32
        out = bytearray(out_len)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(payload, ws, out)
        else:
            self.encode_into(payload, workspace, out)
        return bytes(out)



class Tpc:
    """Zero-allocation Rectangular t=2 Extended-BCH (2D d_min = 36) Turbo Product Code (exports 61..64)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy", "_data_bytes", "_wire_bytes", "_wire_bits")

    def __init__(
        self,
        ctx: Context,
        profile: Union[TpcProfile, int] = TpcProfile.TPC_128X128_CRC32C,
        *,
        half_iterations: int = 0,
        chase_bits: int = 0,
        flags: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        prof_u32 = _u32(profile, "profile")
        raw = _ffi.TpcParamsC()
        raw.profile = prof_u32
        raw.half_iterations = _u32(half_iterations, "half_iterations")
        raw.chase_bits = _u32(chase_bits, "chase_bits")
        raw.flags = _u32(flags, "flags")

        ws_sz = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_tpc_workspace_bytes(ctypes.byref(raw), ctypes.byref(ws_sz)))
        raise_for_status(st, "bobcat_tpc_workspace_bytes")

        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        pol_snap = _snapshot_policy(policy)
        self._default_policy = pol_snap if pol_snap is not None else VerifyPolicy(looks=1)
        if prof_u32 == int(TpcProfile.TPC_128X128):
            self._data_bytes, self._wire_bytes, self._wire_bits = 1597, 2048, 16384
        elif prof_u32 == int(TpcProfile.TPC_128X128_CRC32C):
            self._data_bytes, self._wire_bytes, self._wire_bits = 1593, 2048, 16384
        elif prof_u32 == int(TpcProfile.TPC_256X256):
            self._data_bytes, self._wire_bytes, self._wire_bits = 7141, 8192, 65536
        else:
            self._data_bytes, self._wire_bytes, self._wire_bits = 7137, 8192, 65536

    @property
    def data_bytes(self) -> int:
        return self._data_bytes

    @property
    def wire_bytes(self) -> int:
        return self._wire_bytes

    @property
    def wire_bits(self) -> int:
        return self._wire_bits

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_tpc_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_tpc_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, *, batch: int = 1, policy: Optional[VerifyPolicy] = None) -> Plan:
        eff_pol = policy if policy is not None else self._default_policy
        return Plan(self._ctx, Codec.TPC, self._params_bytes, batch=batch, policy=eff_pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.encode_fast(9, self._ctx._native, self._params_bytes, None, 1, data, 0, workspace, codeword_out, 0)

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self._wire_bytes)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: HardResult,
    ) -> None:
        _ext.decode_hard_fast(
            3, self._ctx._native, self._params_bytes, 1, received, 0, None, workspace, data_out, 0, report, 1
        )

    def decode(
        self,
        received: BufferLike,
        workspace: Optional[BufferLike] = None,
    ) -> Tuple[bytes, HardResult]:
        out = bytearray(self._data_bytes)
        rep = HardResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(received, ws, out, rep)
        else:
            self.decode_into(received, workspace, out, rep)
        return bytes(out), rep

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            12,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            0,
            report,
            1,
        )

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


@dataclass(frozen=True)
class QrModel2Geometry:
    """ISO/IEC 18004 Table 9 + Table E.1 geometry for QR Model 2 (Versions 1..40, L/M/Q/H)."""

    dimension: int
    total_blocks: int
    group1_blocks: int
    group2_blocks: int
    group1_n: int
    group1_k: int
    group2_n: int
    group2_k: int
    parity_bytes: int
    remainder_bits: int
    total_codewords: int
    data_bytes: int
    expected_llr_count: int
    workspace_bytes: int


class QrModel2:
    """Zero-allocation ISO/IEC 18004 QR Model 2 (Versions 1..40, L/M/Q/H) Soft RS Helper (exports 65..67)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_geom", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        version: int = 0,
        ec_level: Union[QrEcLevel, int] = QrEcLevel.M,
        *,
        mask_pattern: int = 0,
        input_kind: Union[QrInputKind, int] = QrInputKind.GRID_LLRS,
        soft_mode: Union[RsSoftMode, int] = RsSoftMode.GMD_CHASE,
        flags: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.QrModel2ParamsC()
        raw.version = _u32(version, "version")
        raw.ec_level = _u32(ec_level, "ec_level")
        raw.mask_pattern = _u32(mask_pattern, "mask_pattern")
        raw.input_kind = _u32(input_kind, "input_kind")
        raw.soft_mode = _u32(soft_mode, "soft_mode")
        raw.flags = _u32(flags, "flags")

        is_self_desc = (int(raw.version) == 0) or ((int(raw.flags) & BOBCAT_QR_FLAG_AUTO_FORMAT) != 0)
        if is_self_desc:
            if (int(raw.flags) & ~BOBCAT_QR_FLAG_AUTO_FORMAT) != 0:
                raise BobcatInvalidArgError(f"Unsupported QR Model 2 flags: {raw.flags:#x}")
            if int(raw.input_kind) != int(QrInputKind.GRID_LLRS):
                raise BobcatInvalidArgError("Self-describing QR Model 2 requires QrInputKind.GRID_LLRS")
            if int(raw.version) > 40:
                raise BobcatUnsupportedError(f"Unsupported QR Model 2 version: {raw.version}")
            geom: Optional[QrModel2Geometry] = None
        else:
            gc = _ffi.QrModel2GeometryC()
            st = int(_ffi.lib.bobcat_qr_model2_geometry(ctypes.byref(raw), ctypes.byref(gc)))
            raise_for_status(st, "bobcat_qr_model2_geometry")
            geom = QrModel2Geometry(
                dimension=int(gc.dimension),
                total_blocks=int(gc.total_blocks),
                group1_blocks=int(gc.group1_blocks),
                group2_blocks=int(gc.group2_blocks),
                group1_n=int(gc.group1_n),
                group1_k=int(gc.group1_k),
                group2_n=int(gc.group2_n),
                group2_k=int(gc.group2_k),
                parity_bytes=int(gc.parity_bytes),
                remainder_bits=int(gc.remainder_bits),
                total_codewords=int(gc.total_codewords),
                data_bytes=int(gc.data_bytes),
                expected_llr_count=int(gc.expected_llr_count),
                workspace_bytes=int(gc.workspace_bytes),
            )
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._geom = geom
        pol_snap = _snapshot_policy(policy)
        if pol_snap is not None:
            self._default_policy = pol_snap
        elif geom is not None:
            self._default_policy = VerifyPolicy(looks=geom.total_blocks)
        else:
            self._default_policy = VerifyPolicy()

    @classmethod
    def auto_grid(
        cls,
        ctx: Context,
        *,
        soft_mode: Union[RsSoftMode, int] = RsSoftMode.GMD_CHASE,
        policy: Optional[VerifyPolicy] = None,
    ) -> "QrModel2":
        """Construct a self-describing QR Model 2 decoder (`version=0`, `flags=QrFlag.AUTO_FORMAT`)."""
        return cls(
            ctx,
            0,
            QrEcLevel.L,
            mask_pattern=0,
            input_kind=QrInputKind.GRID_LLRS,
            soft_mode=soft_mode,
            flags=int(QrFlag.AUTO_FORMAT),
            policy=policy,
        )

    @property
    def geometry(self) -> QrModel2Geometry:
        if self._geom is None:
            raise BobcatInvalidArgError("geometry is not fixed on a self-describing QrModel2 decoder")
        return self._geom

    def workspace_bytes(self) -> int:
        return self._geom.workspace_bytes if self._geom is not None else BOBCAT_QR_MAX_WORKSPACE_BYTES

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def compile_plan(self, *, batch: int = 1, policy: Optional[VerifyPolicy] = None) -> Plan:
        eff_pol = policy if policy is not None else self._default_policy
        return Plan(self._ctx, Codec.QR_MODEL2, self._params_bytes, batch=batch, policy=eff_pol)

    def encode_into(self, data: BufferLike, workspace: BufferLike, output: BufferLike) -> None:
        _ext.encode_fast(10, self._ctx._native, self._params_bytes, None, 1, data, 0, workspace, output, 0)

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        g = self.geometry
        out_len = (
            g.dimension * g.dimension
            if int(self._params_c.input_kind) == int(QrInputKind.GRID_LLRS)
            else g.total_codewords
        )
        out = bytearray(out_len)
        if workspace is None:
            with self.new_workspace() as ws:
                self.encode_into(data, ws, out)
        else:
            self.encode_into(data, workspace, out)
        return bytes(out)

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: SoftResult,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            13,
            self._ctx._native,
            self._params_bytes,
            None,
            pol,
            llrs,
            llr_width,
            0,
            reference_llrs,
            ref_width,
            1,
            workspace,
            data_out,
            0,
            report,
            1,
        )

    def decode_soft(
        self,
        llrs: Union[BufferLike, Sequence[int]],
        workspace: Optional[BufferLike] = None,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
        ref_width: int = 16,
    ) -> Tuple[bytes, SoftResult]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        alloc_len = self._geom.data_bytes if self._geom is not None else BOBCAT_QR_MAX_DATA_BYTES
        out = bytearray(alloc_len)
        rep = SoftResult()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        if self._geom is not None:
            return bytes(out), rep
        ver, ec, mask = qr_unpack_winner(rep.verify.winner)
        resolved = _ffi.QrModel2ParamsC()
        resolved.version = ver
        resolved.ec_level = int(ec)
        resolved.mask_pattern = mask
        resolved.input_kind = int(QrInputKind.GRID_LLRS)
        resolved.soft_mode = int(self._params_c.soft_mode)
        resolved.flags = 0
        gc = _ffi.QrModel2GeometryC()
        st = int(_ffi.lib.bobcat_qr_model2_geometry(ctypes.byref(resolved), ctypes.byref(gc)))
        raise_for_status(st, "bobcat_qr_model2_geometry")
        return bytes(out[: int(gc.data_bytes)]), rep

# ---------------------------------------------------------------------------
# Top-level functional helpers (short_encode, short_decode_batch,
# llr_accumulate, llr_finalize_i8)
# ---------------------------------------------------------------------------

_DEFAULT_CTX_LOCK = threading.Lock()
_DEFAULT_CTX: Optional[Context] = None
_DEFAULT_CTX_PID: int = os.getpid()


def _after_fork_child() -> None:
    global _CONTEXT_INIT_LOCK, _DEFAULT_CTX_LOCK, _DEFAULT_CTX, _DEFAULT_CTX_PID
    _CONTEXT_INIT_LOCK = threading.Lock()
    _DEFAULT_CTX_LOCK = threading.Lock()
    _DEFAULT_CTX = None
    _DEFAULT_CTX_PID = os.getpid()


if hasattr(os, "register_at_fork"):
    os.register_at_fork(after_in_child=_after_fork_child)


def _get_default_context() -> Context:
    global _DEFAULT_CTX, _DEFAULT_CTX_PID
    cur_pid = os.getpid()
    with _DEFAULT_CTX_LOCK:
        if _DEFAULT_CTX is None or _DEFAULT_CTX_PID != cur_pid or _DEFAULT_CTX.closed:
            _DEFAULT_CTX = Context(Isa.AUTO)
            _DEFAULT_CTX_PID = cur_pid
        return _DEFAULT_CTX


def short_encode(
    *args: object,
    profile: Union[ShortProfile, int] = ShortProfile.M17,
    algorithm: Union[ShortAlgorithm, int] = ShortAlgorithm.ML,
    uap: int = 0,
    flags: Union[ShortFlag, int] = 0,
    copies: int = 1,
    coset_mask: int = 0,
    workspace: Optional[BufferLike] = None,
    ctx: Optional[Context] = None,
) -> bytes:
    """Encode a short-code message (bytes-like or integer ID) with optional coset_mask and polarity flags."""
    if len(args) == 1:
        c = _get_default_context() if ctx is None else ctx
        data = args[0]
    elif len(args) == 2 and isinstance(args[0], Context):
        if ctx is not None:
            raise TypeError("ctx passed both positionally and by keyword")
        c = args[0]
        data = args[1]
    else:
        raise TypeError("short_encode expects (data, ...) or (ctx, data, ...)")
    codec = GolayShort(c, profile, algorithm, uap=uap, flags=flags, copies=copies, coset_mask=coset_mask)
    return codec.encode(data, workspace=workspace)  # type: ignore[arg-type]


def short_decode_batch(
    *args: object,
    looks: Optional[int] = None,
    profile: Union[ShortProfile, int] = ShortProfile.M17,
    algorithm: Union[ShortAlgorithm, int] = ShortAlgorithm.ML,
    uap: int = 0,
    flags: Union[ShortFlag, int] = 0,
    copies: int = 1,
    coset_mask: int = 0,
    policy: Optional[VerifyPolicy] = None,
    llr_width: Optional[int] = None,
    reference_llrs: Optional[Union[BufferLike, Sequence[int]]] = None,
    ref_width: Optional[int] = None,
    workspace: Optional[BufferLike] = None,
    return_looks: bool = False,
    ctx: Optional[Context] = None,
) -> ShortBatchDecoded:
    """SIMD-batched multi-hypothesis short-code decode with Bonferroni bobcat_verify gate."""
    if len(args) >= 1 and isinstance(args[0], Context):
        if ctx is not None:
            raise TypeError("ctx passed both positionally and by keyword")
        c = args[0]
        rem = args[1:]
    else:
        c = _get_default_context() if ctx is None else ctx
        rem = args
    if len(rem) == 1:
        llrs = rem[0]
    elif len(rem) == 2:
        llrs = rem[0]
        if looks is not None:
            raise TypeError("looks passed both positionally and by keyword")
        looks = _coerce_looks_int(rem[1])
    else:
        raise TypeError("short_decode_batch expects (llrs[, looks], ...) or (ctx, llrs[, looks], ...)")
    codec = GolayShort(c, profile, algorithm, uap=uap, flags=flags, copies=copies, coset_mask=coset_mask, policy=policy)
    return codec.decode_batch(
        llrs,  # type: ignore[arg-type]
        looks=looks,
        workspace=workspace,
        llr_width=llr_width,
        policy=policy,
        reference_llrs=reference_llrs,
        ref_width=ref_width,
        return_looks=return_looks,
    )


def llr_accumulate(
    *args: object,
    glare_erasure_mask: Optional[Union[BufferLike, Sequence[int]]] = None,
    confidence_weight: Optional[int] = None,
    ctx: Optional[Context] = None,
) -> BufferLike:
    """Pure-integer saturating multi-frame LLR accumulator into int16 [-32767, +32767]."""
    if len(args) >= 1 and isinstance(args[0], Context):
        if ctx is not None:
            raise TypeError("ctx passed both positionally and by keyword")
        c = args[0]
        rem = args[1:]
    else:
        c = _get_default_context() if ctx is None else ctx
        rem = args

    if len(rem) == 2:
        accum, frame_llr = rem
        mask = glare_erasure_mask
        weight = 1 if confidence_weight is None else confidence_weight
    elif len(rem) == 3:
        accum, frame_llr, third = rem
        if isinstance(third, int) and not isinstance(third, bool) and glare_erasure_mask is None and confidence_weight is None:
            mask = None
            weight = third
        else:
            if glare_erasure_mask is not None:
                raise TypeError("glare_erasure_mask passed both positionally and by keyword")
            mask = third  # type: ignore[assignment]
            weight = 1 if confidence_weight is None else confidence_weight
    elif len(rem) == 4:
        accum, frame_llr, mask_pos, weight_pos = rem
        if glare_erasure_mask is not None or confidence_weight is not None:
            raise TypeError("duplicate positional/keyword arguments in llr_accumulate")
        mask = mask_pos  # type: ignore[assignment]
        weight = int(weight_pos)  # type: ignore[arg-type]
    elif len(rem) == 5:
        accum, frame_llr, mask_pos, len_pos, weight_pos = rem
        if glare_erasure_mask is not None or confidence_weight is not None:
            raise TypeError("duplicate positional/keyword arguments in llr_accumulate")
        mv = memoryview(accum)  # type: ignore[arg-type]
        elem_cnt = mv.nbytes // 2
        mv.release()
        if int(len_pos) != elem_cnt:  # type: ignore[arg-type]
            raise BobcatInvalidArgError(f"count {len_pos} mismatches accum length {elem_cnt}")
        mask = mask_pos  # type: ignore[assignment]
        weight = int(weight_pos)  # type: ignore[arg-type]
    else:
        raise TypeError("llr_accumulate expects (accum, frame_llr[, mask][, weight])")

    return c.llr_accumulate(accum, frame_llr, glare_erasure_mask=mask, confidence_weight=weight)  # type: ignore[arg-type]


def llr_finalize_i8(
    *args: object,
    out_llr: Optional[BufferLike] = None,
    ctx: Optional[Context] = None,
) -> BufferLike:
    """Pure-integer Q15 dynamic-range scaling from int16 accumulator to symmetric int8 [-127, +127]."""
    if len(args) >= 1 and isinstance(args[0], Context):
        if ctx is not None:
            raise TypeError("ctx passed both positionally and by keyword")
        c = args[0]
        rem = args[1:]
    else:
        c = _get_default_context() if ctx is None else ctx
        rem = args

    if len(rem) == 1:
        accum = rem[0]
        dst = out_llr
    elif len(rem) == 2:
        if out_llr is not None:
            raise TypeError("out_llr passed both positionally and by keyword")
        accum, dst = rem[0], rem[1]  # type: ignore[assignment]
    elif len(rem) == 3:
        if out_llr is not None:
            raise TypeError("out_llr passed both positionally and by keyword")
        accum, dst, len_pos = rem[0], rem[1], rem[2]  # type: ignore[assignment]
        mv = memoryview(accum)  # type: ignore[arg-type]
        elem_cnt = mv.nbytes // 2
        mv.release()
        if int(len_pos) != elem_cnt:  # type: ignore[arg-type]
            raise BobcatInvalidArgError(f"count {len_pos} mismatches accum length {elem_cnt}")
    else:
        raise TypeError("llr_finalize_i8 expects (accum[, out_llr]) or (ctx, accum[, out_llr])")

    return c.llr_finalize_i8(accum, out_llr=dst)  # type: ignore[arg-type]
