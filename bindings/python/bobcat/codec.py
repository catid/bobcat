# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Safe Pythonic & zero-hot-allocation codec wrappers for BOBCAT_1.0."""

from __future__ import annotations

import array
import ctypes
import threading
from dataclasses import dataclass
from typing import Iterable, List, Optional, Sequence, Tuple, Union

from . import _ffi
from . import _libbobcat_ext as _ext
from ._ffi import (
    BOBCAT_ABI_VERSION,
    BOBCAT_NO_INDEX,
    BOBCAT_LOG_ZERO,
    BobcatInvalidArgError,
    Isa,
    LdpcGraph,
    LineCode,
    OsdProfile,
    QrProfile,
    RfidProfile,
    RsBasis,
    RsSoftMode,
    ShortAlgorithm,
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
VerifyPolicy = _ext.VerifyPolicy
VerifyResult = _ext.VerifyResult
Result = _ext.Result
VaraState = _ext.NativeVaraState

BufferLike = Union[bytes, bytearray, memoryview, "array.array[int]", Workspace]


def _u32(val: int, name: str) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise TypeError(f"{name} must be int, not {type(val).__name__}")
    if val < 0 or val > 0xFFFFFFFF:
        raise ValueError(f"{name} out of uint32 range: {val}")
    return val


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
    ones_per = _popcount64(puncture)
    rem_mask = 0 if rem_bits == 0 else (puncture & ((1 << rem_bits) - 1))
    return full_periods * ones_per + _popcount64(rem_mask)


def _coerce_llr_buffer(llrs: Union[BufferLike, Sequence[int]], width: int) -> BufferLike:
    if isinstance(llrs, (list, tuple)):
        code = "b" if width == 8 else "h"
        return array.array(code, llrs)
    return llrs


@dataclass(frozen=True)
class Evidence:
    """32-byte bobcat_evidence_t hypothesis-test evidence record."""

    omitted_hi: int = BOBCAT_LOG_ZERO
    reference_lo: int = 0
    flags: int = 0

    def to_bytes(self) -> bytes:
        raw = _ffi.EvidenceC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.flags = _u32(self.flags, "flags")
        raw.reserved = 0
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


_CONTEXT_INIT_LOCK = threading.Lock()


class Context:
    """Immutable thread-safe BOBCAT_1.0 execution context."""

    __slots__ = ("_native",)

    def __init__(self, requested_isa: Union[Isa, int] = Isa.AUTO, flags: int = 0) -> None:
        with _CONTEXT_INIT_LOCK:
            if hasattr(self, "_native"):
                raise RuntimeError("Context is already initialized")
            if isinstance(requested_isa, bool):
                raise TypeError("requested_isa must be Isa or int, not bool")
            self._native = _ext.NativeContext(
                int(_u32(int(requested_isa), "requested_isa")),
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
        policy: VerifyPolicy,
        samples_q12: BufferLike,
        llrs_out: BufferLike,
        width: int = 16,
    ) -> None:
        _ext.quantize_fast(self._native, policy, samples_q12, width, llrs_out)

    def quantize(
        self,
        policy: VerifyPolicy,
        samples_q12: Union[BufferLike, Sequence[int]],
        width: int = 16,
    ) -> "array.array[int]":
        src = array.array("h", samples_q12) if isinstance(samples_q12, (list, tuple)) else samples_q12
        mv = memoryview(src)
        if mv.format != "h":
            raise TypeError("samples_q12 must be an int16 (h) buffer or sequence of int")
        count = len(mv)
        mv.release()
        out_code = "b" if width == 8 else "h"
        out = array.array(out_code, [0]) * count
        _ext.quantize_fast(self._native, policy, src, width, out)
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


# ---------------------------------------------------------------------------
# M1-A: Rs1b & QrHeader
# ---------------------------------------------------------------------------


class Rs1b:
    """S=1B GF(2^8) Reed-Solomon hard, erasure, and soft GMD/glare codec."""

    __slots__ = (
        "_ctx",
        "_n",
        "_k",
        "_wk_bytes",
        "_wn_bytes",
        "_wn_bits",
        "_params_c",
        "_params_bytes",
        "_default_policy",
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
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.n = _u32(n, "n")
        raw.k = _u32(k, "k")
        raw.polynomial = _u32(polynomial, "polynomial")
        raw.fcr = _u32(fcr, "fcr")
        raw.prim = _u32(prim, "prim")
        raw.basis = _u32(int(basis), "basis")
        raw.soft_mode = _u32(int(soft_mode), "soft_mode")
        self._ctx = ctx
        self._n = int(raw.n)
        self._k = int(raw.k)
        self._wk_bytes = tuple(w * self._k for w in range(65))
        self._wn_bytes = tuple(w * self._n for w in range(65))
        self._wn_bits = tuple(w * self._n * 8 for w in range(65))
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()
        # Validate parameters eagerly via workspace_bytes(1)
        _ = self.workspace_bytes(1)

    @classmethod
    def qr_v1h(cls, ctx: Context, *, policy: Optional[VerifyPolicy] = None) -> "Rs1b":
        """QR Version 1-H RS(26, 9) over 0x11D with FCR=0, prim=1."""
        return cls(ctx, n=26, k=9, polynomial=0x11D, fcr=0, prim=1, basis=RsBasis.POLY, policy=policy)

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
        out = bytearray(words * self._n)
        if workspace is None:
            with self.new_workspace(words) as ws:
                self.encode_into(messages, ws, out, words)
        else:
            self.encode_into(messages, workspace, out, words)
        return bytes(out)

    def decode_into(
        self,
        received: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[Result, Sequence[Result]],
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
        report: Union[Result, Sequence[Result]],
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
    ) -> Tuple[bytes, Union[Result, List[Result]]]:
        out = bytearray(words * self._n)
        rep: Union[Result, List[Result]] = Result() if words == 1 else [Result() for _ in range(words)]
        if workspace is None:
            with self.new_workspace(words) as ws:
                self.decode_into(received, ws, out, rep, words, erased)
        else:
            self.decode_into(received, workspace, out, rep, words, erased)
        return bytes(out), rep

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        corrected_out: BufferLike,
        report: Union[Result, Sequence[Result]],
        words: int = 1,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        erased: Optional[BufferLike] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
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
        report: Union[Result, Sequence[Result]],
        words: int = 1,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        erased: Optional[BufferLike] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> int:
        pol = policy if policy is not None else self._default_policy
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
    ) -> Tuple[bytes, Union[Result, List[Result]]]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        out = bytearray(words * self._n)
        rep: Union[Result, List[Result]] = Result() if words == 1 else [Result() for _ in range(words)]
        if workspace is None:
            with self.new_workspace(words) as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, words, llr_width, policy, erased, reference_llrs, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, words, llr_width, policy, erased, reference_llrs, ref_width)
        return bytes(out), rep


