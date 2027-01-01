# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Primary Bobcat 2.0 (`BOBCAT_2.0`, 26 C99 exports) arbitrary-(n, k) Bit-FEC & Layer-2 API."""

from __future__ import annotations

import array
from collections.abc import Callable, Sequence
from typing import Union

from . import _libbobcat_ext as _ext
from ._ffi import (
    BOBCAT_DEFAULT_VERIFY_CALLS,
    BOBCAT_MAX_N_BITS,
    BOBCAT_SIP40_KEY_BYTES,
    BOBCAT_SIP40_TAG_BITS,
    BobcatInvalidArgError,
    DecodeFlag,
    DiagFlag,
    Effort,
    Isa,
    Status,
    fec_lib,
)

from bobcat_ctypes import FecPlan as _StandalonePlan, FecPlanInfo, _Native

FecDiag = _ext.FecDiag
Sip40Verifier = _ext.Sip40Verifier
Workspace = _ext.Workspace

VerifyCallback = Callable[[bytes, int], bool]
BufferLike = Union[bytes, bytearray, memoryview, "array.array[int]"]


_native = _Native(fec_lib)


def wire_fingerprint(n: int, k: int) -> int:
    """Return the wire identifier for these dimensions."""
    return _native.wire_fingerprint(n, k)


class FecPlan(_StandalonePlan):
    """Reuse one immutable native plan. Use separate scratch for concurrent decodes."""

    def __init__(self, n: int, k: int):
        self._initialize(n, k, _native)

    def decode_soft(self, llr_q4, **options) -> tuple[bytes, FecDiag]:
        """Decode signed Q4 bytes with the same options as decode_soft."""
        return decode_soft(self._n, self._k, llr_q4, plan=self, **options)

    def decode_soft_q8(self, llr_q8, **options) -> tuple[bytes, FecDiag]:
        """Decode signed int16 Q8 samples with the same options as decode_soft_q8."""
        return decode_soft_q8(self._n, self._k, llr_q8, plan=self, **options)

    def decode_soft_into(self, llr_q4, scratch, msg_out, diag=None, **options) -> None:
        decode_soft_into(self._n, self._k, llr_q4, scratch, msg_out, diag, plan=self, **options)

    def decode_soft_q8_into(self, llr_q8, scratch, msg_out, diag=None, **options) -> None:
        decode_soft_q8_into(self._n, self._k, llr_q8, scratch, msg_out, diag, plan=self, **options)


def _strict_u32(val: int, name: str) -> int:
    if isinstance(val, bool) or not isinstance(val, int):
        raise TypeError(f"{name} must be int, not {type(val).__name__}")
    if val < 0 or val > 0xFFFFFFFF:
        raise ValueError(f"{name} out of uint32 range")
    return int(val)


def packed_bytes(bits: int) -> int:
    """Return `ceil(bits / 8)` byte count for LSB-first packed bit buffers."""
    b = _strict_u32(bits, "bits")
    return (b + 7) >> 3


def params_valid(n_bits: int, k_bits: int) -> bool:
    """Return True iff `1 <= k_bits <= n_bits <= BOBCAT_MAX_N_BITS` (65,536)."""
    n = _strict_u32(n_bits, "n_bits")
    k = _strict_u32(k_bits, "k_bits")
    return bool(fec_lib.bobcat_params_valid(n, k))


def scratch_bytes(
    n_bits: int,
    k_bits: int,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
) -> int:
    """Return 64-byte-aligned scratch size in bytes (32 KiB L1 or 512 KiB L2), or 0 if invalid."""
    n = _strict_u32(n_bits, "n_bits")
    k = _strict_u32(k_bits, "k_bits")
    eff = _strict_u32(int(effort), "effort")
    fl = _strict_u32(int(flags), "flags")
    return int(fec_lib.bobcat_scratch_bytes(n, k, eff, fl))


def new_scratch(
    n_bits: int,
    k_bits: int,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
) -> Workspace:
    """Allocate a reusable 64-byte-aligned `Workspace` sized for `(n_bits, k_bits, effort, flags)`."""
    req = scratch_bytes(n_bits, k_bits, effort=effort, flags=flags)
    if req == 0:
        raise BobcatInvalidArgError("BOBCAT_ERR_INVALID_ARG (-3): invalid (n_bits, k_bits, effort, flags)")
    return Workspace(req)


