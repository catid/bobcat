"""Standalone Bit-FEC plans. Uses only ctypes and libbobcat."""
import ctypes as C
from ctypes.util import find_library
from functools import lru_cache
import os
import sys

P, U, S = C.c_void_p, C.c_uint32, C.c_size_t


class _Options(C.Structure):
    _fields_ = [(n, U) for n in ("effort", "flags", "calls", "isa")] + [
        (n, P) for n in ("verify", "context", "mask", "bits")]


class FecPlanInfo(C.Structure):
    """Snapshot of one initialized plan, including its scratch requirements."""

    _fields_ = [("wire_fingerprint_u64", C.c_uint64)] + [
        (name, U) for name in (
            "n_bits", "k_bits", "wire_id", "engine_id", "plan_bytes",
            "scratch_bytes", "scratch_bytes_low_ram", "scratch_bytes_greedy",
        )
    ]


class _Native:
    def __init__(self, lib):
        def fn(name, result, *args):
            # Subscription returns a fresh function object. Do not overwrite
            # the packaged ctypes signatures on the shared library handle.
            f = lib["bobcat_" + name]
            f.argtypes, f.restype = args, result
            return f

        if fn("abi_version", U)() != 0x20000 or fn("workspace_alignment", S)() != 64:
            raise ImportError("incompatible Bobcat ABI")
        self.fingerprint = fn("wire_fingerprint", C.c_uint64, U, U)
        self.size = fn("plan_bytes", S, U, U)
        self.init = fn("fec_plan_init", C.c_int, U, U, P, S)
        self.info = fn("plan_info", C.c_int, P, C.POINTER(FecPlanInfo))
        self.encode = fn("encode_with_plan", C.c_int, P, P, P)
        self.scratch = fn("scratch_bytes", S, U, U, U, U)
        self.decode = fn("decode_soft_with_plan", C.c_int, P, P, P, P, S, P, P)
        self.decode_q8 = fn("decode_soft_q8_with_plan", C.c_int, P, P, P, P, S, P, P)
        self.message = fn("status_string", C.c_char_p, C.c_int)

    def check(self, status):
        if status:
            raise ValueError(self.message(status).decode())

    def wire_fingerprint(self, n, k):
        if type(n) is not int or type(k) is not int or not 1 <= k <= n <= 65536:
            raise ValueError("invalid dimensions")
        return self.fingerprint(n, k)


@lru_cache(maxsize=1)
def _standalone():
    suffix = ".dll" if os.name == "nt" else ".dylib" if sys.platform == "darwin" else ".so"
    bundled = os.path.join(os.path.dirname(__file__), "bobcat", "_libbobcat" + suffix)
    path = os.getenv("BOBCAT_LIB_PATH") or (bundled if os.path.isfile(bundled) else find_library("bobcat"))
    if not path:
        path = "bobcat.dll" if os.name == "nt" else "libbobcat" + suffix
    return _Native(C.CDLL(os.path.abspath(path) if os.path.isfile(path) else path))


def _aligned(size):
    if not size:
        raise ValueError("unavailable configuration")
    buf = C.create_string_buffer(size + 63)
    return (C.c_ubyte * size).from_buffer(buf, -C.addressof(buf) & 63)


def wire_fingerprint(n, k):
    """Return the wire identifier or zero for an unavailable code."""
    return _standalone().wire_fingerprint(n, k)


class FecPlan:
    """Packed LSB-first input. Decode estimates require separate application verification."""

    def __init__(self, n, k):
        self._initialize(n, k, _standalone())

    def _initialize(self, n, k, native):
        self._native = native
        self.fingerprint = native.wire_fingerprint(n, k)
        self._plan = _aligned(native.size(n, k))
        native.check(native.init(n, k, self._plan, len(self._plan)))
        self._n, self._k = n, k

    def _checked(self):
        # Snapshot all references before entering ctypes, which releases the
        # GIL. The native query requires the caller to know the capacity.
        native, plan, n, k = self._native, self._plan, self._n, self._k
        if not isinstance(plan, C.Array) or C.sizeof(plan) != native.size(n, k):
            raise ValueError("invalid plan capacity")
        info = FecPlanInfo()
        native.check(native.info(plan, C.byref(info)))
        if (info.n_bits, info.k_bits, info.plan_bytes) != (n, k, C.sizeof(plan)):
            raise ValueError("mismatched plan dimensions")
        return native, plan, info

    @property
    def info(self):
        """Return a copy of the native plan metadata."""
        return self._checked()[2]

    def encode(self, message):
        native, plan, info = self._checked()
        data = memoryview(message).cast("B")
        if len(data) != (info.k_bits + 7) // 8:
            raise ValueError("expected one packed message")
        out = C.create_string_buffer((info.n_bits + 7) // 8)
        native.check(native.encode(plan, bytes(data), out))
        return out.raw

    def decode_unverified(self, llr, *, low_ram=False):
        """Decode one signed Q4 byte per bit. Positive favors zero."""
        native, plan, info = self._checked()
        data = memoryview(llr)
        if data.itemsize != 1 or data.nbytes != info.n_bits or not data.c_contiguous:
            raise ValueError("expected one Q4 byte per coded bit")
        return self._estimate(native, plan, info, native.decode, data.tobytes(), low_ram)

    def decode_unverified_q8(self, llr, *, low_ram=False):
        """Return an unverified estimate from native signed int16 Q8 samples."""
        native, plan, info = self._checked()
        data = memoryview(llr)
        formats = ("h", "@h", "=h", "<h" if sys.byteorder == "little" else ">h")
        if (data.format not in formats or data.itemsize != 2 or
                data.nbytes != 2 * info.n_bits or not data.c_contiguous):
            raise ValueError("expected one native signed int16 Q8 sample per coded bit")
        samples = (C.c_int16 * info.n_bits).from_buffer_copy(data)
        return self._estimate(native, plan, info, native.decode_q8, samples, low_ram)

    @staticmethod
    def _estimate(native, plan, info, decode, samples, low_ram):
        opts = _Options(3, 2 | int(bool(low_ram)), 64, 0)  # DEEP, ALLOW_UNVERIFIED, AUTO
        scratch = _aligned(native.scratch(info.n_bits, info.k_bits, opts.effort, opts.flags))
        out = C.create_string_buffer((info.k_bits + 7) // 8)
        native.check(decode(plan, samples, C.byref(opts), scratch, len(scratch), out, None))
        return out.raw