class QrHeader:
    """QR Format (15,5,7) and Version (18,6,6) soft ML header decoder."""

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
        raw = _ffi.QrHeaderParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.profile = _u32(int(profile), "profile")
        raw.copies = _u32(copies, "copies")
        self._ctx = ctx
        self._profile = int(raw.profile)
        self._copies = int(raw.copies)
        self._codeword_bits = 15 if self._profile == int(QrProfile.FORMAT) else 18
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()
        _ = self.workspace_bytes()

    @property
    def total_llr_count(self) -> int:
        return self._copies * self._codeword_bits

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_qr_header_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_qr_header_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        value_out_1b: BufferLike,
        report: Result,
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
        report: Result,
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
    ) -> Tuple[int, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        out = bytearray(1)
        rep = Result()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy)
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
}


class GolayShort:
    """Turyn (24,12,8) Golay & short wireless block codecs (8 BOBCAT_SHORT_* profiles)."""

    __slots__ = (
        "_ctx",
        "_profile",
        "_algorithm",
        "_data_bits",
        "_codeword_bits",
        "_data_bytes",
        "_codeword_bytes",
        "_params_c",
        "_params_bytes",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        profile: Union[ShortProfile, int] = ShortProfile.M17,
        algorithm: Union[ShortAlgorithm, int] = ShortAlgorithm.ML,
        *,
        uap: int = 0,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.GolayShortParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.profile = _u32(int(profile), "profile")
        raw.algorithm = _u32(int(algorithm), "algorithm")
        raw.uap = _u32(uap, "uap")
        self._ctx = ctx
        self._profile = int(raw.profile)
        self._algorithm = int(raw.algorithm)
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()
        # Eagerly validate via C workspace_bytes
        _ = self.workspace_bytes()
        k_bits, n_bits = _SHORT_GEOM[self._profile]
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

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_golay_short_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_golay_short_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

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

    def encode(self, data: BufferLike, workspace: Optional[BufferLike] = None) -> bytes:
        out = bytearray(self._codeword_bytes)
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
        report: Result,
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
        report: Result,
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

    def decode(self, received: BufferLike, workspace: Optional[BufferLike] = None) -> Tuple[bytes, Result]:
        out = bytearray(self._data_bytes)
        rep = Result()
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
        report: Result,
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
        report: Result,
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
    ) -> Tuple[bytes, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        out = bytearray(self._data_bytes)
        rep = Result()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, reference_llrs, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, reference_llrs, ref_width)
        return bytes(out), rep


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
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.constraint = _u32(constraint, "constraint")
        raw.data_bits = _u32(data_bits, "data_bits")
        raw.g0 = _u32(g0, "g0")
        raw.g1 = _u32(g1, "g1")
        raw.invert = _u32(invert, "invert")
        raw.termination = _u32(int(termination), "termination")
        raw.puncture = _u64(puncture, "puncture")
        raw.period = _u32(period, "period")
        raw.list = _u32(list_size, "list_size")
        raw.profile = _u32(int(profile), "profile")
        raw.interleave = _u32(interleave, "interleave")
        raw.start_state = _u32(start_state, "start_state")
        raw.reserved = 0
        self._ctx = ctx
        self._profile = int(raw.profile)
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()
        # Eagerly validate via C workspace_bytes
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
        report: Result,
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
        report: Result,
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
    ) -> Tuple[bytes, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = Result()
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
        report: Result,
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
        report: Result,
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
    ) -> Tuple[bytes, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = Result()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_ccsds_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_ccsds_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


class Mlse:
    """FM0 and Miller (m=2,4,8) line-code sequence MLSE decoder."""

    __slots__ = ("_ctx", "_data_bits", "_data_bytes", "_coded_obs", "_params_c", "_params_bytes", "_default_policy")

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
        raw = _ffi.MlseParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.line_code = _u32(int(line_code), "line_code")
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
        self._default_policy = policy if policy is not None else VerifyPolicy()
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

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: Result,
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
        report: Result,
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
    ) -> Tuple[bytes, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = Result()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


# ---------------------------------------------------------------------------
# M2-B: Osd (Ordered Statistics Decoding order 0..3 & wireless presets)
# ---------------------------------------------------------------------------


class Osd:
    """Binary Ordered Statistics Decoder (orders 0..3) & wireless presets."""

    __slots__ = (
        "_ctx",
        "_n",
        "_k",
        "_order",
        "_data_bytes",
        "_codeword_bytes",
        "_gen_bytes",
        "_gen_c_buf",
        "_params_c",
        "_params_bytes",
        "_default_policy",
    )

    def __init__(
        self,
        ctx: Context,
        profile: Union[OsdProfile, int],
        n: int,
        k: int,
        *,
        order: int = 2,
        generator: Optional[BufferLike] = None,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.OsdParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.profile = _u32(int(profile), "profile")
        raw.order = _u32(order, "order")
        raw.n = _u32(n, "n")
        raw.k = _u32(k, "k")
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

        self._ctx = ctx
        self._n = int(raw.n)
        self._k = int(raw.k)
        self._order = int(raw.order)
        self._data_bytes = (self._k + 7) // 8
        self._codeword_bytes = (self._n + 7) // 8
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()
        _ = self.workspace_bytes()

    @classmethod
    def ebch128(cls, ctx: Context, *, order: int = 2, policy: Optional[VerifyPolicy] = None) -> "Osd":
        """eBCH(128, 64, 22) preset."""
        return cls(ctx, OsdProfile.EBCH128, n=128, k=64, order=order, policy=policy)

    @classmethod
    def qr1h(cls, ctx: Context, *, order: int = 2, policy: Optional[VerifyPolicy] = None) -> "Osd":
        """QR Version 1-H binary image (208, 72) preset."""
        return cls(ctx, OsdProfile.QR1H, n=208, k=72, order=order, policy=policy)

    @classmethod
    def qr2h(cls, ctx: Context, *, order: int = 2, policy: Optional[VerifyPolicy] = None) -> "Osd":
        """QR Version 2-H binary image (352, 128) preset."""
        return cls(ctx, OsdProfile.QR2H, n=352, k=128, order=order, policy=policy)

    @classmethod
    def il2p15(cls, ctx: Context, *, order: int = 2, policy: Optional[VerifyPolicy] = None) -> "Osd":
        """Dire Wolf IL2P header binary image (120, 104) preset."""
        return cls(ctx, OsdProfile.IL2P15, n=120, k=104, order=order, policy=policy)

    @classmethod
    def custom(
        cls,
        ctx: Context,
        n: int,
        k: int,
        generator: BufferLike,
        *,
        order: int = 2,
        policy: Optional[VerifyPolicy] = None,
    ) -> "Osd":
        """Custom binary linear block code defined by k row-major packed MSB-first generator rows."""
        return cls(ctx, OsdProfile.CUSTOM, n=n, k=k, order=order, generator=generator, policy=policy)

    @property
    def n(self) -> int:
        return self._n

    @property
    def k(self) -> int:
        return self._k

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
        report: Result,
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
        report: Result,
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
    ) -> Tuple[bytes, Result]:
        llr_buf = _coerce_llr_buffer(llrs, llr_width)
        ref_buf = _coerce_llr_buffer(reference_llrs, ref_width) if reference_llrs is not None else None
        out = bytearray(self._data_bytes)
        rep = Result()
        if workspace is None:
            with self.new_workspace() as ws:
                self.decode_soft_into(llr_buf, ws, out, rep, llr_width, policy, ref_buf, ref_width)
        else:
            self.decode_soft_into(llr_buf, workspace, out, rep, llr_width, policy, ref_buf, ref_width)
        return bytes(out), rep


# ---------------------------------------------------------------------------
# M3-A & M3-B Hooks (Exports 31–50: LdpcHf, VaraHf, Adsb, Ble, Rfid)
# ---------------------------------------------------------------------------


class LdpcHf:
    """HF & satellite sparse parity-graph LDPC + OSD hybrid codec (exports 31–33)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy")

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
        raw = _ffi.LdpcHfParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.graph = _u32(int(graph), "graph")
        raw.iterations = _u32(iterations, "iterations")
        raw.order = _u32(order, "order")
        raw.fold_crc = _u32(fold_crc, "fold_crc")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_ldpc_hf_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_ldpc_hf_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def encode_into(self, data: BufferLike, workspace: BufferLike, codeword_out: BufferLike) -> None:
        _ext.encode_fast(5, self._ctx._native, self._params_bytes, None, 1, data, 0, workspace, codeword_out, 0)

    def decode_soft_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: Result,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            8, self._ctx._native, self._params_bytes, None, pol, llrs, llr_width, 0,
            reference_llrs, ref_width, 1, workspace, data_out, 0, report, 1,
        )


@dataclass(frozen=True)
class VaraRound:
    """32-byte bobcat_round_t incremental redundancy descriptor."""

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
        raw.kind = _u32(int(self.kind), "kind")
        raw.rv = _u32(self.rv, "rv")
        raw.repeat = _u32(self.repeat, "repeat")
        raw.reserved = 0
        raw.session = _u32(self.session, "session")
        raw.sequence = _u32(self.sequence, "sequence")
        raw.k = _u32(self.k, "k")
        raw.rate = _u32(int(self.rate), "rate")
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
            raise BobcatInvalidArgError("VaraRound requires 32 bytes")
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
    """32-byte bobcat_qrn_params_t impulsive HF noise whitening parameters."""

    symbols: int
    tones: int
    pilots: int = 0
    floor_q24: int = 0
    nominal_q24: int = 0
    _raw_bytes: bytes = b""

    def __post_init__(self) -> None:
        raw = _ffi.QrnParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.symbols = _u32(self.symbols, "symbols")
        raw.tones = _u32(self.tones, "tones")
        raw.pilots = _u32(self.pilots, "pilots")
        raw.floor_q24 = _u32(self.floor_q24, "floor_q24")
        raw.nominal_q24 = _u32(self.nominal_q24, "nominal_q24")
        raw.reserved = 0
        object.__setattr__(self, "_raw_bytes", ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw)))

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, QrnParams):
            return NotImplemented
        return self._raw_bytes == other._raw_bytes

    def to_bytes(self) -> bytes:
        return self._raw_bytes


class VaraHf:
    """Open HF control & incremental-redundancy ARQ codec (exports 34–43)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy")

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
        raw = _ffi.VaraHfParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.k = _u32(k, "k")
        raw.rate = _u32(int(rate), "rate")
        raw.control = _u32(int(control), "control")
        raw.session = _u32(session, "session")
        raw.sequence = _u32(sequence, "sequence")
        raw.reserved = 0
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()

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

    def new_state(self) -> VaraState:
        return _ext.vara_state_create(self._ctx._native, self._params_bytes)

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
            1, self._ctx._native, self._params_bytes, round_desc._raw_bytes,
            None, None, 16, None, 16, workspace, coded_out, None, 1,
        )

    def control_decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        round_out_32b: BufferLike,
        report: Result,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.vara_op_fast(
            2, self._ctx._native, self._params_bytes, None,
            pol, llrs, llr_width, reference_llrs, ref_width, workspace, round_out_32b, report, 1,
        )

    def encode_into(
        self,
        round_desc: VaraRound,
        data: BufferLike,
        workspace: BufferLike,
        transmitted_out: BufferLike,
    ) -> None:
        _ext.vara_op_fast(
            3, self._ctx._native, self._params_bytes, round_desc._raw_bytes,
            None, data, 16, None, 16, workspace, transmitted_out, None, 1,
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
        pol = policy if policy is not None else self._default_policy
        _ext.vara_op_fast(
            4, self._ctx._native, state, round_desc._raw_bytes,
            pol, llrs, llr_width, reference_llrs, ref_width, workspace, None, None, 1,
        )

    def decode_into(self, state: VaraState, workspace: BufferLike, data_out: BufferLike, report: Result) -> None:
        _ext.vara_op_fast(
            5, self._ctx._native, state, None,
            None, None, 16, None, 16, workspace, data_out, report, 1,
        )

    def ack_into(self, state: VaraState, trusted_payload: BufferLike, workspace: BufferLike, coded_out: BufferLike) -> None:
        _ext.vara_op_fast(
            6, self._ctx._native, state, None,
            None, trusted_payload, 16, None, 16, workspace, coded_out, None, 1,
        )


class Adsb:
    """Experimental ADS-B Mode-S soft decoder (exports 44–45; requires explicit opt-in)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy")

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
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.flags = _u32(flags, "flags")
        raw.known_address = _u32(known_address, "known_address")
        raw.track_confirmed = _u32(track_confirmed, "track_confirmed")
        raw.burst_start = _u32(burst_start, "burst_start")
        raw.burst_bits = _u32(burst_bits, "burst_bits")
        raw.reserved = 0
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_adsb_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_adsb_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def decode_into(
        self,
        llrs: BufferLike,
        sums_q12: BufferLike,
        workspace: BufferLike,
        frame_out: BufferLike,
        report: Result,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            9, self._ctx._native, self._params_bytes, sums_q12, pol, llrs, llr_width, 0,
            reference_llrs, ref_width, 1, workspace, frame_out, 0, report, 1,
        )


class Ble:
    """BLE Coded PHY (S=2, S=8) receiver adapter (exports 46–48)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy")

    def __init__(
        self,
        ctx: Context,
        pdu_bits: int,
        *,
        spreading: int = 8,
        access_address: int = 0x8E89BED6,
        crc_init: int = 0x555555,
        channel: int = 37,
        list_size: int = 4,
        policy: Optional[VerifyPolicy] = None,
    ) -> None:
        if not isinstance(ctx, Context):
            raise TypeError("ctx must be a Context")
        raw = _ffi.BleParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.spreading = _u32(spreading, "spreading")
        raw.pdu_bits = _u32(pdu_bits, "pdu_bits")
        raw.access_address = _u32(access_address, "access_address")
        raw.crc_init = _u32(crc_init, "crc_init")
        raw.channel = _u32(channel, "channel")
        raw.list = _u32(list_size, "list_size")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_ble_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_ble_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def encode_into(self, pdu: BufferLike, workspace: BufferLike, chips_out: BufferLike) -> None:
        _ext.encode_fast(6, self._ctx._native, self._params_bytes, None, 1, pdu, 0, workspace, chips_out, 0)

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        pdu_out: BufferLike,
        report: Result,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            10, self._ctx._native, self._params_bytes, None, pol, llrs, llr_width, 0,
            reference_llrs, ref_width, 1, workspace, pdu_out, 0, report, 1,
        )