_I8_BUF_TYPES = (bytes, bytearray, memoryview, array.array)
_I16_BUF_TYPES = (memoryview, array.array)
_STATUS_BY_CODE: dict[int, Status] = {int(s): s for s in Status}


def _as_i8_buf(seq_or_buf: Union[BufferLike, Sequence[int]]) -> BufferLike:
    if isinstance(seq_or_buf, _I8_BUF_TYPES):
        return seq_or_buf
    if isinstance(seq_or_buf, Sequence) and not isinstance(seq_or_buf, (str,)):
        return array.array("b", (int(x) for x in seq_or_buf))
    return seq_or_buf  # type: ignore[return-value]


def _as_i16_buf(seq_or_buf: Union[BufferLike, Sequence[int]]) -> BufferLike:
    if isinstance(seq_or_buf, _I16_BUF_TYPES):
        return seq_or_buf
    if isinstance(seq_or_buf, Sequence) and not isinstance(seq_or_buf, (str, bytes, bytearray)):
        return array.array("h", (int(x) for x in seq_or_buf))
    return seq_or_buf  # type: ignore[return-value]


def encode_into(n_bits: int, k_bits: int, msg: BufferLike, out_codeword: BufferLike) -> None:
    """Zero-allocation in-place `bobcat_encode` into caller-supplied `out_codeword`."""
    _ext.fec_encode_fast(n_bits, k_bits, msg, out_codeword)


def encode(n_bits: int, k_bits: int, msg: BufferLike) -> bytes:
    """Encode `k_bits` LSB-first message bits into `n_bits` LSB-first codeword bits."""
    if not params_valid(n_bits, k_bits):
        raise BobcatInvalidArgError(f"BOBCAT_ERR_INVALID_ARG (-3): invalid (n_bits={n_bits}, k_bits={k_bits})")
    out = bytearray(packed_bytes(n_bits))
    _ext.fec_encode_fast(n_bits, k_bits, msg, out)
    return bytes(out)


def _resolve_verifier(
    verify_cb: Union[VerifyCallback, Sip40Verifier, None],
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None],
) -> Union[VerifyCallback, Sip40Verifier, None]:
    if verify_cb is not None and sip40 is not None:
        raise TypeError("verify_cb and sip40 are mutually exclusive")
    if sip40 is not None:
        if isinstance(sip40, Sip40Verifier):
            return sip40
        if isinstance(sip40, tuple) and len(sip40) == 3:
            fid, mk, wk = sip40
            return Sip40Verifier(fid, mk, wk)
        raise TypeError("sip40 must be a Sip40Verifier or (frame_id, mac_key, whiten_key) tuple")
    return verify_cb


def decode_soft_into(
    n_bits: int,
    k_bits: int,
    llr_q4: Union[BufferLike, Sequence[int]],
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
) -> None:
    """Zero-allocation soft-decision decode into `msg_out` (raises `BobcatError` on failure)."""
    ver = _resolve_verifier(verify_cb, sip40)
    _ext.fec_decode_fast(
        0,
        n_bits,
        k_bits,
        _as_i8_buf(llr_q4),
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        1,
        plan._plan if plan is not None else None,
    )


def try_decode_soft_into(
    n_bits: int,
    k_bits: int,
    llr_q4: Union[BufferLike, Sequence[int]],
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
) -> Status:
    """Zero-allocation non-raising soft decode returning `Status` (`OK`, `ERR_REJECTED_UNVERIFIED`, `ERR_BUDGET_EXHAUSTED`, `ERR_UNCORRECTABLE`)."""
    ver = _resolve_verifier(verify_cb, sip40)
    rc = _ext.fec_decode_fast(
        0,
        n_bits,
        k_bits,
        _as_i8_buf(llr_q4),
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        0,
        plan._plan if plan is not None else None,
    )
    return _STATUS_BY_CODE[rc]


def decode_soft_q8_into(
    n_bits: int,
    k_bits: int,
    llr_q8: Union[BufferLike, Sequence[int]],
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
) -> None:
    """Zero-allocation Q8 decode into `msg_out` (raises `BobcatError` on failure)."""
    ver = _resolve_verifier(verify_cb, sip40)
    _ext.fec_decode_fast(
        2,
        n_bits,
        k_bits,
        _as_i16_buf(llr_q8),
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        1,
        plan._plan if plan is not None else None,
    )


