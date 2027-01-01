# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Low-level ctypes declarations & layout verification for all 67 BOBCAT_SOFT_DECISION_1.0 C99 exports.

High-level `bobcat.codec` requires the compiled `_libbobcat_ext` CPython C extension
for zero-allocation buffer-protocol hot paths, while `bobcat._ffi.lib` binds all 67
exported C99 functions directly via `ctypes` for FFI verification and low-level interop.
"""

from __future__ import annotations

import ctypes
import enum
import os
import pathlib
import sys
from typing import Optional

from . import _libbobcat_ext as _ext

BOBCAT_VERSION_MAJOR = 2
BOBCAT_VERSION_MINOR = 0
BOBCAT_VERSION_PATCH = 0
BOBCAT_ABI_VERSION = 0x00020000
BOBCAT_SD_ABI_VERSION = 0x00010000
BOBCAT_SD_VERSION_MAJOR = 1
BOBCAT_SD_VERSION_MINOR = 0
BOBCAT_SD_VERSION_PATCH = 0
BOBCAT_WORKSPACE_ALIGN = 64
BOBCAT_MAX_N_BITS = 65536
BOBCAT_DEFAULT_VERIFY_CALLS = 64
BOBCAT_SIP40_TAG_BITS = 40
BOBCAT_SIP40_KEY_BYTES = 16
BOBCAT_MAX_WORDS = 4096
BOBCAT_MAX_CANDIDATES = 64
BOBCAT_MAX_OBSERVATIONS = 65536
BOBCAT_LOG_ZERO = -(1 << 63)
BOBCAT_NO_INDEX = 0xFFFFFFFF
BOBCAT_EXPERIMENTAL_ADSB = 0x00000001
BOBCAT_SHORT_FLAG_POLARITY_INVARIANT = 1
BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE = 2
BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER = 4
BOBCAT_OSD_FLAG_DMIN_TAIL = 1
BOBCAT_QR_FLAG_AUTO_FORMAT = 0x00000001
BOBCAT_QR_MAX_DATA_BYTES = 2956
BOBCAT_QR_MAX_WORKSPACE_BYTES = 720896
BOBCAT_GOLAY24_COSET_BALANCED = 0x0000000000208104
GOLAY24_COSET_BALANCED = 0x0000000000208104


class Status(enum.IntEnum):
    OK = 0
    ERR_REJECTED_UNVERIFIED = -1
    ERR_UNCORRECTABLE = -2
    ERR_INVALID_ARG = -3
    ERR_BUFFER_TOO_SMALL = -4
    ERR_WORKSPACE_TOO_SMALL = -5
    ERR_UNALIGNED_WORKSPACE = -6
    ERR_UNSUPPORTED_ISA = -7
    ERR_EXPERIMENTAL_OPT_IN_REQUIRED = -8
    ERR_UNSUPPORTED_PROFILE = -9
    ERR_OVERLAP = -10
    ERR_OVERFLOW = -11
    ERR_BAD_STATE = -12
    ERR_DUPLICATE = -13
    ERR_NEED_MORE = -14
    ERR_CALIBRATION = -15
    ERR_INTERNAL = -16
    ERR_ABI_MISMATCH = -17
    ERR_BUDGET_EXHAUSTED = -18


class Effort(enum.IntEnum):
    ULTRA_FAST = 0
    FAST = 1
    BALANCED = 2
    DEEP = 3


class DecodeFlag(enum.IntFlag):
    NONE = 0
    LOW_RAM_32K = 1
    ALLOW_UNVERIFIED = 2
    GREEDY_ONLY = 4


class DiagFlag(enum.IntFlag):
    NONE = 0
    VERIFIED = 1
    UNVERIFIED_BEST = 2
    LOW_RAM_32K = 4
    BUDGET_HIT = 8


class Isa(enum.IntEnum):
    AUTO = 0
    SCALAR = 1
    SSSE3 = 2
    AVX2 = 3
    AVX2_GFNI = 4
    AVX512 = 5
    AVX512_GFNI = 6
    NEON = 7
    WASM_SIMD128 = 8


class Codec(enum.IntEnum):
    RS1B = 1
    GOLAY_SHORT = 2
    VITERBI_WAVA = 3
    MLSE = 4
    OSD = 5
    LDPC_HF = 6
    VARA_HF = 7
    ADSB = 8
    BLE = 9
    RFID = 10
    TPC = 11
    QR_MODEL2 = 12


class CheckFlag(enum.IntFlag):
    SYNDROME = 1
    CRC = 2
    PARITY = 4
    SYNC = 8
    SYNTAX = 16
    TRACK = 32
    SESSION = 64
    REENCODE = 128


class VerifyFlag(enum.IntFlag):
    H0 = 1
    NP_PASS = 2
    FORNEY_PASS = 4
    CHECKS_PASS = 8
    TAIL_BOUND = 16
    COMPLETE = 32
    CALIBRATED = 64
    TIE = 128
    CLAMPED = 256
    FOLDED = 512
    EXPERIMENTAL = 1024
    ERASURE = 2048
    POLARITY_FLIPPED = 4096


class VerifyModel(enum.IntEnum):
    SIGN = 1
    REFERENCE = 2


class TailMode(enum.IntEnum):
    ANALYTIC = 1
    CELL = 2


class ConfirmKind(enum.IntEnum):
    ORIGINAL_VALID = 1
    ALGEBRAIC_CORRECTED = 2
    SOFT_ML_CONFIRMED = 3
    SOFT_LIST_CONFIRMED = 4
    ERASURE_RECOVERED = 5


class RsBasis(enum.IntEnum):
    POLY = 0
    CCSDS_DUAL = 1


class RsSoftMode(enum.IntEnum):
    GMD_CHASE = 1
    BIT_ERASURES = 2
    GRAY_CHASE2 = 3


class QrProfile(enum.IntEnum):
    FORMAT = 1
    VERSION = 2


class ShortProfile(enum.IntEnum):
    M17 = 1
    POCSAG31 = 2
    POCSAG32 = 3
    BT15 = 4
    BT_HEC = 5
    TC63 = 6
    P25_NID = 7
    DMR_QR16 = 8
    QR_FORMAT = 9
    QR_VERSION = 10


class ShortFlag(enum.IntFlag):
    NONE = 0
    POLARITY_INVARIANT = 1
    ANTIPODAL_HALF_SPACE = 2
    TC63_IGNORE_FILLER = 4


class ShortAlgorithm(enum.IntEnum):
    ML = 1
    CHASE = 2


class Termination(enum.IntEnum):
    ZERO_TAIL = 1
    TRUNCATED = 2
    TAIL_BITING = 3


class TrellisProfile(enum.IntEnum):
    RAW = 0
    M17_LSF = 1
    CCSDS_RS = 2


class LineCode(enum.IntEnum):
    FM0 = 1
    MILLER = 2


class OsdProfile(enum.IntEnum):
    CUSTOM = 0
    QR1H = 1
    QR2H = 2
    EBCH128 = 3
    IL2P15 = 4


class OsdFlag(enum.IntFlag):
    NONE = 0
    DMIN_TAIL = 1


class LdpcGraph(enum.IntEnum):
    FT8 = 1
    MSK80 = 2
    MSK90 = 3
    FST101 = 4
    FST74 = 5
    TC128 = 6
    TC256 = 7
    TC512 = 8
    HRA56 = 9
    HRA112 = 10
    C2_128_256 = 11
    C2_256_512 = 12
    HRAB396 = 13
    H2064_516 = 14
    C2_1024_2048 = 15
    C2_4096_8192 = 16
    DATAC0 = 17
    DATAC1 = 18
    DATAC3 = 19
    DATAC4 = 20
    DATAC13 = 21
    C2_2020 = 22


class VaraControl(enum.IntEnum):
    WAVA = 1
    EBCH = 2


class VaraRate(enum.IntEnum):
    R_7_8 = 0
    R_3_4 = 1
    R_1_2 = 2
    R_1_3 = 3
    R_1_4 = 4


class VaraRoundKind(enum.IntEnum):
    DATA = 0
    NAK = 1
    ACK = 2


class RfidProfile(enum.IntEnum):
    EPC = 1
    QUERY = 2


class TpcProfile(enum.IntEnum):
    TPC_128X128 = 1
    TPC_128X128_CRC32C = 2
    TPC_256X256 = 3
    TPC_256X256_CRC32C = 4


class QrEcLevel(enum.IntEnum):
    L = 0
    M = 1
    Q = 2
    H = 3


class QrInputKind(enum.IntEnum):
    CODEWORD_LLRS = 0
    GRID_LLRS = 1


class QrFlag(enum.IntFlag):
    NONE = 0
    AUTO_FORMAT = 1


class BobcatError(Exception):
    """Base exception for BOBCAT_SOFT_DECISION_1.0 operational errors."""

    status: int = int(Status.ERR_INTERNAL)


class BobcatRejectedError(BobcatError):
    """Candidate failed verification acceptance gate (BOBCAT_ERR_REJECTED_UNVERIFIED)."""

    status: int = int(Status.ERR_REJECTED_UNVERIFIED)


class BobcatBudgetExhaustedError(BobcatRejectedError):
    """External verify_cb call budget exhausted before finding an accepted candidate (BOBCAT_ERR_BUDGET_EXHAUSTED)."""

    status: int = int(Status.ERR_BUDGET_EXHAUSTED)


class BobcatUncorrectableError(BobcatError):
    """Hard or soft decoder found no valid codeword (BOBCAT_ERR_UNCORRECTABLE)."""

    status: int = int(Status.ERR_UNCORRECTABLE)


class BobcatInvalidArgError(BobcatError, ValueError):
    """Invalid argument, truncated slice, unaligned arena, or aliasing buffers."""

    status: int = int(Status.ERR_INVALID_ARG)


class BobcatUnsupportedError(BobcatError):
    """Unsupported ISA, disabled experimental profile, ABI mismatch, or unimplemented profile."""

    status: int = int(Status.ERR_UNSUPPORTED_PROFILE)


class BobcatStateError(BobcatError, RuntimeError):
    """Closed handle, overflow, need-more, duplicate, calibration, or invalid session state."""

    status: int = int(Status.ERR_BAD_STATE)


def raise_for_status(code: int, detail: Optional[str] = None) -> None:
    if code == 0:
        return
    name = status_string(code)
    msg = f"{name} ({code}): {detail}" if detail else f"{name} ({code})"
    if code == Status.ERR_REJECTED_UNVERIFIED:
        cls = BobcatRejectedError
    elif code == Status.ERR_UNCORRECTABLE:
        cls = BobcatUncorrectableError
    elif code in (
        Status.ERR_INVALID_ARG,
        Status.ERR_BUFFER_TOO_SMALL,
        Status.ERR_WORKSPACE_TOO_SMALL,
        Status.ERR_UNALIGNED_WORKSPACE,
        Status.ERR_OVERLAP,
    ):
        cls = BobcatInvalidArgError
    elif code in (
        Status.ERR_UNSUPPORTED_ISA,
        Status.ERR_EXPERIMENTAL_OPT_IN_REQUIRED,
        Status.ERR_UNSUPPORTED_PROFILE,
        Status.ERR_ABI_MISMATCH,
    ):
        cls = BobcatUnsupportedError
    else:
        cls = BobcatStateError
    err = cls(msg)
    err.status = int(code)
    raise err


# ---------------------------------------------------------------------------
# Exact C99 record definitions & static layout assertions (all 28 structs)
# ---------------------------------------------------------------------------


class RoSpanC(ctypes.Structure):
    _fields_ = [("data", ctypes.c_void_p), ("bytes", ctypes.c_size_t)]


class RwSpanC(ctypes.Structure):
    _fields_ = [("data", ctypes.c_void_p), ("bytes", ctypes.c_size_t)]


class LlrSpanC(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.c_void_p),
        ("count", ctypes.c_size_t),
        ("width", ctypes.c_uint32),
    ]


class ContextC(ctypes.Structure):
    _fields_ = [
        ("abi_cookie", ctypes.c_uint32),
        ("requested_isa", ctypes.c_uint32),
        ("active_isa", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
    ]


class ChannelModelC(ctypes.Structure):
    _fields_ = [("sigma2_q20", ctypes.c_uint32)]


class VerifyPolicyC(ctypes.Structure):
    _fields_ = [
        ("model", ctypes.c_uint32),
        ("tail_mode", ctypes.c_uint32),
        ("llr_scale_q16", ctypes.c_uint32),
        ("es_n0_q20", ctypes.c_uint32),
        ("fa_bits", ctypes.c_uint32),
        ("odds_bits", ctypes.c_uint32),
        ("looks", ctypes.c_uint32),
        ("required_checks", ctypes.c_uint32),
        ("calibration_id", ctypes.c_uint32),
        ("log_h0_h1_q16", ctypes.c_int32),
    ]


class RxC(ctypes.Structure):
    _fields_ = [
        ("policy", ctypes.POINTER(VerifyPolicyC)),
        ("data", LlrSpanC),
        ("reference", LlrSpanC),
    ]


class CandidateC(ctypes.Structure):
    _fields_ = [
        ("log_mass_lo", ctypes.c_int64),
        ("log_mass_hi", ctypes.c_int64),
        ("index", ctypes.c_uint32),
        ("checked", ctypes.c_uint32),
        ("failed", ctypes.c_uint32),
        ("residual_rank", ctypes.c_uint32),
    ]


class EvidenceC(ctypes.Structure):
    _fields_ = [
        ("flags", ctypes.c_uint32),
        ("omitted_hi", ctypes.c_int64),
        ("reference_lo", ctypes.c_int64),
    ]


class VerifyResultC(ctypes.Structure):
    _fields_ = [
        ("log_post_ratio", ctypes.c_int64),
        ("accepted", ctypes.c_uint32),
        ("candidate_count", ctypes.c_uint32),
        ("pfa_bound_log2", ctypes.c_int32),
        ("flags", ctypes.c_uint32),
        ("winner", ctypes.c_uint32),
        ("residual_rank", ctypes.c_uint32),
    ]


class HardResultC(ctypes.Structure):
    _fields_ = [
        ("status", ctypes.c_int32),
        ("kind", ctypes.c_uint32),
        ("corrected", ctypes.c_uint32),
        ("erased_used", ctypes.c_uint32),
        ("failing_word_index", ctypes.c_uint32),
    ]


class SoftResultC(ctypes.Structure):
    _fields_ = [
        ("verify", VerifyResultC),
        ("best_metric", ctypes.c_int64),
        ("second_metric", ctypes.c_int64),
        ("kind", ctypes.c_uint32),
        ("corrected", ctypes.c_uint32),
        ("iterations", ctypes.c_uint32),
        ("trials", ctypes.c_uint32),
    ]


ResultC = SoftResultC


class Rs1bParamsC(ctypes.Structure):
    _fields_ = [
        ("n", ctypes.c_uint32),
        ("k", ctypes.c_uint32),
        ("polynomial", ctypes.c_uint32),
        ("fcr", ctypes.c_uint32),
        ("prim", ctypes.c_uint32),
        ("basis", ctypes.c_uint32),
        ("soft_mode", ctypes.c_uint32),
    ]


class GolayShortParamsC(ctypes.Structure):
    _fields_ = [
        ("profile", ctypes.c_uint32),
        ("algorithm", ctypes.c_uint32),
        ("uap", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
        ("copies", ctypes.c_uint32),
        ("coset_mask", ctypes.c_uint64),
    ]


class ShortLookC(ctypes.Structure):
    _fields_ = [
        ("best_metric", ctypes.c_int64),
        ("second_metric", ctypes.c_int64),
        ("corrected", ctypes.c_uint32),
        ("polarity_flipped", ctypes.c_uint8),
    ]


class ShortBatchResultC(ctypes.Structure):
    _fields_ = [
        ("verify", VerifyResultC),
        ("best_metric", ctypes.c_int64),
        ("second_metric", ctypes.c_int64),
        ("llr_margin", ctypes.c_int64),
        ("hypothesis_index", ctypes.c_uint32),
        ("kind", ctypes.c_uint32),
        ("corrected", ctypes.c_uint32),
        ("effective_looks", ctypes.c_uint32),
        ("polarity_flipped", ctypes.c_uint8),
    ]


class ViterbiWavaParamsC(ctypes.Structure):
    _fields_ = [
        ("constraint", ctypes.c_uint32),
        ("data_bits", ctypes.c_uint32),
        ("g0", ctypes.c_uint32),
        ("g1", ctypes.c_uint32),
        ("invert", ctypes.c_uint32),
        ("termination", ctypes.c_uint32),
        ("puncture", ctypes.c_uint64),
        ("period", ctypes.c_uint32),
        ("list", ctypes.c_uint32),
        ("profile", ctypes.c_uint32),
        ("interleave", ctypes.c_uint32),
        ("start_state", ctypes.c_uint32),
    ]


class MlseParamsC(ctypes.Structure):
    _fields_ = [
        ("line_code", ctypes.c_uint32),
        ("data_bits", ctypes.c_uint32),
        ("m", ctypes.c_uint32),
        ("list", ctypes.c_uint32),
        ("last_level", ctypes.c_uint32),
        ("last_bit", ctypes.c_uint32),
    ]


class OsdParamsC(ctypes.Structure):
    _fields_ = [
        ("profile", ctypes.c_uint32),
        ("order", ctypes.c_uint32),
        ("n", ctypes.c_uint32),
        ("k", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
        ("generator", RoSpanC),
    ]


class LdpcHfParamsC(ctypes.Structure):
    _fields_ = [
        ("graph", ctypes.c_uint32),
        ("iterations", ctypes.c_uint32),
        ("order", ctypes.c_uint32),
        ("fold_crc", ctypes.c_uint32),
    ]


class VaraHfParamsC(ctypes.Structure):
    _fields_ = [
        ("k", ctypes.c_uint32),
        ("rate", ctypes.c_uint32),
        ("control", ctypes.c_uint32),
        ("session", ctypes.c_uint32),
        ("sequence", ctypes.c_uint32),
    ]


class RoundC(ctypes.Structure):
    _fields_ = [
        ("kind", ctypes.c_uint32),
        ("rv", ctypes.c_uint32),
        ("repeat", ctypes.c_uint32),
        ("session", ctypes.c_uint32),
        ("sequence", ctypes.c_uint32),
        ("k", ctypes.c_uint32),
        ("rate", ctypes.c_uint32),
    ]


class QrnParamsC(ctypes.Structure):
    _fields_ = [
        ("symbols", ctypes.c_uint32),
        ("tones", ctypes.c_uint32),
        ("pilots", ctypes.c_uint32),
        ("floor_q24", ctypes.c_uint32),
        ("nominal_q24", ctypes.c_uint32),
    ]


class AdsbParamsC(ctypes.Structure):
    _fields_ = [
        ("flags", ctypes.c_uint32),
        ("known_address", ctypes.c_uint32),
        ("track_confirmed", ctypes.c_uint32),
        ("burst_start", ctypes.c_uint32),
        ("burst_bits", ctypes.c_uint32),
    ]


class BleParamsC(ctypes.Structure):
    _fields_ = [
        ("spreading", ctypes.c_uint32),
        ("pdu_bits", ctypes.c_uint32),
        ("access_address", ctypes.c_uint32),
        ("crc_init", ctypes.c_uint32),
        ("channel", ctypes.c_uint32),
        ("list", ctypes.c_uint32),
    ]


class RfidParamsC(ctypes.Structure):
    _fields_ = [
        ("profile", ctypes.c_uint32),
        ("line", MlseParamsC),
    ]


class TpcParamsC(ctypes.Structure):
    _fields_ = [
        ("profile", ctypes.c_uint32),
        ("half_iterations", ctypes.c_uint32),
        ("chase_bits", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
    ]


class QrModel2ParamsC(ctypes.Structure):
    _fields_ = [
        ("version", ctypes.c_uint32),
        ("ec_level", ctypes.c_uint32),
        ("mask_pattern", ctypes.c_uint32),
        ("input_kind", ctypes.c_uint32),
        ("soft_mode", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
    ]


class QrModel2GeometryC(ctypes.Structure):
    _fields_ = [
        ("dimension", ctypes.c_uint32),
        ("total_blocks", ctypes.c_uint32),
        ("group1_blocks", ctypes.c_uint32),
        ("group2_blocks", ctypes.c_uint32),
        ("group1_n", ctypes.c_uint32),
        ("group1_k", ctypes.c_uint32),
        ("group2_n", ctypes.c_uint32),
        ("group2_k", ctypes.c_uint32),
        ("parity_bytes", ctypes.c_uint32),
        ("remainder_bits", ctypes.c_uint32),
        ("total_codewords", ctypes.c_size_t),
        ("data_bytes", ctypes.c_size_t),
        ("expected_llr_count", ctypes.c_size_t),
        ("workspace_bytes", ctypes.c_size_t),
    ]


class PlanSpecC(ctypes.Structure):
    _fields_ = [
        ("codec", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
        ("batch", ctypes.c_size_t),
        ("params", ctypes.c_void_p),
    ]


class GeometryC(ctypes.Structure):
    _fields_ = [
        ("codec", ctypes.c_uint32),
        ("min_looks", ctypes.c_uint32),
        ("mandatory_checks", ctypes.c_uint32),
        ("max_batch", ctypes.c_uint32),
        ("data_bits", ctypes.c_size_t),
        ("wire_bits", ctypes.c_size_t),
        ("data_bytes", ctypes.c_size_t),
        ("wire_bytes", ctypes.c_size_t),
        ("workspace_bytes", ctypes.c_size_t),
        ("plan_bytes", ctypes.c_size_t),
    ]


def _require_abi_layout(cond: bool, label: str) -> None:
    if not cond:
        raise RuntimeError(f"BOBCAT_SOFT_DECISION_1.0 ctypes ABI layout mismatch: {label}")


_U64_PAD = ctypes.alignment(ctypes.c_uint64) - 4
_require_abi_layout(ctypes.sizeof(ContextC) == 16, "ContextC size")
_require_abi_layout(ctypes.sizeof(ChannelModelC) == 4, "ChannelModelC size")
_require_abi_layout(ctypes.sizeof(VerifyPolicyC) == 40, "VerifyPolicyC size")
_require_abi_layout(ctypes.sizeof(CandidateC) == 32, "CandidateC size")
_require_abi_layout(ctypes.sizeof(VerifyResultC) == 32, "VerifyResultC size")
_require_abi_layout(VerifyResultC.flags.offset == 20, "VerifyResultC.flags offset")
_require_abi_layout(ctypes.sizeof(HardResultC) == 20, "HardResultC size")
_require_abi_layout(ctypes.sizeof(SoftResultC) == 64, "SoftResultC size")
_require_abi_layout(ctypes.sizeof(Rs1bParamsC) == 28, "Rs1bParamsC size")
_require_abi_layout(ctypes.sizeof(GolayShortParamsC) == 28 + _U64_PAD, "GolayShortParamsC size")
_require_abi_layout(GolayShortParamsC.flags.offset == 12, "GolayShortParamsC.flags offset")
_require_abi_layout(GolayShortParamsC.copies.offset == 16, "GolayShortParamsC.copies offset")
_require_abi_layout(GolayShortParamsC.coset_mask.offset == 20 + _U64_PAD, "GolayShortParamsC.coset_mask offset")
_require_abi_layout(ctypes.sizeof(ShortLookC) == 24, "ShortLookC size")
_require_abi_layout(ctypes.sizeof(ShortBatchResultC) == 76 + _U64_PAD, "ShortBatchResultC size")
_require_abi_layout(ShortBatchResultC.hypothesis_index.offset == 56, "ShortBatchResultC.hypothesis_index offset")
_require_abi_layout(ShortBatchResultC.polarity_flipped.offset == 72, "ShortBatchResultC.polarity_flipped offset")
_require_abi_layout(ctypes.sizeof(ViterbiWavaParamsC) == 52 + _U64_PAD, "ViterbiWavaParamsC size")
_require_abi_layout(ctypes.sizeof(MlseParamsC) == 24, "MlseParamsC size")
_require_abi_layout(ctypes.sizeof(LdpcHfParamsC) == 16, "LdpcHfParamsC size")
_require_abi_layout(ctypes.sizeof(VaraHfParamsC) == 20, "VaraHfParamsC size")
_require_abi_layout(ctypes.sizeof(RoundC) == 28, "RoundC size")
_require_abi_layout(ctypes.sizeof(QrnParamsC) == 20, "QrnParamsC size")
_require_abi_layout(ctypes.sizeof(AdsbParamsC) == 20, "AdsbParamsC size")
_require_abi_layout(ctypes.sizeof(BleParamsC) == 24, "BleParamsC size")
_require_abi_layout(ctypes.sizeof(RfidParamsC) == 28, "RfidParamsC size")
_require_abi_layout(ctypes.sizeof(TpcParamsC) == 16, "TpcParamsC size")
_require_abi_layout(ctypes.sizeof(QrModel2ParamsC) == 24, "QrModel2ParamsC size")
_require_abi_layout(ctypes.sizeof(QrModel2GeometryC) == 40 + 4 * ctypes.sizeof(ctypes.c_size_t), "QrModel2GeometryC size")
if ctypes.sizeof(ctypes.c_void_p) == 8:
    _require_abi_layout(ctypes.sizeof(RoSpanC) == 16, "RoSpanC LP64 size")
    _require_abi_layout(ctypes.sizeof(RwSpanC) == 16, "RwSpanC LP64 size")
    _require_abi_layout(ctypes.sizeof(LlrSpanC) == 24, "LlrSpanC LP64 size")
    _require_abi_layout(ctypes.sizeof(RxC) == 56, "RxC LP64 size")
    _require_abi_layout(ctypes.sizeof(EvidenceC) == 24, "EvidenceC LP64 size")
    _require_abi_layout(ctypes.sizeof(OsdParamsC) == 40, "OsdParamsC LP64 size")
    _require_abi_layout(ctypes.sizeof(PlanSpecC) == 24, "PlanSpecC LP64 size")
    _require_abi_layout(ctypes.sizeof(GeometryC) == 64, "GeometryC LP64 size")
elif ctypes.sizeof(ctypes.c_void_p) == 4:
    _require_abi_layout(ctypes.sizeof(RoSpanC) == 8, "RoSpanC ILP32 size")
    _require_abi_layout(ctypes.sizeof(RwSpanC) == 8, "RwSpanC ILP32 size")
    _require_abi_layout(ctypes.sizeof(LlrSpanC) == 12, "LlrSpanC ILP32 size")
    _require_abi_layout(ctypes.sizeof(RxC) == 28, "RxC ILP32 size")
    _require_abi_layout(ctypes.sizeof(EvidenceC) == 20 + _U64_PAD, "EvidenceC ILP32 size")
    _require_abi_layout(ctypes.sizeof(OsdParamsC) == 28, "OsdParamsC ILP32 size")
    _require_abi_layout(ctypes.sizeof(PlanSpecC) == 16, "PlanSpecC ILP32 size")
    _require_abi_layout(ctypes.sizeof(GeometryC) == 40, "GeometryC ILP32 size")


def _find_library(*, soft_decision: bool = False) -> pathlib.Path:
    env_key = "BOBCAT_SD_LIB_PATH" if soft_decision else "BOBCAT_LIB_PATH"
    env_p = os.environ.get(env_key)
    if env_p:
        p = pathlib.Path(env_p)
        if p.is_file():
            return p.resolve()
    pkg_dir = pathlib.Path(__file__).resolve().parent
    stem = "_libbobcat_soft_decision" if soft_decision else "_libbobcat"
    if sys.platform == "darwin":
        ext_sfx = ".dylib"
    elif os.name == "nt":
        ext_sfx = ".dll"
    else:
        ext_sfx = ".so"
    names = [
        f"{stem}{ext_sfx}",
        *[
            x.name
            for x in sorted(pkg_dir.glob(f"{stem}*{ext_sfx}"))
            if not x.name.startswith("_libbobcat_ext")
            and (soft_decision or not x.name.startswith("_libbobcat_soft_decision"))
        ],
    ]
    for name in names:
        cand = pkg_dir / name
        if cand.is_file():
            return cand.resolve()
    raise RuntimeError(
        f"bobcat native shared library ({stem}{ext_sfx}) not found; run `python3 setup.py build_ext --inplace`"
    )


class DecodeOptsC(ctypes.Structure):
    _fields_ = [
        ("effort", ctypes.c_int32),
        ("flags", ctypes.c_uint32),
        ("max_verify_calls", ctypes.c_uint32),
        ("isa", ctypes.c_int32),
        ("verify_cb", ctypes.c_void_p),
        ("verify_ctx", ctypes.c_void_p),
        ("known_mask", ctypes.POINTER(ctypes.c_uint8)),
        ("known_bits", ctypes.POINTER(ctypes.c_uint8)),
    ]


class FecDiagC(ctypes.Structure):
    _fields_ = [
        ("verify_calls", ctypes.c_uint32),
        ("subblocks", ctypes.c_uint32),
        ("subblocks_verified", ctypes.c_uint32),
        ("effort_used", ctypes.c_int32),
        ("isa_used", ctypes.c_int32),
        ("flags_out", ctypes.c_uint32),
    ]


_require_abi_layout(
    ctypes.sizeof(DecodeOptsC) == 16 + 4 * ctypes.sizeof(ctypes.c_void_p),
    "DecodeOptsC size",
)
_require_abi_layout(ctypes.sizeof(FecDiagC) == 24, "FecDiagC size")

FEC_LIB_PATH = _find_library(soft_decision=False)
fec_lib = ctypes.CDLL(str(FEC_LIB_PATH))

_c_status = ctypes.c_int32
_c_isa = ctypes.c_int32
_c_effort = ctypes.c_int32
_p_u8 = ctypes.POINTER(ctypes.c_uint8)
_p_i8 = ctypes.POINTER(ctypes.c_int8)
_p_i16 = ctypes.POINTER(ctypes.c_int16)

from bobcat_ctypes import FecPlanInfo

_require_abi_layout(ctypes.sizeof(FecPlanInfo) == 40, "FecPlanInfo size")
_require_abi_layout(FecPlanInfo.wire_id.offset == 16, "FecPlanInfo.wire_id offset")
_require_abi_layout(FecPlanInfo.scratch_bytes.offset == 28, "FecPlanInfo.scratch_bytes offset")

# All 26 BOBCAT_2.0 Bit-FEC & Layer-2 C99 exports in exact include/bobcat/bobcat.h order:
FEC_SYMBOL_SPECS = [
    ("bobcat_abi_version", [], ctypes.c_uint32),
    ("bobcat_version_string", [], ctypes.c_char_p),
    ("bobcat_detected_isa", [], _c_isa),
    ("bobcat_isa_name", [_c_isa], ctypes.c_char_p),
    ("bobcat_status_string", [_c_status], ctypes.c_char_p),
    ("bobcat_workspace_alignment", [], ctypes.c_size_t),
    ("bobcat_params_valid", [ctypes.c_uint32, ctypes.c_uint32], ctypes.c_bool),
    ("bobcat_wire_fingerprint", [ctypes.c_uint32, ctypes.c_uint32], ctypes.c_uint64),
    ("bobcat_plan_bytes", [ctypes.c_uint32, ctypes.c_uint32], ctypes.c_size_t),
    ("bobcat_fec_plan_init", [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_size_t], _c_status),
    ("bobcat_plan_info", [ctypes.c_void_p, ctypes.POINTER(FecPlanInfo)], _c_status),
    ("bobcat_encode_with_plan", [ctypes.c_void_p, _p_u8, _p_u8], _c_status),
    ("bobcat_decode_soft_with_plan", [ctypes.c_void_p, _p_i8, ctypes.POINTER(DecodeOptsC),
                                      ctypes.c_void_p, ctypes.c_size_t, _p_u8, ctypes.POINTER(FecDiagC)], _c_status),
    ("bobcat_decode_soft_q8_with_plan", [ctypes.c_void_p, _p_i16, ctypes.POINTER(DecodeOptsC),
                                         ctypes.c_void_p, ctypes.c_size_t, _p_u8, ctypes.POINTER(FecDiagC)], _c_status),
    ("bobcat_scratch_bytes", [ctypes.c_uint32, ctypes.c_uint32, _c_effort, ctypes.c_uint32], ctypes.c_size_t),
    ("bobcat_encode", [ctypes.c_uint32, ctypes.c_uint32, _p_u8, _p_u8], _c_status),
    (
        "bobcat_decode_soft",
        [
            ctypes.c_uint32,
            ctypes.c_uint32,
            _p_i8,
            ctypes.POINTER(DecodeOptsC),
            ctypes.c_void_p,
            ctypes.c_size_t,
            _p_u8,
            ctypes.POINTER(FecDiagC),
        ],
        _c_status,
    ),
    ("bobcat_decode_soft_q8", [ctypes.c_uint32, ctypes.c_uint32, _p_i16, ctypes.POINTER(DecodeOptsC),
                               ctypes.c_void_p, ctypes.c_size_t, _p_u8, ctypes.POINTER(FecDiagC)], _c_status),
    (
        "bobcat_decode_hard",
        [
            ctypes.c_uint32,
            ctypes.c_uint32,
            _p_u8,
            ctypes.POINTER(DecodeOptsC),
            ctypes.c_void_p,
            ctypes.c_size_t,
            _p_u8,
            ctypes.POINTER(FecDiagC),
        ],
        _c_status,
    ),
    ("bobcat_boxplus_q4_i8", [ctypes.c_int8, ctypes.c_int8], ctypes.c_int8),
    ("bobcat_boxplus_q4_array", [_p_i8, _p_i8, ctypes.c_size_t, _p_i8], _c_status),
    ("bobcat_combine_xor_q4", [ctypes.c_uint32, _p_i8, _p_i8, _p_u8, _p_i8], _c_status),
    ("bobcat_glare_filter_q4", [_p_i16, _p_u8, ctypes.c_size_t, _p_i8], _c_status),
    ("bobcat_glare_filter_quads224_q4", [_p_i16, _p_u8, ctypes.c_uint32, _p_i8], _c_status),
    (
        "bobcat_sip40_seal",
        [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, _p_u8, _p_u8, _p_u8, _p_u8],
        _c_status,
    ),
    (
        "bobcat_sip40_open",
        [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, _p_u8, _p_u8, _p_u8, _p_u8],
        _c_status,
    ),
]

_require_abi_layout(len(FEC_SYMBOL_SPECS) == 26, "FEC_SYMBOL_SPECS count != 26")

_fec_fn_addrs = []
for _sym_name, _argtypes, _restype in FEC_SYMBOL_SPECS:
    _fn = getattr(fec_lib, _sym_name)
    _fn.argtypes = _argtypes
    _fn.restype = _restype
    _fec_fn_addrs.append(ctypes.cast(_fn, ctypes.c_void_p).value)

if int(fec_lib.bobcat_abi_version()) != BOBCAT_ABI_VERSION:
    raise RuntimeError(
        f"BOBCAT_2.0 ABI mismatch: expected 0x{BOBCAT_ABI_VERSION:08x}, got 0x{int(fec_lib.bobcat_abi_version()):08x}"
    )

if int(fec_lib.bobcat_workspace_alignment()) != BOBCAT_WORKSPACE_ALIGN:
    raise RuntimeError("Unexpected bobcat_workspace_alignment()")

_ext._bind_fec_fn_table(tuple(_fec_fn_addrs), BobcatBudgetExhaustedError)

LIB_PATH = _find_library(soft_decision=True)
lib = ctypes.CDLL(str(LIB_PATH))
SD_LIB_PATH = LIB_PATH
sd_lib = lib

_p_ctx = ctypes.POINTER(ContextC)
_p_cm = ctypes.POINTER(ChannelModelC)
_p_pol = ctypes.POINTER(VerifyPolicyC)
_p_rx = ctypes.POINTER(RxC)
_p_hres = ctypes.POINTER(HardResultC)
_p_sres = ctypes.POINTER(SoftResultC)
_p_sz = ctypes.POINTER(ctypes.c_size_t)
_p_vara_state = ctypes.c_void_p
_p_plan = ctypes.c_void_p

# All 67 BOBCAT_SOFT_DECISION_1.0 C99 exports in exact include/bobcat/soft_decision.h order:
SD_SYMBOL_SPECS = [
    ("bobcat_sd_version_string", [], ctypes.c_char_p),
    ("bobcat_sd_abi_version", [], ctypes.c_uint32),
    ("bobcat_sd_status_string", [_c_status], ctypes.c_char_p),
    ("bobcat_sd_isa_name", [_c_isa], ctypes.c_char_p),
    ("bobcat_sd_detected_isa", [], _c_isa),
    ("bobcat_context_init_abi", [_p_ctx, _c_isa, ctypes.c_uint32, ctypes.c_uint32], _c_status),
    ("bobcat_sd_workspace_alignment", [], ctypes.c_size_t),
    ("bobcat_workspace_soft_diag", [RoSpanC, _p_sres], _c_status),
    ("bobcat_workspace_hard_diag", [RoSpanC, _p_hres, ctypes.c_size_t, _p_sz], _c_status),
    ("bobcat_plan_storage_bytes", [ctypes.POINTER(PlanSpecC), _p_sz], _c_status),
    ("bobcat_plan_init", [_p_ctx, ctypes.POINTER(PlanSpecC), RwSpanC, ctypes.POINTER(_p_plan)], _c_status),
    ("bobcat_plan_geometry", [_p_plan, ctypes.POINTER(GeometryC)], _c_status),
    ("bobcat_plan_encode", [_p_plan, RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_plan_decode", [_p_plan, RoSpanC, RoSpanC, RwSpanC, RwSpanC, _p_hres, ctypes.c_size_t], _c_status),
    ("bobcat_plan_decode_soft", [_p_plan, _p_rx, RoSpanC, RwSpanC, RwSpanC, _p_sres, ctypes.c_size_t], _c_status),
    ("bobcat_verify_policy_init", [_p_pol], _c_status),
    ("bobcat_quantize", [_p_ctx, _p_cm, RoSpanC, ctypes.c_uint32, RwSpanC], _c_status),
    (
        "bobcat_llr_accumulate",
        [
            _p_ctx,
            ctypes.POINTER(ctypes.c_int16),
            ctypes.POINTER(ctypes.c_int8),
            ctypes.POINTER(ctypes.c_uint8),
            ctypes.c_size_t,
            ctypes.c_uint16,
        ],
        _c_status,
    ),
    (
        "bobcat_llr_finalize_i8",
        [_p_ctx, ctypes.POINTER(ctypes.c_int16), ctypes.POINTER(ctypes.c_int8), ctypes.c_size_t],
        _c_status,
    ),
    ("bobcat_verify_workspace_bytes", [ctypes.c_size_t, _p_sz], _c_status),
    (
        "bobcat_verify",
        [
            _p_ctx,
            _p_pol,
            ctypes.POINTER(EvidenceC),
            ctypes.POINTER(CandidateC),
            ctypes.c_size_t,
            RwSpanC,
            ctypes.POINTER(VerifyResultC),
        ],
        _c_status,
    ),
    ("bobcat_rs1b_workspace_bytes", [ctypes.POINTER(Rs1bParamsC), ctypes.c_size_t, _p_sz], _c_status),
    ("bobcat_rs1b_encode", [_p_ctx, ctypes.POINTER(Rs1bParamsC), ctypes.c_size_t, RoSpanC, RwSpanC, RwSpanC], _c_status),
    (
        "bobcat_rs1b_decode",
        [_p_ctx, ctypes.POINTER(Rs1bParamsC), ctypes.c_size_t, RoSpanC, RoSpanC, RwSpanC, RwSpanC, _p_hres, ctypes.c_size_t],
        _c_status,
    ),
    (
        "bobcat_rs1b_decode_soft",
        [_p_ctx, ctypes.POINTER(Rs1bParamsC), _p_rx, ctypes.c_size_t, RoSpanC, RwSpanC, RwSpanC, _p_sres, ctypes.c_size_t],
        _c_status,
    ),
    ("bobcat_golay_short_workspace_bytes", [ctypes.POINTER(GolayShortParamsC), _p_sz], _c_status),
    ("bobcat_golay_short_encode", [_p_ctx, ctypes.POINTER(GolayShortParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_golay_short_decode", [_p_ctx, ctypes.POINTER(GolayShortParamsC), RoSpanC, RwSpanC, RwSpanC, _p_hres], _c_status),
    ("bobcat_golay_short_decode_soft", [_p_ctx, ctypes.POINTER(GolayShortParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    (
        "bobcat_short_decode_batch",
        [
            _p_ctx,
            ctypes.POINTER(GolayShortParamsC),
            _p_rx,
            ctypes.c_size_t,
            RwSpanC,
            RwSpanC,
            ctypes.POINTER(ShortBatchResultC),
            ctypes.POINTER(ShortLookC),
            ctypes.c_size_t,
        ],
        _c_status,
    ),
    ("bobcat_viterbi_wava_workspace_bytes", [ctypes.POINTER(ViterbiWavaParamsC), _p_sz], _c_status),
    ("bobcat_viterbi_wava_encode", [_p_ctx, ctypes.POINTER(ViterbiWavaParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_viterbi_wava_decode", [_p_ctx, ctypes.POINTER(ViterbiWavaParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_mlse_workspace_bytes", [ctypes.POINTER(MlseParamsC), _p_sz], _c_status),
    ("bobcat_mlse_decode", [_p_ctx, ctypes.POINTER(MlseParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_osd_workspace_bytes", [ctypes.POINTER(OsdParamsC), _p_sz], _c_status),
    ("bobcat_osd_encode", [_p_ctx, ctypes.POINTER(OsdParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_osd_decode", [_p_ctx, ctypes.POINTER(OsdParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_ldpc_hf_workspace_bytes", [ctypes.POINTER(LdpcHfParamsC), _p_sz], _c_status),
    ("bobcat_ldpc_hf_encode", [_p_ctx, ctypes.POINTER(LdpcHfParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_ldpc_hf_decode", [_p_ctx, ctypes.POINTER(LdpcHfParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_vara_hf_workspace_bytes", [ctypes.POINTER(VaraHfParamsC), _p_sz], _c_status),
    ("bobcat_vara_hf_state_bytes", [ctypes.POINTER(VaraHfParamsC), _p_sz], _c_status),
    ("bobcat_vara_hf_init", [_p_ctx, ctypes.POINTER(VaraHfParamsC), _p_pol, RwSpanC, ctypes.POINTER(_p_vara_state)], _c_status),
    ("bobcat_vara_hf_qrn", [_p_ctx, ctypes.POINTER(QrnParamsC), RoSpanC, RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_vara_hf_control_encode", [_p_ctx, ctypes.POINTER(VaraHfParamsC), ctypes.POINTER(RoundC), RwSpanC, RwSpanC], _c_status),
    ("bobcat_vara_hf_control_decode", [_p_ctx, ctypes.POINTER(VaraHfParamsC), _p_rx, RwSpanC, ctypes.POINTER(RoundC), _p_sres], _c_status),
    ("bobcat_vara_hf_encode", [_p_ctx, ctypes.POINTER(VaraHfParamsC), ctypes.POINTER(RoundC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_vara_hf_combine", [_p_ctx, _p_vara_state, ctypes.POINTER(RoundC), _p_rx, RwSpanC], _c_status),
    ("bobcat_vara_hf_decode", [_p_ctx, _p_vara_state, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_vara_hf_ack", [_p_ctx, _p_vara_state, RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_adsb_workspace_bytes", [ctypes.POINTER(AdsbParamsC), _p_sz], _c_status),
    ("bobcat_adsb_encode", [_p_ctx, ctypes.POINTER(AdsbParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_adsb_decode", [_p_ctx, ctypes.POINTER(AdsbParamsC), _p_rx, RoSpanC, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_ble_workspace_bytes", [ctypes.POINTER(BleParamsC), _p_sz], _c_status),
    ("bobcat_ble_encode", [_p_ctx, ctypes.POINTER(BleParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_ble_decode", [_p_ctx, ctypes.POINTER(BleParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_rfid_workspace_bytes", [ctypes.POINTER(RfidParamsC), _p_sz], _c_status),
    ("bobcat_rfid_encode", [_p_ctx, ctypes.POINTER(RfidParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_rfid_decode", [_p_ctx, ctypes.POINTER(RfidParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_tpc_workspace_bytes", [ctypes.POINTER(TpcParamsC), _p_sz], _c_status),
    ("bobcat_tpc_encode", [_p_ctx, ctypes.POINTER(TpcParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_tpc_decode", [_p_ctx, ctypes.POINTER(TpcParamsC), RoSpanC, RwSpanC, RwSpanC, _p_hres], _c_status),
    ("bobcat_tpc_decode_soft", [_p_ctx, ctypes.POINTER(TpcParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
    ("bobcat_qr_model2_geometry", [ctypes.POINTER(QrModel2ParamsC), ctypes.POINTER(QrModel2GeometryC)], _c_status),
    ("bobcat_qr_model2_encode", [_p_ctx, ctypes.POINTER(QrModel2ParamsC), RoSpanC, RwSpanC, RwSpanC], _c_status),
    ("bobcat_qr_model2_decode_soft", [_p_ctx, ctypes.POINTER(QrModel2ParamsC), _p_rx, RwSpanC, RwSpanC, _p_sres], _c_status),
]

SYMBOL_SPECS = SD_SYMBOL_SPECS
_require_abi_layout(len(SD_SYMBOL_SPECS) == 67, "SD_SYMBOL_SPECS count != 67")

_fn_addrs = []
for _sym_name, _argtypes, _restype in SD_SYMBOL_SPECS:
    _fn = getattr(sd_lib, _sym_name)
    _fn.argtypes = _argtypes
    _fn.restype = _restype
    _fn_addrs.append(ctypes.cast(_fn, ctypes.c_void_p).value)

if int(sd_lib.bobcat_sd_abi_version()) != BOBCAT_SD_ABI_VERSION:
    raise RuntimeError(
        f"BOBCAT_SOFT_DECISION_1.0 ABI mismatch: expected 0x{BOBCAT_SD_ABI_VERSION:08x}, got 0x{int(sd_lib.bobcat_sd_abi_version()):08x}"
    )

if int(sd_lib.bobcat_sd_workspace_alignment()) != BOBCAT_WORKSPACE_ALIGN:
    raise RuntimeError("Unexpected bobcat_sd_workspace_alignment()")

_ext._bind_fn_table(
    tuple(_fn_addrs),
    (
        BobcatError,
        BobcatRejectedError,
        BobcatUncorrectableError,
        BobcatInvalidArgError,
        BobcatUnsupportedError,
        BobcatStateError,
    ),
)


def version_string() -> str:
    raw = fec_lib.bobcat_version_string()
    return raw.decode("utf-8", errors="replace") if raw else ""


def abi_version() -> int:
    return int(fec_lib.bobcat_abi_version())


def status_string(status: int) -> str:
    raw = fec_lib.bobcat_status_string(int(status))
    return raw.decode("utf-8", errors="replace") if raw else f"BOBCAT_STATUS_{status}"


def isa_name(isa: int) -> str:
    raw = fec_lib.bobcat_isa_name(int(isa))
    return raw.decode("utf-8", errors="replace") if raw else f"ISA_{isa}"


def detected_isa() -> Isa:
    return Isa(int(fec_lib.bobcat_detected_isa()))


def workspace_alignment() -> int:
    return int(fec_lib.bobcat_workspace_alignment())


def sd_version_string() -> str:
    raw = sd_lib.bobcat_sd_version_string()
    return raw.decode("utf-8", errors="replace") if raw else ""


def sd_abi_version() -> int:
    return int(sd_lib.bobcat_sd_abi_version())


def sd_status_string(status: int) -> str:
    raw = sd_lib.bobcat_sd_status_string(int(status))
    return raw.decode("utf-8", errors="replace") if raw else f"BOBCAT_STATUS_{status}"


def sd_isa_name(isa: int) -> str:
    raw = sd_lib.bobcat_sd_isa_name(int(isa))
    return raw.decode("utf-8", errors="replace") if raw else f"ISA_{isa}"


def sd_detected_isa() -> Isa:
    return Isa(int(sd_lib.bobcat_sd_detected_isa()))


def sd_workspace_alignment() -> int:
    return int(sd_lib.bobcat_sd_workspace_alignment())
