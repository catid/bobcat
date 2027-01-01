"""Standalone Bit-FEC plans. Uses only ctypes and libbobcat."""
import ctypes as C
from ctypes.util import find_library
import os
import sys

P, U, S = C.c_void_p, C.c_uint32, C.c_size_t
_suffix = ".dll" if os.name == "nt" else ".dylib" if sys.platform == "darwin" else ".so"
_bundled = os.path.join(os.path.dirname(__file__), "bobcat", "_libbobcat" + _suffix)
_path = os.getenv("BOBCAT_LIB_PATH") or (_bundled if os.path.isfile(_bundled) else find_library("bobcat"))
if not _path:
    _path = "bobcat.dll" if os.name == "nt" else "libbobcat.dylib" if sys.platform == "darwin" else "libbobcat.so"
_lib = C.CDLL(_path)


def _fn(name, result, *args):
    f = getattr(_lib, "bobcat_" + name)
    f.argtypes, f.restype = args, result
    return f


class _Options(C.Structure):
    _fields_ = [(n, U) for n in ("effort", "flags", "calls", "isa")] + [
        (n, P) for n in ("verify", "context", "mask", "bits")]


if _fn("abi_version", U)() != 0x10000 or _fn("workspace_alignment", S)() != 64:
    raise ImportError("incompatible Bobcat ABI")

_fingerprint = _fn("wire_fingerprint", C.c_uint64, U, U)
_size = _fn("plan_bytes", S, U, U)
_init = _fn("fec_plan_init", C.c_int, U, U, P, S)
_encode = _fn("encode_with_plan", C.c_int, P, P, P)
_scratch = _fn("scratch_bytes", S, U, U, U, U)
_decode = _fn("decode_soft_with_plan", C.c_int, P, P, P, P, S, P, P)
_message = _fn("status_string", C.c_char_p, C.c_int)


def _check(status):
    if status:
        raise ValueError(_message(status).decode())


def _aligned(size):
    if not size:
        raise ValueError("unavailable configuration")
    buf = C.create_string_buffer(size + 63)
    return (C.c_ubyte * size).from_buffer(buf, -C.addressof(buf) & 63)


def wire_fingerprint(n, k):
    """Return the wire identifier or zero for an unavailable code."""
    if type(n) is not int or type(k) is not int or not 1 <= k <= n <= 65536:
        raise ValueError("invalid dimensions")
    return _fingerprint(n, k)


class FecPlan:
    """Packed LSB-first input. Decode estimates require separate application verification."""

    def __init__(self, n, k):
        self.fingerprint = wire_fingerprint(n, k)
        self._plan = _aligned(_size(n, k))
        _check(_init(n, k, self._plan, len(self._plan)))
        self._n, self._k = n, k

    def encode(self, message):
        data = memoryview(message).cast("B")
        if len(data) != (self._k + 7) // 8:
            raise ValueError("expected one packed message")
        out = C.create_string_buffer((self._n + 7) // 8)
        _check(_encode(self._plan, bytes(data), out))
        return out.raw

    def decode_unverified(self, llr):
        """Accept one signed Q4 byte per bit. Positive favors zero."""
        data = memoryview(llr).cast("B")
        if len(data) != self._n:
            raise ValueError("expected one LLR per coded bit")
        opts = _Options(3, 2, 64, 0)  # DEEP, ALLOW_UNVERIFIED, AUTO
        scratch = _aligned(_scratch(self._n, self._k, opts.effort, opts.flags))
        out = C.create_string_buffer((self._k + 7) // 8)
        _check(_decode(self._plan, bytes(data), C.byref(opts), scratch, len(scratch), out, None))
        return out.raw