def try_decode_soft_q8_into(
    n_bits: int,
    k_bits: int,
    llr_q8: Union[BufferLike, Sequence[int]],
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
) -> Status:
    """Zero-allocation non-raising Q8 decode returning `Status` (`OK`, `ERR_REJECTED_UNVERIFIED`, `ERR_BUDGET_EXHAUSTED`, `ERR_UNCORRECTABLE`)."""
    ver = _resolve_verifier(verify_cb, sip40)
    rc = _ext.fec_decode_fast(
        2,
        n_bits,
        k_bits,
        _as_i16_buf(llr_q8),
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        0,
        plan._plan if plan is not None else None,
    )
    return _STATUS_BY_CODE[rc]


def decode_soft(
    n_bits: int,
    k_bits: int,
    llr_q4: Union[BufferLike, Sequence[int]],
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
    scratch: Union[Workspace, BufferLike, None] = None,
) -> tuple[bytes, FecDiag]:
    """Decode `n_bits` Q4 `int8` LLRs into `(msg_bytes, FecDiag)`."""
    return _decode_samples(decode_soft_into, n_bits, k_bits, llr_q4, effort, flags, max_verify_calls,
                           isa, verify_cb, sip40, known_mask, known_bits, scratch, plan)


def decode_soft_q8(
    n_bits: int,
    k_bits: int,
    llr_q8: Union[BufferLike, Sequence[int]],
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    plan: Union[FecPlan, None] = None,
    scratch: Union[Workspace, BufferLike, None] = None,
) -> tuple[bytes, FecDiag]:
    """Decode `n_bits` Q8 `int16` LLRs into `(msg_bytes, FecDiag)`."""
    return _decode_samples(decode_soft_q8_into, n_bits, k_bits, llr_q8, effort, flags, max_verify_calls,
                           isa, verify_cb, sip40, known_mask, known_bits, scratch, plan)


def _decode_samples(decode_into, n_bits, k_bits, samples, effort, flags, max_verify_calls,
                    isa, verify_cb, sip40, known_mask, known_bits, scratch, plan):
    if not params_valid(n_bits, k_bits):
        raise BobcatInvalidArgError(f"BOBCAT_ERR_INVALID_ARG (-3): invalid (n_bits={n_bits}, k_bits={k_bits})")
    out = bytearray(packed_bytes(k_bits))
    diag = FecDiag()
    if scratch is None:
        with new_scratch(n_bits, k_bits, effort=effort, flags=flags) as ws:
            decode_into(
                n_bits,
                k_bits,
                samples,
                ws,
                out,
                diag,
                effort=effort,
                flags=flags,
                max_verify_calls=max_verify_calls,
                isa=isa,
                verify_cb=verify_cb,
                sip40=sip40,
                known_mask=known_mask,
                known_bits=known_bits,
                plan=plan,
            )
    else:
        decode_into(
            n_bits,
            k_bits,
            samples,
            scratch,
            out,
            diag,
            effort=effort,
            flags=flags,
            max_verify_calls=max_verify_calls,
            isa=isa,
            verify_cb=verify_cb,
            sip40=sip40,
            known_mask=known_mask,
            known_bits=known_bits,
            plan=plan,
        )
    return bytes(out), diag


def decode_hard_into(
    n_bits: int,
    k_bits: int,
    codeword: BufferLike,
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
) -> None:
    """Zero-allocation hard-decision decode into `msg_out`."""
    ver = _resolve_verifier(verify_cb, sip40)
    _ext.fec_decode_fast(
        1,
        n_bits,
        k_bits,
        codeword,
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        1,
    )


def try_decode_hard_into(
    n_bits: int,
    k_bits: int,
    codeword: BufferLike,
    scratch: Union[Workspace, BufferLike],
    msg_out: BufferLike,
    diag: Union[FecDiag, None] = None,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
) -> Status:
    """Zero-allocation non-raising hard decode returning `Status`."""
    ver = _resolve_verifier(verify_cb, sip40)
    rc = _ext.fec_decode_fast(
        1,
        n_bits,
        k_bits,
        codeword,
        effort,
        flags,
        max_verify_calls,
        isa,
        ver,
        known_mask,
        known_bits,
        scratch,
        msg_out,
        diag,
        0,
    )
    return _STATUS_BY_CODE[rc]