class Rfid:
    """EPC Gen2 UHF RFID FM0/Miller receiver adapter (exports 49–50)."""

    __slots__ = ("_ctx", "_params_c", "_params_bytes", "_default_policy")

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
        prof_u32 = _u32(int(profile), "profile")
        raw = _ffi.RfidParamsC()
        raw.struct_bytes = ctypes.sizeof(raw)
        raw.abi_version = BOBCAT_ABI_VERSION
        raw.profile = prof_u32
        raw.reserved = 0
        if prof_u32 != int(RfidProfile.QUERY) or any(x is not None for x in (line_code, data_bits, m, list_size)):
            raw.line.struct_bytes = ctypes.sizeof(_ffi.MlseParamsC)
            raw.line.abi_version = BOBCAT_ABI_VERSION
            raw.line.line_code = _u32(int(LineCode.FM0 if line_code is None else line_code), "line_code")
            raw.line.data_bits = _u32(128 if data_bits is None else data_bits, "data_bits")
            raw.line.m = _u32(1 if m is None else m, "m")
            raw.line.list = _u32(4 if list_size is None else list_size, "list_size")
            raw.line.last_level = _u32(last_level, "last_level")
            raw.line.last_bit = _u32(last_bit, "last_bit")
        self._ctx = ctx
        self._params_c = raw
        self._params_bytes = ctypes.string_at(ctypes.addressof(raw), ctypes.sizeof(raw))
        self._default_policy = policy if policy is not None else VerifyPolicy()

    def workspace_bytes(self) -> int:
        out = ctypes.c_size_t(0)
        st = int(_ffi.lib.bobcat_rfid_workspace_bytes(ctypes.byref(self._params_c), ctypes.byref(out)))
        raise_for_status(st, "bobcat_rfid_workspace_bytes")
        return int(out.value)

    def new_workspace(self) -> Workspace:
        return Workspace(self.workspace_bytes())

    def decode_into(
        self,
        llrs: BufferLike,
        workspace: BufferLike,
        data_out: BufferLike,
        report: Result,
        llr_width: int = 16,
        policy: Optional[VerifyPolicy] = None,
        reference_llrs: Optional[BufferLike] = None,
        ref_width: int = 16,
    ) -> None:
        pol = policy if policy is not None else self._default_policy
        _ext.decode_soft_fast(
            11, self._ctx._native, self._params_bytes, None, pol, llrs, llr_width, 0,
            reference_llrs, ref_width, 1, workspace, data_out, 0, report, 1,
        )