def decode_hard(
    n_bits: int,
    k_bits: int,
    codeword: BufferLike,
    *,
    effort: Union[Effort, int] = Effort.DEEP,
    flags: Union[DecodeFlag, int] = 0,
    max_verify_calls: int = BOBCAT_DEFAULT_VERIFY_CALLS,
    isa: Union[Isa, int] = Isa.AUTO,
    verify_cb: Union[VerifyCallback, Sip40Verifier, None] = None,
    sip40: Union[Sip40Verifier, tuple[int, BufferLike, BufferLike], None] = None,
    known_mask: Union[BufferLike, None] = None,
    known_bits: Union[BufferLike, None] = None,
    scratch: Union[Workspace, BufferLike, None] = None,
) -> tuple[bytes, FecDiag]:
    """Decode `n_bits` LSB-first hard codeword bits into `(msg_bytes, FecDiag)`."""
    if not params_valid(n_bits, k_bits):
        raise BobcatInvalidArgError(f"BOBCAT_ERR_INVALID_ARG (-3): invalid (n_bits={n_bits}, k_bits={k_bits})")
    out = bytearray(packed_bytes(k_bits))
    diag = FecDiag()
    if scratch is None:
        with new_scratch(n_bits, k_bits, effort=effort, flags=flags) as ws:
            decode_hard_into(
                n_bits,
                k_bits,
                codeword,
                ws,
                out,
                diag,
                effort=effort,
                flags=flags,
                max_verify_calls=max_verify_calls,
                isa=isa,
                verify_cb=verify_cb,
                sip40=sip40,
                known_mask=known_mask,
                known_bits=known_bits,
            )
    else:
        decode_hard_into(
            n_bits,
            k_bits,
            codeword,
            scratch,
            out,
            diag,
            effort=effort,
            flags=flags,
            max_verify_calls=max_verify_calls,
            isa=isa,
            verify_cb=verify_cb,
            sip40=sip40,
            known_mask=known_mask,
            known_bits=known_bits,
        )
    return bytes(out), diag


# ---------------------------------------------------------------------------
# Layer-2 Opt-In Channel & Framing Helpers
# ---------------------------------------------------------------------------


def boxplus_q4_i8(a_q4: int, b_q4: int) -> int:
    """Exact scalar Q4 `2 * atanh(tanh(a/2) * tanh(b/2))` in `[-127, +127]`."""
    if isinstance(a_q4, bool) or isinstance(b_q4, bool) or not isinstance(a_q4, int) or not isinstance(b_q4, int):
        raise TypeError("a_q4 and b_q4 must be int")
    if a_q4 < -128 or a_q4 > 127 or b_q4 < -128 or b_q4 > 127:
        raise ValueError("a_q4 and b_q4 must be in int8 range [-128, 127]")
    return int(fec_lib.bobcat_boxplus_q4_i8(a_q4, b_q4))


def boxplus_q4_array_into(
    a_q4: Union[BufferLike, Sequence[int]],
    b_q4: Union[BufferLike, Sequence[int]],
    out_q4: BufferLike,
    count: Union[int, None] = None,
) -> None:
    """Zero-allocation SIMD Q4 boxplus array evaluation into `out_q4`."""
    _ext.fec_boxplus_array_fast(_as_i8_buf(a_q4), _as_i8_buf(b_q4), count, out_q4)


def boxplus_q4_array(
    a_q4: Union[BufferLike, Sequence[int]],
    b_q4: Union[BufferLike, Sequence[int]],
    count: Union[int, None] = None,
) -> "array.array[int]":
    """Evaluate exact Q4 boxplus across `count` elements, returning `array('b')`."""
    ab = _as_i8_buf(a_q4)
    bb = _as_i8_buf(b_q4)
    n = len(ab) if count is None else count
    out = array.array("b", [0]) * int(n)
    _ext.fec_boxplus_array_fast(ab, bb, n, out)
    return out


def combine_xor_q4_into(
    n_bits: int,
    rx_target_llr_q4: Union[BufferLike, Sequence[int]],
    rx_xor_llr_q4: Union[BufferLike, Sequence[int]],
    partner_codeword: BufferLike,
    out_llr_q4: BufferLike,
) -> None:
    """Zero-allocation soft XOR packet combining into `out_llr_q4`."""
    _ext.fec_combine_xor_fast(
        n_bits,
        _as_i8_buf(rx_target_llr_q4),
        _as_i8_buf(rx_xor_llr_q4),
        partner_codeword,
        out_llr_q4,
    )


def combine_xor_q4(
    n_bits: int,
    rx_target_llr_q4: Union[BufferLike, Sequence[int]],
    rx_xor_llr_q4: Union[BufferLike, Sequence[int]],
    partner_codeword: BufferLike,
) -> "array.array[int]":
    """Combine direct target LLRs with a known-partner XOR parity frame, returning `array('b')`."""
    n = _strict_u32(n_bits, "n_bits")
    out = array.array("b", [0]) * n
    combine_xor_q4_into(n, rx_target_llr_q4, rx_xor_llr_q4, partner_codeword, out)
    return out


def glare_filter_q4_into(
    raw_samples_q3: Union[BufferLike, Sequence[int]],
    out_llr_q4: BufferLike,
    sat_mask: Union[BufferLike, None] = None,
    count: Union[int, None] = None,
) -> None:
    """Zero-allocation Q3 -> Q4 glare/clipping filter into `out_llr_q4`."""
    _ext.fec_glare_filter_fast(_as_i16_buf(raw_samples_q3), sat_mask, count, out_llr_q4)


def glare_filter_q4(
    raw_samples_q3: Union[BufferLike, Sequence[int]],
    sat_mask: Union[BufferLike, None] = None,
    count: Union[int, None] = None,
) -> "array.array[int]":
    """Convert raw `int16` Q3 soft samples + optional LSB-first saturation mask into Q4 `array('b')`."""
    rb = _as_i16_buf(raw_samples_q3)
    if count is None:
        n = (rb.nbytes // 2) if isinstance(rb, memoryview) else len(rb)
    else:
        n = int(count)
    out = array.array("b", [0]) * n
    _ext.fec_glare_filter_fast(rb, sat_mask, n, out)
    return out


def glare_filter_quads224_q4_into(
    raw_q3: Union[BufferLike, Sequence[int]],
    out_q4: BufferLike,
    sat_lsb: Union[BufferLike, None] = None,
    valid_symbols: Union[int, None] = None,
) -> None:
    """Zero-allocation spatial 2x2-quad Bayesian Q3 -> Q4 glare filter into `out_q4`."""
    _ext.fec_glare_filter_quads224_fast(_as_i16_buf(raw_q3), sat_lsb, valid_symbols, out_q4)


def glare_filter_quads224_q4(
    raw_q3: Union[BufferLike, Sequence[int]],
    sat_lsb: Union[BufferLike, None] = None,
    valid_symbols: Union[int, None] = None,
) -> "array.array[int]":
    """Spatial 2x2-quad Bayesian Q3 -> Q4 glare filter over `4 <= valid_symbols <= 224` (multiple of 4)."""
    rb = _as_i16_buf(raw_q3)
    if valid_symbols is None:
        n = (rb.nbytes // 2) if isinstance(rb, memoryview) else len(rb)
    else:
        n = _strict_u32(valid_symbols, "valid_symbols")
    if n < 4 or n > 224 or (n & 3) != 0:
        raise BobcatInvalidArgError("BOBCAT_ERR_INVALID_ARG (-3): valid_symbols must satisfy 4 <= valid_symbols <= 224 and valid_symbols % 4 == 0")
    out = array.array("b", [0]) * n
    _ext.fec_glare_filter_quads224_fast(rb, sat_lsb, n, out)
    return out


def sip40_seal_into(
    n_bits: int,
    k_bits: int,
    frame_id: int,
    mac_key: BufferLike,
    whiten_key: BufferLike,
    payload: BufferLike,
    framed_msg_out: BufferLike,
) -> None:
    """Zero-allocation SipHash-2-4 40-bit tag + stream whitening seal into `framed_msg_out`."""
    _ext.fec_sip40_seal_fast(n_bits, k_bits, frame_id, mac_key, whiten_key, payload, framed_msg_out)


def sip40_seal(
    n_bits: int,
    k_bits: int,
    frame_id: int,
    mac_key: BufferLike,
    whiten_key: BufferLike,
    payload: BufferLike,
) -> bytes:
    """Seal `(k_bits - 40)` payload bits into `k_bits` whitened + SipHash-40 authenticated message bytes."""
    k = _strict_u32(k_bits, "k_bits")
    if not params_valid(n_bits, k) or k <= BOBCAT_SIP40_TAG_BITS:
        raise BobcatInvalidArgError("BOBCAT_ERR_INVALID_ARG (-3): sip40_seal requires valid (n_bits, k_bits) with k_bits >= 41")
    out = bytearray(packed_bytes(k))
    _ext.fec_sip40_seal_fast(n_bits, k, frame_id, mac_key, whiten_key, payload, out)
    return bytes(out)


def sip40_open_into(
    n_bits: int,
    k_bits: int,
    frame_id: int,
    mac_key: BufferLike,
    whiten_key: BufferLike,
    framed_msg: BufferLike,
    payload_out: Union[BufferLike, None] = None,
) -> None:
    """Zero-allocation SipHash-40 authenticate + unwhiten into `payload_out` (raises `BobcatRejectedError` on tag mismatch)."""
    _ext.fec_sip40_open_fast(n_bits, k_bits, frame_id, mac_key, whiten_key, framed_msg, payload_out, 1)


def try_sip40_open_into(
    n_bits: int,
    k_bits: int,
    frame_id: int,
    mac_key: BufferLike,
    whiten_key: BufferLike,
    framed_msg: BufferLike,
    payload_out: Union[BufferLike, None] = None,
) -> Status:
    """Zero-allocation non-raising SipHash-40 authenticate + unwhiten returning `Status`."""
    rc = _ext.fec_sip40_open_fast(n_bits, k_bits, frame_id, mac_key, whiten_key, framed_msg, payload_out, 0)
    return _STATUS_BY_CODE[rc]


def sip40_open(
    n_bits: int,
    k_bits: int,
    frame_id: int,
    mac_key: BufferLike,
    whiten_key: BufferLike,
    framed_msg: BufferLike,
) -> bytes:
    """Authenticate and unwhiten a `k_bits` SipHash-40 framed message into `(k_bits - 40)` payload bytes."""
    k = _strict_u32(k_bits, "k_bits")
    if not params_valid(n_bits, k) or k <= BOBCAT_SIP40_TAG_BITS:
        raise BobcatInvalidArgError("BOBCAT_ERR_INVALID_ARG (-3): sip40_open requires valid (n_bits, k_bits) with k_bits >= 41")
    out = bytearray(packed_bytes(k - BOBCAT_SIP40_TAG_BITS))
    _ext.fec_sip40_open_fast(n_bits, k, frame_id, mac_key, whiten_key, framed_msg, out, 1)
    return bytes(out)


__all__ = [
    "BOBCAT_MAX_N_BITS",
    "BOBCAT_DEFAULT_VERIFY_CALLS",
    "BOBCAT_SIP40_TAG_BITS",
    "BOBCAT_SIP40_KEY_BYTES",
    "Effort",
    "DecodeFlag",
    "DiagFlag",
    "FecDiag",
    "FecPlan",
    "FecPlanInfo",
    "wire_fingerprint",
    "Sip40Verifier",
    "packed_bytes",
    "params_valid",
    "scratch_bytes",
    "new_scratch",
    "encode",
    "encode_into",
    "decode_soft",
    "decode_soft_into",
    "try_decode_soft_into",
    "decode_soft_q8",
    "decode_soft_q8_into",
    "try_decode_soft_q8_into",
    "decode_hard",
    "decode_hard_into",
    "try_decode_hard_into",
    "boxplus_q4_i8",
    "boxplus_q4_array",
    "boxplus_q4_array_into",
    "combine_xor_q4",
    "combine_xor_q4_into",
    "glare_filter_q4",
    "glare_filter_q4_into",
    "glare_filter_quads224_q4",
    "glare_filter_quads224_q4_into",
    "sip40_seal",
    "sip40_seal_into",
    "sip40_open",
    "sip40_open_into",
    "try_sip40_open_into",
]
