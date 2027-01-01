#!/usr/bin/env python3
"""Machine-checked BOBCAT_2.0 Repo Spec Anchor, KernelTable Liveness/Reachability,
Zero-Alloc/Zero-Float Wire Source Gate & Full-Matrix CSV Performance/Integrity Ratchet."""

from __future__ import annotations

import argparse
import csv
import decimal
import fractions
import functools
import hashlib
import io
import json
import math
import platform
import re
import shlex
import shutil
import tempfile
import struct
import subprocess
import sys
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Set, Tuple

EXPECTED_TIERS: Tuple[str, ...] = (
    "scalar",
    "ssse3",
    "avx2",
    "avx2_gfni",
    "avx512",
    "avx512_gfni",
    "neon_v80",
)

EXPECTED_TABLE_SYMBOLS: Dict[str, str] = {
    "scalar": "kTableScalar",
    "ssse3": "kTableSsse3",
    "avx2": "kTableAvx2",
    "avx2_gfni": "kTableAvx2Gfni",
    "avx512": "kTableAvx512",
    "avx512_gfni": "kTableAvx512Gfni",
    "neon_v80": "kTableNeonV80",
}

FORBIDDEN_SRC_ALLOC_RE = re.compile(
    r"\b(?:malloc|calloc|realloc|free|aligned_alloc|posix_memalign|memalign|valloc|pvalloc|"
    r"mmap|mmap64|munmap|mremap|brk|sbrk|VirtualAlloc|VirtualFree)\s*\("
    r"|\b(?:new|delete)\b"
    r"|\bstd::(?:vector|string|map|unordered_map|set|unique_ptr|shared_ptr)\b"
    r"|\b(?:throw|try|catch|dynamic_cast|typeid)\b"
    r"|#\s*include\s*[<\"](?:cmath|math\.h|vector|string|map|memory|stdexcept|exception)[>\"]"
    r"|\b(?:float|double)\b"
)

LATENCY_COLS: Tuple[str, ...] = (
    "cell", "pair", "impl", "sha", "host", "compiler", "selector", "active", "scope",
    "profile", "batch", "cache", "block", "position", "jobs", "ns", "cycles",
    "input_bits", "bytes_out", "p99_ns", "cpu", "migrations", "switches", "irq_ns",
    "temp_mc", "clock_khz", "input_hash", "output_hash", "trace_hash",
)

QUALITY_COLS: Tuple[str, ...] = (
    "cell", "pair", "impl", "sha", "split", "seed_hash", "snr_cdb", "shard",
    "frames", "correct", "rejected", "wrong", "acks", "false_acks",
    "tx_bits", "rounds", "input_hash", "decisions_hash",
)

ALARMS_COLS: Tuple[str, ...] = (
    "cell", "impl", "sha", "split", "law", "seed_hash", "shard",
    "attempts", "looks", "accepts", "ack_accepts", "unverified",
    "fa_bits", "calibration_id", "input_hash", "decisions_hash",
)

GOLDEN_COLS: Tuple[str, ...] = (
    "cell", "impl", "sha", "selector", "active", "binding", "fixture_set",
    "cases", "ok", "rejected", "errors", "mismatches", "stores_on_error",
    "allocations", "input_hash", "oracle_hash", "observed_hash",
)


DEAD_IF_ELIF_SENTINEL = "#__BOBCAT_INVALID_DEAD_IF_ELIF__"
UNCLOSED_DEAD_IF_SENTINEL = "#__BOBCAT_UNCLOSED_DEAD_IF__"
UNSUPPORTED_PP_COND_SENTINEL = "#__BOBCAT_UNSUPPORTED_PP_COND__"

ALLOWED_FIXED_PP_MACROS: Set[str] = {
    "BOBCAT_SVE2", "BOBCAT_THIN_SIMD", "__AARCH64EB__", "__wasm_relaxed_simd__",
    "__x86_64__",
    "_M_X64",
    "__aarch64__",
    "_M_ARM64",
    "__linux__",
    "__APPLE__",
    "_WIN32",
    "__STDC_HOSTED__",
    "__GNUC__",
    "__clang__",
    "_MSC_VER",
    "__cplusplus",
    "__SIZEOF_INT128__",
    "WIN32_LEAN_AND_MEAN",
    "NOMINMAX",
    "__BYTE_ORDER__",
    "__ORDER_LITTLE_ENDIAN__",
    "__GFNI__",
    "__SSE2__",
    "__AVX__",
    "HWCAP_ASIMD",
    "BOBCAT_STATIC",
    "BOBCAT_DLL",
    "BOBCAT_BUILDING",
    "BOBCAT_RS1B_HAS_TOWER16",
    "BOBCAT_LDPC_USE_ZMM_GAUSS",
    "BOBCAT_VARA_USE_GFNI",
    "BOBCAT_WL_USE_GFNI",
    "BOBCAT_GOLAY_AVX2_NS",
    "BOBCAT_GOLAY_AVX512_NS",
    "BOBCAT_GOLAY_KERN_NS",
    "BOBCAT_STANDALONE_ADAPTER",
    "BOBCAT_TPC_NEON_DETAIL_NS",
    "BOBCAT_FEC_TU_ISA",
    "BOBCAT_FEC_GCC_X86_RELEASE",
    "BOBCAT_WASM_ONLY", "NDEBUG", "BOBCAT_MAX_BLOCK", "SCALAR", "WIDE", "__SSE4_1__",
    "BOBCAT_HAS_FEC_SCALAR",
    "__wasm__",
    "__wasm_simd128__",
    "__AVX2__",
    "__SSSE3__",
    "__AVX512F__",
    "__AVX512BW__",
    "__AVX512VL__",
    "__ARM_NEON",
    "O14J3_ISA_MODE",
    "O14J3_STANDALONE_KERNEL_ONLY",
    "O14_FORCE_SCALAR",
    "PURRFEC_O14_FORCE_SCALAR",
    "O14_SCALAR",
    "O14A_SCALAR",
    "O14A_FORCE_SCALAR",
    "O14D_FORCE_SCALAR",
    "O14J3_FORCE_SCALAR",
    "O14J3_FORCE_SSSE3",
    "O14J3_FORCE_AVX2",
    "O14J3_FORCE_AVX512",
}


def _is_allowed_pp_macro(name: str) -> bool:
    if name in ALLOWED_FIXED_PP_MACROS:
        return True
    if re.fullmatch(r"BOBCAT_HAS_[A-Z0-9_]+", name):
        return True
    if re.fullmatch(r"BOBCAT(?:_[A-Z0-9_]+)?_H(?:PP)?", name):
        return True
    return False


def _tokenize_pp_expr(expr: str) -> Optional[List[Tuple[str, Any]]]:
    tokens: List[Tuple[str, Any]] = []
    i = 0
    n = len(expr)
    two_char_ops = ("&&", "||", "==", "!=", "<=", ">=", "<<", ">>")
    one_char_ops = set("()!~+-*/%<>|&^?:")
    while i < n:
        if expr[i].isspace():
            i += 1
            continue
        matched_two = False
        for op2 in two_char_ops:
            if expr.startswith(op2, i):
                tokens.append(("OP", op2))
                i += 2
                matched_two = True
                break
        if matched_two:
            continue
        if expr[i] in one_char_ops:
            tokens.append(("OP", expr[i]))
            i += 1
            continue
        m_num = re.match(r"(?:0[xX][0-9A-Fa-f]+|\d+)[uUlL]*", expr[i:])
        if m_num:
            raw_num = m_num.group(0)
            end_num = i + len(raw_num)
            if end_num < n and (expr[end_num].isalnum() or expr[end_num] == "_"):
                return None
            val = int(raw_num.rstrip("uUlL"), 0)
            tokens.append(("INT", val))
            i = end_num
            continue
        m_id = re.match(r"[A-Za-z_][A-Za-z0-9_]*", expr[i:])
        if m_id:
            ident = m_id.group(0)
            i += len(ident)
            if ident == "true":
                tokens.append(("INT", 1))
            elif ident == "false":
                tokens.append(("INT", 0))
            elif ident == "__has_include":
                while i < n and expr[i].isspace():
                    i += 1
                if i >= n or expr[i] != "(":
                    return None
                i += 1
                while i < n and expr[i].isspace():
                    i += 1
                m_hi = re.match(r'(?:<[^>\n]+>|"[^"\n]+")', expr[i:])
                if not m_hi:
                    return None
                hi_arg = m_hi.group(0)
                i += len(hi_arg)
                while i < n and expr[i].isspace():
                    i += 1
                if i >= n or expr[i] != ")":
                    return None
                i += 1
                tokens.append(("DEFINED", f"__has_include:{hi_arg}"))
            elif ident == "defined":
                while i < n and expr[i].isspace():
                    i += 1
                if i < n and expr[i] == "(":
                    i += 1
                    while i < n and expr[i].isspace():
                        i += 1
                    m_arg = re.match(r"[A-Za-z_][A-Za-z0-9_]*", expr[i:])
                    if not m_arg:
                        return None
                    arg_name = m_arg.group(0)
                    i += len(arg_name)
                    while i < n and expr[i].isspace():
                        i += 1
                    if i >= n or expr[i] != ")":
                        return None
                    i += 1
                else:
                    m_arg = re.match(r"[A-Za-z_][A-Za-z0-9_]*", expr[i:])
                    if not m_arg:
                        return None
                    arg_name = m_arg.group(0)
                    i += len(arg_name)
                if not _is_allowed_pp_macro(arg_name):
                    return None
                tokens.append(("DEFINED", arg_name))
            else:
                if i < n and expr[i] == "(":
                    return None
                if not _is_allowed_pp_macro(ident):
                    return None
                tokens.append(("IDENT", ident))
            continue
        return None
    return tokens if tokens else None


def _eval_pp_tokens(tokens: List[Tuple[str, Any]], env: Dict[str, Optional[int]]) -> Optional[int]:
    pos = 0
    n = len(tokens)

    def peek() -> Optional[Tuple[str, Any]]:
        return tokens[pos] if pos < n else None

    def parse_ternary() -> int:
        nonlocal pos
        cond = parse_lor()
        if peek() == ("OP", "?"):
            pos += 1
            t_val = parse_ternary()
            if peek() != ("OP", ":"):
                raise ValueError("missing ':' in ternary")
            pos += 1
            f_val = parse_ternary()
            return t_val if cond != 0 else f_val
        return cond

    def parse_lor() -> int:
        nonlocal pos
        v = parse_land()
        while peek() == ("OP", "||"):
            pos += 1
            rhs = parse_land()
            v = 1 if (v != 0 or rhs != 0) else 0
        return v

    def parse_land() -> int:
        nonlocal pos
        v = parse_bor()
        while peek() == ("OP", "&&"):
            pos += 1
            rhs = parse_bor()
            v = 1 if (v != 0 and rhs != 0) else 0
        return v

    def parse_bor() -> int:
        nonlocal pos
        v = parse_bxor()
        while peek() == ("OP", "|"):
            pos += 1
            v = v | parse_bxor()
        return v

    def parse_bxor() -> int:
        nonlocal pos
        v = parse_band()
        while peek() == ("OP", "^"):
            pos += 1
            v = v ^ parse_band()
        return v

    def parse_band() -> int:
        nonlocal pos
        v = parse_eq()
        while peek() == ("OP", "&"):
            pos += 1
            v = v & parse_eq()
        return v

    def parse_eq() -> int:
        nonlocal pos
        v = parse_rel()
        while peek() in (("OP", "=="), ("OP", "!=")):
            op = tokens[pos][1]
            pos += 1
            rhs = parse_rel()
            v = int(v == rhs) if op == "==" else int(v != rhs)
        return v

    def parse_rel() -> int:
        nonlocal pos
        v = parse_shift()
        while peek() in (("OP", "<"), ("OP", "<="), ("OP", ">"), ("OP", ">=")):
            op = tokens[pos][1]
            pos += 1
            rhs = parse_shift()
            if op == "<":
                v = int(v < rhs)
            elif op == "<=":
                v = int(v <= rhs)
            elif op == ">":
                v = int(v > rhs)
            else:
                v = int(v >= rhs)
        return v

    def parse_shift() -> int:
        nonlocal pos
        v = parse_add()
        while peek() in (("OP", "<<"), ("OP", ">>")):
            op = tokens[pos][1]
            pos += 1
            rhs = parse_add()
            if rhs < 0 or rhs > 63:
                raise ValueError("shift out of range")
            v = (v << rhs) if op == "<<" else (v >> rhs)
        return v

    def parse_add() -> int:
        nonlocal pos
        v = parse_mul()
        while peek() in (("OP", "+"), ("OP", "-")):
            op = tokens[pos][1]
            pos += 1
            rhs = parse_mul()
            v = (v + rhs) if op == "+" else (v - rhs)
        return v

    def parse_mul() -> int:
        nonlocal pos
        v = parse_unary()
        while peek() in (("OP", "*"), ("OP", "/"), ("OP", "%")):
            op = tokens[pos][1]
            pos += 1
            rhs = parse_unary()
            if op == "*":
                v = v * rhs
            else:
                if rhs == 0:
                    raise ValueError("div by zero")
                v = int(v / rhs) if op == "/" else (v - int(v / rhs) * rhs)
        return v

    def parse_unary() -> int:
        nonlocal pos
        tk = peek()
        if tk in (("OP", "+"), ("OP", "-"), ("OP", "!"), ("OP", "~")):
            op = tk[1]
            pos += 1
            u = parse_unary()
            if op == "+":
                return +u
            if op == "-":
                return -u
            if op == "!":
                return 1 if u == 0 else 0
            return ~u
        return parse_primary()

    def parse_primary() -> int:
        nonlocal pos
        tk = peek()
        if tk is None:
            raise ValueError("unexpected EOF")
        if tk == ("OP", "("):
            pos += 1
            v = parse_ternary()
            if peek() != ("OP", ")"):
                raise ValueError("unclosed '('")
            pos += 1
            return v
        if tk[0] == "INT":
            pos += 1
            return int(tk[1])
        if tk[0] == "DEFINED":
            pos += 1
            return 1 if env.get(str(tk[1])) is not None else 0
        if tk[0] == "IDENT":
            pos += 1
            mv = env.get(str(tk[1]))
            return 0 if mv is None else int(mv)
        raise ValueError(f"unexpected token {tk}")

    try:
        res = parse_ternary()
    except ValueError:
        return None
    if pos != n:
        return None
    return res


@functools.lru_cache(maxsize=1024)
def _classify_pp_conditional(directive: str, expr: str, is_cpp_tu: bool) -> str:
    """Classify `#if`/`#elif`/`#ifdef`/`#ifndef` into 'DEAD' | 'ALWAYS_LIVE' | 'MAYBE_LIVE' | 'UNSUPPORTED'."""
    s = expr.strip()
    if not s:
        return "UNSUPPORTED"
    if directive in ("ifdef", "ifndef"):
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", s) or not _is_allowed_pp_macro(s):
            return "UNSUPPORTED"
        if s == "BOBCAT_STANDALONE_ADAPTER":
            return "DEAD" if directive == "ifdef" else "ALWAYS_LIVE"
        if s == "O14J3_STANDALONE_KERNEL_ONLY":
            return "ALWAYS_LIVE" if directive == "ifdef" else "DEAD"
        if s == "__cplusplus" and is_cpp_tu:
            return "ALWAYS_LIVE" if directive == "ifdef" else "DEAD"
        return "MAYBE_LIVE"

    toks = _tokenize_pp_expr(s)
    if toks is None:
        return "UNSUPPORTED"
    free_vars = sorted({
        str(v) for kind, v in toks
        if kind in ("DEFINED", "IDENT") and v not in ("BOBCAT_STANDALONE_ADAPTER", "O14J3_STANDALONE_KERNEL_ONLY")
    })
    if is_cpp_tu and "__cplusplus" in free_vars:
        free_vars.remove("__cplusplus")
    if len(free_vars) > 10:
        return "UNSUPPORTED"

    domains: List[Tuple[Optional[int], ...]] = []
    for fv in free_vars:
        if fv == "__GNUC__":
            domains.append((None, 13, 14))
        elif fv == "__SIZEOF_INT128__":
            domains.append((None, 16))
        elif fv in ("__BYTE_ORDER__", "__ORDER_LITTLE_ENDIAN__"):
            domains.append((None, 1234))
        elif fv == "__cplusplus":
            domains.append((None, 202002))
        elif fv == "BOBCAT_MAX_BLOCK":
            domains.append((None, 224, 256, 640, 641, 2048, 65536))
        elif fv in ("BOBCAT_FEC_TU_ISA", "O14J3_ISA_MODE"):
            domains.append((None, 0, 1, 2, 3, 4, 5))
        else:
            domains.append((None, 1))

    seen_true = False
    seen_false = False

    def _rec(idx: int, cur_env: Dict[str, Optional[int]]) -> bool:
        nonlocal seen_true, seen_false
        if idx == len(free_vars):
            is_x86 = (cur_env.get("__x86_64__") is not None) or (cur_env.get("_M_X64") is not None)
            is_arm = (cur_env.get("__aarch64__") is not None) or (cur_env.get("_M_ARM64") is not None)
            if is_x86 and is_arm:
                return True
            os_cnt = sum(1 for k in ("__linux__", "__APPLE__", "_WIN32") if cur_env.get(k) is not None)
            if os_cnt > 1:
                return True
            val = _eval_pp_tokens(toks, cur_env)
            if val is None:
                return False
            if val != 0:
                seen_true = True
            else:
                seen_false = True
            return True
        fv = free_vars[idx]
        for dv in domains[idx]:
            cur_env[fv] = dv
            if not _rec(idx + 1, cur_env):
                return False
        return True

    init_env: Dict[str, Optional[int]] = {
        "BOBCAT_STANDALONE_ADAPTER": None,
        "O14J3_STANDALONE_KERNEL_ONLY": 1,
    }
    if is_cpp_tu:
        init_env["__cplusplus"] = 202002
    if not _rec(0, init_env):
        return "UNSUPPORTED"
    if not seen_true and not seen_false:
        return "UNSUPPORTED"
    if not seen_true:
        return "DEAD"
    if not seen_false:
        return "ALWAYS_LIVE"
    return "MAYBE_LIVE"


def _join_pp_backslash_continuations(no_comments_text: str) -> str:
    """Join physical backslash-continued `#...` directive lines while preserving total newline count."""
    raw_lines = no_comments_text.splitlines()
    out_lines: List[str] = []
    i = 0
    n = len(raw_lines)
    while i < n:
        ln = raw_lines[i]
        if ln.lstrip().startswith("#") and ln.endswith("\\"):
            acc = [ln[:-1]]
            pad_blank = 0
            i += 1
            while i < n:
                nxt = raw_lines[i]
                pad_blank += 1
                if nxt.endswith("\\"):
                    acc.append(nxt[:-1])
                    i += 1
                else:
                    acc.append(nxt)
                    i += 1
                    break
            out_lines.append(" ".join(acc))
            out_lines.extend([""] * pad_blank)
        else:
            out_lines.append(ln)
            i += 1
    return "\n".join(out_lines)


def _strip_dead_if0_blocks(cleaned: str, is_cpp_tu: bool = False) -> str:
    """Evaluate `#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif` stack; strip dead branches & fail closed on `#elif` after dead `#if` or unsupported conditionals."""
    joined = _join_pp_backslash_continuations(cleaned)
    lines_out: List[str] = []
    stack: List[List[bool]] = []
    pp_re = re.compile(r"^#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
    for ln in joined.splitlines():
        s = ln.strip()
        m_pp = pp_re.match(s)
        if not m_pp:
            if not stack or stack[-1][4]:
                lines_out.append(ln)
            else:
                lines_out.append("")
            continue
        kw, rest = m_pp.group(1), m_pp.group(2).strip()
        parent_active = True if not stack else stack[-1][4]
        if kw in ("if", "ifdef", "ifndef"):
            if not parent_active:
                stack.append([False, False, False, False, False])
                lines_out.append("")
            else:
                cls = _classify_pp_conditional(kw, rest, is_cpp_tu)
                if cls == "UNSUPPORTED":
                    stack.append([True, False, False, False, True])
                    lines_out.append(UNSUPPORTED_PP_COND_SENTINEL)
                elif cls == "DEAD":
                    stack.append([True, True, False, False, False])
                    lines_out.append("")
                elif cls == "ALWAYS_LIVE":
                    stack.append([True, False, True, False, True])
                    lines_out.append("")
                else:
                    stack.append([True, False, False, False, True])
                    lines_out.append(ln)
        elif kw == "elif":
            if not stack or stack[-1][3]:
                lines_out.append(UNSUPPORTED_PP_COND_SENTINEL)
                continue
            fr = stack[-1]
            if not fr[0]:
                lines_out.append("")
                continue
            if fr[1]:
                fr[4] = True
                lines_out.append(DEAD_IF_ELIF_SENTINEL)
                continue
            cls = _classify_pp_conditional("elif", rest, is_cpp_tu)
            if cls == "UNSUPPORTED":
                fr[4] = True
                lines_out.append(UNSUPPORTED_PP_COND_SENTINEL)
            elif fr[2] or cls == "DEAD":
                fr[4] = False
                lines_out.append("")
            elif cls == "ALWAYS_LIVE":
                fr[2] = True
                fr[4] = True
                lines_out.append(ln)
            else:
                fr[4] = True
                lines_out.append(ln)
        elif kw == "else":
            if not stack or stack[-1][3] or rest != "":
                lines_out.append(UNSUPPORTED_PP_COND_SENTINEL)
                continue
            fr = stack[-1]
            fr[3] = True
            if not fr[0]:
                fr[4] = False
                lines_out.append("")
            elif fr[2]:
                fr[4] = False
                lines_out.append("")
            elif fr[1]:
                fr[4] = True
                lines_out.append("")
            else:
                fr[4] = True
                lines_out.append(ln)
        elif kw == "endif":
            if not stack or rest != "":
                lines_out.append(UNSUPPORTED_PP_COND_SENTINEL)
                continue
            fr = stack.pop()
            if fr[0] and not fr[1] and not fr[2]:
                lines_out.append(ln)
            else:
                lines_out.append("")
    if stack:
        lines_out.append(UNCLOSED_DEAD_IF_SENTINEL)
    return "\n".join(lines_out)


def _match_cpp_raw_string_end(text: str, start: int) -> int:
    """If text[start:] begins a C++ raw string literal (optional u8/u/U/L prefix + R"delim(...)delim"),
    return the exclusive end index; otherwise return -1."""
    n = len(text)
    if start >= n:
        return -1
    if start > 0 and (text[start - 1].isalnum() or text[start - 1] == "_"):
        return -1
    j = start
    if text.startswith("u8R\"", j):
        j += 3
    elif text.startswith(("uR\"", "UR\"", "LR\"") , j):
        j += 2
    elif text.startswith("R\"", j):
        j += 1
    else:
        return -1
    # j points to opening '"'
    k = j + 1
    while k < n and text[k] != "(":
        ch = text[k]
        if ch in (")", "\\", " ", "\t", "\r", "\n", "\v", "\f") or (k - (j + 1)) > 16:
            return -1
        k += 1
    if k >= n or text[k] != "(":
        return -1
    delim = text[j + 1:k]
    close_seq = f"){delim}\""
    end_pos = text.find(close_seq, k + 1)
    if end_pos == -1:
        return n
    return end_pos + len(close_seq)


def _splice_c_physical_lines(text: str) -> str:
    """Resolve C/C++ backslash-newline physical line splicing outside raw string literals."""
    out: List[str] = []
    i = 0
    n = len(text)
    while i < n:
        raw_end = _match_cpp_raw_string_end(text, i)
        if raw_end != -1:
            out.append(text[i:raw_end])
            i = raw_end
            continue
        if text[i] == "\\":
            if i + 1 < n and text[i + 1] == "\n":
                i += 2
                continue
            if i + 2 < n and text[i + 1] == "\r" and text[i + 2] == "\n":
                i += 3
                continue
        out.append(text[i])
        i += 1
    return "".join(out)


@functools.lru_cache(maxsize=512)
def strip_c_comments_only_keep_strings(text: str) -> str:
    """Remove C/C++ comments ONLY (preserving preprocessor directives and normal/raw string literals)."""
    text = _splice_c_physical_lines(text)
    out: List[str] = []
    i = 0
    n = len(text)
    while i < n:
        raw_end = _match_cpp_raw_string_end(text, i)
        if raw_end != -1:
            out.append(text[i:raw_end])
            i = raw_end
            continue
        if text.startswith("//", i):
            nl = text.find("\n", i + 2)
            if nl == -1:
                break
            out.append("\n")
            i = nl + 1
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            if end == -1:
                break
            newlines = text.count("\n", i, end + 2)
            out.append("\n" * newlines)
            i = end + 2
        elif text[i] in ('"', "'"):
            q = text[i]
            out.append(q)
            i += 1
            while i < n:
                ch = text[i]
                out.append(ch)
                if ch == "\\" and i + 1 < n:
                    out.append(text[i + 1])
                    i += 2
                    continue
                i += 1
                if ch == q:
                    break
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


@functools.lru_cache(maxsize=1024)
def strip_c_comments_keep_strings(text: str, is_cpp_tu: bool = False) -> str:
    """Remove C/C++ comments and dead `#if` blocks while preserving string/char literals."""
    return _strip_dead_if0_blocks(strip_c_comments_only_keep_strings(text), is_cpp_tu=is_cpp_tu)


@functools.lru_cache(maxsize=1024)
def strip_c_comments_and_strings(text: str, is_cpp_tu: bool = False) -> str:
    """Remove C/C++ comments, string/char/raw-string literals, and dead `#if` blocks."""
    no_comments = strip_c_comments_only_keep_strings(text)
    no_strings = _strip_c_string_literals_only(no_comments)
    return _strip_dead_if0_blocks(no_strings, is_cpp_tu=is_cpp_tu)


def _strip_c_string_literals_only(no_comments_text: str) -> str:
    """Replace C/C++ string, char, and raw-string literals with spaces on comment-stripped text."""
    out: List[str] = []
    i = 0
    n = len(no_comments_text)
    while i < n:
        raw_end = _match_cpp_raw_string_end(no_comments_text, i)
        if raw_end != -1:
            newlines = no_comments_text.count("\n", i, raw_end)
            out.append(" " + ("\n" * newlines))
            i = raw_end
            continue
        ch = no_comments_text[i]
        if ch in ('"', "'"):
            q = ch
            out.append(" ")
            i += 1
            while i < n and no_comments_text[i] != q:
                if no_comments_text[i] == "\\" and i + 1 < n:
                    if no_comments_text[i + 1] == "\n":
                        out.append("\n")
                    i += 2
                else:
                    if no_comments_text[i] == "\n":
                        out.append("\n")
                    i += 1
            i += 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def extract_struct_body_preserving_includes(
    raw_text: str,
    st_name: str,
    hdr_rel: str,
) -> Tuple[Optional[str], List[str]]:
    """Extract `struct <st_name> { ... }` body via comment-only-stripped balanced brace matching (preserving all `#` lines)."""
    errs: List[str] = []
    no_comments = strip_c_comments_only_keep_strings(raw_text)
    pat = re.compile(rf"\bstruct\s+((?:alignas\s*\([^)]*\)\s+)?){re.escape(st_name)}\s*\{{")
    matches = list(pat.finditer(no_comments))
    if not matches:
        return None, [f"{hdr_rel}: missing 'struct {st_name} {{ ... }}'"]
    if len(matches) > 1:
        errs.append(f"{hdr_rel}: duplicate definition of 'struct {st_name}'")
    m0 = matches[0]
    if m0.group(1).strip():
        errs.append(f"{st_name} ({hdr_rel}): unsupported alignas(...) on struct {st_name}")
    open_b = m0.end() - 1
    n = len(no_comments)
    i = open_b + 1
    depth = 1
    while i < n and depth > 0:
        ch = no_comments[i]
        if ch in ('"', "'"):
            q = ch
            i += 1
            while i < n:
                c2 = no_comments[i]
                if c2 == "\\" and i + 1 < n:
                    i += 2
                    continue
                i += 1
                if c2 == q:
                    break
            continue
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return no_comments[open_b + 1 : i], errs
        i += 1
    errs.append(f"{hdr_rel}: unclosed brace in 'struct {st_name}'")
    return None, errs


def _expand_simple_object_macros(text: str) -> str:
    macros = dict(re.findall(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+([A-Za-z_][A-Za-z0-9_]*)\s*$", text, flags=re.M))
    out = text
    for k, v in macros.items():
        out = re.sub(rf"\b{re.escape(k)}\b", v, out)
    return out


def _is_kernel_tu_path(pk: str) -> bool:
    if pk.startswith(("src/kernels/", "src/soft_decision/kernels/", "src/fec/bobcat_fec_", "src/fec/detail/")) or "/kernels/" in pk:
        return True
    bn = Path(pk).name
    return "_kernels_" in bn



def strip_lean_comments(text: str) -> str:
    """Strip nested Lean 4 block comments `/- ... -/` and line comments `-- ...`."""
    out: List[str] = []
    i = 0
    n = len(text)
    depth = 0
    in_str = False
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if depth == 0 and in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if depth == 0 and ch == '"':
            in_str = True
            out.append(ch)
            i += 1
            continue
        if ch == "/" and nxt == "-":
            depth += 1
            out.append("  ")
            i += 2
            continue
        if depth > 0 and ch == "-" and nxt == "/":
            depth -= 1
            out.append("  ")
            i += 2
            continue
        if depth > 0:
            out.append("\n" if ch == "\n" else " ")
            i += 1
            continue
        if ch == "-" and nxt == "-":
            while i < n and text[i] != "\n":
                i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def _parse_c_u32_array(clean_inc: str, sym_name: str, expected_len: int, errors: List[str]) -> Optional[List[int]]:
    m = re.search(
        rf"\b{re.escape(sym_name)}\s*\[\s*(\d+)\s*\]\s*=\s*\{{([^}}]+)\}}\s*;",
        clean_inc,
        re.DOTALL,
    )
    if not m:
        errors.append(f"src/soft_decision/generated/logadd.inc: missing uint32_t array '{sym_name}[{expected_len}]'")
        return None
    decl_len = int(m.group(1))
    if decl_len != expected_len:
        errors.append(
            f"src/soft_decision/generated/logadd.inc: '{sym_name}' declared length {decl_len} != {expected_len}"
        )
        return None
    raw_items = [tok.strip() for tok in m.group(2).split(",") if tok.strip()]
    if len(raw_items) != expected_len:
        errors.append(
            f"src/soft_decision/generated/logadd.inc: '{sym_name}' initializer count {len(raw_items)} != {expected_len}"
        )
        return None
    vals: List[int] = []
    for idx, tok in enumerate(raw_items):
        cleaned = tok.rstrip("uUlL")
        try:
            vals.append(int(cleaned, 0))
        except ValueError:
            errors.append(f"src/soft_decision/generated/logadd.inc: invalid integer '{tok}' at {sym_name}[{idx}]")
            return None
    return vals


def verify_lean_logadd_fixture_parity(logadd_inc_raw: str, fixtures_lean_raw: str) -> List[str]:
    """Verify exact 8,193-entry integer equality between Fixtures.lean and src/soft_decision/generated/logadd.inc."""
    errs: List[str] = []
    clean_inc = strip_c_comments_and_strings(logadd_inc_raw)
    c_floor = _parse_c_u32_array(clean_inc, "kLogAddFloorQ16", 8193, errs)
    c_ceil = _parse_c_u32_array(clean_inc, "kLogAddCeilQ16", 8193, errs)
    if c_floor is None or c_ceil is None:
        return errs

    clean_lean = strip_lean_comments(fixtures_lean_raw)

    # Parse all `def <name> : NatTree := <expr>` definitions in declaration order.
    tree_env: Dict[str, Tuple[int, Tuple[int, ...]]] = {}
    def_re = re.compile(
        r"(?m)^\s*def\s+([A-Za-z0-9_']+)\s*:\s*NatTree\s*:=\s*(.+?)(?=^\s*(?:def|theorem|private|end)\b|\Z)",
        re.DOTALL,
    )
    tok_re = re.compile(r"\(|\)|[A-Za-z0-9_.']+")

    for dm in def_re.finditer(clean_lean):
        tname = dm.group(1)
        tokens = tok_re.findall(dm.group(2))
        pos = 0

        def parse_tree_expr() -> Tuple[int, Tuple[int, ...]]:
            nonlocal pos
            if pos >= len(tokens):
                raise ValueError(f"unexpected EOF in NatTree '{tname}'")
            tk = tokens[pos]
            if tk == "(":
                pos += 1
                val = parse_tree_expr()
                if pos >= len(tokens) or tokens[pos] != ")":
                    raise ValueError(f"unclosed '(' in NatTree '{tname}'")
                pos += 1
                return val
            if tk in ("NatTree.leaf", "leaf"):
                pos += 1
                if pos >= len(tokens):
                    raise ValueError(f"missing literal after NatTree.leaf in '{tname}'")
                lit_tk = tokens[pos]
                if lit_tk == "(":
                    lit_val_tree = parse_tree_expr()
                    return lit_val_tree
                pos += 1
                return (0, (int(lit_tk, 0),))
            if tk in ("NatTree.node", "node"):
                pos += 1
                left_d, left_v = parse_tree_expr()
                right_d, right_v = parse_tree_expr()
                if left_d != right_d:
                    raise ValueError(
                        f"unbalanced NatTree.node in '{tname}': left depth {left_d} != right depth {right_d}"
                    )
                return (left_d + 1, left_v + right_v)
            if tk in tree_env:
                pos += 1
                return tree_env[tk]
            raise ValueError(f"unexpected token '{tk}' in NatTree '{tname}'")

        try:
            parsed = parse_tree_expr()
            if pos != len(tokens):
                errs.append(f"Fixtures.lean: trailing tokens in NatTree '{tname}': {tokens[pos:pos+4]}")
                return errs
            tree_env[tname] = parsed
        except ValueError as exc:
            errs.append(f"Fixtures.lean: failed parsing NatTree '{tname}': {exc}")
            return errs

    if "kLogAddFloorTree" not in tree_env:
        errs.append("Fixtures.lean: missing 'def kLogAddFloorTree : NatTree'")
        return errs

    fl_depth, fl_leaves = tree_env["kLogAddFloorTree"]
    if fl_depth != 14 or len(fl_leaves) != 16384:
        errs.append(
            f"Fixtures.lean: kLogAddFloorTree has depth={fl_depth} (leaves={len(fl_leaves)}), expected depth=14 (16384 leaves)"
        )
        return errs

    ws_norm = re.sub(r"\s+", " ", clean_lean)
    expected_floor_fn = (
        "def kLogAddFloorQ16 (j : Nat) : Nat := "
        "if j ≤ 8192 then natTreeGetAt 14 kLogAddFloorTree j else 0"
    )
    expected_ceil_fn = (
        "def kLogAddCeilQ16 (j : Nat) : Nat := "
        "if j == 0 then 65536 else if j ≤ 8192 then kLogAddFloorQ16 j + 1 else 1"
    )
    if expected_floor_fn not in ws_norm:
        errs.append("Fixtures.lean: 'kLogAddFloorQ16' definition drifted from canonical depth-14 natTreeGetAt Lookup")
    if expected_ceil_fn not in ws_norm:
        errs.append("Fixtures.lean: 'kLogAddCeilQ16' definition drifted from canonical outward +1 Q16 formula")

    for j in range(8193):
        lean_fl = fl_leaves[j]
        lean_cl = 65536 if j == 0 else (lean_fl + 1)
        if lean_fl != c_floor[j]:
            errs.append(
                f"Fixtures.lean vs src/soft_decision/generated/logadd.inc mismatch at kLogAddFloorQ16[{j}]: "
                f"Lean={lean_fl} != C++={c_floor[j]}"
            )
            break
        if lean_cl != c_ceil[j]:
            errs.append(
                f"Fixtures.lean vs src/soft_decision/generated/logadd.inc mismatch at kLogAddCeilQ16[{j}]: "
                f"Lean={lean_cl} != C++={c_ceil[j]}"
            )
            break

    return errs


def verify_lean_qrn_scale_parity(vara_engine_raw: str, defs_lean_raw: str) -> List[str]:
    """Verify exact 65-entry integer equality between kQrnPilotScaleQ20[65] in src/soft_decision/vara_hf/engine.cpp
    and qrnPilotScaleQ20 (0..64) in proofs/bobcat_bounds/BobcatBounds/Defs.lean."""
    errs: List[str] = []
    clean_cpp = strip_c_comments_and_strings(vara_engine_raw)
    c_scale = _parse_c_u32_array(clean_cpp, "kQrnPilotScaleQ20", 65, errs)
    if c_scale is None:
        return [e.replace("src/soft_decision/generated/logadd.inc", "src/soft_decision/vara_hf/engine.cpp") for e in errs]

    clean_lean = strip_lean_comments(defs_lean_raw)
    m_def = re.search(
        r"(?m)^\s*def\s+qrnPilotScaleQ20\s*\(\s*[A-Za-z_][A-Za-z0-9_']*\s*:\s*Nat\s*\)\s*:\s*Nat\s*:=\s*"
        r"match\s+[A-Za-z_][A-Za-z0-9_']*\s+with\s*\n((?:\s*\|\s*(?:\d+|_)\s*=>\s*\d+\s*\n?)+)",
        clean_lean,
    )
    if m_def is None:
        return ["proofs/bobcat_bounds/BobcatBounds/Defs.lean: missing canonical `def qrnPilotScaleQ20` match table"]

    arm_map: Dict[int, int] = {}
    default_val: Optional[int] = None
    for tok_lhs, tok_rhs in re.findall(r"\|\s*(\d+|_)\s*=>\s*(\d+)", m_def.group(1)):
        if tok_lhs == "_":
            default_val = int(tok_rhs)
        else:
            p_idx = int(tok_lhs)
            if p_idx in arm_map:
                errs.append(f"Defs.lean: duplicate qrnPilotScaleQ20 arm for pilots={p_idx}")
            arm_map[p_idx] = int(tok_rhs)
    if default_val is None:
        errs.append("Defs.lean: qrnPilotScaleQ20 missing `| _ => <asymptotic_scale>` wildcard arm")
        return errs

    for p_idx in range(65):
        lean_val = arm_map.get(p_idx, default_val)
        if lean_val != c_scale[p_idx]:
            errs.append(
                f"Defs.lean vs src/soft_decision/vara_hf/engine.cpp mismatch at kQrnPilotScaleQ20[{p_idx}]: "
                f"Lean={lean_val} != C++={c_scale[p_idx]}"
            )
            break
    return errs



PRIMITIVE_LP64_LAYOUT: Dict[str, Tuple[int, int]] = {
    "uint8_t": (1, 1),
    "int8_t": (1, 1),
    "char": (1, 1),
    "bool": (1, 1),
    "uint16_t": (2, 2),
    "int16_t": (2, 2),
    "uint32_t": (4, 4),
    "int32_t": (4, 4),
    "unsigned": (4, 4),
    "int": (4, 4),
    "uint64_t": (8, 8),
    "int64_t": (8, 8),
    "size_t": (8, 8),
    "uintptr_t": (8, 8),
    "ptrdiff_t": (8, 8),
}

CPP_CALLGRAPH_KEYWORDS: Set[str] = {
    "if", "for", "while", "switch", "return", "sizeof", "alignof",
    "alignas", "static_assert", "catch", "decltype",
}


def _parse_c_field_stmt_abi(
    s: str,
    known_types: Dict[str, Tuple[int, int]],
    ptr_size: int,
    ctx_label: str,
) -> Tuple[List[Tuple[str, int, int, int]], List[str]]:
    """Parse one semicolon-delimited C struct field declaration on LP64 without dropping multi-pointer declarators."""
    errs: List[str] = []
    out: List[Tuple[str, int, int, int]] = []
    if re.search(r"\balignas\b", s):
        return [], [f"{ctx_label}: unsupported alignas(...) qualifier in '{s}'"]
    if "=" in s:
        return [], [f"{ctx_label}: default member initializer forbidden in '{s}'"]
    m_base = re.match(r"^(?:const\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*(.*)$", s)
    if not m_base:
        return [], [f"{ctx_label}: malformed field '{s}'"]
    tname, rhs = m_base.group(1), m_base.group(2).strip()
    if tname == "const":
        return [], [f"{ctx_label}: malformed const field '{s}'"]
    if not rhs:
        return [], [f"{ctx_label}: missing declarator in '{s}'"]
    raw_decls = [d.strip() for d in rhs.split(",")]
    if any(not d for d in raw_decls):
        return [], [f"{ctx_label}: empty declarator in '{s}'"]
    for raw_d in raw_decls:
        if raw_d.startswith("*"):
            f_size, f_align = ptr_size, ptr_size
            decl_core = re.sub(r"^(?:\*\s*(?:const\s+)?)+", "", raw_d).strip()
        else:
            if "*" in raw_d:
                return [], [f"{ctx_label}: misplaced '*' in declarator '{raw_d}' of '{s}'"]
            if tname not in known_types:
                return [], [f"{ctx_label}: unsupported field type '{tname}' in '{s}'"]
            f_size, f_align = known_types[tname]
            decl_core = raw_d
        am = re.fullmatch(r"([A-Za-z_][A-Za-z0-9_]*)(?:\[(\d+)\])?", decl_core)
        if not am:
            errs.append(f"{ctx_label}: malformed declarator '{raw_d}' in '{s}'")
            continue
        fname = am.group(1)
        arr_n = int(am.group(2)) if am.group(2) else 1
        out.append((fname, f_size, f_align, arr_n))
    return out, errs


def _parse_c_field_stmt_lp64(
    s: str,
    known_types: Dict[str, Tuple[int, int]],
    ctx_label: str,
) -> Tuple[List[Tuple[str, int, int, int]], List[str]]:
    return _parse_c_field_stmt_abi(s, known_types, 8, ctx_label)


def parse_bobcat_h_structs_abi(
    hdr_clean: str, ptr_size: int, u64_align: int
) -> Tuple[Dict[str, Dict[str, Any]], List[str]]:
    parsed: Dict[str, Dict[str, Any]] = {}
    errs: List[str] = []
    known_types: Dict[str, Tuple[int, int]] = dict(PRIMITIVE_LP64_LAYOUT)
    known_types["uint64_t"] = (8, u64_align)
    known_types["int64_t"] = (8, u64_align)
    known_types["size_t"] = (ptr_size, ptr_size)
    known_types["uintptr_t"] = (ptr_size, ptr_size)
    known_types["ptrdiff_t"] = (ptr_size, ptr_size)
    for m in re.finditer(
        r"typedef\s+struct\s+[A-Za-z0-9_]*\s*\{([^}]*)\}\s*([A-Za-z0-9_]+)\s*;",
        hdr_clean,
        flags=re.S,
    ):
        body, sname = m.group(1), m.group(2)
        off = 0
        max_align = 1
        offsets: Dict[str, int] = {}
        for stmt in body.split(";"):
            s = " ".join(stmt.strip().split())
            if not s:
                continue
            fields, ferrs = _parse_c_field_stmt_abi(
                s, known_types, ptr_size, f"include/bobcat/bobcat.h ({sname})"
            )
            errs.extend(ferrs)
            for fname, f_size, f_align, arr_n in fields:
                off = (off + f_align - 1) & ~(f_align - 1)
                offsets[fname] = off
                off += f_size * arr_n
                if f_align > max_align:
                    max_align = f_align
        total_sz = (off + max_align - 1) & ~(max_align - 1)
        parsed[sname] = {
            "alignof": max_align,
            "offsets": offsets,
            "sizeof": total_sz,
        }
        known_types[sname] = (total_sz, max_align)
    return parsed, errs


def parse_bobcat_h_structs_lp64(hdr_clean: str) -> Tuple[Dict[str, Dict[str, Any]], List[str]]:
    raw, errs = parse_bobcat_h_structs_abi(hdr_clean, 8, 8)
    return {
        k: {"alignof_lp64": v["alignof"], "offsets": v["offsets"], "sizeof_lp64": v["sizeof"]}
        for k, v in raw.items()
    }, errs


def _find_matching_close_paren(s: str, open_idx: int) -> int:
    depth = 0
    for i in range(open_idx, len(s)):
        if s[i] == "(":
            depth += 1
        elif s[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _find_matching_brace(s: str, open_idx: int) -> int:
    depth = 0
    for i in range(open_idx, len(s)):
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _parse_kernel_slot_fn_ptr(s: str) -> Tuple[Optional[str], Optional[str]]:
    """Strictly parse a single C/C++ function-pointer slot declaration `ret (*name)(params...) [noexcept]`."""
    p0 = s.find("(")
    if p0 == -1:
        return None, f"Malformed KernelTable slot '{s}'"
    ret_part = s[:p0].strip()
    if (
        not ret_part
        or re.search(r"\b(?:typedef|using|static|virtual|inline|constexpr|alignas)\b", ret_part)
        or not re.fullmatch(r"(?:const\s+)?[A-Za-z_][A-Za-z0-9_:]*(\s*(?:\*\s*(?:const\s+)?)+)?", ret_part)
    ):
        return None, f"Invalid return type or qualifier in KernelTable slot '{s}'"
    q0 = _find_matching_close_paren(s, p0)
    if q0 == -1:
        return None, f"Unclosed declarator parenthesis in KernelTable slot '{s}'"
    inner_ptr = s[p0 + 1 : q0].strip()
    m_ptr = re.fullmatch(r"\*\s*([A-Za-z_][A-Za-z0-9_]*)", inner_ptr)
    if not m_ptr:
        return None, f"Invalid function-pointer declarator '({inner_ptr})' in KernelTable slot '{s}'"
    slot_name = m_ptr.group(1)
    rest = s[q0 + 1 :].lstrip()
    if not rest.startswith("("):
        return slot_name, f"Missing parameter list after '(*{slot_name})' in KernelTable slot '{s}'"
    q1 = _find_matching_close_paren(rest, 0)
    if q1 == -1:
        return slot_name, f"Unclosed parameter list in KernelTable slot '{s}'"
    tail = rest[q1 + 1 :].strip()
    if tail not in ("", "noexcept"):
        return slot_name, f"Unsupported trailing tokens / multi-declarator / initializer '{tail}' in KernelTable slot '{s}'"
    return slot_name, None


def compute_kernel_table_slot_offsets_lp64(full_struct_body_clean: str) -> Tuple[List[Tuple[str, int]], int, List[str]]:
    off = 0
    lead_count = 0
    slot_offsets: List[Tuple[str, int]] = []
    errs: List[str] = []
    if "\\" in full_struct_body_clean:
        errs.append("Line-continuation backslash is forbidden inside KernelTable body")
    non_pp_lines: List[str] = []
    for raw_ln in full_struct_body_clean.splitlines():
        s_ln = raw_ln.strip()
        if s_ln.startswith("#"):
            errs.append(f"Unsupported preprocessor directive '{s_ln}' inside KernelTable body")
        else:
            non_pp_lines.append(raw_ln)
    body_no_pp = "\n".join(non_pp_lines)
    if "{" in body_no_pp or "}" in body_no_pp:
        errs.append("Nested braces, brace initializers, or inline methods are forbidden in KernelTable")
    for stmt in body_no_pp.split(";"):
        s = " ".join(stmt.strip().split())
        if not s:
            continue
        if re.search(r"\balignas\b", s):
            errs.append(f"Unsupported alignas(...) qualifier in KernelTable member '{s}'")
            continue
        if "(" in s or ")" in s:
            sname, serr = _parse_kernel_slot_fn_ptr(s)
            if serr is not None:
                errs.append(serr)
            if sname is not None:
                off = (off + 7) & ~7
                slot_offsets.append((sname, off))
                off += 8
        else:
            if slot_offsets:
                errs.append(f"Non-slot data field '{s}' after function pointer slots in kernel table")
                continue
            kt_types = dict(PRIMITIVE_LP64_LAYOUT)
            kt_types["bobcat_isa_t"] = (4, 4)
            fields, ferrs = _parse_c_field_stmt_lp64(s, kt_types, "KernelTable")
            errs.extend(ferrs)
            for _fname, f_size, f_align, arr_n in fields:
                off = (off + f_align - 1) & ~(f_align - 1)
                off += f_size * arr_n
                lead_count += 1
    return slot_offsets, lead_count, errs


EXTERN_C_MARKER = "__bobcat_extern_c_linkage__"
EXTERN_NON_C_MARKER = "__bobcat_extern_non_c_linkage__"


def _strip_balanced_angles_and_attrs(s: str) -> str:
    """Strip balanced `[[...]]` attributes and `<...>` template argument/parameter lists (respecting nested parens)."""
    out: List[str] = []
    i = 0
    n = len(s)
    while i < n:
        if s.startswith("[[", i):
            b_depth = 2
            i += 2
            while i < n and b_depth > 0:
                if s[i] == "[":
                    b_depth += 1
                elif s[i] == "]":
                    b_depth -= 1
                i += 1
            out.append(" ")
            continue
        if s[i] == "<" and not s.startswith("<<", i) and not s.startswith("<=", i):
            a_depth = 1
            p_depth = 0
            i += 1
            while i < n and a_depth > 0:
                ch = s[i]
                if ch in "([":
                    p_depth += 1
                elif ch in ")]" and p_depth > 0:
                    p_depth -= 1
                elif p_depth == 0:
                    if ch == "<" and not s.startswith("<<", i) and not s.startswith("<=", i):
                        a_depth += 1
                    elif ch == ">" and not s.startswith(">=", i):
                        a_depth -= 1
                i += 1
            out.append(" ")
            continue
        out.append(s[i])
        i += 1
    return "".join(out)


def _truncate_top_level_trailing_return(s: str) -> str:
    """Truncate C++11/20 top-level `-> RetType` after the parameter list."""
    p_depth = 0
    b_depth = 0
    a_depth = 0
    seen_top_close_paren = False
    i = 0
    n = len(s)
    while i < n:
        ch = s[i]
        if ch == "(":
            p_depth += 1
        elif ch == ")":
            if p_depth > 0:
                p_depth -= 1
                if p_depth == 0 and b_depth == 0 and a_depth == 0:
                    seen_top_close_paren = True
        elif ch == "[":
            b_depth += 1
        elif ch == "]" and b_depth > 0:
            b_depth -= 1
        elif p_depth == 0 and b_depth == 0:
            if seen_top_close_paren and a_depth == 0 and s.startswith("->", i):
                return s[:i].rstrip()
            if ch == "<" and not s.startswith("<<", i) and not s.startswith("<=", i):
                a_depth += 1
            elif ch == ">" and a_depth > 0 and not s.startswith(">=", i):
                a_depth -= 1
        i += 1
    return s


def prepare_cpp_for_callgraph(raw_text: str, file_kind: str = "cpp") -> Tuple[str, List[str]]:
    """Strip comments, dead `#if` blocks & all preprocessor lines, then tag `extern "C"` vs `extern "C++"`."""
    errs: List[str] = []
    if EXTERN_C_MARKER in raw_text or EXTERN_NON_C_MARKER in raw_text:
        errs.append("Reserved internal extern-linkage marker token found in source")
    is_cpp_mode = file_kind != "c"
    no_comments = strip_c_comments_keep_strings(raw_text, is_cpp_tu=is_cpp_mode)

    non_pp_lines: List[str] = []
    for ln in _join_pp_backslash_continuations(no_comments).splitlines():
        s_ln = ln.strip()
        if s_ln.startswith("#"):
            if s_ln not in (DEAD_IF_ELIF_SENTINEL, UNCLOSED_DEAD_IF_SENTINEL, UNSUPPORTED_PP_COND_SENTINEL):
                m_def = re.match(r"^#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\b(.*)$", s_ln)
                if m_def and re.search(r"\bextern\b", m_def.group(2)):
                    errs.append(f"Macro '{m_def.group(1)}' aliasing 'extern' linkage is forbidden in production source")
            non_pp_lines.append("")
        else:
            non_pp_lines.append(ln)
    no_pp = "\n".join(non_pp_lines)

    def _tag_extern_spec(m_ext: re.Match[str]) -> str:
        parts = re.findall(r'"([^"]*)"', m_ext.group(1))
        if len(parts) > 1:
            errs.append("Adjacent concatenated string literals in extern linkage specification are forbidden")
            return EXTERN_NON_C_MARKER
        return EXTERN_C_MARKER if parts == ["C"] else EXTERN_NON_C_MARKER

    tagged = re.sub(r'\bextern\s+("[^"]*"(?:\s*"[^"]*")*)', _tag_extern_spec, no_pp)
    return _strip_c_string_literals_only(tagged), errs


def _visible_ns_variants(ns_tup: Tuple[str, ...]) -> List[Tuple[str, ...]]:
    """Expand namespace scope tuple with all C++ `[namespace.unnamed]/1` & inline-namespace elisions."""
    variants: List[Tuple[str, ...]] = [()]
    for seg in ns_tup:
        if seg.startswith("<anon#"):
            variants = [v + (seg,) for v in variants] + list(variants)
        elif seg.startswith("<inline:"):
            real_seg = seg[len("<inline:") : -1]
            variants = [v + (real_seg,) for v in variants] + list(variants)
        else:
            variants = [v + (seg,) for v in variants]
    out: List[Tuple[str, ...]] = []
    seen: Set[Tuple[str, ...]] = set()
    for v in variants:
        if v not in seen:
            seen.add(v)
            out.append(v)
    return out


def extract_cpp_functions_for_callgraph(
    prepared_text: str,
    file_kind: str = "cpp",
) -> Tuple[List[Tuple[Tuple[str, ...], str, bool, bool, str]], List[str]]:
    """Extract (enclosing_ns_tuple, fn_name, is_tu_local, is_global_extern_c, fn_body) across C/C++ scopes."""
    funcs: List[Tuple[Tuple[str, ...], str, bool, bool, str]] = []
    errs: List[str] = []
    anon_counter = 0
    is_compiled_tu = file_kind in ("cpp", "c")

    def _walk_scope(
        region: str,
        ns_prefix: Tuple[str, ...],
        in_anon_ns: bool,
        in_extern_c_block: bool,
    ) -> None:
        nonlocal anon_counter
        n = len(region)
        i = 0
        while i < n:
            ob = region.find("{", i)
            if ob == -1:
                break
            depth = 1
            j = ob + 1
            while j < n and depth > 0:
                if region[j] == "{":
                    depth += 1
                elif region[j] == "}":
                    depth -= 1
                j += 1
            inner = region[ob + 1 : j - 1]
            prev_sep = max(
                region.rfind(";", i, ob),
                region.rfind("}", i, ob),
                region.rfind("{", i, ob),
            )
            hdr = " ".join(region[(prev_sep + 1 if prev_sep >= i else i) : ob].strip().split())

            # 1a. Exact extern "C" { ... }
            if re.search(rf"\b{EXTERN_C_MARKER}\s*$", hdr):
                if ns_prefix != () or in_anon_ns:
                    errs.append("extern \"C\" linkage block inside a C++ namespace/type scope is forbidden")
                    _walk_scope(inner, ns_prefix, in_anon_ns, False)
                else:
                    _walk_scope(inner, ns_prefix, in_anon_ns, True)
                i = j
                continue

            # 1b. Explicit non-C linkage block (e.g. extern "C++" { ... })
            if re.search(rf"\b(?:{EXTERN_NON_C_MARKER}|extern)\s*$", hdr):
                _walk_scope(inner, ns_prefix, in_anon_ns, False)
                i = j
                continue

            # 2. [inline] namespace [a::b] { ... }
            m_ns = re.search(r"\b(inline\s+)?namespace(?:\s+([A-Za-z_][A-Za-z0-9_:]*))?\s*$", hdr)
            if m_ns and "(" not in hdr:
                is_inl_ns = bool(m_ns.group(1))
                raw_ns = m_ns.group(2)
                if not raw_ns:
                    if file_kind == "header":
                        errs.append("Anonymous namespace inside header file is forbidden")
                    aid = anon_counter
                    anon_counter += 1
                    _walk_scope(inner, ns_prefix + (f"<anon#{aid}>",), True, False)
                else:
                    raw_segs = [seg for seg in raw_ns.split("::") if seg]
                    if is_inl_ns and raw_segs:
                        raw_segs[-1] = f"<inline:{raw_segs[-1]}>"
                    _walk_scope(inner, ns_prefix + tuple(raw_segs), in_anon_ns, False)
                i = j
                continue

            # 3. struct/class/union [alignas(...)] TypeName { ... }
            hdr_no_alignas = re.sub(r"\balignas\s*\([^()]*\)", "", hdr)
            m_ty = re.search(r"\b(?:struct|class|union)\s+([A-Za-z_][A-Za-z0-9_]*)(?:\s*:[^({]*)?$", hdr_no_alignas)
            if m_ty and "(" not in hdr_no_alignas:
                _walk_scope(inner, ns_prefix + (m_ty.group(1),), in_anon_ns, False)
                i = j
                continue

            # 4a. Namespace/type-scope callable lambda variable `auto invoke = [...](...) { ... }`
            hdr_clean_top = _strip_balanced_angles_and_attrs(hdr)
            if "=" in hdr_clean_top and "[" in hdr_clean_top:
                m_lam_var = re.search(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*=\s*\[", hdr_clean_top)
                if m_lam_var and m_lam_var.group(1) not in CPP_CALLGRAPH_KEYWORDS:
                    lam_name = m_lam_var.group(1)
                    is_static_l = bool(re.search(r"\bstatic\b", hdr_clean_top[: m_lam_var.start()]))
                    tu_local_l = is_compiled_tu and (
                        in_anon_ns
                        or is_static_l
                        or not bool(re.search(r"\binline\b", hdr_clean_top[: m_lam_var.start()]))
                    )
                    funcs.append((ns_prefix, lam_name, tu_local_l, False, inner))
                    i = j
                    continue

            # 4b. Function/method/template-function definition
            scan_hdr = _truncate_top_level_trailing_return(hdr)
            while True:
                cp_tmp = scan_hdr.rfind(")")
                if cp_tmp == -1:
                    break
                pd_tmp = 1
                kt = cp_tmp - 1
                while kt >= 0 and pd_tmp > 0:
                    if scan_hdr[kt] == ")":
                        pd_tmp += 1
                    elif scan_hdr[kt] == "(":
                        pd_tmp -= 1
                    kt -= 1
                if pd_tmp != 0:
                    break
                op_tmp = kt + 1
                pref_tmp = scan_hdr[:op_tmp].rstrip()
                m_spec = re.search(r"\b(noexcept|__attribute__|__attribute|throw|alignas|requires)\s*$", pref_tmp)
                if m_spec:
                    scan_hdr = pref_tmp[: m_spec.start()].rstrip() + " " + scan_hdr[cp_tmp + 1 :].lstrip()
                    continue
                break

            close_p = scan_hdr.rfind(")")
            if close_p != -1:
                pdepth = 1
                k = close_p - 1
                while k >= 0 and pdepth > 0:
                    if scan_hdr[k] == ")":
                        pdepth += 1
                    elif scan_hdr[k] == "(":
                        pdepth -= 1
                    k -= 1
                if pdepth == 0:
                    open_p = k + 1
                    before_p = scan_hdr[:open_p].rstrip()
                    before_p_clean = _strip_balanced_angles_and_attrs(before_p).rstrip()
                    m_fn = re.search(
                        r"(?:\(\s*)?((?:[A-Za-z_][A-Za-z0-9_]*::)*)([A-Za-z_][A-Za-z0-9_]*)(?:\s*\))?\s*$",
                        before_p_clean,
                    )
                    if (
                        m_fn
                        and m_fn.group(2) not in CPP_CALLGRAPH_KEYWORDS
                        and not re.search(r"\b(?:namespace|typedef|using)\b", before_p_clean)
                        and "=" not in before_p_clean
                    ):
                        extra_q = tuple(seg for seg in m_fn.group(1).split("::") if seg)
                        fn_name = m_fn.group(2)
                        has_inline_extern_c = bool(re.search(rf"\b{EXTERN_C_MARKER}\b", before_p_clean))
                        has_inline_extern_non_c = bool(re.search(rf"\b{EXTERN_NON_C_MARKER}\b", before_p_clean))
                        if has_inline_extern_c and has_inline_extern_non_c:
                            errs.append(f"Conflicting extern linkage specifiers on function '{fn_name}'")
                        if has_inline_extern_c and (ns_prefix != () or in_anon_ns or extra_q != ()):
                            errs.append(f"extern \"C\" function '{fn_name}' inside a C++ namespace/type scope is forbidden")
                        full_ns = ns_prefix + extra_q
                        is_static = bool(re.search(r"\bstatic\b", before_p_clean))
                        is_template = bool(re.search(r"\btemplate\b", before_p_clean))
                        tu_local = (not is_compiled_tu and in_anon_ns) or (is_compiled_tu and (in_anon_ns or is_static))
                        if has_inline_extern_non_c or (has_inline_extern_c and has_inline_extern_non_c):
                            effective_extern_c = False
                        elif has_inline_extern_c:
                            effective_extern_c = True
                        else:
                            effective_extern_c = (file_kind == "c") or in_extern_c_block
                        is_global_extern_c = (
                            is_compiled_tu
                            and full_ns == ()
                            and not tu_local
                            and not is_template
                            and effective_extern_c
                        )
                        funcs.append((full_ns, fn_name, tu_local, is_global_extern_c, inner))
                        i = j
                        continue
            i = j

    _walk_scope(prepared_text, (), False, False)
    return funcs, errs


def check_source_map(files: Dict[str, str]) -> List[str]:
    """Pure in-memory source & Spec-Anchor auditor (supports zero-disk self-tests)."""
    errors: List[str] = []

    required_files = (
        "AGENTS.md",
        "CMakeLists.txt",
        "cmake/BobcatISA.cmake",
        "include/bobcat/common.h",
        "include/bobcat/bobcat.h",
        "include/bobcat/soft_decision.h",
        "src/fec/bobcat.map",
        "abi/exports.txt",
        "src/soft_decision/bobcat_soft_decision.map",
        "abi/soft_decision_exports.txt",
        "abi/layout.json",
        "scripts/anchor.json",
        "scripts/reachability.json",
        "src/fec/internal.hpp",
        "src/fec/api.cpp",
        "src/fec/detail/fec_tu_body.inl",
        "src/soft_decision/kernels/table.hpp",
        "src/soft_decision/core/dispatch.cpp",
        "src/soft_decision/core/commit.cpp",
        "src/soft_decision/generated/logadd.inc",
        "src/soft_decision/vara_hf/engine.cpp",
        "proofs/bobcat_bounds/BobcatBounds/Fixtures.lean",
        "proofs/bobcat_bounds/BobcatBounds/Defs.lean",
    )
    for rf in required_files:
        if rf not in files:
            errors.append(f"Missing required file: {rf}")
    if errors:
        return errors

    # 1. Spec Anchor check
    try:
        anchor_cfg = json.loads(files["scripts/anchor.json"])
    except Exception as exc:
        return [f"scripts/anchor.json: invalid JSON: {exc}"]

    agents = files["AGENTS.md"]
    h_anchor = str(anchor_cfg.get("anchor_heading", ""))
    h_rules = str(anchor_cfg.get("rules_heading", ""))
    anchor_lines = [ln for ln in agents.splitlines() if ln == h_anchor]
    rules_lines = [ln for ln in agents.splitlines() if ln == h_rules]
    if len(anchor_lines) != 1:
        errors.append(f"AGENTS.md must contain exactly 1 column-0 '{h_anchor}', found {len(anchor_lines)}")
    if len(rules_lines) != 1:
        errors.append(f"AGENTS.md must contain exactly 1 column-0 '{h_rules}', found {len(rules_lines)}")

    raw_abi_cnt = anchor_cfg.get("abi_export_count")
    if not isinstance(raw_abi_cnt, int) or isinstance(raw_abi_cnt, bool) or raw_abi_cnt <= 0:
        errors.append(f"scripts/anchor.json: invalid abi_export_count {raw_abi_cnt!r}")
        expected_abi_exports = 56
    else:
        expected_abi_exports = raw_abi_cnt

    if h_anchor in agents:
        anchor_slice = agents[agents.index(h_anchor):]
        got_sha = hashlib.sha256(anchor_slice.encode("utf-8")).hexdigest()
        if got_sha != anchor_cfg.get("anchor_section_sha256"):
            errors.append(
                f"AGENTS.md Spec Anchor drift vs scripts/anchor.json! "
                f"got={got_sha[:16]} != expected={str(anchor_cfg.get('anchor_section_sha256'))[:16]}"
            )
        for b in anchor_cfg.get("required_bullets", []):
            if b not in anchor_slice:
                errors.append(f"AGENTS.md Spec Anchor missing required bullet: {b}")
        c99_cnts = [int(x) for x in re.findall(r"exactly\s+\*\*(\d+)\*\*\s+C99\s+functions", anchor_slice)]
        exp_cnts = [int(x) for x in re.findall(r"Exactly\s+(\d+)\s+versioned\s+C\s+exports", anchor_slice)]
        if c99_cnts != [expected_abi_exports] or exp_cnts != [expected_abi_exports]:
            errors.append(
                f"AGENTS.md Spec Anchor export count mismatch vs scripts/anchor.json ({expected_abi_exports}): "
                f"core_invariants={c99_cnts}, primary_floors={exp_cnts}"
            )

    # 2. Both BOBCAT_2.0 manifests must agree with their headers and export maps.
    raw_sd_cnt = anchor_cfg.get("sd_abi_export_count", 67)
    expected_sd_abi_exports = raw_sd_cnt if (isinstance(raw_sd_cnt, int) and not isinstance(raw_sd_cnt, bool) and raw_sd_cnt > 0) else 67
    abi_ver_node = str(anchor_cfg.get("abi_version_node", "BOBCAT_2.0"))

    def _parse_version_script_syms(map_txt_in: str, map_rel: str, ver_node: str) -> List[str]:
        text = re.sub(r"#[^\n]*", "", map_txt_in)
        m_b = re.fullmatch(rf"\s*{re.escape(ver_node)}\s*\{{([^{{}}]*)\}}\s*;\s*", text, flags=re.S)
        syms_out: List[str] = []
        if not m_b:
            errors.append(f"{map_rel}: expected only the {ver_node} version node")
            return syms_out
        in_g = False
        saw_loc = False
        for raw_ln in m_b.group(1).splitlines():
            s_l = raw_ln.split("#", 1)[0].strip()
            if not s_l:
                continue
            if s_l == "global:":
                in_g = True
                continue
            if s_l == "local:" or s_l.startswith("local:"):
                in_g = False
                if "*" in s_l:
                    saw_loc = True
                continue
            if not in_g and s_l == "*;":
                saw_loc = True
                continue
            if in_g:
                if "*" in s_l or "?" in s_l:
                    errors.append(f"{map_rel}: forbidden wildcard in global section: {s_l}")
                elif s_l.endswith(";"):
                    syms_out.append(s_l[:-1].strip())
        if not saw_loc:
            errors.append(f"{map_rel}: missing 'local: *;' visibility barrier")
        return syms_out

    fec_hdr_clean = strip_c_comments_and_strings(files["include/bobcat/bobcat.h"])
    fec_hdr_decls = re.findall(r"\bBOBCAT_API\b[^;{}]*?\b(bobcat_[A-Za-z0-9_]+)\s*\(", fec_hdr_clean, flags=re.S)
    if len(fec_hdr_decls) != expected_abi_exports or len(set(fec_hdr_decls)) != expected_abi_exports:
        errors.append(
            f"include/bobcat/bobcat.h: expected {expected_abi_exports} unique BOBCAT_API functions, got {len(fec_hdr_decls)}"
        )
    if "bobcat_fec_abi_guard_" not in fec_hdr_clean:
        errors.append("include/bobcat/bobcat.h: missing bobcat_fec_abi_guard_ static size/offset check")

    fec_map_syms = _parse_version_script_syms(files["src/fec/bobcat.map"], "src/fec/bobcat.map", abi_ver_node)
    fec_exp_syms = [ln.strip() for ln in files["abi/exports.txt"].splitlines() if ln.strip()]
    if (
        set(fec_hdr_decls) != set(fec_map_syms)
        or set(fec_hdr_decls) != set(fec_exp_syms)
        or len(fec_exp_syms) != expected_abi_exports
    ):
        errors.append(
            f"4-way BOBCAT_2.0 ABI symbol mismatch (expected {expected_abi_exports}): "
            f"header={len(set(fec_hdr_decls))}, map={len(set(fec_map_syms))}, exports.txt={len(set(fec_exp_syms))}"
        )

    hdr_clean = strip_c_comments_and_strings(files["include/bobcat/soft_decision.h"])
    hdr_decls = re.findall(r"\bBOBCAT_API\b[^;{}]*?\b(bobcat_[A-Za-z0-9_]+)\s*\(", hdr_clean, flags=re.S)
    if len(hdr_decls) != expected_sd_abi_exports or len(set(hdr_decls)) != expected_sd_abi_exports:
        errors.append(
            f"include/bobcat/soft_decision.h: expected {expected_sd_abi_exports} unique BOBCAT_API functions, got {len(hdr_decls)}"
        )

    # Ensure zero bare enum fields inside public structs in soft_decision.h
    for sm in re.finditer(r"typedef\s+struct\s+[A-Za-z0-9_]+\s*\{([^}]*)\}", hdr_clean, flags=re.S):
        body = sm.group(1)
        if re.search(r"\bbobcat_(?:status|isa)_t\b", body):
            errors.append("include/bobcat/soft_decision.h: forbidden bare enum inside public struct")

    sd_map_syms = _parse_version_script_syms(
        files["src/soft_decision/bobcat_soft_decision.map"],
        "src/soft_decision/bobcat_soft_decision.map",
        abi_ver_node,
    )
    sd_exp_syms = [ln.strip() for ln in files["abi/soft_decision_exports.txt"].splitlines() if ln.strip()]
    if (
        set(hdr_decls) != set(sd_map_syms)
        or set(hdr_decls) != set(sd_exp_syms)
        or len(sd_exp_syms) != expected_sd_abi_exports
    ):
        errors.append(
            f"4-way Soft Decision BOBCAT_2.0 ABI symbol mismatch (expected {expected_sd_abi_exports}): "
            f"header={len(set(hdr_decls))}, map={len(set(sd_map_syms))}, exports.txt={len(set(sd_exp_syms))}"
        )

    abi_collisions = sorted(set(fec_exp_syms) & set(sd_exp_syms))
    if abi_collisions:
        errors.append(f"Symbol collision between libbobcat and libbobcat_soft_decision: {abi_collisions}")
    exp_txt_syms = sorted(set(fec_exp_syms) | set(sd_exp_syms))

    try:
        layout = json.loads(files["abi/layout.json"])
        if layout.get("abi_version") != 0x00020000:
            errors.append("abi/layout.json: abi_version != 0x00020000")
        enums_l = layout.get("enums", {})
        if (
            enums_l.get("bobcat_status_t") != 4
            or enums_l.get("bobcat_isa_t") != 4
            or enums_l.get("bobcat_codec_t") != 4
        ):
            errors.append("abi/layout.json: public enums (status/isa/codec) must all be 4 bytes")
        layout_structs = layout.get("structs", {})
        if len(layout_structs) != 31:
            errors.append(f"abi/layout.json: expected 31 public structs, got {len(layout_structs)}")
        parsed_hdr_structs, hdr_st_errs = parse_bobcat_h_structs_lp64(hdr_clean)
        errors.extend(hdr_st_errs)
        if set(parsed_hdr_structs.keys()) != set(layout_structs.keys()):
            errors.append(
                f"abi/layout.json struct set mismatch vs soft_decision.h: "
                f"diff={sorted(set(parsed_hdr_structs.keys()) ^ set(layout_structs.keys()))}"
            )
        else:
            for st_k, exp_info in sorted(layout_structs.items()):
                got_info = parsed_hdr_structs[st_k]
                if (
                    got_info.get("sizeof_lp64") != exp_info.get("sizeof_lp64")
                    or got_info.get("alignof_lp64") != exp_info.get("alignof_lp64")
                    or got_info.get("offsets") != exp_info.get("offsets")
                ):
                    errors.append(
                        f"abi/layout.json layout drift on '{st_k}': "
                        f"soft_decision.h={got_info} != layout.json={exp_info}"
                    )
        for ilp_key, ptr_sz, u64_al in (
            ("structs_ilp32_align4", 4, 4),
            ("structs_ilp32_align8", 4, 8),
        ):
            ilp_expected = layout.get(ilp_key, {})
            if len(ilp_expected) != 31:
                errors.append(f"abi/layout.json: {ilp_key} must contain 31 structs, got {len(ilp_expected)}")
                continue
            ilp_got, ilp_errs = parse_bobcat_h_structs_abi(hdr_clean, ptr_sz, u64_al)
            errors.extend(ilp_errs)
            if set(ilp_got.keys()) != set(ilp_expected.keys()):
                errors.append(f"abi/layout.json {ilp_key} struct set mismatch vs soft_decision.h")
            else:
                for st_k, exp_info in sorted(ilp_expected.items()):
                    if ilp_got[st_k] != exp_info:
                        errors.append(
                            f"abi/layout.json {ilp_key} drift on '{st_k}': "
                            f"soft_decision.h={ilp_got[st_k]} != layout.json={exp_info}"
                        )
    except Exception as exc:
        errors.append(f"abi/layout.json: invalid JSON: {exc}")

    # 3. CMake & Per-TU Flag Isolation Gate
    cmake_all = files["CMakeLists.txt"] + "\n" + files["cmake/BobcatISA.cmake"]
    for req_tok in (
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-lto",
        "-fvisibility=hidden",
        "-fstack-usage",
        "CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF",
        "CMAKE_UNITY_BUILD OFF",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-march=armv8-a+nosimd+nocrypto",
        "-mgeneral-regs-only",
        "-march=armv8-a+simd+nocrypto",
    ):
        if req_tok not in cmake_all:
            errors.append(f"CMake configuration missing mandatory isolation token: '{req_tok}'")

    if not re.search(r'option\s*\(\s*BOBCAT_ENABLE_PGO\s+"[^"]*"\s+OFF\s*\)', files["CMakeLists.txt"]):
        errors.append("CMakeLists.txt: BOBCAT_ENABLE_PGO must default to OFF")
    if not re.search(r'option\s*\(\s*BOBCAT_TEST_HOOKS\s+"[^"]*"\s+OFF\s*\)', files["CMakeLists.txt"]):
        errors.append("CMakeLists.txt: BOBCAT_TEST_HOOKS must default to OFF")
    if re.search(r"-flto\b|-march=native\b|-mcpu=native\b", cmake_all):
        errors.append("CMake configuration contains forbidden -flto or -march=native/-mcpu=native")

    # 4. Zero-Alloc / Zero-Exception / Zero-Float Wire Source Gate across include/ and src/
    for path_k, content in sorted(files.items()):
        if not (path_k.startswith("src/") or path_k.startswith("include/")):
            continue
        if not path_k.endswith((".c", ".h", ".cpp", ".hpp", ".inl", ".inc")):
            continue
        stripped = strip_c_comments_and_strings(content)
        stripped_no_eq_del = re.sub(r"=\s*delete\s*;", "= 0;", stripped)
        m_bad = FORBIDDEN_SRC_ALLOC_RE.search(stripped_no_eq_del)
        if m_bad:
            errors.append(f"{path_k}: forbidden allocator/exception/float/STL construct '{m_bad.group(0).strip()}'")

    # 5. Full BOBCAT_2.0 10-Table (53/53-Slot, 71/71-TU) KernelTable Liveness & Production Reachability Gate
    try:
        reach = json.loads(files["scripts/reachability.json"])
    except Exception as exc:
        return errors + [f"scripts/reachability.json: invalid JSON: {exc}"]

    ms = str(reach.get("active_milestone", ""))
    expected_slot_count = reach.get("milestone_slot_counts", {}).get(ms)
    slot_entries = reach.get("slots", [])
    table_entries = reach.get("tables", [])
    if ms != "BOBCAT_2.0":
        errors.append(f"scripts/reachability.json: active_milestone '{ms}' != 'BOBCAT_2.0'")
    if expected_slot_count is None or len(slot_entries) != expected_slot_count:
        errors.append(f"scripts/reachability.json: slot count {len(slot_entries)} != milestone {ms} count {expected_slot_count}")
    if tuple(reach.get("tiers", [])) != EXPECTED_TIERS:
        errors.append(f"scripts/reachability.json: tiers {reach.get('tiers')} != {list(EXPECTED_TIERS)}")
    if len(table_entries) != 10:
        errors.append(f"scripts/reachability.json: expected 10 kernel tables, found {len(table_entries)}")

    registered_structs = {str(te.get("struct_name", "")) for te in table_entries}
    for path_k, content in sorted(files.items()):
        if not path_k.startswith("src/") or not path_k.endswith((".h", ".hpp", ".cpp", ".inl", ".inc")):
            continue
        sc = strip_c_comments_and_strings(content)
        for m_st in re.finditer(r"\bstruct\s+(?:alignas\s*\([^)]*\)\s+)?([A-Za-z0-9_]*(?:KernelTable|KernelSet))\s*\{", sc):
            found_st = m_st.group(1)
            if found_st not in registered_structs:
                errors.append(f"{path_k}: unregistered kernel dispatch table struct '{found_st}' not in scripts/reachability.json")

    all_declared_slots: List[Tuple[str, str]] = []
    for te in table_entries:
        st_name = str(te.get("struct_name", ""))
        hdr_rel = str(te.get("header", ""))
        disp_rel = str(te.get("dispatch_cpp", ""))
        tu_pat = str(te.get("tu_pattern", ""))
        mod_name = str(te.get("module", ""))
        lead_fields = int(te.get("leading_data_fields", 0))
        tier_syms: Dict[str, str] = dict(te.get("tier_symbols", {}))
        disp_toks: Dict[str, str] = dict(te.get("dispatch_tokens", {}))

        if hdr_rel not in files:
            errors.append(f"Missing kernel table header: {hdr_rel}")
            continue
        if disp_rel not in files:
            errors.append(f"Missing kernel dispatch source: {disp_rel}")
            continue

        hdr_raw = files[hdr_rel]
        raw_struct_body_opt, st_extract_errs = extract_struct_body_preserving_includes(
            hdr_raw, st_name, hdr_rel
        )
        errors.extend(st_extract_errs)
        if raw_struct_body_opt is None:
            continue
        raw_struct_body = raw_struct_body_opt

        inc_paths = re.findall(r'#\s*include\s+"([^"]+\.inc)"', raw_struct_body)
        if mod_name == "verify" and not inc_paths:
            errors.append("src/soft_decision/kernels/table.hpp: no slots.inc included in KernelTable")

        def _expand_kt_inc(m_i: re.Match[str]) -> str:
            cand_sd = f"src/soft_decision/{m_i.group(1)}"
            cand_baseline = f"src/{m_i.group(1)}"
            full_inc = cand_sd if cand_sd in files else cand_baseline
            if full_inc not in files:
                errors.append(f"{hdr_rel} includes missing {cand_sd}")
                return ""
            return strip_c_comments_only_keep_strings(files[full_inc])

        expanded_raw_body = re.sub(r'#\s*include\s+"([^"]+\.inc)"', _expand_kt_inc, raw_struct_body)
        expanded_clean_body = _strip_c_string_literals_only(expanded_raw_body)
        derived_slot_offs, derived_lead_cnt, kt_off_errs = compute_kernel_table_slot_offsets_lp64(
            expanded_clean_body
        )
        for ke in kt_off_errs:
            errors.append(f"{st_name} ({hdr_rel}): {ke}")
        if derived_lead_cnt != lead_fields:
            errors.append(
                f"{st_name} ({hdr_rel}): leading_data_fields={lead_fields} != parsed {derived_lead_cnt}"
            )
        declared_slots: List[str] = [sn for sn, _ in derived_slot_offs]

        tbl_slot_entries = [e for e in slot_entries if str(e.get("table", "")) == st_name]
        expected_tbl_slots = [str(e.get("slot", "")) for e in tbl_slot_entries]
        if declared_slots != expected_tbl_slots:
            errors.append(
                f"{st_name} ({hdr_rel}) slot declaration mismatch: "
                f"declared={declared_slots} vs reachability.json={expected_tbl_slots}"
            )
        else:
            for t_idx, (se_tbl, (sn, exp_byte_off)) in enumerate(zip(tbl_slot_entries, derived_slot_offs)):
                if se_tbl.get("table_slot_index") != t_idx:
                    errors.append(
                        f"scripts/reachability.json: '{st_name}::{sn}' table_slot_index={se_tbl.get('table_slot_index')} != expected {t_idx}"
                    )
                if se_tbl.get("byte_offset_lp64") != exp_byte_off:
                    errors.append(
                        f"scripts/reachability.json: '{st_name}::{sn}' byte_offset_lp64={se_tbl.get('byte_offset_lp64')} != derived LP64 offset {exp_byte_off}"
                    )
        for sl in declared_slots:
            all_declared_slots.append((st_name, sl))

        tbl_tiers: Tuple[str, ...] = tuple(te.get("tiers", EXPECTED_TIERS))
        body_inl_rel = str(te.get("body_inl", ""))
        disp_clean = strip_c_comments_and_strings(files[disp_rel])
        if len(set(disp_toks.values())) != len(tbl_tiers):
            errors.append(f"scripts/reachability.json: {st_name} dispatch_tokens must be distinct across all {len(tbl_tiers)} tiers")

        # Scope dispatch case->table matching strictly to the single resolver function body!
        resolver_matches = list(
            re.finditer(
                rf"\bconst\s+{re.escape(st_name)}\s*\*\s*[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*\)[^{{;]*\{{",
                disp_clean,
                flags=re.S,
            )
        )
        resolver_body = ""
        if len(resolver_matches) != 1:
            errors.append(
                f"{disp_rel}: expected exactly 1 resolver function returning 'const {st_name} *', found {len(resolver_matches)}"
            )
        else:
            rm = resolver_matches[0]
            rb_end = _find_matching_brace(disp_clean, rm.end() - 1)
            resolver_body = disp_clean[rm.end():rb_end] if rb_end > rm.end() else ""

        for tier in tbl_tiers:
            ktu = tu_pat.format(tier=tier)
            tsym = tier_syms.get(tier, "")
            dtok = disp_toks.get(tier, "")
            if not tsym or not dtok:
                errors.append(f"scripts/reachability.json: {st_name} missing tier_symbols/dispatch_tokens for '{tier}'")
                continue
            if ktu not in files:
                errors.append(f"Missing per-ISA kernel TU: {ktu}")
                continue
            init_source_rel = ktu
            if body_inl_rel:
                if body_inl_rel not in files:
                    errors.append(f"{ktu}: missing shared TU body '{body_inl_rel}'")
                    continue
                if 'detail/fec_tu_body.inl' not in files[ktu]:
                    errors.append(f"{ktu}: missing '#include \"detail/fec_tu_body.inl\"'")
                    continue
                ktu_only_clean = strip_c_comments_and_strings(files[ktu])
                if not re.search(rf"\breturn\s+&[A-Za-z0-9_]+::{re.escape(tsym)}\s*;", ktu_only_clean):
                    errors.append(f"{ktu}: missing 'return &tu_<isa>::{tsym};'")
                init_source_rel = body_inl_rel
            ktu_clean = _expand_simple_object_macros(strip_c_comments_and_strings(files[init_source_rel]))
            m_init = re.search(rf"\b{re.escape(st_name)}\s+{re.escape(tsym)}\s*=\s*\{{([^}}]*)\}}", ktu_clean, flags=re.S)
            if not m_init:
                errors.append(f"{init_source_rel}: missing '{st_name} {tsym} = {{ ... }}' definition")
            else:
                items = [it.strip() for it in m_init.group(1).split(",") if it.strip()]
                exp_items = lead_fields + len(declared_slots)
                if len(items) != exp_items:
                    errors.append(f"{init_source_rel}: {tsym} initializes {len(items)} item(s), expected {exp_items}")
                for fn_item in items[lead_fields:]:
                    if fn_item in ("nullptr", "NULL", "0", "0u", "0U", "0L", "0UL"):
                        errors.append(f"{init_source_rel}: {tsym} contains forbidden null slot '{fn_item}'")
            tier_to_isa_enum = {
                "scalar": "BOBCAT_ISA_SCALAR",
                "ssse3": "BOBCAT_ISA_SSSE3",
                "avx2": "BOBCAT_ISA_AVX2",
                "avx2_gfni": "BOBCAT_ISA_AVX2_GFNI",
                "avx512": "BOBCAT_ISA_AVX512",
                "avx512_gfni": "BOBCAT_ISA_AVX512_GFNI",
                "neon_v80": "BOBCAT_ISA_NEON",
            }
            isa_enum = tier_to_isa_enum.get(tier, "")
            case_matches = list(
                re.finditer(
                    rf"\bcase\s+(?:static_cast\s*<\s*uint32_t\s*>\s*\(\s*)?{re.escape(isa_enum)}(?:\s*\))?\s*:(?:\s*default\s*:)?\s*return\s+(&?[A-Za-z_][A-Za-z0-9_]*(?:\s*\(\s*\))?)\s*;",
                    resolver_body,
                    flags=re.S,
                )
            )
            got_tok = re.sub(r"\s+", "", case_matches[0].group(1)) if len(case_matches) == 1 else (
                f"<ambiguous:{len(case_matches)}>" if len(case_matches) > 1 else "<missing>"
            )
            if len(case_matches) != 1 or got_tok != dtok:
                errors.append(
                    f"{disp_rel}: missing dispatch reference to {dtok} (resolver case '{isa_enum}' returns '{got_tok}')"
                )

            if mod_name == "verify":
                for sl in declared_slots:
                    inl_p = f"src/soft_decision/verify/kernels/{tier}.inl"
                    if inl_p not in files:
                        errors.append(f"Missing tier kernel body {inl_p} for slot '{sl}'")
                    else:
                        inl_clean = strip_c_comments_and_strings(files[inl_p])
                        if not re.search(rf"\b{re.escape(sl)}_impl\s*\(", inl_clean):
                            errors.append(f"{inl_p}: missing definition of '{sl}_impl'")

    reach_pairs = [(str(e.get("table", "")), str(e.get("slot", ""))) for e in slot_entries]
    if all_declared_slots != reach_pairs:
        errors.append(
            f"Global 10-table slot order mismatch: declared={len(all_declared_slots)} vs reachability.json={len(reach_pairs)}"
        )

    for g_idx, se in enumerate(slot_entries):
        if se.get("index") != g_idx:
            errors.append(
                f"scripts/reachability.json: slot '{se.get('table')}::{se.get('slot')}' global index={se.get('index')} != expected {g_idx}"
            )

    # Verify >= 1 live non-test, non-#if-0, non-kernel-TU production caller for EVERY slot in src/,
    # AND transitive call-graph reachability from public_roots to each declared internal_caller!
    prod_non_kernel: Dict[str, str] = {
        pk: strip_c_comments_and_strings(cv, is_cpp_tu=not pk.endswith(".c"))
        for pk, cv in files.items()
        if pk.startswith("src/") and not _is_kernel_tu_path(pk) and pk.endswith((".c", ".cpp"))
    }
    cg_files: Dict[str, str] = {
        pk: strip_c_comments_and_strings(cv, is_cpp_tu=not pk.endswith(".c"))
        for pk, cv in files.items()
        if pk.startswith("src/")
        and not _is_kernel_tu_path(pk)
        and "/kernels/" not in pk
        and not pk.endswith(("_common.hpp",))
        and not pk.startswith(("src/generated/", "src/soft_decision/generated/", "src/fec/fec_wire_"))
        and pk.endswith((".c", ".cpp", ".hpp", ".h"))
    }
    call_tok_re = re.compile(
        r"(?<![.>A-Za-z0-9_])(::)?((?:[A-Za-z_][A-Za-z0-9_]*::)*)([A-Za-z_][A-Za-z0-9_]*)\s*\("
    )
    for cm_path, cm_txt in sorted(files.items()):
        if (cm_path == "CMakeLists.txt" or cm_path.startswith("cmake/")) and "BOBCAT_STANDALONE_ADAPTER" in cm_txt:
            errors.append(f"{cm_path}: BOBCAT_STANDALONE_ADAPTER must never be defined in production CMake builds")
        if cm_path.startswith(("src/", "include/")) and cm_path.endswith((".h", ".hpp", ".c", ".cpp", ".inl", ".inc")):
            is_cpp_chk = cm_path.startswith("src/") and not cm_path.endswith(".c")
            sc_chk = strip_c_comments_and_strings(cm_txt, is_cpp_tu=is_cpp_chk)
            if DEAD_IF_ELIF_SENTINEL in sc_chk:
                errors.append(
                    f"{cm_path}: unsupported '#elif' on dead '#if 0' / 'BOBCAT_STANDALONE_ADAPTER' conditional"
                )
            if UNCLOSED_DEAD_IF_SENTINEL in sc_chk:
                errors.append(
                    f"{cm_path}: unclosed preprocessor '#if' / '#ifdef' / '#ifndef' conditional"
                )
            if UNSUPPORTED_PP_COND_SENTINEL in sc_chk:
                errors.append(
                    f"{cm_path}: unsupported or malformed preprocessor conditional directive"
                )

    cg_nodes: List[Tuple[str, Tuple[str, ...], str, bool, bool, str, Set[Tuple[bool, Tuple[str, ...], str]]]] = []
    cg_by_qname_ext: Dict[Tuple[str, ...], List[int]] = {}
    cg_by_file_qname: Dict[Tuple[str, Tuple[str, ...]], List[int]] = {}
    cg_public_roots: Dict[str, List[int]] = {}
    for pk in sorted(cg_files.keys()):
        if pk.endswith(".cpp"):
            fkind = "cpp"
        elif pk.endswith(".c"):
            fkind = "c"
        else:
            fkind = "header"
        prep_body, prep_errs = prepare_cpp_for_callgraph(files[pk], file_kind=fkind)
        for pe in prep_errs:
            errors.append(f"{pk}: {pe}")
        if re.search(r"\busing\s+namespace\b", prep_body):
            errors.append(f"{pk}: 'using namespace' is forbidden in non-kernel production source (breaks deterministic callgraph scoping)")
        if re.search(r"\busing\s+(?!namespace\b)(?:::)?[A-Za-z_][A-Za-z0-9_:]*::[A-Za-z_][A-Za-z0-9_]*\s*;", prep_body):
            errors.append(f"{pk}: 'using ns::symbol;' declaration is forbidden in non-kernel production source")
        extracted_fns, ext_errs = extract_cpp_functions_for_callgraph(prep_body, file_kind=fkind)
        for ee in ext_errs:
            errors.append(f"{pk}: {ee}")
        for ns_tup, fn_name, tu_local, is_global_extern_c, fn_body in extracted_fns:
            nid = len(cg_nodes)
            raw_callees: Set[Tuple[bool, Tuple[str, ...], str]] = set()
            for m_c in call_tok_re.finditer(fn_body):
                c_fn = m_c.group(3)
                if c_fn in CPP_CALLGRAPH_KEYWORDS:
                    continue
                lead_root = bool(m_c.group(1))
                q_segs = tuple(seg for seg in (m_c.group(2) or "").split("::") if seg)
                raw_callees.add((lead_root, q_segs, c_fn))
            cg_nodes.append((pk, ns_tup, fn_name, tu_local, is_global_extern_c, fn_body, raw_callees))
            if is_global_extern_c:
                cg_public_roots.setdefault(fn_name, []).append(nid)
            elif fn_name in exp_txt_syms:
                errors.append(
                    f"{pk}: function '{'::'.join(ns_tup + (fn_name,))}' shadows exported BOBCAT_2.0 C ABI symbol "
                    f"'{fn_name}' outside global extern \"C\" scope"
                )
            for vis_ns in _visible_ns_variants(ns_tup):
                qvis = vis_ns + (fn_name,)
                f_bucket = cg_by_file_qname.setdefault((pk, qvis), [])
                if nid not in f_bucket:
                    f_bucket.append(nid)
                if not tu_local:
                    e_bucket = cg_by_qname_ext.setdefault(qvis, [])
                    if nid not in e_bucket:
                        e_bucket.append(nid)

    for exp_sym, exp_nids in sorted(cg_public_roots.items()):
        if exp_sym in exp_txt_syms and len(exp_nids) > 1:
            errors.append(
                f"Exported BOBCAT_2.0 C ABI symbol '{exp_sym}' has {len(exp_nids)} global extern \"C\" definitions in src/"
            )

    # First resolve all candidate target sets without ANY arity guessing (0 heuristics),
    # build the over-approximate reverse graph G_max, and identify every node that could
    # directly or transitively reach any KernelTable slot invocation.
    resolved_calls_per_node: List[List[Tuple[Tuple[str, ...], str, List[int]]]] = [[] for _ in cg_nodes]
    rev_max_adj: List[List[int]] = [[] for _ in cg_nodes]
    for nid, (cur_pk, cur_ns, _cur_fn, _tu_loc, _is_ext_c, _fbody, raw_callees) in enumerate(cg_nodes):
        for lead_root, q_segs, c_fn in sorted(raw_callees):
            matched_nids: List[int] = []
            if lead_root:
                q_target = q_segs + (c_fn,)
                local_m = list(cg_by_file_qname.get((cur_pk, q_target), []))
                ext_m = [x for x in cg_by_qname_ext.get(q_target, []) if x not in local_m]
                matched_nids = local_m + ext_m
            elif q_segs:
                for k in range(len(cur_ns), -1, -1):
                    q_target = cur_ns[:k] + q_segs + (c_fn,)
                    local_m = list(cg_by_file_qname.get((cur_pk, q_target), []))
                    ext_m = [x for x in cg_by_qname_ext.get(q_target, []) if x not in local_m]
                    if local_m or ext_m:
                        matched_nids = local_m + ext_m
                        break
            else:
                for k in range(len(cur_ns), -1, -1):
                    q_target = cur_ns[:k] + (c_fn,)
                    local_m = list(cg_by_file_qname.get((cur_pk, q_target), []))
                    ext_m = [x for x in cg_by_qname_ext.get(q_target, []) if x not in local_m]
                    if local_m or ext_m:
                        matched_nids = local_m + ext_m
                        break
            if matched_nids:
                resolved_calls_per_node[nid].append((q_segs, c_fn, matched_nids))
                for tgt in matched_nids:
                    rev_max_adj[tgt].append(nid)

    all_slot_names = sorted({sl for _st, sl in all_declared_slots} | {str(se.get("slot", "")) for se in slot_entries if se.get("slot")})
    any_slot_call_re = (
        re.compile(r"(?:\.|->)\s*(?:" + "|".join(re.escape(sn) for sn in all_slot_names) + r")\s*\(")
        if all_slot_names
        else None
    )
    # Forbid KernelTable slot invocations inside conditional `#if`/`#elif`/`#else` blocks in non-dispatch production files
    if any_slot_call_re is not None:
        pp_cond_re = re.compile(r"^#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
        for pk_cond, clean_cond in sorted(cg_files.items()):
            if pk_cond.endswith("/dispatch.cpp") or pk_cond.endswith("/kernels.hpp"):
                continue
            cond_depth = 0
            header_guard_open = False
            for ln_c in clean_cond.splitlines():
                s_c = ln_c.strip()
                m_pc = pp_cond_re.match(s_c)
                if m_pc:
                    kw_c, rest_c = m_pc.group(1), m_pc.group(2).strip()
                    if kw_c == "ifndef" and cond_depth == 0 and pk_cond.endswith((".h", ".hpp")) and re.fullmatch(r"BOBCAT(?:_[A-Z0-9_]+)?_H(?:PP)?", rest_c):
                        header_guard_open = True
                        cond_depth = 1
                    elif kw_c in ("if", "ifdef", "ifndef"):
                        cond_depth += 1
                    elif kw_c in ("elif", "else") and cond_depth == 1 and header_guard_open:
                        header_guard_open = False
                    elif kw_c == "endif":
                        if cond_depth == 1 and header_guard_open:
                            header_guard_open = False
                        if cond_depth > 0:
                            cond_depth -= 1
                    continue
                active_cond_nesting = (cond_depth - 1) if header_guard_open else cond_depth
                if active_cond_nesting > 0 and any_slot_call_re.search(ln_c):
                    errors.append(
                        f"{pk_cond}: KernelTable slot invocation inside preprocessor conditional block is forbidden"
                    )
                    break

    slot_ancestors_max: Set[int] = set()
    if any_slot_call_re is not None:
        rev_q: List[int] = [
            idx for idx, nd in enumerate(cg_nodes) if any_slot_call_re.search(nd[5])
        ]
        slot_ancestors_max.update(rev_q)
        while rev_q:
            cur_v = rev_q.pop()
            for prev_u in rev_max_adj[cur_v]:
                if prev_u not in slot_ancestors_max:
                    slot_ancestors_max.add(prev_u)
                    rev_q.append(prev_u)

    # cg_adj ONLY ever traverses 100% unambiguous (len == 1) edges; any multi-candidate
    # call where >= 1 candidate can reach a KernelTable slot fails closed as AMBIGUOUS CALLGRAPH EDGE.
    cg_adj: List[List[int]] = [[] for _ in cg_nodes]
    cg_ambig_from: Dict[int, List[str]] = {}
    for nid, (cur_pk, cur_ns, cur_fn, _tu_loc, _is_ext_c, _fbody, _rc) in enumerate(cg_nodes):
        edges: Set[int] = set()
        for q_segs, c_fn, matched_nids in resolved_calls_per_node[nid]:
            if len(matched_nids) == 1:
                edges.add(matched_nids[0])
            elif any(x in slot_ancestors_max for x in matched_nids):
                q_disp = "::".join(q_segs + (c_fn,))
                cand_desc = [
                    f"{cg_nodes[x][0]}:{'::'.join(cg_nodes[x][1] + (cg_nodes[x][2],))}"
                    for x in matched_nids
                ]
                cg_ambig_from.setdefault(nid, []).append(
                    f"AMBIGUOUS CALLGRAPH EDGE: call to '{q_disp}' in {cur_pk} "
                    f"({'::'.join(cur_ns + (cur_fn,))}) matches multiple definitions {cand_desc}"
                )
        cg_adj[nid] = sorted(edges)

    for se in slot_entries:
        st_name = str(se.get("table", ""))
        slot_name = str(se.get("slot", ""))
        call_re = re.compile(rf"(?:\.|->)\s*{re.escape(slot_name)}\s*\(")
        live_callers = [pk for pk, body in sorted(prod_non_kernel.items()) if call_re.search(body)]
        if not live_callers:
            errors.append(f"DEAD KERNEL SLOT: '{st_name}::{slot_name}' has 0 live non-test production callers in src/")

        pub_roots = list(se.get("public_roots", []))
        if not pub_roots:
            errors.append(f"scripts/reachability.json: '{st_name}::{slot_name}' has empty public_roots")

        union_reachable_files: Set[str] = set()
        for req_root in pub_roots:
            if req_root not in exp_txt_syms:
                errors.append(f"Public root '{req_root}' for '{st_name}::{slot_name}' is not an exported BOBCAT_2.0 symbol")
            root_nids = cg_public_roots.get(req_root, [])
            if len(root_nids) != 1:
                errors.append(
                    f"Public root '{req_root}' for '{st_name}::{slot_name}' must have exactly 1 global extern \"C\" definition in src/, found {len(root_nids)}"
                )
                continue

            visited_nids: Set[int] = set(root_nids)
            bfs_q: List[int] = list(root_nids)
            while bfs_q:
                cur_nid = bfs_q.pop()
                for amb_err in cg_ambig_from.get(cur_nid, []):
                    if amb_err not in errors:
                        errors.append(amb_err)
                for nxt_nid in cg_adj[cur_nid]:
                    if nxt_nid not in visited_nids:
                        visited_nids.add(nxt_nid)
                        bfs_q.append(nxt_nid)

            root_caller_files = {
                cg_nodes[nid][0]
                for nid in visited_nids
                if cg_nodes[nid][0] in prod_non_kernel and call_re.search(cg_nodes[nid][5])
            }
            if not root_caller_files:
                errors.append(
                    f"UNREACHABLE KERNEL SLOT: '{st_name}::{slot_name}' is not transitively reachable from declared public_root '{req_root}'"
                )
            union_reachable_files.update(root_caller_files)

        for req_caller in se.get("internal_callers", []):
            if req_caller not in prod_non_kernel or not call_re.search(prod_non_kernel[req_caller]):
                errors.append(
                    f"Declared internal_caller '{req_caller}' for '{st_name}::{slot_name}' has no live call site"
                )
            elif req_caller not in union_reachable_files:
                errors.append(
                    f"Declared internal_caller '{req_caller}' for '{st_name}::{slot_name}' is not transitively reachable from public_roots {pub_roots}"
                )

    # 5b. Complete production TU inventory in comment-stripped CMakeLists.txt / src/*/simd.cmake
    def _strip_cmake_comments(raw_cmake: str) -> str:
        no_br = re.sub(
            r"#\[(=*)\[.*?\]\1\]",
            lambda m: "\n" * m.group(0).count("\n"),
            raw_cmake,
            flags=re.S,
        )
        return "\n".join(re.sub(r"#.*$", "", ln) for ln in no_br.splitlines())

    req_prod_common = list(reach.get("required_production_tus", []))
    req_prod_x86 = list(reach.get("required_production_tus_x86_64", []))
    req_prod_arm = list(reach.get("required_production_tus_arm64", []))
    opt_sve2 = list(reach.get("optional_production_tus_arm64_sve2", []))
    all_req_prod_tus = req_prod_common + req_prod_x86 + req_prod_arm + opt_sve2
    prod_tu_targets = dict(reach.get("production_tu_targets", {}))
    all_src_cpp_in_tree = sorted(k for k in files if k.startswith("src/") and k.endswith(".cpp"))
    if sorted(all_req_prod_tus) != all_src_cpp_in_tree:
        missing_in_manifest = sorted(set(all_src_cpp_in_tree) - set(all_req_prod_tus))
        extra_in_manifest = sorted(set(all_req_prod_tus) - set(all_src_cpp_in_tree))
        errors.append(
            f"INCOMPLETE PRODUCTION TU MANIFEST: missing={missing_in_manifest} extra={extra_in_manifest}"
        )
    if sorted(prod_tu_targets.keys()) != all_src_cpp_in_tree:
        errors.append("INCOMPLETE production_tu_targets MAP in scripts/reachability.json")

    # Follow active include() statements (and foreach(... IN ITEMS ...) include() loops) from CMakeLists.txt
    def _norm_cmake_inc(raw_arg: str) -> str:
        rel_inc = raw_arg.strip().strip('"').strip("'")
        for pref in ("${CMAKE_CURRENT_SOURCE_DIR}/", "${CMAKE_SOURCE_DIR}/", "${PROJECT_SOURCE_DIR}/"):
            if rel_inc.startswith(pref):
                rel_inc = rel_inc[len(pref):]
        return rel_inc.lstrip("/")

    def _collect_active_cmake_texts(root_rel: str) -> List[Tuple[str, str]]:
        seen_cm: Set[str] = set()
        ordered_cm: List[Tuple[str, str]] = []
        queue_cm: List[str] = [root_rel]
        while queue_cm:
            cur_rel = queue_cm.pop(0)
            if cur_rel in seen_cm or cur_rel not in files:
                continue
            seen_cm.add(cur_rel)
            cleaned = _strip_cmake_comments(files[cur_rel])
            ordered_cm.append((cur_rel, cleaned))
            loop_vars: Dict[str, List[str]] = {}
            for m_fl in re.finditer(
                r"\bforeach\s*\(\s*([A-Za-z0-9_]+)\s+IN\s+ITEMS\b([^)]*)\)(.*?)\bendforeach\s*\(",
                cleaned,
                flags=re.S,
            ):
                lv = m_fl.group(1)
                items_l = [t.strip().strip('"').strip("'") for t in m_fl.group(2).split() if t.strip()]
                loop_vars[lv] = items_l
                for m_linc in re.finditer(r"\binclude\s*\(([^)]*)\)", m_fl.group(3), flags=re.S):
                    raw_la = m_linc.group(1).strip().split()[0] if m_linc.group(1).strip() else ""
                    pat_inc = _norm_cmake_inc(raw_la)
                    tok_var = f"${{{lv}}}"
                    if tok_var in pat_inc:
                        for it_v in items_l:
                            exp_rel = pat_inc.replace(tok_var, it_v)
                            if exp_rel in files and exp_rel not in seen_cm:
                                queue_cm.append(exp_rel)
            for m_inc in re.finditer(r"\binclude\s*\(([^)]*)\)", cleaned, flags=re.S):
                raw_arg = m_inc.group(1).strip().split()[0] if m_inc.group(1).strip() else ""
                if not raw_arg:
                    continue
                rel_inc = _norm_cmake_inc(raw_arg)
                if "${" not in rel_inc and rel_inc in files and rel_inc not in seen_cm:
                    queue_cm.append(rel_inc)
        return ordered_cm

    active_cmake_docs = _collect_active_cmake_texts("CMakeLists.txt")
    cm_root_clean = active_cmake_docs[0][1] if active_cmake_docs else ""
    active_fec_core_tus: Set[str] = set()
    active_sd_core_tus: Set[str] = set()
    active_simd_tu_targets: Dict[str, str] = {}
    for _cm_rel, cm_c in active_cmake_docs:
        if re.search(r"\badd_library\s*\(\s*bobcat_sve2\s+OBJECT\s+src/bobcat_sve2\.cpp\s*\)", cm_c):
            active_simd_tu_targets["src/bobcat_sve2.cpp"] = "bobcat_sve2"
        for m_set in re.finditer(r"\b(?:set|list\s*\(\s*APPEND)\s*\(?\s*BOBCAT_FEC_CORE_SOURCES\b([^)]*)\)", cm_c, flags=re.S):
            for raw_tok in m_set.group(1).split():
                tok = raw_tok.strip().strip('"').strip("'")
                if re.fullmatch(r"src/[A-Za-z0-9_./-]+\.cpp", tok):
                    active_fec_core_tus.add(tok)
        for m_set in re.finditer(r"\b(?:set|list\s*\(\s*APPEND)\s*\(?\s*BOBCAT_(?:SD_)?CORE_SOURCES\b([^)]*)\)", cm_c, flags=re.S):
            for raw_tok in m_set.group(1).split():
                tok = raw_tok.strip().strip('"').strip("'")
                if re.fullmatch(r"src/[A-Za-z0-9_./-]+\.cpp", tok):
                    active_sd_core_tus.add(tok)
        for m_simd in re.finditer(
            r'\bbobcat_add_(?:fec_|sd_)?simd_tu\s*\(\s*([A-Za-z0-9_]+)\s+("([^"]+)"|([^\s()"]+))(?=[\s)])',
            cm_c,
            flags=re.S,
        ):
            tu_tok = m_simd.group(3) if m_simd.group(3) is not None else m_simd.group(4)
            if tu_tok and re.fullmatch(r"src/[A-Za-z0-9_./-]+\.cpp", tu_tok):
                active_simd_tu_targets[tu_tok] = m_simd.group(1)
    for m_def_loop in re.finditer(
        r"\bforeach\s*\(\s*_mod\s+IN\s+ITEMS\b([^)]*)\)(.*?)\bendforeach\s*\(",
        cm_root_clean,
        flags=re.S,
    ):
        body_loop = m_def_loop.group(2)
        if re.search(r"\blist\s*\(\s*APPEND\s+BOBCAT_(?:SD_)?CORE_SOURCES\b[^)]*src/(?:soft_decision/)?core/deferred/\$\{_mod\}\.cpp", body_loop, flags=re.S):
            for tok in m_def_loop.group(1).split():
                stem = tok.strip().strip('"').strip("'")
                if stem and re.fullmatch(r"[A-Za-z0-9_-]+", stem):
                    cand_api = f"src/soft_decision/{stem}/api.cpp"
                    if cand_api in files:
                        active_sd_core_tus.add(cand_api)
                    else:
                        active_sd_core_tus.add(f"src/soft_decision/core/deferred/{stem}.cpp")

    for req_tu in all_req_prod_tus:
        if req_tu not in files:
            errors.append(f"MISSING PRODUCTION TU: '{req_tu}' is missing from source tree")
            continue
        exp_tgt = prod_tu_targets.get(req_tu, "")
        if exp_tgt == "bobcat_fec_core_obj":
            if req_tu not in active_fec_core_tus:
                errors.append(
                    f"UNWIRED PRODUCTION TU: '{req_tu}' is not registered in active BOBCAT_FEC_CORE_SOURCES"
                )
        elif exp_tgt in ("bobcat_sd_core_obj", "bobcat_core_obj"):
            if req_tu not in active_sd_core_tus:
                errors.append(
                    f"UNWIRED PRODUCTION TU: '{req_tu}' is not registered in active BOBCAT_SD_CORE_SOURCES in CMakeLists.txt"
                )
        elif exp_tgt:
            if active_simd_tu_targets.get(req_tu) != exp_tgt:
                errors.append(
                    f"UNWIRED PRODUCTION TU: '{req_tu}' expected active bobcat_add_*_simd_tu({exp_tgt} ...) registration, got '{active_simd_tu_targets.get(req_tu, '<missing>')}'"
                )
        else:
            errors.append(f"MISSING TARGET MAPPING: '{req_tu}' has no production_tu_targets entry")

    # Enforce exact 1 global extern "C" definition in src/soft_decision/core/plan.cpp via cg_public_roots
    for plan_sym in (
        "bobcat_plan_storage_bytes",
        "bobcat_plan_init",
        "bobcat_plan_geometry",
        "bobcat_plan_encode",
        "bobcat_plan_decode",
        "bobcat_plan_decode_soft",
    ):
        plan_nids = cg_public_roots.get(plan_sym, [])
        if len(plan_nids) != 1 or cg_nodes[plan_nids[0]][0] != "src/soft_decision/core/plan.cpp":
            errors.append(
                f"MISSING PLAN EXPORT DEFINITION: '{plan_sym}' must have exactly 1 global extern \"C\" definition in src/soft_decision/core/plan.cpp (found {len(plan_nids)})"
            )

    # 5c. Specialized hot-path reachability checks with exact dispatch, call-graph, canonical guards & witness checks (, /05, )
    declared_slots_by_table: Dict[str, List[str]] = {}
    for _st_t, _sl_n in all_declared_slots:
        declared_slots_by_table.setdefault(_st_t, []).append(_sl_n)
    slot_entry_map: Dict[Tuple[str, str], Dict[str, Any]] = {
        (str(e.get("table", "")), str(e.get("slot", ""))): e for e in slot_entries
    }
    table_entry_map: Dict[str, Dict[str, Any]] = {
        str(te.get("struct_name", "")): te for te in table_entries
    }

    def _norm_ws(s: str) -> str:
        s = re.sub(r"\s+", " ", s.strip())
        s = re.sub(r"\(\s+", "(", s)
        s = re.sub(r"\s+\)", ")", s)
        return s

    def _extract_controlling_if_conds(src_text: str, call_pos: int) -> List[str]:
        conds: List[str] = []
        n = min(call_pos, len(src_text))
        for m_if in re.finditer(r"\bif\s*\(", src_text[:n]):
            p_start = m_if.end() - 1
            depth = 0
            p_end = -1
            for j in range(p_start, n):
                ch = src_text[j]
                if ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        p_end = j
                        break
            if p_end < 0:
                continue
            k = p_end + 1
            while k < len(src_text) and src_text[k].isspace():
                k += 1
            if k < len(src_text) and src_text[k] == "{":
                b_end = _find_matching_brace(src_text, k)
                if k < call_pos < b_end:
                    conds.append(src_text[p_start + 1:p_end])
        return conds

    def _mask_nested_lambda_bodies(src_text: str) -> str:
        """Blank out nested C++ lambda bodies `[...](...) { ... }` preserving indices so lambda-local
        returns are not confused with enclosing-function early returns."""
        chars = list(src_text)
        for m_lam in re.finditer(r"\[[^\]]*\]\s*(?:\([^)]*\))?\s*(?:mutable\s+)?(?:noexcept\s*)?(?:->\s*[A-Za-z0-9_:*&<>\s]+)?\{", src_text):
            brace_pos = m_lam.end() - 1
            b_end = _find_matching_brace(src_text, brace_pos)
            if b_end > brace_pos:
                for idx_c in range(brace_pos + 1, b_end):
                    if chars[idx_c] != "\n":
                        chars[idx_c] = " "
        return "".join(chars)

    def _extract_preceding_return_if_conds(src_text: str, call_pos: int) -> List[str]:
        """Extract BOTH braced `if (...) { ... return ...; }` AND unbraced `if (...) return ...;`
        preceding early returns in the enclosing function."""
        masked = _mask_nested_lambda_bodies(src_text)
        out_conds: List[str] = []
        n = min(call_pos, len(masked))
        encl_conds = _extract_controlling_if_conds(masked, call_pos)
        for m_if in re.finditer(r"\bif\s*\(", masked[:n]):
            p_start = m_if.end() - 1
            depth = 0
            p_end = -1
            for j in range(p_start, n):
                ch = masked[j]
                if ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        p_end = j
                        break
            if p_end < 0:
                continue
            k = p_end + 1
            while k < len(masked) and masked[k].isspace():
                k += 1
            has_ret = False
            if k < len(masked) and masked[k] == "{":
                b_end = _find_matching_brace(masked, k)
                if b_end <= call_pos:
                    body_if = masked[k + 1:b_end]
                    if re.search(r"\breturn\b", body_if):
                        has_ret = True
            elif k < call_pos:
                # Single-statement unbraced `if (...) return ...;` (including braced return `{ ... };`)
                semi = masked.find(";", k, call_pos)
                if semi != -1:
                    stmt = masked[k:semi].strip()
                    if re.match(r"^return\b", stmt) or ("{" not in stmt and re.search(r"\breturn\b", stmt)):
                        has_ret = True
            if has_ret:
                outer_conds = _extract_controlling_if_conds(masked, m_if.start())
                if all(oc in encl_conds for oc in outer_conds):
                    out_conds.append(_norm_ws(masked[p_start + 1:p_end]))
        return out_conds

    def _split_top_level_and(expr: str) -> List[str]:
        expr = expr.strip()
        while expr.startswith("(") and expr.endswith(")"):
            d = 0
            ok = True
            for idx_p, ch in enumerate(expr):
                if ch == "(":
                    d += 1
                elif ch == ")":
                    d -= 1
                    if d == 0 and idx_p != len(expr) - 1:
                        ok = False
                        break
            if ok and d == 0:
                expr = expr[1:-1].strip()
            else:
                break
        parts: List[str] = []
        depth = 0
        cur: List[str] = []
        i = 0
        while i < len(expr):
            ch = expr[i]
            if ch == "(":
                depth += 1
                cur.append(ch)
                i += 1
            elif ch == ")":
                depth = max(0, depth - 1)
                cur.append(ch)
                i += 1
            elif depth == 0 and expr[i:i + 2] == "&&":
                parts.append("".join(cur).strip())
                cur = []
                i += 2
            else:
                cur.append(ch)
                i += 1
        if cur:
            parts.append("".join(cur).strip())
        flat: List[str] = []
        for p_item in parts:
            if p_item.startswith("(") and p_item.endswith(")") and "||" not in p_item:
                flat.extend(_split_top_level_and(p_item))
            else:
                flat.append(p_item)
        return flat

    def _has_contradictory_guard(conds: Sequence[str], pre_ctx: str) -> bool:
        if re.search(r"\bif\s*\(\s*(?:false|0u?)\s*(?:&&|\))", pre_ctx) or re.search(r"&&\s*(?:false|0u?)\b", pre_ctx):
            return True
        all_conjuncts: List[str] = []
        for c in conds:
            all_conjuncts.extend(_split_top_level_and(c))
        num_cmp_re = re.compile(r"^\(?\s*([A-Za-z_][A-Za-z0-9_.]*)\s*(==|!=|<=|>=|<|>)\s*(-?\d+)[uUlL]*\s*\)?$")
        sym_cmp_re = re.compile(r"^\(?\s*([A-Za-z_][A-Za-z0-9_.]*)\s*(==|!=)\s*([A-Za-z_][A-Za-z0-9_:]*)\s*\)?$")
        bounds: Dict[str, List[Tuple[str, int]]] = {}
        sym_eq: Dict[str, Set[str]] = {}
        sym_ne: Dict[str, Set[str]] = {}
        for conj in all_conjuncts:
            c_clean = conj.strip()
            if c_clean in ("false", "0", "0u", "!true", "!1"):
                return True
            mc = num_cmp_re.match(c_clean)
            if mc:
                var, op, val = mc.group(1), mc.group(2), int(mc.group(3))
                bounds.setdefault(var, []).append((op, val))
                continue
            ms = sym_cmp_re.match(c_clean)
            if ms:
                var, op, rhs = ms.group(1), ms.group(2), ms.group(3)
                if op == "==":
                    sym_eq.setdefault(var, set()).add(rhs)
                else:
                    sym_ne.setdefault(var, set()).add(rhs)
        for var, eq_syms in sym_eq.items():
            if len(eq_syms) > 1:
                return True
            if eq_syms & sym_ne.get(var, set()):
                return True
        for var, preds in bounds.items():
            lo_inc: Optional[int] = None
            hi_inc: Optional[int] = None
            eq_vals: Set[int] = set()
            ne_vals: Set[int] = set()
            for op, val in preds:
                if op == "==":
                    eq_vals.add(val)
                elif op == "!=":
                    ne_vals.add(val)
                elif op == ">=":
                    lo_inc = val if lo_inc is None else max(lo_inc, val)
                elif op == ">":
                    lo_inc = (val + 1) if lo_inc is None else max(lo_inc, val + 1)
                elif op == "<=":
                    hi_inc = val if hi_inc is None else min(hi_inc, val)
                elif op == "<":
                    hi_inc = (val - 1) if hi_inc is None else min(hi_inc, val - 1)
            if len(eq_vals) > 1:
                return True
            if eq_vals & ne_vals:
                return True
            if lo_inc is not None and hi_inc is not None and lo_inc > hi_inc:
                return True
            for ev in eq_vals:
                if lo_inc is not None and ev < lo_inc:
                    return True
                if hi_inc is not None and ev > hi_inc:
                    return True
        return False

    def _cg_reachable_from_root(req_root: str) -> Set[int]:
        root_nids = cg_public_roots.get(req_root, [])
        if len(root_nids) != 1:
            return set()
        vis = set(root_nids)
        q = list(root_nids)
        while q:
            cur = q.pop()
            for nxt in cg_adj[cur]:
                if nxt not in vis:
                    vis.add(nxt)
                    q.append(nxt)
        return vis

    # Pin mandatory specialized paths, required wrapper tiers, and required public roots IN PYTHON
    # so editing scripts/reachability.json to drop a path, drop a wrapper tier, or empty public_roots fails closed!
    pinned_specialized_paths: Dict[str, Dict[str, Any]] = {
        "conv_acs_k7_u16_avx512": {
            "kind": "header_fastpath",
            "file": "src/soft_decision/viterbi/avx512_common.hpp",
            "callee_function": "conv_acs_k7_u16_avx512",
            "table": "ViterbiKernelTable",
            "slot": "conv_acs_forward",
            "required_wrapper_tiers": ("avx512", "avx512_gfni"),
            "required_public_roots": ("bobcat_viterbi_wava_decode",),
        },
        "vara_k128_affine_osd2_rescue": {
            "kind": "callgraph_function",
            "file": "src/soft_decision/vara_hf/engine.cpp",
            "callee_function": "run_k128_osd2_rescue",
            "required_public_roots": ("bobcat_vara_hf_decode",),
        },
    }
    sp_entries = list(reach.get("specialized_paths", []))
    seen_sp_names: Set[str] = set()
    for sp in sp_entries:
        sp_name = str(sp.get("name", ""))
        seen_sp_names.add(sp_name)
        sp_kind = str(sp.get("kind", ""))
        sp_file = str(sp.get("file", ""))
        callee_fn = str(sp.get("callee_function", ""))
        guard_toks = list(sp.get("required_guard_tokens", []))
        req_ctrl_preds = [_norm_ws(p_s) for p_s in sp.get("required_controlling_predicates", [])]
        allowed_pre_rets = (
            [_norm_ws(p_s) for p_s in sp["allowed_preceding_return_predicates"]]
            if sp.get("allowed_preceding_return_predicates") is not None
            else None
        )
        pub_roots_sp = [str(r) for r in sp.get("public_roots", []) if str(r)]
        if not pub_roots_sp:
            errors.append(f"SPECIALIZED PATH '{sp_name}': public_roots must be non-empty")
            continue
        pin = pinned_specialized_paths.get(sp_name)
        if pin is not None:
            for pk in ("kind", "file", "callee_function", "table", "slot"):
                if pk in pin and str(sp.get(pk, "")) != pin[pk]:
                    errors.append(
                        f"SPECIALIZED PATH '{sp_name}': manifest field '{pk}'={sp.get(pk)!r} != pinned {pin[pk]!r}"
                    )
            for pr_req in pin.get("required_public_roots", ()):
                if pr_req not in pub_roots_sp:
                    errors.append(
                        f"SPECIALIZED PATH '{sp_name}': missing pinned public root '{pr_req}'"
                    )
        if sp_file not in files:
            errors.append(f"SPECIALIZED PATH '{sp_name}': missing file '{sp_file}'")
            continue
        sp_clean = strip_c_comments_and_strings(files[sp_file])
        sp_table = str(sp.get("table", ""))
        sp_slot = str(sp.get("slot", ""))
        if sp_table or sp_slot:
            if sp_table not in declared_slots_by_table:
                errors.append(f"SPECIALIZED PATH '{sp_name}': unknown dispatch table '{sp_table}'")
                continue
            if sp_slot not in declared_slots_by_table[sp_table]:
                errors.append(
                    f"SPECIALIZED PATH '{sp_name}': slot '{sp_slot}' does not exist in dispatch table '{sp_table}'"
                )
                continue
        for req_root in pub_roots_sp:
            if len(cg_public_roots.get(req_root, [])) != 1:
                errors.append(f"SPECIALIZED PATH '{sp_name}': public root '{req_root}' missing")
        if sp_kind == "header_fastpath":
            caller_fn = str(sp.get("caller_function", ""))
            slot_idx = declared_slots_by_table[sp_table].index(sp_slot) if sp_table and sp_slot else -1
            te_info = table_entry_map.get(sp_table, {})
            tbl_lead = int(te_info.get("leading_data_fields", 0))
            wrapper_tables = dict(sp.get("wrapper_tables", {}))
            wrapper_tiers = list(sp.get("wrapper_tiers", []))
            forbidden_w_toks = list(sp.get("forbidden_wrapper_tokens", []))
            pinned_tiers = list(pin.get("required_wrapper_tiers", ())) if pin is not None else []
            if pinned_tiers and sorted(wrapper_tiers) != sorted(pinned_tiers):
                errors.append(
                    f"SPECIALIZED PATH '{sp_name}': wrapper_tiers {wrapper_tiers} != pinned required tiers {pinned_tiers}"
                )
            eff_tiers = pinned_tiers or wrapper_tiers
            if eff_tiers:
                tu_pat_str = str(te_info.get("tu_pattern", ""))
                tier_syms = dict(te_info.get("tier_symbols", {}))
                expected_wt = {tu_pat_str.format(tier=t): tier_syms.get(t, "") for t in eff_tiers}
                if wrapper_tables != expected_wt:
                    errors.append(
                        f"SPECIALIZED PATH '{sp_name}': wrapper_tables {wrapper_tables} != expected complete tier set {expected_wt}"
                    )
            if not wrapper_tables:
                errors.append(f"SPECIALIZED PATH '{sp_name}': missing wrapper_tables dispatch trace")
            se_rec = slot_entry_map.get((sp_table, sp_slot), {})
            se_roots = set(se_rec.get("public_roots", []))
            slot_call_re = re.compile(rf"(?:->|\.)\s*{re.escape(sp_slot)}\s*\(")
            for req_root in sp.get("public_roots", []):
                if req_root not in se_roots:
                    errors.append(
                        f"UNREACHABLE SPECIALIZED PATH '{sp_name}': public root '{req_root}' is not a registered root of '{sp_table}::{sp_slot}'"
                    )
                vis_root = _cg_reachable_from_root(req_root)
                if not any(slot_call_re.search(cg_nodes[nid][5]) for nid in vis_root):
                    errors.append(
                        f"UNREACHABLE SPECIALIZED PATH '{sp_name}': public root '{req_root}' does not transitively call slot '{sp_table}::{sp_slot}'"
                    )
            for w_tu, w_tbl_sym in sorted(wrapper_tables.items()):
                if w_tu not in files:
                    errors.append(f"SPECIALIZED PATH '{sp_name}': missing wrapper TU '{w_tu}'")
                    continue
                w_clean = strip_c_comments_and_strings(files[w_tu])
                m_init = re.search(
                    rf"extern\s+const\s+{re.escape(sp_table)}\s+{re.escape(w_tbl_sym)}\s*=\s*\{{([^}}]*)\}}",
                    w_clean,
                    flags=re.S,
                )
                if not m_init:
                    errors.append(f"SPECIALIZED PATH '{sp_name}': missing table initializer '{w_tbl_sym}' in {w_tu}")
                    continue
                init_items = [it.strip() for it in m_init.group(1).split(",") if it.strip()]
                target_pos = tbl_lead + slot_idx
                if target_pos < 0 or target_pos >= len(init_items):
                    errors.append(
                        f"SPECIALIZED PATH '{sp_name}': table '{w_tbl_sym}' in {w_tu} has {len(init_items)} items, need index {target_pos}"
                    )
                    continue
                bound_expr = init_items[target_pos].lstrip("&").strip()
                bound_fn = bound_expr.split("::")[-1]
                m_wdef = re.search(rf"\b{re.escape(bound_fn)}\s*\([^)]*\)[^{{;]*\{{", w_clean, flags=re.S)
                if not m_wdef:
                    errors.append(
                        f"UNREACHABLE SPECIALIZED PATH '{sp_name}': bound wrapper '{bound_fn}' missing in {w_tu}"
                    )
                    continue
                wb_end = _find_matching_brace(w_clean, m_wdef.end() - 1)
                w_body = w_clean[m_wdef.end():wb_end] if wb_end > m_wdef.end() else ""
                if not re.search(rf"\b{re.escape(caller_fn)}\s*\(", w_body):
                    errors.append(
                        f"UNREACHABLE SPECIALIZED PATH '{sp_name}': wrapper '{bound_fn}' in {w_tu} does not invoke '{caller_fn}'"
                    )
                for ftok in forbidden_w_toks:
                    if re.search(rf"\b{re.escape(ftok)}\b", w_body):
                        errors.append(
                            f"UNREACHABLE SPECIALIZED PATH '{sp_name}': wrapper '{bound_fn}' in {w_tu} redirects to forbidden '{ftok}'"
                        )

            m_caller = re.search(rf"\b{re.escape(caller_fn)}\s*\([^)]*\)[^{{;]*\{{", sp_clean, flags=re.S)
            if not m_caller:
                errors.append(f"SPECIALIZED PATH '{sp_name}': caller '{caller_fn}' missing in {sp_file}")
                continue
            b_end = _find_matching_brace(sp_clean, m_caller.end() - 1)
            caller_body = sp_clean[m_caller.end():b_end] if b_end > m_caller.end() else ""
            if not re.search(rf"\b{re.escape(callee_fn)}\s*\(", sp_clean[:m_caller.start()]):
                errors.append(f"SPECIALIZED PATH '{sp_name}': definition '{callee_fn}' missing in {sp_file}")
            m_call = re.search(rf"\b{re.escape(callee_fn)}\s*\(", caller_body)
            if not m_call:
                errors.append(f"UNREACHABLE SPECIALIZED PATH '{sp_name}': '{caller_fn}' does not call '{callee_fn}'")
                continue
            pre_ctx = caller_body[max(0, m_call.start() - 1200):m_call.start()]
            ctrl_conds = _extract_controlling_if_conds(caller_body, m_call.start())
            norm_ctrl = [_norm_ws(c) for c in ctrl_conds]
            if _has_contradictory_guard(ctrl_conds, pre_ctx):
                errors.append(f"UNREACHABLE SPECIALIZED PATH '{sp_name}': contradictory/constant-false guard before '{callee_fn}'")
            if req_ctrl_preds and norm_ctrl != req_ctrl_preds:
                errors.append(
                    f"UNREACHABLE SPECIALIZED PATH '{sp_name}': controlling predicates {norm_ctrl} != canonical {req_ctrl_preds}"
                )
            if allowed_pre_rets is not None:
                pre_rets = _extract_preceding_return_if_conds(caller_body, m_call.start())
                for pr in pre_rets:
                    if pr not in allowed_pre_rets:
                        errors.append(
                            f"UNREACHABLE SPECIALIZED PATH '{sp_name}': unexpected preceding early-return guard '{pr}' before '{callee_fn}' (allowed={allowed_pre_rets})"
                        )
            for gtok in guard_toks:
                if gtok not in pre_ctx:
                    errors.append(f"UNREACHABLE SPECIALIZED PATH '{sp_name}': missing required guard token '{gtok}' before '{callee_fn}'")
        elif sp_kind == "callgraph_function":
            callee_nids = [idx for idx, nd in enumerate(cg_nodes) if nd[0] == sp_file and nd[2] == callee_fn]
            if len(callee_nids) != 1:
                errors.append(f"SPECIALIZED PATH '{sp_name}': expected 1 definition of '{callee_fn}' in {sp_file}, found {len(callee_nids)}")
                continue
            callee_nid = callee_nids[0]
            vis_by_root: List[Set[int]] = []
            for req_root in sp.get("public_roots", []):
                vis = _cg_reachable_from_root(req_root)
                vis_by_root.append(vis)
                if callee_nid not in vis:
                    errors.append(f"UNREACHABLE SPECIALIZED PATH '{sp_name}': '{callee_fn}' not reachable from '{req_root}'")
            caller_nids = [
                idx for idx, nd in enumerate(cg_nodes)
                if nd[0] == sp_file and idx != callee_nid
                and re.search(rf"\b{re.escape(callee_fn)}\s*\(", nd[5])
                and all(idx in vis for vis in vis_by_root)
            ]
            if not caller_nids:
                errors.append(f"UNREACHABLE SPECIALIZED PATH '{sp_name}': no root-reachable call to '{callee_fn}' in {sp_file}")
            else:
                ok_site = False
                pre_ret_violation: Optional[str] = None
                for cnid in caller_nids:
                    cb = cg_nodes[cnid][5]
                    for m_call in re.finditer(rf"\b{re.escape(callee_fn)}\s*\(", cb):
                        pre_ctx = cb[max(0, m_call.start() - 500):m_call.start()]
                        ctrl_conds = _extract_controlling_if_conds(cb, m_call.start())
                        norm_ctrl = [_norm_ws(c) for c in ctrl_conds]
                        if _has_contradictory_guard(ctrl_conds, pre_ctx):
                            continue
                        # Require exact canonical controlling predicate equality (no extra wrapping guards)
                        if req_ctrl_preds and norm_ctrl != req_ctrl_preds:
                            continue
                        if allowed_pre_rets is not None:
                            pre_rets = _extract_preceding_return_if_conds(cb, m_call.start())
                            bad_pr = [pr for pr in pre_rets if pr not in allowed_pre_rets]
                            if bad_pr:
                                pre_ret_violation = (
                                    f"UNREACHABLE SPECIALIZED PATH '{sp_name}': unexpected preceding early-return guard "
                                    f"{bad_pr!r} before '{callee_fn}' (allowed={allowed_pre_rets})"
                                )
                                continue
                        if all(gtok in pre_ctx for gtok in guard_toks):
                            ok_site = True
                            break
                    if ok_site:
                        break
                if not ok_site:
                    if pre_ret_violation is not None:
                        errors.append(pre_ret_violation)
                    else:
                        errors.append(
                            f"UNREACHABLE SPECIALIZED PATH '{sp_name}': root-reachable call to '{callee_fn}' lacks canonical non-contradictory guard {req_ctrl_preds or guard_toks}"
                        )
        wtest = sp.get("witness_test")
        if isinstance(wtest, dict):
            wt_file = str(wtest.get("file", ""))
            wt_toks = list(wtest.get("required_tokens", []))
            if wt_file not in files:
                errors.append(f"SPECIALIZED PATH '{sp_name}': missing required execution witness file '{wt_file}'")
            else:
                wt_clean = strip_c_comments_and_strings(files[wt_file])
                for wtok in wt_toks:
                    if not re.search(rf"\b{re.escape(wtok)}\b", wt_clean):
                        errors.append(
                            f"SPECIALIZED PATH '{sp_name}': execution witness '{wt_file}' missing non-comment code token '{wtok}'"
                        )

    for pin_name in sorted(pinned_specialized_paths.keys()):
        if pin_name not in seen_sp_names:
            errors.append(f"MISSING PINNED SPECIALIZED PATH: '{pin_name}' omitted from scripts/reachability.json")

    # 6. Verify-Then-Commit (VTC) structural check in src/soft_decision/core/commit.cpp
    commit_clean = strip_c_comments_and_strings(files["src/soft_decision/core/commit.cpp"])
    for req_vtc in (
        "BOBCAT_V_H0",
        "BOBCAT_V_NP_PASS",
        "BOBCAT_V_FORNEY_PASS",
        "BOBCAT_V_CHECKS_PASS",
        "BOBCAT_V_TAIL_BOUND",
        "BOBCAT_V_TIE",
        "accepted != 1u",
    ):
        if req_vtc not in commit_clean:
            errors.append(f"src/soft_decision/core/commit.cpp missing mandatory VTC guard '{req_vtc}'")

    # 7. Formal Proof Fixture Binding: Fixtures.lean == src/soft_decision/generated/logadd.inc (8,193 entries)
    # and Defs.lean qrnPilotScaleQ20 == src/soft_decision/vara_hf/engine.cpp kQrnPilotScaleQ20 (65 entries)
    errors.extend(
        verify_lean_logadd_fixture_parity(
            files["src/soft_decision/generated/logadd.inc"],
            files["proofs/bobcat_bounds/BobcatBounds/Fixtures.lean"],
        )
    )
    errors.extend(
        verify_lean_qrn_scale_parity(
            files["src/soft_decision/vara_hf/engine.cpp"],
            files["proofs/bobcat_bounds/BobcatBounds/Defs.lean"],
        )
    )

    return errors


def load_repo_files_for_source_check(source_dir: Path) -> Dict[str, str]:
    out: Dict[str, str] = {}
    for rel in ("AGENTS.md", "CMakeLists.txt",
                "src/fec/bobcat.map", "abi/exports.txt",
                "src/soft_decision/bobcat_soft_decision.map", "abi/soft_decision_exports.txt",
                "abi/layout.json",
                "scripts/anchor.json", "scripts/reachability.json",
                "proofs/bobcat_bounds/BobcatBounds/Fixtures.lean",
                "proofs/bobcat_bounds/BobcatBounds/Defs.lean",
                "tests/viterbi/differential.cpp",
                "tests/test_adversarial.cpp"):
        p = source_dir / rel
        if p.is_file():
            out[rel] = p.read_text(encoding="utf-8")
    for sub in ("cmake", "include", "src"):
        base = source_dir / sub
        if base.is_dir():
            for p in sorted(base.rglob("*")):
                if p.is_file() and p.suffix in (".c", ".h", ".cpp", ".hpp", ".inl", ".inc", ".cmake", ".in", ".map"):
                    rel_s = "/".join(p.relative_to(source_dir).parts)
                    out[rel_s] = p.read_text(encoding="utf-8")
    return out


def macho_exports_match(output: str, expected: List[str]) -> bool:
    found = re.findall(r"^[0-9a-fA-F]+\s+T\s+_(\w+)$", output, re.MULTILINE)
    return len(found) == len(output.splitlines()) and sorted(found) == sorted(expected)


_ELF_DYNSYM_RE = re.compile(
    r"^\s*(\d+):\s+[0-9a-fA-F]+\s+\d+\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*(.*)$"
)
_ELF_IGNORED_LINKER_DATA_SYMS = frozenset({
    "__bss_start",
    "_edata",
    "_end",
    "_fini",
    "_init",
})


def verify_elf_dynsyms(
    dyn_stdout: str,
    expected_exports: Set[str],
    so_label: str,
    version_node: str = "BOBCAT_2.0",
) -> List[str]:
    """Enumerate ALL defined non-LOCAL dynamic symbols (incl. GLOBAL, WEAK, UNIQUE) from readelf --dyn-syms -W."""
    errs: List[str] = []
    found_exports: Set[str] = set()
    saw_row = False
    ver_suffix = f"@@{version_node}"
    for line in dyn_stdout.splitlines():
        m = _ELF_DYNSYM_RE.match(line)
        if not m:
            continue
        saw_row = True
        _num, sym_type, bind, vis, ndx, raw_name = m.groups()
        name = raw_name.strip().split()[0] if raw_name.strip() else ""
        # Skip ONLY undefined or LOCAL entries so GLOBAL, WEAK, UNIQUE, and unnamed non-LOCAL rows are audited.
        if ndx == "UND" or bind == "LOCAL":
            continue
        if (
            name == version_node
            and sym_type == "OBJECT"
            and bind == "GLOBAL"
            and vis == "DEFAULT"
            and ndx == "ABS"
        ):
            continue
        # Permit unversioned linker-synthesized section markers ONLY.
        if (
            name in _ELF_IGNORED_LINKER_DATA_SYMS
            and bind == "GLOBAL"
            and vis == "DEFAULT"
            and sym_type in ("OBJECT", "NOTYPE")
        ):
            continue
        if (
            sym_type != "FUNC"
            or bind != "GLOBAL"
            or vis != "DEFAULT"
            or not ndx.isdigit()
            or not name.endswith(ver_suffix)
        ):
            errs.append(
                f"{so_label}: unexpected defined dynamic symbol '{name}' "
                f"(type={sym_type}, bind={bind}, vis={vis}, ndx={ndx})"
            )
            continue
        sym_unver = name[:-len(ver_suffix)]
        if sym_unver not in expected_exports:
            errs.append(f"{so_label}: unexpected exported symbol '{name}' not in export manifest")
            continue
        found_exports.add(sym_unver)
    if not saw_row:
        errs.append(f"{so_label}: readelf --dyn-syms produced no symbol rows")
    missing = sorted(expected_exports - found_exports)
    if missing:
        errs.append(
            f"{so_label}: missing {len(missing)} required {ver_suffix} exports "
            f"(e.g. {', '.join(missing[:5])})"
        )
    return errs


def _read_ar_member_basenames(ar_path: Path) -> List[str]:
    """Parse POSIX/GNU/BSD `ar` archive headers directly in Python preserving exact duplicate multiplicity."""
    data = ar_path.read_bytes()
    if len(data) < 8 or data[:8] != b"!<arch>\n":
        raise ValueError(f"{ar_path}: invalid ar magic")
    pos = 8
    long_names = b""
    members: List[str] = []
    n = len(data)
    while pos + 60 <= n:
        hdr = data[pos:pos + 60]
        if hdr[58:60] != b"`\n":
            raise ValueError(f"{ar_path}: corrupt ar member header at offset {pos}")
        raw_name = hdr[:16].decode("latin-1")
        size_str = hdr[48:58].decode("ascii").strip()
        if not re.fullmatch(r"[0-9]+", size_str):
            raise ValueError(f"{ar_path}: invalid non-decimal/negative ar member size {size_str!r} at offset {pos}")
        size = int(size_str)
        body_start = pos + 60
        body_end = body_start + size
        if body_end > n:
            raise ValueError(f"{ar_path}: truncated ar member at offset {pos}")
        body = data[body_start:body_end]
        next_pos = body_end + (size & 1)
        if next_pos <= pos:
            raise ValueError(f"{ar_path}: non-advancing ar offset at {pos}")
        pos = next_pos

        if raw_name.startswith("//"):
            long_names = body
            continue
        if raw_name.startswith("/ ") or raw_name.strip() in ("/", "/SYM64/"):
            continue
        if raw_name.startswith("#1/"):
            raw_ext = raw_name[3:].strip()
            if not re.fullmatch(r"[0-9]+", raw_ext):
                raise ValueError(f"{ar_path}: invalid BSD extended name length {raw_ext!r}")
            ext_len = int(raw_ext)
            if ext_len > len(body):
                raise ValueError(f"{ar_path}: BSD extended name length {ext_len} > member size {len(body)}")
            name = body[:ext_len].rstrip(b"\x00").decode("latin-1")
        elif raw_name.startswith("/"):
            raw_off = raw_name[1:].strip()
            if not re.fullmatch(r"[0-9]+", raw_off):
                raise ValueError(f"{ar_path}: invalid SysV long-name offset {raw_off!r}")
            off = int(raw_off)
            if off >= len(long_names):
                raise ValueError(f"{ar_path}: SysV long-name offset {off} out of bounds ({len(long_names)})")
            end_l = long_names.find(b"\n", off)
            raw_ln = long_names[off:end_l] if end_l != -1 else long_names[off:]
            name = raw_ln.decode("latin-1").rstrip("/")
        else:
            name = raw_name.strip().rstrip("/")
        if name and name not in ("__.SYMDEF", "__.SYMDEF SORTED"):
            members.append(Path(name).name)
    if pos != n:
        raise ValueError(f"{ar_path}: trailing bytes at offset {pos}/{n}")
    return members


def _write_minimal_ar_archive(ar_path: Path, member_names: Sequence[str]) -> None:
    """Write a valid GNU/POSIX `ar` archive with SysV `//` long-name table directly in Python."""
    chunks: List[bytes] = [b"!<arch>\n"]
    long_tbl = bytearray()
    long_offsets: Dict[int, int] = {}
    for idx_m, mname in enumerate(member_names):
        bname = mname.encode("latin-1")
        if len(bname) > 15:
            long_offsets[idx_m] = len(long_tbl)
            long_tbl.extend(bname + b"/\n")

    def _emit(hdr_name: str, payload: bytes) -> None:
        hdr = f"{hdr_name:<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{len(payload):<10}`\n".encode("ascii")
        assert len(hdr) == 60
        chunks.append(hdr)
        chunks.append(payload)
        if len(payload) & 1:
            chunks.append(b"\n")

    if long_tbl:
        _emit("//", bytes(long_tbl))
    for idx_m, mname in enumerate(member_names):
        if idx_m in long_offsets:
            hname = f"/{long_offsets[idx_m]}"
        else:
            hname = f"{mname}/"
        _emit(hname, b"\x7fELF")
    ar_path.write_bytes(b"".join(chunks))


def check_build_dir_artifacts(source_dir: Path, build_dir: Path) -> List[str]:
    errors: List[str] = []
    cc_path = build_dir / "compile_commands.json"
    if not cc_path.is_file():
        return [f"{build_dir}: missing compile_commands.json"]
    try:
        entries = json.loads(cc_path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{cc_path}: invalid JSON: {exc}"]

    src_root_resolved = source_dir.resolve()
    build_root_resolved = build_dir.resolve()

    def _norm_build_rel(raw_out: str, entry_dir: Any) -> str:
        raw_out = raw_out.strip()
        if not raw_out:
            return ""
        op = Path(raw_out)
        if not op.is_absolute():
            op = (Path(str(entry_dir)) if entry_dir else build_root_resolved) / op
        try:
            rel_out = op.resolve().relative_to(build_root_resolved)
        except Exception:
            return ""
        return "/".join(rel_out.parts)

    def _extract_cmd_outputs(e_obj: Dict[str, Any]) -> List[str]:
        toks = e_obj.get("arguments")
        if not toks:
            cmd = str(e_obj.get("command", ""))
            if cmd:
                try:
                    toks = shlex.split(cmd)
                except Exception:
                    toks = cmd.split()
        outs: List[str] = []
        if isinstance(toks, list):
            idx_t = 0
            while idx_t < len(toks):
                ts = str(toks[idx_t])
                if ts == "-o" and idx_t + 1 < len(toks):
                    outs.append(str(toks[idx_t + 1]))
                    idx_t += 2
                    continue
                if ts.startswith("-o") and len(ts) > 2:
                    outs.append(ts[2:])
                elif ts.startswith("/Fo") and len(ts) > 3:
                    outs.append(ts[3:])
                idx_t += 1
        return outs

    def _extract_prod_target_dir(out_rel: str) -> str:
        if not out_rel:
            return ""
        m_tgt = re.match(r"^CMakeFiles/([A-Za-z0-9_]+)\.dir/", out_rel)
        if not m_tgt:
            return ""
        tgt = m_tgt.group(1)
        if "_fuzz" in tgt or tgt.startswith(("test_", "bench_", "fuzz_")):
            return ""
        return tgt

    reach_cfg_b = json.loads((source_dir / "scripts/reachability.json").read_text(encoding="utf-8"))
    prod_tu_targets_b = dict(reach_cfg_b.get("production_tu_targets", {}))

    compiled_prod_targets: Dict[str, Set[str]] = {}
    for e in entries:
        if not isinstance(e, dict):
            continue
        raw_f = str(e.get("file", ""))
        if not raw_f:
            continue
        fp = Path(raw_f)
        if not fp.is_absolute():
            entry_dir = e.get("directory")
            fp = (Path(str(entry_dir)) if entry_dir else build_root_resolved) / fp
        try:
            rel_s = "/".join(fp.resolve().relative_to(src_root_resolved).parts)
        except Exception:
            continue
        if not (rel_s.startswith("src/") and rel_s.endswith(".cpp")):
            continue
        entry_dir = e.get("directory")
        raw_out_field = str(e.get("output", "")).strip()
        raw_cmd_outs = [o.strip() for o in _extract_cmd_outputs(e) if o.strip()]
        norm_cmd_outs = [_norm_build_rel(o, entry_dir) for o in raw_cmd_outs]
        if len(raw_cmd_outs) > 1 and (len(set(norm_cmd_outs)) > 1 or any(not x for x in norm_cmd_outs)):
            errors.append(
                f"{cc_path}: conflicting multiple -o/-Fo outputs for '{rel_s}': {raw_cmd_outs!r}"
            )
            continue
        raw_out_cmd = raw_cmd_outs[0] if raw_cmd_outs else ""
        rel_out_field = _norm_build_rel(raw_out_field, entry_dir) if raw_out_field else ""
        rel_out_cmd = norm_cmd_outs[0] if norm_cmd_outs else ""
        # Reconcile `output` vs `-o`/`/Fo` in command; reject any mismatch or build-tree escape!
        if raw_out_field and raw_out_cmd and (rel_out_field != rel_out_cmd or not rel_out_field):
            errors.append(
                f"{cc_path}: conflicting output vs -o/-Fo for '{rel_s}': output={raw_out_field!r} ({rel_out_field!r}) vs cmd={raw_out_cmd!r} ({rel_out_cmd!r})"
            )
            continue
        out_rel = rel_out_cmd or rel_out_field
        tgt = _extract_prod_target_dir(out_rel)
        if tgt:
            compiled_prod_targets.setdefault(rel_s, set()).add(tgt)

    req_prod_tus_b = list(reach_cfg_b.get("required_production_tus", []))
    arch_hint = ""
    sd_enabled_b = True
    sve2_enabled = False
    cache_path = build_dir / "CMakeCache.txt"
    if cache_path.is_file():
        cache_txt_b = cache_path.read_text(encoding="utf-8")
        m_proc = re.search(r"^CMAKE_SYSTEM_PROCESSOR:[^=]*=(.+)$", cache_txt_b, re.M)
        if m_proc:
            arch_hint = m_proc.group(1).strip().lower()
        sve2_enabled = bool(re.search(r"^BOBCAT_SVE2:BOOL=(ON|YES|TRUE|1)$", cache_txt_b, re.M | re.I))
        m_sd_opt = re.search(r"^BOBCAT_BUILD_SOFT_DECISION:[^=]*=(.+)$", cache_txt_b, re.M)
        if m_sd_opt and m_sd_opt.group(1).strip().upper() in ("OFF", "0", "FALSE", "NO"):
            sd_enabled_b = False
    if not arch_hint:
        if any(f.endswith(("_ssse3.cpp", "_avx2.cpp", "_avx512.cpp")) for f in compiled_prod_targets):
            arch_hint = "x86_64"
        elif any(f.endswith("_neon_v80.cpp") for f in compiled_prod_targets):
            arch_hint = "aarch64"
        else:
            arch_hint = platform.machine().lower()
    if arch_hint in ("x86_64", "amd64"):
        req_prod_tus_b.extend(reach_cfg_b.get("required_production_tus_x86_64", []))
    elif arch_hint in ("aarch64", "arm64"):
        req_prod_tus_b.extend(reach_cfg_b.get("required_production_tus_arm64", []))

    if not sd_enabled_b:
        req_prod_tus_b = [t for t in req_prod_tus_b if t.startswith("src/fec/")]

    sve2_sources = reach_cfg_b.get("optional_production_tus_arm64_sve2", [])
    if sve2_enabled and arch_hint in ("aarch64", "arm64"):
        req_prod_tus_b.extend(sve2_sources)
    for req_cpp in req_prod_tus_b:
        exp_tgt = prod_tu_targets_b.get(req_cpp, "")
        got_tgts = compiled_prod_targets.get(req_cpp, set())
        # Reject missing target AND extra conflicting production targets for the same source!
        if not exp_tgt or got_tgts != {exp_tgt}:
            errors.append(
                f"{cc_path}: required production library TU '{req_cpp}' expected exact target '{exp_tgt}', found targets={sorted(got_tgts)}"
            )

    def _audit_built_library(
        lib_stem: str,
        cm_shared_target: str,
        req_tus_sub: List[str],
        exports_rel: str,
        ver_node_str: str,
    ) -> None:
        st_lib = build_dir / f"lib{lib_stem}_static.a"
        so_cands_l = [
            p for p in sorted(build_dir.glob(f"lib{lib_stem}.so*"))
            if not (lib_stem == "bobcat" and p.name.startswith("libbobcat_soft_decision"))
        ]
        dy_cands_l = [
            p for p in sorted(build_dir.glob(f"lib{lib_stem}*.dylib"))
            if not (lib_stem == "bobcat" and p.name.startswith("libbobcat_soft_decision"))
        ]
        win_cands_l = [p for p in (build_dir / f"{lib_stem}_static.lib", build_dir / f"{lib_stem}.lib") if p.is_file()]
        if not st_lib.is_file() and not so_cands_l and not dy_cands_l and not win_cands_l:
            errors.append(
                f"{build_dir}: missing built production library artifact for {lib_stem} "
                f"(expected lib{lib_stem}_static.a, lib{lib_stem}.so*, lib{lib_stem}*.dylib, or {lib_stem}*.lib)"
            )

        if st_lib.is_file():
            ar_ok = False
            ar_list: List[str] = []
            try:
                ar_list = _read_ar_member_basenames(st_lib)
                ar_ok = True
            except Exception as exc:
                errors.append(f"{st_lib}: failed to parse ar archive: {exc}")
            if ar_ok:
                norm_ar_counts: Dict[str, int] = {}
                for m_base in ar_list:
                    if m_base.endswith(".o"):
                        stem = m_base[:-2]
                    elif m_base.endswith(".obj"):
                        stem = m_base[:-4]
                    else:
                        continue
                    norm_ar_counts[stem] = norm_ar_counts.get(stem, 0) + 1
                exp_base_counts: Dict[str, int] = {}
                for req_cpp in req_tus_sub:
                    bcpp = Path(req_cpp).name
                    exp_base_counts[bcpp] = exp_base_counts.get(bcpp, 0) + 1
                for bcpp, exp_cnt in sorted(exp_base_counts.items()):
                    got_cnt = norm_ar_counts.get(bcpp, 0)
                    if got_cnt < exp_cnt:
                        errors.append(
                            f"{st_lib}: production object '{bcpp}.o' multiplicity {got_cnt} < required {exp_cnt} in static archive"
                        )

        if so_cands_l or dy_cands_l:
            link_txt = build_dir / "CMakeFiles" / f"{cm_shared_target}.dir" / "link.txt"
            ninja_file = build_dir / "build.ninja"
            link_tokens: Set[str] = set()
            found_manifest = False
            if link_txt.is_file():
                found_manifest = True
                raw_link = link_txt.read_text(encoding="utf-8", errors="replace").replace("\\", "/")
                try:
                    toks_l = shlex.split(raw_link)
                except Exception:
                    toks_l = raw_link.split()
                for t_l in toks_l:
                    if not t_l.startswith("-") and t_l.endswith((".o", ".obj")):
                        norm_t = _norm_build_rel(t_l, build_root_resolved)
                        if norm_t:
                            link_tokens.add(norm_t)
            elif ninja_file.is_file():
                n_txt = ninja_file.read_text(encoding="utf-8", errors="replace").replace("\\", "/")
                m_rule = re.search(
                    rf"^build\s+[^:\n]*lib{re.escape(lib_stem)}(?:\.(?:so[^:\s]*|(?:[0-9]+\.)*dylib))[^:\n]*:\s*CXX_SHARED_LIBRARY_LINKER__{re.escape(cm_shared_target)}_[^\n]*",
                    n_txt,
                    flags=re.M,
                )
                if m_rule:
                    found_manifest = True
                    rule_line = m_rule.group(0)
                    rhs = rule_line.split(":", 1)[1] if ":" in rule_line else ""
                    explicit_part = rhs.split("||", 1)[0].split("|", 1)[0]
                    for t_n in explicit_part.split():
                        tn_norm = t_n.replace("$ ", " ").replace("$:", ":")
                        if not tn_norm.startswith("-") and "$" not in tn_norm and tn_norm.endswith((".o", ".obj")):
                            norm_t = _norm_build_rel(tn_norm, build_root_resolved)
                            if norm_t:
                                link_tokens.add(norm_t)
            if not found_manifest:
                errors.append(
                    f"{build_dir}: shared library present without {cm_shared_target} link manifest "
                    f"(CMakeFiles/{cm_shared_target}.dir/link.txt or build.ninja)"
                )
            else:
                for req_cpp in req_tus_sub:
                    exp_tgt = prod_tu_targets_b.get(req_cpp, "")
                    obj_o = f"CMakeFiles/{exp_tgt}.dir/{req_cpp}.o"
                    obj_obj = f"CMakeFiles/{exp_tgt}.dir/{req_cpp}.obj"
                    if obj_o not in link_tokens and obj_obj not in link_tokens:
                        errors.append(
                            f"{build_dir}: shared library link inputs missing compiled production object '{obj_o}'"
                        )

        so_resolved = sorted({p.resolve() for p in so_cands_l if p.exists()})
        if so_resolved:
            readelf_bin = shutil.which("readelf")
            if not readelf_bin:
                errors.append(f"readelf missing; cannot verify lib{lib_stem}.so exports")
            else:
                expected = {
                    ln.strip() for ln in (source_dir / exports_rel).read_text(encoding="utf-8").splitlines() if ln.strip()
                }
                for so_path in so_resolved:
                    dyn = subprocess.run(
                        [readelf_bin, "--dyn-syms", "-W", str(so_path)],
                        check=True,
                        capture_output=True,
                        text=True,
                    ).stdout
                    errors.extend(verify_elf_dynsyms(dyn, expected, str(so_path), version_node=ver_node_str))
        for dylib in sorted({p.resolve() for p in dy_cands_l if p.is_file() and p.stat().st_size > 0}):
            nm = shutil.which("llvm-nm") or shutil.which("llvm-nm-18") or shutil.which("nm")
            if not nm:
                errors.append(f"{dylib}: missing nm for Mach-O ABI check")
                continue
            proc = subprocess.run([nm, "-gU", str(dylib)], capture_output=True, text=True)
            expected_l = (source_dir / exports_rel).read_text(encoding="utf-8").split()
            if proc.returncode or not macho_exports_match(proc.stdout, expected_l):
                errors.append(f"{dylib}: Mach-O exports do not match {exports_rel}")

    fec_tus_b = [t for t in req_prod_tus_b if t.startswith("src/fec/") or t in sve2_sources]
    sd_tus_b = [t for t in req_prod_tus_b if t.startswith("src/soft_decision/")]
    _audit_built_library("bobcat", "bobcat_shared", fec_tus_b, "abi/exports.txt", "BOBCAT_2.0")
    if sd_enabled_b:
        _audit_built_library(
            "bobcat_soft_decision",
            "bobcat_soft_decision_shared",
            sd_tus_b,
            "abi/soft_decision_exports.txt",
            "BOBCAT_2.0",
        )
    return errors


CANONICAL_HEX64_RE = re.compile(r"^[0-9a-f]{64}$")


def _is_valid_revision_sha64(val: str) -> bool:
    return bool(CANONICAL_HEX64_RE.fullmatch(val)) and val[:40] != ("0" * 40)


def _is_valid_digest_hex64(val: str) -> bool:
    return bool(CANONICAL_HEX64_RE.fullmatch(val)) and val != ("0" * 64)


def _parse_csv_strict(text: str, expected_cols: Sequence[str], label: str) -> Tuple[List[Dict[str, str]], List[str]]:
    if text.startswith("\ufeff"):
        return [], [f"{label}: forbidden UTF-8 BOM"]
    if "\r" in text:
        return [], [f"{label}: forbidden CR line ending (RFC 4180 LF-only required)"]
    reader = csv.reader(io.StringIO(text))
    rows_raw = list(reader)
    if not rows_raw:
        return [], [f"{label}: empty CSV"]
    hdr = rows_raw[0]
    for h_idx, h_val in enumerate(hdr):
        if any(ch.isspace() for ch in h_val):
            return [], [f"{label}:1: forbidden whitespace in header column #{h_idx + 1}: {h_val!r}"]
    if tuple(hdr) != tuple(expected_cols):
        return [], [f"{label}: header {hdr} != expected {list(expected_cols)}"]
    if len(rows_raw) < 2:
        return [], [f"{label}: 0 data rows"]
    out: List[Dict[str, str]] = []
    errs: List[str] = []
    for idx, r in enumerate(rows_raw[1:], start=2):
        if len(r) != len(expected_cols):
            errs.append(f"{label}:{idx}: column count {len(r)} != {len(expected_cols)}")
            continue
        ws_cols = [cn for cn, cv in zip(expected_cols, r) if any(ch.isspace() for ch in cv)]
        if ws_cols:
            for cn in ws_cols:
                errs.append(f"{label}:{idx}: forbidden whitespace in column '{cn}'")
            continue
        out.append(dict(zip(expected_cols, r)))
    return out, errs



CellRegEntry = Tuple[int, int, Tuple[int, int, int, int, int, int], Tuple[int, int, int, int], int, int, int, int]
CellSpecExpected = Tuple[int, int, Tuple[int, int, int, int, int, int], Tuple[int, int, int, int], int, int]


@functools.lru_cache(maxsize=4)
def load_registered_cells_from_inc(inc_text: str) -> Dict[int, CellRegEntry]:
    """Parse src/generated/cell_bounds.inc -> {cal_id: (family, llr_widths, param6, digest4, model, fa_bits, odds_bits, looks)}."""
    reg: Dict[int, CellRegEntry] = {}
    num_re = re.compile(r"0x[0-9a-fA-F]+|\b\d+\b")
    in_table = False
    for line in inc_text.splitlines():
        if "kCalibratedCells[]" in line:
            in_table = True
            continue
        if not in_table:
            continue
        if "};" in line:
            break
        if "DecoderCellSpec" not in line:
            continue
        clean = line.replace("DecoderCellSpec", " ").replace("ULL", "").replace("u", "")
        vals = [int(m.group(0), 0) for m in num_re.finditer(clean)]
        if len(vals) >= 17:
            cal_id = vals[0]
            family = vals[1]
            llr_widths = vals[2]
            param6 = (vals[3], vals[4], vals[5], vals[6], vals[7], vals[8])
            digest4 = (vals[9], vals[10], vals[11], vals[12])
            model = vals[13]
            fa_bits = vals[14]
            odds_bits = vals[15]
            looks = vals[16]
            reg[cal_id] = (family, llr_widths, param6, digest4, model, fa_bits, odds_bits, looks)
    return reg


def _default_registered_cells() -> Dict[int, CellRegEntry]:
    inc_path = Path(__file__).resolve().parent.parent / "src/soft_decision/generated/cell_bounds.inc"
    if inc_path.is_file():
        return load_registered_cells_from_inc(inc_path.read_text(encoding="utf-8"))
    return {}


def deterministic_h0_seed_hash(cell: str, shard: str = "0", split: str = "release") -> str:
    return hashlib.sha256(f"B1/alarms/{cell}/{shard}/{split}/0".encode("ascii")).hexdigest()


RELEASE_BASELINE_SHA64 = "11752ccacb2f7236f174bc7b252a8142b6396aaa000000000000000000000000"
RELEASE_ALARMS_BASELINE_SHA64 = "c8f1606de4b0b0a86cb02fa9b40b0175b5c4f4a8000000000000000000000000"
RELEASE_BASELINE_ALARM_SHAS: Tuple[str, ...] = (
    RELEASE_BASELINE_SHA64,
    RELEASE_ALARMS_BASELINE_SHA64,
)

# Canonical 3,145,728-trial H0_golay_m17_public_np digests binding 24 data + 128 ref LLRs & 0 accepts.
PINNED_H0_M17_PUBLIC_NP_3M_INPUT_HASH = "43a4b81946907ea1abca9977eb7c56891b5bee2fef2f52e144dceb10ef6c0008"
PINNED_H0_M17_PUBLIC_NP_3M_DECISIONS_HASH = "c84271e9d288f50b3d4c7be66c609fe9f97cf0995f2b09f7ab20ed733f6cb6ac"


def compute_latency_trace_hash(
    cell: str,
    impl: str,
    block: int,
    jobs: int,
    ns: int,
    cycles: int,
    baseline_v100: bool = False,
) -> str:
    """Recompute bench_bobcat.cpp per-block latency trace_hash (big-endian u64 serialization)."""
    payload = (
        struct.pack(">QQQ", block, ns, cycles)
        if baseline_v100
        else struct.pack(">QQQQ", block, jobs, ns, cycles)
    )
    return hashlib.sha256(cell.encode("ascii") + impl.encode("ascii") + payload).hexdigest()


# Keep the deterministic schema domain independent of the display label.
QUALITY_SCHEMA = 2
EXTENDED_SPLIT = "release_extended"

# Independently pinned canonical (jobs, bytes_out, output_hash) execution & output identities across all
# 60 release/release_extended (cell, impl) latency pairs at full release scale=6.
PINNED_RELEASE_LATENCY_EXECUTIONS: Dict[Tuple[str, str], Tuple[int, str, str]] = {
    ("A_quantize_128_q12_q8", "bobcat"): (4800, "256", "cfbdad0732273763e44184dd81fcd0ff7b00522323804ee8a0cbf341d2e9e63c"),
    ("A_quantize_128_q12_q8", "ref_quantize_scalar"): (2400, "256", "8001da22af08bb2e9791bdfa162b6cfd3833bc89e04a721f7f3f5ec71ed7624b"),
    ("A_verify_64cand_cell", "bobcat"): (3600, "32", "c498d1c4053daee783e5ef4f6de976ad76d8b57a25632796614e3e11ac51a9c0"),
    ("A_verify_64cand_cell", "ref_verifier_scalar"): (1800, "8", "014b45fdf44172e9e8d4bbad8ac57824f9ed724680b6d82f8db5df17c3b678eb"),
    ("A_verify_64cand_analytic", "bobcat"): (3600, "32", "054a4728ee5626c643a35a0b7cb7e078847ef15d1fcbe718595085422db2184e"),
    ("A_verify_64cand_analytic", "ref_verifier_scalar"): (1800, "8", "014b45fdf44172e9e8d4bbad8ac57824f9ed724680b6d82f8db5df17c3b678eb"),
    ("A_rs1b_qr_26_19_b1", "bobcat"): (3000, "26", "008fa47b3f81886e1243de75e59d2822ea477c70a087b283bebb6989456db4a4"),
    ("A_rs1b_qr_26_19_b1", "ref_rs_bm_scalar"): (480, "26", "008fa47b3f81886e1243de75e59d2822ea477c70a087b283bebb6989456db4a4"),
    ("A_rs1b_qr_26_19_b64", "bobcat"): (46080, "26", "d002af9244f19b075fd35c7eb5f0d2cf58d7e7ebecaee7722673aef4ef190c6a"),
    ("A_rs1b_qr_26_19_b64", "ref_rs_bm_scalar"): (1536, "26", "d002af9244f19b075fd35c7eb5f0d2cf58d7e7ebecaee7722673aef4ef190c6a"),
    ("A_rs1b_qr_44_28_b1", "bobcat"): (3000, "44", "a5ea12e498b26caae08041ce9404f89caa5b881681090c7cbeb94697d470001a"),
    ("A_rs1b_qr_44_28_b1", "ref_rs_bm_scalar"): (480, "44", "a5ea12e498b26caae08041ce9404f89caa5b881681090c7cbeb94697d470001a"),
    ("A_rs1b_qr_44_28_b64", "bobcat"): (46080, "44", "d1602ba25a5067e41fb968df8aa7fbdbd7659fad9fb921a3edfaa1e2e7050895"),
    ("A_rs1b_qr_44_28_b64", "ref_rs_bm_scalar"): (1536, "44", "d1602ba25a5067e41fb968df8aa7fbdbd7659fad9fb921a3edfaa1e2e7050895"),
    ("A_rs1b_dm_60_36_b1", "bobcat"): (3000, "60", "ee4b2df73ead3321f597f0bb74b5f54fa5ba8a7af3ee53a2c6ffe91049c67238"),
    ("A_rs1b_dm_60_36_b1", "ref_rs_bm_scalar"): (480, "60", "ee4b2df73ead3321f597f0bb74b5f54fa5ba8a7af3ee53a2c6ffe91049c67238"),
    ("A_rs1b_dm_60_36_b64", "bobcat"): (46080, "60", "871201e9e55761d9fb48e1e3f7eb7e9d88c2c1bcedb0babb303d7e86ed3ab65e"),
    ("A_rs1b_dm_60_36_b64", "ref_rs_bm_scalar"): (1536, "60", "871201e9e55761d9fb48e1e3f7eb7e9d88c2c1bcedb0babb303d7e86ed3ab65e"),
    ("A_rs1b_cimbar_155_125_b1", "bobcat"): (3000, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_cimbar_155_125_b1", "ref_rs_bm_scalar"): (480, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_cimbar_155_125_b64", "bobcat"): (46080, "155", "151a1e8e17000e3d7941552daec0732575d4c77d7c857c47090a6986c45f9aa5"),
    ("A_rs1b_cimbar_155_125_b64", "ref_rs_bm_scalar"): (1536, "155", "151a1e8e17000e3d7941552daec0732575d4c77d7c857c47090a6986c45f9aa5"),
    ("A_rs1b_cimbar_155_125_clean_b1", "bobcat"): (4800, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_cimbar_155_125_clean_b1", "ref_rs_bm_scalar"): (720, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_cimbar_155_125_clean_b64", "bobcat"): (76800, "155", "151a1e8e17000e3d7941552daec0732575d4c77d7c857c47090a6986c45f9aa5"),
    ("A_rs1b_cimbar_155_125_clean_b64", "ref_rs_bm_scalar"): (3072, "155", "151a1e8e17000e3d7941552daec0732575d4c77d7c857c47090a6986c45f9aa5"),
    ("A_rs1b_soft_cimbar_155_125", "bobcat"): (480, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_soft_cimbar_155_125", "ref_rs_chase64_scalar"): (24, "155", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    ("A_rs1b_soft_qr_44_28", "bobcat"): (720, "44", "a6c095132d213a75c45413cfca9ba24daa8418572d55cc171e3e4cc0deb5ce48"),
    ("A_rs1b_soft_qr_44_28", "ref_rs_chase64_scalar"): (48, "44", "a6c095132d213a75c45413cfca9ba24daa8418572d55cc171e3e4cc0deb5ce48"),
    ("A_qr_header_format_2copy", "bobcat"): (3600, "1", "2b4c342f5433ebe591a1da77e013d1b72475562d48578dca8b84bac6651c3cb9"),
    ("A_qr_header_format_2copy", "ref_qr_ml_scalar"): (1200, "1", "2b4c342f5433ebe591a1da77e013d1b72475562d48578dca8b84bac6651c3cb9"),
    ("A_golay_m17_soft_ml", "bobcat"): (4800, "2", "c04f8ce33a1a8eb12c5b6da4a1c7f527db746003b4cc81ed7adb7e23197d47ca"),
    ("A_golay_m17_soft_ml", "ref_golay_ml4096_scalar"): (120, "2", "c04f8ce33a1a8eb12c5b6da4a1c7f527db746003b4cc81ed7adb7e23197d47ca"),
    ("K_golay_turyn_ml", "bobcat"): (24000, "2", "4ba4cc2309083f697d1f1095dc54774379f660c90cc2acdd836c4f78bdd7ebe3"),
    ("K_golay_turyn_ml", "ref_golay_ml4096_scalar"): (120, "2", "c04f8ce33a1a8eb12c5b6da4a1c7f527db746003b4cc81ed7adb7e23197d47ca"),
    ("A_viterbi_k7_1024_l1", "bobcat"): (480, "128", "44b64efbfdbb8cb1ad12a470b2b464da90e9bcb51106e2e44fe72f54df5cea1b"),
    ("A_viterbi_k7_1024_l1", "ref_viterbi_k7_scalar"): (36, "128", "44b64efbfdbb8cb1ad12a470b2b464da90e9bcb51106e2e44fe72f54df5cea1b"),
    ("A_wava_k9_64_4pass", "bobcat"): (720, "8", "55c53f5d490297900cefa825d0c8e8e9532ee8a118abe7d8570762cd38be9818"),
    ("A_wava_k9_64_4pass", "ref_wava_k9_scalar"): (48, "8", "55c53f5d490297900cefa825d0c8e8e9532ee8a118abe7d8570762cd38be9818"),
    ("A_mlse_fm0_128", "bobcat"): (1800, "16", "58bfaec6ef295090caffa9cabd7f754bf74bd4fb74b8fc2aadc78a918b745b1e"),
    ("A_mlse_fm0_128", "ref_mlse_fm0_scalar"): (360, "16", "58bfaec6ef295090caffa9cabd7f754bf74bd4fb74b8fc2aadc78a918b745b1e"),
    ("A_osd_ebch128_ord2", "bobcat"): (600, "8", "af77ffdab817c17e7c062c04cf8280b18058778209630ea28912213bf1cbd03c"),
    ("A_osd_ebch128_ord2", "ref_osd_ebch128_scalar"): (24, "8", "af77ffdab817c17e7c062c04cf8280b18058778209630ea28912213bf1cbd03c"),
    ("A_osd_ebch128_ord3", "bobcat"): (72, "8", "af77ffdab817c17e7c062c04cf8280b18058778209630ea28912213bf1cbd03c"),
    ("K_osd_qr1h_ord2", "bobcat"): (480, "9", "cd85590a95b09fdbc12a6d5aae3c488bd98f9dbc3c48821193d978194db050cf"),
    ("K_osd_qr1h_ord2", "ref_osd_qr1h_scalar"): (36, "9", "cd85590a95b09fdbc12a6d5aae3c488bd98f9dbc3c48821193d978194db050cf"),
    ("A_ldpc_ft8_bp25", "bobcat"): (480, "10", "b1a37b57b6af468197b3cd1b9a308ceeafa3046398163d096869028edd9871d0"),
    ("A_ldpc_ft8_bp25", "ref_ft8_bp25_float"): (36, "22", "09d459a9f6cbeb76b7db2ac9d570cf51c2da4228dca3b36082eff18e3adbbb66"),
    ("A_ldpc_ft8_bp25_multi", "bobcat"): (300, "10", "b1a37b57b6af468197b3cd1b9a308ceeafa3046398163d096869028edd9871d0"),
    ("A_ldpc_ft8_bp25_multi", "ref_ft8_bp25_float"): (36, "22", "09d459a9f6cbeb76b7db2ac9d570cf51c2da4228dca3b36082eff18e3adbbb66"),
    ("A_ldpc_ft8_osd2", "bobcat"): (180, "10", "b1a37b57b6af468197b3cd1b9a308ceeafa3046398163d096869028edd9871d0"),
    ("A_ldpc_tc128_osd3", "bobcat"): (72, "8", "116c3649ea95b8a60fb1e6d37abeb468bb9ba7a8fe70575485f2f5d83b6c7e81"),
    ("A_ldpc_datac0_osd2", "bobcat"): (120, "14", "ab107f1bd632d3c3f5c724a99d024f7faa033f33c07696384b604bfe78ac352d"),
    ("A_vara_qrn_16x32", "bobcat"): (1800, "1024", "305f488dcc961d4cb86cb5386b380296be1b53f64a7328d0e43bafec58eea217"),
    ("A_vara_qrn_16x32", "ref_qrn_scalar"): (480, "1024", "305f488dcc961d4cb86cb5386b380296be1b53f64a7328d0e43bafec58eea217"),
    ("A_vara_ir_k512_2rv", "bobcat"): (120, "54", "b32836e84c01365ab4d5dbd82a49e2f413ba5b831426345e5df39cb64e598df0"),
    ("A_ble_s2_128_l8", "bobcat"): (240, "16", "ec39dee324f36a5f78c98bda146c52e53b8699c9d0fe02240cd6fcf31a23f4af"),
    ("A_rfid_epc_fm0_l16", "bobcat"): (240, "14", "f8d7dc6bcb1fc483f31fffbdde249ab3ccff74478b9623e2458ecda2a8ca9fb0"),
    ("A_adsb_df17_repair", "bobcat"): (360, "14", "ec4b9fc05b74f8f917d766a18940e56fff55c9ab9ef2219910d6c53daf6da135"),
}

# Independently pinned quality SNR grid & aggregated per-point exposure inventory across all 20 release pairs:
# pair -> (snr_min_cdb, snr_max_basic_cdb, snr_max_extended_cdb, snr_step_cdb, frames_per_pt, tx_bits_per_pt, rounds_per_pt)
# Defeats self-compared frame-doubling or SNR-point deletion.
PINNED_RELEASE_QUALITY_EXPOSURE: Dict[str, Tuple[int, int, int, int, int, int, int]] = {
    "P_adsb_df17":           (400, 1150, 1150, 50, 4500,  504000, 4500),
    "P_ble_s2_l8":           (300, 1200, 1200, 75, 4500, 2727000, 4500),
    "P_golay_m17":           (150,  750,  750, 50, 4500,  108000, 4500),
    "P_golay_m17_search":    (150,  750,  750, 50, 4500,  108000, 4500),
    "P_golay_m17_public_np": (150,  750,  750, 50, 4500,  108000, 4500),
    "P_ldpc_datac0":         (100,  450,  550, 50, 4500, 1152000, 4500),
    "P_ldpc_ft8":            (100,  500,  500, 50, 4500,  783000, 4500),
    "P_ldpc_msk80":          (200,  600,  600, 50, 4500,  576000, 4500),
    "P_ldpc_tc128":          (100,  550,  550, 50, 4500,  576000, 4500),
    "P_mlse_fm0":            (500, 1250, 1250, 50, 4500, 1152000, 4500),
    "P_osd_ebch128":         (100,  600,  600, 50, 4500,  576000, 4500),
    "P_osd_qr1h":            (150,  850,  850, 50, 4500,  936000, 4500),
    "P_pocsag32":            (250,  800,  800, 50, 4500,  144000, 4500),
    "P_qr_format_2copy":     (100,  850,  850, 50, 4500,  135000, 4500),
    "P_qr_version_2copy":    (100,  750,  750, 50, 4500,  162000, 4500),
    "P_rfid_epc_l16":        (550, 1375, 1375, 75, 4500, 1152000, 4500),
    "P_rs1b_qr44":           (350,  900,  900, 50, 4500, 1584000, 4500),
    "P_vara_ctrl_wava":      (150,  850,  850, 50, 4500,  576000, 4500),
    "P_viterbi_k7":          (150,  750,  750, 50, 4500, 1350000, 4500),
    "P_wava_k9":             (100,  800,  800, 50, 4500,  576000, 4500),
}

# Canonical 512-case vara_hf_ir_ctrl_qrn_fs digests ():
# input_hash serializes QRN geometry + floor_q24 + nominal_q24 + VARA frame config + all 7 signal arrays.
PINNED_QRN_FS_512_INPUT_HASH = "c6afa55287e521e02114a79e526055d45f0bb7270822bf6d590f6016d3e577f9"
PINNED_QRN_FS_512_ORACLE_HASH = "c53371872e8d7b1f6dc7bfd281bf3f42f9aedb7c6b2e800e31e6052139fd75be"

# SHA-256 of the decoded 9-byte QR-1H payload {0x51,0x52,0x31,0x48,0x4F,0x53,0x44,0x32,0x21}.
PINNED_K_OSD_QR1H_ORD2_OUTPUT_HASH = "cd85590a95b09fdbc12a6d5aae3c488bd98f9dbc3c48821193d978194db050cf"

# Independently pinned canonical (pair, scope, profile, batch, input_bits, input_hash) workload identities
# across all 34 release latency cells (& — defeats joint baseline+candidate substitution!).
PINNED_RELEASE_LATENCY_WORKLOADS: Dict[str, Tuple[str, str, str, str, str, str]] = {
    "A_quantize_128_q12_q8": ("L_quantize_128", "A", "quantize_128", "1", "2048", "405f7cc8b665af6cd2fecfbfd176bc90a6778090355f7240f46c274b26b7f00e"),
    "A_verify_64cand_cell": ("L_verify_64", "A", "verify_64cand", "1", "4096", "8a2e33722c7595f264d7a55b8bf5dde148151b2e3f9cac29276b941a34f7f9a3"),
    "A_verify_64cand_analytic": ("L_verify_64_analytic", "A", "verify_64cand_analytic", "1", "4096", "8a2e33722c7595f264d7a55b8bf5dde148151b2e3f9cac29276b941a34f7f9a3"),
    "A_rs1b_qr_26_19_b1": ("L_rs_qr26_b1", "A", "rs_qr_26_19", "1", "208", "708440a8bd26be88ffa10fff94af2ef2a249bad044d3760ba8319093ee0dc7db"),
    "A_rs1b_qr_26_19_b64": ("L_rs_qr26_b64", "A", "rs_qr_26_19", "64", "208", "283499808207046aabf6b178555dec95627e5b61d5c97c42ac945c64e31245a1"),
    "A_rs1b_qr_44_28_b1": ("L_rs_qr44_b1", "A", "rs_qr_44_28", "1", "352", "b587c8b6c1604862cea8179184cd7c18b21099d06ef1d460260c1c02de929dad"),
    "A_rs1b_qr_44_28_b64": ("L_rs_qr44_b64", "A", "rs_qr_44_28", "64", "352", "926c8349835f648eb99921e5b2b81786c96d569037466f4765583e003623bf30"),
    "A_rs1b_dm_60_36_b1": ("L_rs_dm60_b1", "A", "rs_dm_60_36", "1", "480", "f9a810cbf91bd288a37924da76ef07c7de97a3ce2d0da910b97e49dd7ad47b1c"),
    "A_rs1b_dm_60_36_b64": ("L_rs_dm60_b64", "A", "rs_dm_60_36", "64", "480", "dc7088e368e950095b7ebb2532107e0230315408e9223de2efbd0bd97ada9263"),
    "A_rs1b_cimbar_155_125_b1": ("L_rs_155_b1", "A", "rs_155_125", "1", "1240", "0278bff71f61350b41fe9199cdf6d2feb20151392f2ae3a8523f8906c420d42c"),
    "A_rs1b_cimbar_155_125_b64": ("L_rs_155_b64", "A", "rs_155_125", "64", "1240", "451f0a18a6aa6da60828f5c0e45589c83c7c76185dd2e99184d8300f93370537"),
    "A_rs1b_cimbar_155_125_clean_b1": ("L_rs_155_clean_b1", "A", "rs_155_125_clean", "1", "1240", "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"),
    "A_rs1b_cimbar_155_125_clean_b64": ("L_rs_155_clean_b64", "A", "rs_155_125_clean", "64", "1240", "151a1e8e17000e3d7941552daec0732575d4c77d7c857c47090a6986c45f9aa5"),
    "A_rs1b_soft_qr_44_28": ("L_rs_soft_44", "A", "rs_chase64_44_28", "1", "352", "7626d49cdae22e10f52656492c0b6c6cc185ba84749d2b045d5c7a7fd0e1b3f1"),
    "A_rs1b_soft_cimbar_155_125": ("L_rs_soft_155", "A", "rs_chase64_155_125_12weakbits", "1", "1240", "9f7d065596add64677c8fc0594ace979dd30c601d8cb74a35667a56a0cd80fd0"),
    "A_qr_header_format_2copy": ("L_qr_format", "A", "qr_format_2copy", "1", "30", "d214fee0b5e407da9601b42056acb102b3fa363dfbee189501fe29af454fee85"),
    "A_golay_m17_soft_ml": ("L_golay_m17", "A", "m17_golay_turyn_ml", "1", "24", "65e1485432bafb8711988459f695ff5b64096929c1f3fa0f8b24bc785ad5b7e9"),
    "K_golay_turyn_ml": ("L_k_golay_turyn", "K", "k_turyn_ml_24_12", "1", "24", "65e1485432bafb8711988459f695ff5b64096929c1f3fa0f8b24bc785ad5b7e9"),
    "A_viterbi_k7_1024_l1": ("L_viterbi_k7", "A", "viterbi_k7_1024", "1", "2060", "8590332ca06298c0761e0804b1e9ab304345e172c048f578e03b8b8f6d3f3794"),
    "A_wava_k9_64_4pass": ("L_wava_k9", "A", "wava_k9_64", "1", "128", "1943d8307e22aa87f11cca8eceaf7ae219887268bff530a03b4e9a3b78b1f535"),
    "A_mlse_fm0_128": ("L_mlse_fm0", "A", "mlse_fm0_128", "1", "256", "f46ebf710a7f6e96c37e2a713ec13d807859d830518e6d82dc7e27eda9e42be8"),
    "K_osd_qr1h_ord2": ("L_k_osd_qr1h_o2", "K", "k_qr1h_208_72_osd2", "1", "208", "a976687580152aeae42a189afa11fe980c39a04b51d5309db2a4fa0235a0ca07"),
    "A_osd_ebch128_ord2": ("L_osd_ebch128_o2", "A", "ebch128_osd2", "1", "128", "a8d764c2c82522eac92cec4a038b8ffb89dbdb74a8cb35a6965f7b10359ccdce"),
    "A_osd_ebch128_ord3": ("L_osd_ebch128_o3", "A", "ebch128_osd3", "1", "128", "a8d764c2c82522eac92cec4a038b8ffb89dbdb74a8cb35a6965f7b10359ccdce"),
    "A_ldpc_ft8_bp25": ("L_ldpc_ft8_bp", "A", "ldpc_ft8_bp25", "1", "174", "600659125015aafaedf78f8c50656660a6c8c6da3213caf59420892688322b86"),
    "A_ldpc_ft8_bp25_multi": ("L_ldpc_ft8_bp_multi", "A", "ldpc_ft8_bp25_multi", "1", "174", "b5863020b3ef87421deebf8b4b12f28a17fb2af3a49265973807007b182ad126"),
    "A_ldpc_ft8_osd2": ("L_ldpc_ft8_o2", "A", "ldpc_ft8_osd2", "1", "174", "efed6f2f28ae0c6efcc9c9c35476afc7a7f22df297fc09ae4665763c115c8721"),
    "A_ldpc_tc128_osd3": ("L_ldpc_tc128", "A", "ldpc_tc128_osd3", "1", "128", "e07c58c6d61c1b1a242117307695f8577542c4bd449aedaed8d53c22d083b78e"),
    "A_ldpc_datac0_osd2": ("L_ldpc_datac0", "A", "ldpc_datac0_osd2", "1", "256", "0caea417b6dfc204b96003c7550d9738c6e22cc0d35a491f26ae17090b7715df"),
    "A_vara_qrn_16x32": ("L_vara_qrn", "A", "vara_qrn_16x32", "1", "8192", "0ca4a70441061fe0d506c234c5d4d3aad11c5e7e185ec97408fd80da4072673d"),
    "A_vara_ir_k512_2rv": ("L_vara_ir512", "A", "vara_ir_k512_2rv", "1", "1664", "0b10add01fc8e6df7ce7dd6e89db53abdbcd839472ad9e2a5e61321f21fd6505"),
    "A_ble_s2_128_l8": ("L_ble_s2", "A", "ble_s2_128_l8", "1", "606", "4ac465f1262b51b254fd5193f5a0fc3f89e113c28541668bd880f66929c8bdef"),
    "A_rfid_epc_fm0_l16": ("L_rfid_epc", "A", "rfid_epc_fm0_l16", "1", "256", "e9b26de5a89ceab7b5ca78af4fb28f877ec8464579c9c5830acee13ea9bc64f3"),
    "A_adsb_df17_repair": ("L_adsb_df17", "A", "adsb_df17_112", "1", "112", "5806cf963622b07ad49a1dd19acf8dc8fe8bcb41f8b9799d6c6712ef75bd09c7"),
}


def deterministic_quality_seed_hash(pair: str, snr_cdb: int, split: str, shard: str = "0") -> str:
    if split == "release":
        domain = "release"
    elif split == EXTENDED_SPLIT:
        domain = f"release_v{QUALITY_SCHEMA}"
    else:
        raise ValueError(f"unknown quality split {split!r}")
    return hashlib.sha256(f"B1/quality/{pair}/{snr_cdb}/{domain}/{shard}".encode("ascii")).hexdigest()


# QA-owned mandatory release warm latency cells and built-in absolute ceilings (ns/job).
# Caller --floors may tighten (lower) any ceiling, never loosen it — including via :warm/:cold keys!
# Note on RS(155,125) & QR-H OSD-2 ceilings vs AGENTS.md:21 wording (queued for explicit user sign-off):
# - AGENTS.md:21 200 ns (B=1) and 3,200 ns / 50 ns/job (B=64) are enforced directly on 0-error clean
# operational cells A_rs1b_cimbar_155_125_clean_b1 (<= 200 ns) & A_rs1b_cimbar_155_125_clean_b64
# (<= 50 ns/job), while worst-case max-radius t=15 (15 errors/word + full syndrome & re-encode audit)
# A_rs1b_cimbar_155_125_b1 / _b64 are pinned at <= 475 ns and <= 97 ns/job (6,208 ns) matching
# published baseline 9980X @ 5.033 GHz results/latency.csv (450.5 ns and 92.43 ns/job).
# - K_golay_turyn_ml (<= 21.5 ns) and A_wava_k9_64_4pass / K_wava_k9_64_4pass (<= 4,160 ns) enforce
# AGENTS.md:21 verbatim; A_rs1b_soft_cimbar_155_125 (<= 7,200 ns, 12 weakened erroneous bits) and
# K_osd_qr1h_ord2 (<= 11,000 ns for full reliability sort + MRIP + reduced-matrix transpose + 34 nibble
# tables + 2,629 real order-2 proposals + encode_uG winner reconstruction @ 5.025 GHz vs ~47,500 ns
# scalar; perf_smoke's 5.49 us omitted table/tile generation) are
# explicitly approved by user sign-off in AGENTS.md:21 and docs/plans/BOBCAT_ROADMAP.md §5.2.
DEFAULT_RELEASE_MAX_NS_PER_JOB: Dict[str, decimal.Decimal] = {
    "A_quantize_128_q12_q8": decimal.Decimal("40"),
    "A_verify_64cand_cell": decimal.Decimal("350"),
    "A_verify_64cand_analytic": decimal.Decimal("350"),
    "A_rs1b_qr_26_19_b1": decimal.Decimal("200"),
    "A_rs1b_qr_26_19_b64": decimal.Decimal("50"),
    "A_rs1b_qr_44_28_b1": decimal.Decimal("320"),
    "A_rs1b_qr_44_28_b64": decimal.Decimal("50"),
    "A_rs1b_dm_60_36_b1": decimal.Decimal("420"),
    "A_rs1b_dm_60_36_b64": decimal.Decimal("60"),
    "A_rs1b_cimbar_155_125_clean_b1": decimal.Decimal("200"),
    "A_rs1b_cimbar_155_125_clean_b64": decimal.Decimal("50"),
    "A_rs1b_cimbar_155_125_b1": decimal.Decimal("475"),
    "A_rs1b_cimbar_155_125_b64": decimal.Decimal("97"),
    "A_rs1b_soft_qr_44_28": decimal.Decimal("4200"),
    "A_rs1b_soft_cimbar_155_125": decimal.Decimal("7200"),
    "A_qr_header_format_2copy": decimal.Decimal("800"),
    "A_golay_m17_soft_ml": decimal.Decimal("2200"),
    "K_golay_turyn_ml": decimal.Decimal("21.5"),
    "A_viterbi_k7_1024_l1": decimal.Decimal("11000"),
    "A_wava_k9_64_4pass": decimal.Decimal("4160"),
    "K_wava_k9_64_4pass": decimal.Decimal("4160"),
    "A_mlse_fm0_128": decimal.Decimal("1500"),
    "K_osd_qr1h_ord2": decimal.Decimal("11000"),
    "A_osd_ebch128_ord2": decimal.Decimal("18000"),
    "A_osd_ebch128_ord3": decimal.Decimal("95000"),
    "A_ldpc_ft8_bp25": decimal.Decimal("2500"),
    "A_ldpc_ft8_bp25_multi": decimal.Decimal("12000"),
    "A_ldpc_ft8_osd2": decimal.Decimal("3200"),
    "A_ldpc_tc128_osd3": decimal.Decimal("4200"),
    "A_ldpc_datac0_osd2": decimal.Decimal("4800"),
    "A_vara_qrn_16x32": decimal.Decimal("550"),
    "A_vara_ir_k512_2rv": decimal.Decimal("75000"),
    "A_ble_s2_128_l8": decimal.Decimal("5500"),
    "A_rfid_epc_fm0_l16": decimal.Decimal("18000"),
    "A_adsb_df17_repair": decimal.Decimal("7500"),
}

# QA-owned mandatory release latency cells (26 fixed + A_verify_64cand_{cell|analytic}, plus
# MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS on all non-baseline candidate SHAs.
MANDATORY_RELEASE_LATENCY_CELLS: Tuple[str, ...] = (
    "A_quantize_128_q12_q8",
    "A_rs1b_qr_26_19_b1",
    "A_rs1b_qr_26_19_b64",
    "A_rs1b_qr_44_28_b1",
    "A_rs1b_qr_44_28_b64",
    "A_rs1b_dm_60_36_b1",
    "A_rs1b_dm_60_36_b64",
    "A_rs1b_cimbar_155_125_b1",
    "A_rs1b_cimbar_155_125_b64",
    "A_rs1b_soft_qr_44_28",
    "A_qr_header_format_2copy",
    "A_golay_m17_soft_ml",
    "A_viterbi_k7_1024_l1",
    "A_wava_k9_64_4pass",
    "A_mlse_fm0_128",
    "A_osd_ebch128_ord2",
    "A_osd_ebch128_ord3",
    "A_ldpc_ft8_bp25",
    "A_ldpc_ft8_osd2",
    "A_ldpc_tc128_osd3",
    "A_ldpc_datac0_osd2",
    "A_vara_qrn_16x32",
    "A_vara_ir_k512_2rv",
    "A_ble_s2_128_l8",
    "A_rfid_epc_fm0_l16",
    "A_adsb_df17_repair",
)

# QA-owned mandatory matched incumbent implementations on warm primary latency cells.
MANDATORY_RELEASE_LATENCY_INCUMBENTS: Dict[str, str] = {
    "A_quantize_128_q12_q8": "ref_quantize_scalar",
    "A_rs1b_qr_26_19_b1": "ref_rs_bm_scalar",
    "A_rs1b_qr_26_19_b64": "ref_rs_bm_scalar",
    "A_rs1b_qr_44_28_b1": "ref_rs_bm_scalar",
    "A_rs1b_qr_44_28_b64": "ref_rs_bm_scalar",
    "A_rs1b_dm_60_36_b1": "ref_rs_bm_scalar",
    "A_rs1b_dm_60_36_b64": "ref_rs_bm_scalar",
    "A_rs1b_cimbar_155_125_b1": "ref_rs_bm_scalar",
    "A_rs1b_cimbar_155_125_b64": "ref_rs_bm_scalar",
    "A_rs1b_soft_qr_44_28": "ref_rs_chase64_scalar",
    "A_qr_header_format_2copy": "ref_qr_ml_scalar",
    "A_golay_m17_soft_ml": "ref_golay_ml4096_scalar",
    "A_viterbi_k7_1024_l1": "ref_viterbi_k7_scalar",
    "A_wava_k9_64_4pass": "ref_wava_k9_scalar",
    "A_mlse_fm0_128": "ref_mlse_fm0_scalar",
    "A_osd_ebch128_ord2": "ref_osd_ebch128_scalar",
    "A_ldpc_ft8_bp25": "ref_ft8_bp25_float",
    "A_vara_qrn_16x32": "ref_qrn_scalar",
}

# Dedicated non-baseline anchor & multi-iteration latency cells + matched incumbents.
MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS: Dict[str, str] = {
    "A_rs1b_cimbar_155_125_clean_b1": "ref_rs_bm_scalar",
    "A_rs1b_cimbar_155_125_clean_b64": "ref_rs_bm_scalar",
    "A_rs1b_soft_cimbar_155_125": "ref_rs_chase64_scalar",
    "K_golay_turyn_ml": "ref_golay_ml4096_scalar",
    "K_osd_qr1h_ord2": "ref_osd_qr1h_scalar",
    "A_ldpc_ft8_bp25_multi": "ref_ft8_bp25_float",
}

# QA-owned mandatory release quality pairs -> (expected_rival_impl, min_gain_db_at_fer_1e2).
# - Extended release_extended bundles enforce MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS directly:
# * P_golay_m17_search >= 1.80 dB (Spec Anchor 4,096-codeword Turyn ML search vs t=3 BDD; ~+1.99 dB)
# * P_golay_m17_public_np >= 1.50 dB (Roadmap §5.4 public H0 <= 2^-20 NP-gated M17 vs t=3 BDD; ~+1.91 dB)
# - Supplemental P_golay_m17 (>= 1.15 dB) measures pol_q1 (odds_bits=4, 16:1 runner-up posterior odds)
# against ungated 56.76%-H0-accept t=3 BDD (2M-frame Q8 asymptotic gain ~+1.273 dB; 4.5k-frame ~+1.22..1.25 dB).
# - P_ldpc_msk80 >= 0.20 dB matches docs/plans/BOBCAT_ROADMAP.md:1379 (measured ~+0.253 dB).
# Note on P_pocsag32: measured gain under odds_bits=2 + 32-bit syncword is +0.364 dB in
# release_extended (+0.423 dB in baseline) vs BOBCAT_ROADMAP.md:1368's 1.00 dB planning target; gated at
# >= 0.30 dB per explicit user sign-off in AGENTS.md:21 and docs/plans/BOBCAT_ROADMAP.md §5.4.
MANDATORY_RELEASE_QUALITY_PAIRS: Dict[str, Tuple[str, float]] = {
    "P_rs1b_qr44": ("ref_rs44_hard_t8", 0.35),
    "P_qr_format_2copy": ("ref_qr_hard_2copy", 1.80),
    "P_qr_version_2copy": ("ref_qr_ver_hard_2copy", 1.80),
    "P_golay_m17": ("ref_golay_hard_t3", 1.15),
    "P_pocsag32": ("ref_pocsag32_hard_t2", 0.30),
    "P_viterbi_k7": ("ref_viterbi_k7_hard", 1.10),
    "P_wava_k9": ("ref_wava_k9_hard", 2.50),
    "P_mlse_fm0": ("ref_fm0_halfslice", 2.00),
    "P_osd_qr1h": ("ref_rs_qr1h_hard_bdd", 4.00),
    "P_osd_ebch128": ("ref_ebch128_hard_t10", 2.00),
    "P_ldpc_ft8": ("ref_ft8_bp25", 0.50),
    "P_ldpc_msk80": ("ref_msk80_bp25", 0.20),
    "P_ldpc_tc128": ("ref_tc128_bp25", 0.70),
    "P_ldpc_datac0": ("ref_datac0_bp25", 0.25),
    "P_vara_ctrl_wava": ("ref_vara_ctrl_hard", 1.00),
    "P_ble_s2_l8": ("ref_ble_s2_hard_l1", 2.00),
    "P_rfid_epc_l16": ("ref_rfid_fm0_slicer", 3.00),
    "P_adsb_df17": ("ref_adsb_hard_crc24", 2.00),
}

MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS: Dict[str, Tuple[str, float]] = {
    "P_golay_m17_search": ("ref_golay_hard_t3", 1.80),
    "P_golay_m17_public_np": ("ref_golay_hard_t3_np", 1.50),
}

# Complete implied golden.csv ISA selector ladders from Auto's resolved active ISA,
# matching include/bobcat/bobcat.h, src/core/dispatch.cpp:compute_isa_bitmask, and bench_bobcat.cpp:kAllTiers.
IMPLIED_GOLDEN_ISA_LADDER: Dict[str, Tuple[str, ...]] = {
    "Scalar": ("Auto", "Scalar"),
    "SSSE3": ("Auto", "Scalar", "SSSE3"),
    "AVX2": ("Auto", "Scalar", "SSSE3", "AVX2"),
    "AVX2_GFNI": ("Auto", "Scalar", "SSSE3", "AVX2", "AVX2_GFNI"),
    "AVX512": ("Auto", "Scalar", "SSSE3", "AVX2", "AVX512"),
    "AVX512_GFNI": ("Auto", "Scalar", "SSSE3", "AVX2", "AVX2_GFNI", "AVX512", "AVX512_GFNI"),
    "NEON": ("Auto", "Scalar", "NEON"),
}

ALLOWED_GRID_TOP_KEYS: Tuple[str, ...] = (
    "version",
    "milestone",
    "min_blocks",
    "latency_cells",
    "quality_pairs",
    "alarm_cells",
    "golden_cells",
)

ALLOWED_GRID_LATENCY_ITEM_KEYS: Tuple[str, ...] = (
    "cell",
    "cache",
    "incumbent",
    "max_ns_per_job",
)

ALLOWED_GRID_QUALITY_ITEM_KEYS: Tuple[str, ...] = (
    "rival",
    "min_gain_db",
)


def _is_valid_json_number(val: Any) -> bool:
    if isinstance(val, bool) or not isinstance(val, (int, float, decimal.Decimal)):
        return False
    try:
        dv = decimal.Decimal(str(val)) if not isinstance(val, decimal.Decimal) else val
    except Exception:
        return False
    return dv.is_finite()


def validate_grid_object(obj: Any, label: str = "--grid") -> Optional[str]:
    if not isinstance(obj, dict):
        return f"{label} must be a JSON object"
    bad_keys = sorted(k for k in obj if k not in ALLOWED_GRID_TOP_KEYS)
    if bad_keys:
        return f"{label} contains unsupported keys {bad_keys}"
    if "version" in obj:
        v = obj["version"]
        if isinstance(v, bool) or not (isinstance(v, int) or (isinstance(v, str) and v.strip())):
            return f"{label}: 'version' must be an integer or non-empty string"
    if "milestone" in obj and (not isinstance(obj["milestone"], str) or not obj["milestone"].strip()):
        return f"{label}: 'milestone' must be a non-empty string"
    if "min_blocks" in obj and (
        not isinstance(obj["min_blocks"], int)
        or isinstance(obj["min_blocks"], bool)
        or obj["min_blocks"] <= 0
    ):
        return f"{label}: 'min_blocks' must be a positive integer"
    if "latency_cells" in obj:
        val = obj["latency_cells"]
        if not isinstance(val, list) or not all(isinstance(x, (str, dict)) for x in val):
            return f"{label}: 'latency_cells' must be a list of cell IDs or spec objects"
        for x in val:
            if isinstance(x, str):
                if not x.strip():
                    return f"{label}: empty string in 'latency_cells'"
            elif isinstance(x, dict):
                bad_lk = sorted(k for k in x if k not in ALLOWED_GRID_LATENCY_ITEM_KEYS)
                if bad_lk:
                    return f"{label}: unsupported keys {bad_lk} in 'latency_cells' entry"
                if not isinstance(x.get("cell"), str) or not x["cell"].strip():
                    return f"{label}: object in 'latency_cells' missing non-empty string 'cell'"
                if "cache" in x and x["cache"] not in ("warm", "cold"):
                    return f"{label}: 'latency_cells' entry '{x['cell']}' has invalid cache '{x['cache']}'"
                if "incumbent" in x and (not isinstance(x["incumbent"], str) or not x["incumbent"].strip()):
                    return f"{label}: 'latency_cells' entry '{x['cell']}' has non-string or empty 'incumbent'"
                if "max_ns_per_job" in x:
                    mx_v = x["max_ns_per_job"]
                    if not _is_valid_json_number(mx_v) or (mx_v if isinstance(mx_v, decimal.Decimal) else decimal.Decimal(str(mx_v))) <= 0:
                        return f"{label}: 'latency_cells' entry '{x['cell']}' has invalid 'max_ns_per_job'"
    for lkey in ("alarm_cells", "golden_cells"):
        if lkey in obj:
            val = obj[lkey]
            if not isinstance(val, list) or not all(isinstance(x, (str, dict)) for x in val):
                return f"{label}: '{lkey}' must be a list of cell IDs or spec objects"
            for x in val:
                if isinstance(x, str):
                    if not x.strip():
                        return f"{label}: empty string in '{lkey}'"
                elif isinstance(x, dict):
                    bad_ak = sorted(k for k in x if k != "cell")
                    if bad_ak:
                        return f"{label}: unsupported keys {bad_ak} in '{lkey}' entry"
                    if not isinstance(x.get("cell"), str) or not x["cell"].strip():
                        return f"{label}: object in '{lkey}' missing non-empty string 'cell'"
    if "quality_pairs" in obj:
        qp = obj["quality_pairs"]
        if not isinstance(qp, (list, dict)):
            return f"{label}: 'quality_pairs' must be a list or object"
        if isinstance(qp, list) and not all(isinstance(x, str) and x.strip() for x in qp):
            return f"{label}: 'quality_pairs' list must contain non-empty strings"
        if isinstance(qp, dict):
            for pk, pv in qp.items():
                if not isinstance(pk, str) or not pk.strip():
                    return f"{label}: empty pair key in 'quality_pairs'"
                if isinstance(pv, dict):
                    bad_qk = sorted(k for k in pv if k not in ALLOWED_GRID_QUALITY_ITEM_KEYS)
                    if bad_qk:
                        return f"{label}: unsupported keys {bad_qk} in quality pair '{pk}'"
                    if "rival" in pv and (not isinstance(pv["rival"], str) or not pv["rival"].strip()):
                        return f"{label}: quality pair '{pk}' has non-string or empty 'rival'"
                    if "min_gain_db" in pv and not _is_valid_json_number(pv["min_gain_db"]):
                        return f"{label}: quality pair '{pk}' has invalid numeric 'min_gain_db'"
                elif not _is_valid_json_number(pv):
                    return f"{label}: invalid spec for quality pair '{pk}'"
    return None


def load_and_validate_grid_file(grid_path: Path) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    if not grid_path.is_file():
        return None, f"missing --grid {grid_path}"
    try:
        obj = json.loads(grid_path.read_text(encoding="utf-8"), parse_float=decimal.Decimal)
    except Exception as exc:
        return None, f"malformed JSON in --grid {grid_path}: {exc}"
    v_err = validate_grid_object(obj, f"--grid {grid_path}")
    if v_err is not None:
        return None, v_err
    return obj, None

def _pava_nonincreasing(ys: Sequence[float], weights: Sequence[float]) -> List[float]:
    blocks: List[List[float]] = []
    for y, w in zip(ys, weights):
        blocks.append([-y * w, w, 1.0])
        while len(blocks) >= 2 and (blocks[-2][0] / blocks[-2][1]) > (blocks[-1][0] / blocks[-1][1]):
            blocks[-2][0] += blocks[-1][0]
            blocks[-2][1] += blocks[-1][1]
            blocks[-2][2] += blocks[-1][2]
            blocks.pop()
    res: List[float] = []
    for wsum, wtot, cnt in blocks:
        val = -(wsum / wtot)
        res.extend([val] * int(round(cnt)))
    return res


def _estimate_fer_crossing_db(
    snrs_db: Sequence[float],
    errors_cnt: Sequence[int],
    frames_cnt: Sequence[int],
    target_fer: float = 0.01,
) -> Optional[float]:
    if len(snrs_db) < 2:
        return None
    adj_fers = [(e + 0.5) / (n + 1.0) for e, n in zip(errors_cnt, frames_cnt)]
    weights = [float(n) for n in frames_cnt]
    smooth = _pava_nonincreasing(adj_fers, weights)
    if not (smooth[0] >= target_fer >= smooth[-1]):
        return None
    log_t = math.log10(target_fer)
    for i in range(len(snrs_db) - 1):
        f0, f1 = smooth[i], smooth[i + 1]
        if f0 >= target_fer >= f1:
            l0 = math.log10(max(f0, 1e-9))
            l1 = math.log10(max(f1, 1e-9))
            if abs(l1 - l0) < 1e-12:
                return 0.5 * (snrs_db[i] + snrs_db[i + 1])
            frac = (log_t - l0) / (l1 - l0)
            return snrs_db[i] + frac * (snrs_db[i + 1] - snrs_db[i])
    return None


def evaluate_csv_bundle(
    base_csvs: Dict[str, str],
    cand_csvs: Dict[str, str],
    floors: Dict[str, Any],
    max_reg_pct: decimal.Decimal,
    cell_registry: Optional[Dict[int, CellRegEntry]] = None,
    expected_h0_sha: Optional[str] = None,
    require_release_inventory: bool = True,
    grid: Optional[Dict[str, Any]] = None,
    allow_cross_host: bool = False,
) -> List[str]:
    errors: List[str] = []
    if not max_reg_pct.is_finite() or max_reg_pct < decimal.Decimal("0") or max_reg_pct > decimal.Decimal("5"):
        return [f"--max-regression-pct {max_reg_pct} outside finite [0, 5]"]
    if grid is not None:
        g_schema_err = validate_grid_object(grid, "--grid")
        if g_schema_err is not None:
            return [g_schema_err]

    active_registry = _default_registered_cells() if cell_registry is None else cell_registry
    base_file_shas: Dict[str, Set[str]] = {}
    cand_file_shas: Dict[str, Set[str]] = {}

    # Two-sided bundle-level release_extended detection: independently classifies both
    # baseline and candidate bundles so neither side can evade release_extended mandatory suites by omitting rows.
    def _bundle_is_release_extended(bundle_map: Dict[str, str], side_tag: str) -> bool:
        for pre_name, pre_cols in (
            ("latency.csv", LATENCY_COLS),
            ("quality.csv", QUALITY_COLS),
            ("alarms.csv", ALARMS_COLS),
            ("golden.csv", GOLDEN_COLS),
        ):
            if pre_name not in bundle_map:
                continue
            pre_rows, pre_err = _parse_csv_strict(bundle_map[pre_name], pre_cols, f"{side_tag}/{pre_name}")
            if pre_err:
                continue
            pre_shas = {r["sha"].strip() for r in pre_rows if "sha" in r}
            if pre_name == "latency.csv":
                if (pre_shas and pre_shas != {RELEASE_BASELINE_SHA64}) or any(
                    r["cell"] in MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS or r["cell"] == "A_verify_64cand_analytic"
                    for r in pre_rows
                ):
                    return True
            elif pre_name == "quality.csv":
                if (pre_shas and pre_shas != {RELEASE_BASELINE_SHA64}) or any(
                    r.get("split") == EXTENDED_SPLIT or r.get("pair") in MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS
                    for r in pre_rows
                ):
                    return True
            elif pre_name == "alarms.csv":
                if (pre_shas and not pre_shas.issubset(set(RELEASE_BASELINE_ALARM_SHAS))) or any(
                    r.get("cell") == "H0_golay_m17_public_np" for r in pre_rows
                ):
                    return True
            elif pre_name == "golden.csv":
                if (pre_shas and pre_shas != {RELEASE_BASELINE_SHA64}) or any(
                    r.get("fixture_set") == "vara_hf_ir_ctrl_qrn_fs" for r in pre_rows
                ):
                    return True
        return False

    base_is_release_extended = _bundle_is_release_extended(base_csvs, "baseline") if require_release_inventory else False
    cand_is_release_extended = _bundle_is_release_extended(cand_csvs, "candidate") if require_release_inventory else False

    def _extract_latency_auto_isas(bundle_map: Dict[str, str], side_tag: str) -> Set[str]:
        if "latency.csv" not in bundle_map:
            return set()
        l_rows, l_err = _parse_csv_strict(bundle_map["latency.csv"], LATENCY_COLS, f"{side_tag}/latency.csv")
        if l_err:
            return set()
        return {
            r["active"].strip()
            for r in l_rows
            if r.get("impl", "").strip() == "bobcat" and r.get("selector", "").strip() == "Auto"
        }

    base_lat_auto_isas = _extract_latency_auto_isas(base_csvs, "baseline") if require_release_inventory else set()
    cand_lat_auto_isas = _extract_latency_auto_isas(cand_csvs, "candidate") if require_release_inventory else set()

    for req_name, cols in (
        ("latency.csv", LATENCY_COLS),
        ("quality.csv", QUALITY_COLS),
        ("alarms.csv", ALARMS_COLS),
        ("golden.csv", GOLDEN_COLS),
    ):
        if req_name not in cand_csvs or req_name not in base_csvs:
            errors.append(f"Missing required CSV '{req_name}' in baseline or candidate bundle")
            continue
        b_rows, b_err = _parse_csv_strict(base_csvs[req_name], cols, f"baseline/{req_name}")
        c_rows, c_err = _parse_csv_strict(cand_csvs[req_name], cols, f"candidate/{req_name}")
        errors.extend(b_err)
        errors.extend(c_err)
        if b_err or c_err:
            continue
        b_shas = {r["sha"] for r in b_rows if "sha" in r}
        c_shas = {r["sha"] for r in c_rows if "sha" in r}
        base_file_shas[req_name] = b_shas
        cand_file_shas[req_name] = c_shas
        if len(b_shas) > 1:
            errors.append(
                f"baseline/{req_name}: mixed revision SHAs across rows ({sorted(b_shas)})"
            )
        if len(c_shas) > 1:
            errors.append(
                f"candidate/{req_name}: mixed revision SHAs across rows ({sorted(c_shas)})"
            )

        if req_name == "quality.csv":
            def _index_quality(
                rows: Sequence[Dict[str, str]], tag: str
            ) -> Tuple[Dict[Tuple[str, str, str, str], Dict[str, str]], Set[str]]:
                idx_map: Dict[Tuple[str, str, str, str], Dict[str, str]] = {}
                splits_seen: Set[str] = set()
                for r in rows:
                    frames = int(r["frames"])
                    corr = int(r["correct"])
                    rej = int(r["rejected"])
                    wrong = int(r["wrong"])
                    acks = int(r["acks"])
                    f_acks = int(r["false_acks"])
                    tx_bits = int(r["tx_bits"])
                    rounds = int(r["rounds"])
                    snr_i = int(r["snr_cdb"])
                    if frames <= 0 or corr < 0 or rej < 0 or wrong < 0 or corr + rej + wrong != frames:
                        errors.append(
                            f"{tag}/quality.csv cell {r['cell']}: invalid frame counts "
                            f"(frames={frames}, correct={corr}, rejected={rej}, wrong={wrong})"
                        )
                    if tx_bits < frames or rounds < frames:
                        errors.append(
                            f"{tag}/quality.csv cell {r['cell']}: invalid exposure counters "
                            f"(tx_bits={tx_bits}, rounds={rounds}, frames={frames})"
                        )
                    if f_acks > 0 or not (0 <= f_acks <= acks <= frames):
                        errors.append(f"{tag}/quality.csv cell {r['cell']}: invalid false_acks={f_acks} / acks={acks}")
                    sp = r.get("split", "")
                    if sp not in ("release", EXTENDED_SPLIT):
                        errors.append(f"{tag}/quality.csv cell {r['cell']}: invalid protocol split='{sp}'")
                    splits_seen.add(sp)
                    if not _is_valid_revision_sha64(r.get("sha", "")):
                        errors.append(f"{tag}/quality.csv cell {r['cell']}: invalid/zero 64-hex sha='{r.get('sha', '')}'")
                    for hfield in ("seed_hash", "input_hash", "decisions_hash"):
                        hv = r.get(hfield, "")
                        if not _is_valid_digest_hex64(hv):
                            errors.append(f"{tag}/quality.csv cell {r['cell']}: invalid/zero 64-hex {hfield}='{hv}'")
                    if require_release_inventory and sp in ("release", EXTENDED_SPLIT):
                        exp_q_seed = deterministic_quality_seed_hash(r["pair"], snr_i, sp, r["shard"])
                        if r.get("seed_hash", "") != exp_q_seed:
                            errors.append(
                                f"{tag}/quality.csv ({r['pair']}, {r['impl']}, {snr_i}, {r['shard']}): "
                                f"seed_hash {r.get('seed_hash', '')} != deterministic B1 seed {exp_q_seed}"
                            )
                        if r.get("decisions_hash", "") in (r.get("seed_hash", ""), r.get("input_hash", "")):
                            errors.append(
                                f"{tag}/quality.csv cell {r['cell']}: degenerate decisions_hash colliding with seed/input"
                            )
                        if r["pair"] in PINNED_RELEASE_QUALITY_EXPOSURE and (
                            r["snr_cdb"] != str(snr_i) or r["cell"] != f"{r['pair']}_{snr_i}"
                        ):
                            errors.append(
                                f"{tag}/quality.csv ({r['pair']}, {r['impl']}, {r['snr_cdb']}, {r['shard']}): "
                                f"non-canonical (cell, snr_cdb)=('{r['cell']}', '{r['snr_cdb']}') != "
                                f"('{r['pair']}_{snr_i}', '{snr_i}')"
                            )
                    key = (r["cell"], r["impl"], r["snr_cdb"], r["shard"])
                    if key in idx_map:
                        errors.append(f"{tag}/quality.csv: duplicate row key {key}")
                    idx_map[key] = r
                if len(splits_seen) > 1:
                    errors.append(f"{tag}/quality.csv: mixed channel-generation protocol splits {sorted(splits_seen)}")
                if require_release_inventory:
                    is_extended_split = EXTENDED_SPLIT in splits_seen
                    exp_agg: Dict[Tuple[str, str, int], List[int]] = {}
                    shards_by_pt: Dict[Tuple[str, str, int], Set[str]] = {}
                    snrs_by_pair_impl: Dict[Tuple[str, str], Set[int]] = {}
                    for r in rows:
                        p_id = r["pair"]
                        im_id = r["impl"]
                        s_i = int(r["snr_cdb"])
                        snrs_by_pair_impl.setdefault((p_id, im_id), set()).add(s_i)
                        shards_by_pt.setdefault((p_id, im_id, s_i), set()).add(r["shard"].strip())
                        acc_e = exp_agg.setdefault((p_id, im_id, s_i), [0, 0, 0])
                        acc_e[0] += int(r["frames"])
                        acc_e[1] += int(r["tx_bits"])
                        acc_e[2] += int(r["rounds"])
                    for (p_id, im_id), obs_snrs in sorted(snrs_by_pair_impl.items()):
                        if p_id not in PINNED_RELEASE_QUALITY_EXPOSURE:
                            continue
                        s_min, s_max1, s_max2, s_step, exp_fr, exp_tx, exp_rn = PINNED_RELEASE_QUALITY_EXPOSURE[p_id]
                        exp_snrs = set(range(s_min, (s_max2 if is_extended_split else s_max1) + 1, s_step))
                        if obs_snrs != exp_snrs:
                            errors.append(
                                f"{tag}/quality.csv ({p_id}, {im_id}): SNR grid {sorted(obs_snrs)} != "
                                f"pinned release SNR grid {sorted(exp_snrs)}"
                            )
                        for s_i in sorted(obs_snrs):
                            sh_set = shards_by_pt[(p_id, im_id, s_i)]
                            exp_sh_set = {str(k) for k in range(len(sh_set))}
                            if sh_set != exp_sh_set:
                                errors.append(
                                    f"{tag}/quality.csv ({p_id}, {im_id}, {s_i}): non-contiguous shard IDs {sorted(sh_set)}"
                                )
                            got_tot = tuple(exp_agg[(p_id, im_id, s_i)])
                            if got_tot != (exp_fr, exp_tx, exp_rn):
                                errors.append(
                                    f"{tag}/quality.csv ({p_id}, {im_id}, {s_i}): aggregated exposure "
                                    f"(frames, tx_bits, rounds)={got_tot} != pinned {(exp_fr, exp_tx, exp_rn)}"
                                )
                return idx_map, splits_seen

            b_q, b_q_splits = _index_quality(b_rows, "baseline")
            c_q, c_q_splits = _index_quality(c_rows, "candidate")
            for qk, br in b_q.items():
                if qk not in c_q:
                    errors.append(f"quality.csv: missing baseline row {qk} in candidate")
                    continue
                cr = c_q[qk]
                if cr["split"] != br["split"]:
                    errors.append(
                        f"quality.csv {qk}: channel protocol split '{cr['split']}' != baseline '{br['split']}'"
                    )
                if cr["seed_hash"] != br["seed_hash"]:
                    errors.append(
                        f"quality.csv {qk}: seed_hash '{cr['seed_hash']}' != baseline '{br['seed_hash']}'"
                    )
                if cr["input_hash"] != br["input_hash"]:
                    errors.append(
                        f"quality.csv {qk}: input_hash '{cr['input_hash']}' != baseline '{br['input_hash']}'"
                    )
                b_fr, c_fr = int(br["frames"]), int(cr["frames"])
                b_tx, c_tx = int(br["tx_bits"]), int(cr["tx_bits"])
                b_rn, c_rn = int(br["rounds"]), int(cr["rounds"])
                b_co, c_co = int(br["correct"]), int(cr["correct"])
                b_wr, c_wr = int(br["wrong"]), int(cr["wrong"])
                if c_fr < b_fr:
                    errors.append(f"quality.csv {qk}: candidate frames {c_fr} < baseline {b_fr}")
                if (
                    cr["split"] == br["split"]
                    or cr["input_hash"] == br["input_hash"]
                    or cr["seed_hash"] == br["seed_hash"]
                ):
                    if c_fr != b_fr or c_tx != b_tx or c_rn != b_rn:
                        errors.append(
                            f"quality.csv {qk}: immutable shard exposure changed under matching provenance/split "
                            f"(frames {b_fr}->{c_fr}, tx_bits {b_tx}->{c_tx}, rounds {b_rn}->{c_rn})"
                        )
                # Unchanged per-frame decisions_hash strictly binds all reported outcome counters!
                if cr["decisions_hash"] == br["decisions_hash"]:
                    for out_col in ("frames", "correct", "rejected", "wrong", "acks", "false_acks"):
                        if int(cr[out_col]) != int(br[out_col]):
                            errors.append(
                                f"quality.csv {qk}: outcome counter '{out_col}' changed ({br[out_col]}->{cr[out_col]}) "
                                f"under unchanged decisions_hash '{cr['decisions_hash']}'"
                            )
                if b_fr > 0 and c_fr > 0:
                    if c_wr * b_fr > b_wr * c_fr:
                        errors.append(f"quality.csv {qk}: wrong-frame rate regressed ({c_wr}/{c_fr} > {b_wr}/{b_fr})")
                    if c_co * b_fr < b_co * c_fr:
                        errors.append(f"quality.csv {qk}: correct-frame rate regressed ({c_co}/{c_fr} < {b_co}/{b_fr})")

            # Bidirectional baseline/candidate point-set parity when protocol split matches
            # (permitting ONLY exact approved MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS shard-0 rows with canonical
            # cell, SNR grid point, and implementation identities on additive baseline -> release_extended migration)!
            if b_q_splits and c_q_splits == b_q_splits:
                allowed_mig_q_pairs = (
                    dict(MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS)
                    if (require_release_inventory and not base_is_release_extended and cand_is_release_extended)
                    else {}
                )
                is_cand_extended_split = EXTENDED_SPLIT in c_q_splits

                def _is_exempt_extended_mig_q_key(qk_cand: Tuple[str, str, str, str]) -> bool:
                    cr_cand = c_q[qk_cand]
                    p_id = cr_cand["pair"]
                    if p_id not in allowed_mig_q_pairs:
                        return False
                    if qk_cand[3] != "0" or cr_cand["shard"] != "0":
                        return False
                    if p_id not in PINNED_RELEASE_QUALITY_EXPOSURE:
                        return False
                    s_min, s_max1, s_max2, s_step, _efr, _etx, _ern = PINNED_RELEASE_QUALITY_EXPOSURE[p_id]
                    try:
                        snr_i = int(cr_cand["snr_cdb"])
                    except ValueError:
                        return False
                    if cr_cand["snr_cdb"] != str(snr_i) or qk_cand[2] != str(snr_i):
                        return False
                    exp_snrs = range(s_min, (s_max2 if is_cand_extended_split else s_max1) + 1, s_step)
                    if snr_i not in exp_snrs:
                        return False
                    exp_cell = f"{p_id}_{snr_i}"
                    if cr_cand["cell"] != exp_cell or qk_cand[0] != exp_cell:
                        return False
                    exp_riv, _min_g = allowed_mig_q_pairs[p_id]
                    if cr_cand["impl"] not in ("bobcat", exp_riv) or qk_cand[1] != cr_cand["impl"]:
                        return False
                    return True

                extra_q_keys = sorted(
                    k for k in (set(c_q.keys()) - set(b_q.keys())) if not _is_exempt_extended_mig_q_key(k)
                )
                if extra_q_keys:
                    errors.append(
                        f"candidate/quality.csv: unexpected extra candidate rows not in baseline "
                        f"({len(extra_q_keys)} extra, first={extra_q_keys[0]})"
                    )

            def _validate_quality_side(
                side_rows: Sequence[Dict[str, str]],
                side_splits: Set[str],
                side_is_extended: bool,
                tag: str,
                apply_grid: bool,
            ) -> None:
                by_pt: Dict[Tuple[str, str, str], Dict[str, Dict[str, str]]] = {}
                rivals_by_pair: Dict[str, Set[str]] = {}
                bobcat_by_pair: Dict[str, List[int]] = {}
                for r in side_rows:
                    pair_id = r["pair"]
                    im = r["impl"]
                    pt_key = (pair_id, r["snr_cdb"], r["shard"])
                    impl_slot = by_pt.setdefault(pt_key, {})
                    if im in impl_slot:
                        errors.append(f"{tag}/quality.csv {pt_key}: duplicate impl '{im}'")
                    impl_slot[im] = r
                    if im == "bobcat":
                        bobcat_by_pair.setdefault(pair_id, []).append(int(r["correct"]))
                    else:
                        rivals_by_pair.setdefault(pair_id, set()).add(im)

                agg_by_pair_impl_snr: Dict[Tuple[str, str, int], List[int]] = {}
                for pt_key, impl_map in sorted(by_pt.items()):
                    pair_id, snr_str, _shard_str = pt_key
                    if "bobcat" not in impl_map or len(impl_map) != 2:
                        errors.append(
                            f"{tag}/quality.csv {pt_key}: unmatched point inventory {sorted(impl_map.keys())} "
                            f"(expected ['bobcat', '<matched_ref>'])"
                        )
                        continue
                    bc_r = impl_map["bobcat"]
                    o_im = next(im for im in impl_map if im != "bobcat")
                    o_r = impl_map[o_im]
                    pt_ok = True
                    for m_col in ("cell", "frames", "split", "tx_bits", "rounds", "seed_hash", "input_hash"):
                        if bc_r[m_col] != o_r[m_col]:
                            errors.append(
                                f"{tag}/quality.csv {pt_key}: bobcat vs {o_im} mismatched {m_col} "
                                f"('{bc_r[m_col]}' vs '{o_r[m_col]}')"
                            )
                            pt_ok = False
                    if bc_r["decisions_hash"] == o_r["decisions_hash"]:
                        for out_col in ("frames", "correct", "rejected", "wrong", "acks", "false_acks"):
                            if int(bc_r[out_col]) != int(o_r[out_col]):
                                errors.append(
                                    f"{tag}/quality.csv {pt_key}: bobcat vs {o_im} mismatched {out_col} "
                                    f"under identical decisions_hash"
                                )
                                pt_ok = False
                    if pt_ok:
                        snr_i = int(snr_str)
                        for im_k, row_k in (("bobcat", bc_r), (o_im, o_r)):
                            fr_k = int(row_k["frames"])
                            er_k = int(row_k["rejected"]) + int(row_k["wrong"])
                            if (
                                fr_k > 0
                                and int(row_k["correct"]) >= 0
                                and int(row_k["rejected"]) >= 0
                                and int(row_k["wrong"]) >= 0
                            ):
                                acc = agg_by_pair_impl_snr.setdefault((pair_id, im_k, snr_i), [0, 0])
                                acc[0] += er_k
                                acc[1] += fr_k

                curves_by_pair_impl: Dict[Tuple[str, str], List[Tuple[float, int, int]]] = {}
                for (pair_id, im_k, snr_i), (tot_er, tot_fr) in sorted(
                    agg_by_pair_impl_snr.items(), key=lambda kv: kv[0][2]
                ):
                    curves_by_pair_impl.setdefault((pair_id, im_k), []).append(
                        (float(snr_i) / 100.0, tot_er, tot_fr)
                    )

                for pair_id, corrs in bobcat_by_pair.items():
                    if len(corrs) >= 3 and sum(corrs) == 0:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': 0 correct frames across entire {len(corrs)}-point SNR sweep"
                        )

                pairs_to_check: Dict[str, Tuple[Optional[str], float]] = {}
                if require_release_inventory:
                    for req_pair, (req_riv, req_gain) in MANDATORY_RELEASE_QUALITY_PAIRS.items():
                        pairs_to_check[req_pair] = (req_riv, req_gain)
                    if EXTENDED_SPLIT in side_splits or side_is_extended:
                        for req_pair, (req_riv, req_gain) in MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS.items():
                            pairs_to_check[req_pair] = (req_riv, req_gain)
                if apply_grid and grid is not None and "quality_pairs" in grid:
                    g_qp = grid["quality_pairs"]
                    if isinstance(g_qp, list):
                        for req_pair in g_qp:
                            if req_pair not in pairs_to_check:
                                pairs_to_check[req_pair] = (None, 0.0)
                    elif isinstance(g_qp, dict):
                        for req_pair, qspec in g_qp.items():
                            prev_riv, prev_g = pairs_to_check.get(req_pair, (None, 0.0))
                            if isinstance(qspec, (int, float, decimal.Decimal)):
                                pairs_to_check[req_pair] = (prev_riv, max(prev_g, float(qspec)))
                            elif isinstance(qspec, dict):
                                eff_riv = prev_riv
                                if "rival" in qspec:
                                    supplied_riv = str(qspec["rival"])
                                    if prev_riv is not None and supplied_riv != prev_riv:
                                        errors.append(
                                            f"quality.csv --grid pair '{req_pair}': rival '{supplied_riv}' "
                                            f"conflicts with mandatory QA rival '{prev_riv}'"
                                        )
                                    elif prev_riv is None:
                                        eff_riv = supplied_riv
                                g_min = float(qspec.get("min_gain_db", prev_g))
                                pairs_to_check[req_pair] = (eff_riv, max(prev_g, g_min))

                for pair_id in set(bobcat_by_pair.keys()) | set(rivals_by_pair.keys()):
                    rset = rivals_by_pair.get(pair_id, set())
                    if len(rset) != 1 and pair_id not in pairs_to_check:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': expected exactly 1 reference baseline, got {sorted(rset)}"
                        )
                    elif pair_id not in pairs_to_check and len(rset) == 1:
                        only_riv = next(iter(rset))
                        if len(curves_by_pair_impl.get((pair_id, "bobcat"), [])) >= 3:
                            pairs_to_check[pair_id] = (only_riv, 0.0)

                for pair_id, (exp_riv, min_gain_db) in pairs_to_check.items():
                    rset = rivals_by_pair.get(pair_id, set())
                    if exp_riv is not None and exp_riv not in rset:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': missing mandatory reference baseline '{exp_riv}'"
                        )
                        continue
                    if len(rset) != 1:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': expected exactly 1 reference baseline, got {sorted(rset)}"
                        )
                        continue
                    riv_im = next(iter(rset))
                    bc_curve = sorted(curves_by_pair_impl.get((pair_id, "bobcat"), []), key=lambda t: t[0])
                    rv_curve = sorted(curves_by_pair_impl.get((pair_id, riv_im), []), key=lambda t: t[0])
                    if not bc_curve or len(bc_curve) != len(rv_curve):
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': missing or mismatched 'bobcat' vs '{riv_im}' sweep"
                        )
                        continue
                    bc_x = _estimate_fer_crossing_db(
                        [p[0] for p in bc_curve], [p[1] for p in bc_curve], [p[2] for p in bc_curve], 0.01
                    )
                    rv_x = _estimate_fer_crossing_db(
                        [p[0] for p in rv_curve], [p[1] for p in rv_curve], [p[2] for p in rv_curve], 0.01
                    )
                    if bc_x is None or rv_x is None:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': unbracketed FER=0.01 crossing "
                            f"(bobcat={bc_x}, {riv_im}={rv_x})"
                        )
                        continue
                    gain_db = rv_x - bc_x
                    if gain_db <= 0.0 or gain_db < min_gain_db:
                        errors.append(
                            f"{tag}/quality.csv pair '{pair_id}': coding gain {gain_db:+.3f} dB @ FER=0.01 "
                            f"(bobcat={bc_x:.3f} dB vs {riv_im}={rv_x:.3f} dB) below required > 0 / >= {min_gain_db:+.2f} dB"
                        )

            if require_release_inventory:
                _validate_quality_side(b_rows, b_q_splits, base_is_release_extended, "baseline", apply_grid=False)
            _validate_quality_side(c_rows, c_q_splits, cand_is_release_extended, "candidate", apply_grid=True)

        elif req_name == "alarms.csv":
            # Independent pinned mandatory H0 suite inventory:
            # cell -> (law, min_attempts, min_fa_bits, looks, expected_full_spec_or_None)
            # expected_full_spec = (family, llr_widths, param6, digest4, model, odds_bits) matching src/verify/cell_registry.hpp.
            _Z4 = (0, 0, 0, 0)
            mandatory_h0_inventory: Dict[str, Tuple[str, int, int, int, Optional[CellSpecExpected]]] = {
                "H0_rs1b_soft_qr44": (
                    "gaussian_q8_null", 3_000_000, 20, 2,
                    (1, 0, (0x0000002c0000001c, 0x0000011d00000000, 0x0000000100000000, 0x0000000100000000, 0, 0), _Z4, 1, 8),
                ),
                "H0_qr_header_format":        ("gaussian_q8_null",                   3_000_000, 20,  2, None),
                "H0_golay_m17_cell": (
                    "gaussian_q8_null", 3_000_000, 20, 2,
                    (3, 0, (0x0000000100000001, 0, 0, 0, 0, 0), _Z4, 1, 8),
                ),
                "H0_wava_k9_128":             ("gaussian_q8_null",                   3_000_000, 20,  2, None),
                "H0_mlse_fm0_128":            ("gaussian_q8_null",                   3_000_000, 20,  2, None),
                "H0_osd_ebch128_ord1": (
                    "gaussian_q8_null", 3_000_000, 20, 2,
                    (7, 0, (0x0000000300000080, 0x0000004000000001, 0, 0, 0, 0), _Z4, 1, 8),
                ),
                "H0_ldpc_ft8_folded":         ("gaussian_q8_null",                   3_000_000, 20,  2, None),
                "H0_ldpc_datac0_bp": (
                    "gaussian_q8_null", 3_000_000, 20, 2,
                    (8, 0, (0x0000001100000010, 0, 0, 0, 0, 0), _Z4, 1, 8),
                ),
                "H0_ldpc_ft8_impulsive_qrn":  ("impulsive_5pct_12x_null",            3_000_000, 20,  2, None),
                "H0_ldpc_ft8_ref_dcbias": (
                    "dc_biased_data_unbiased_ref_null", 3_000_000, 20, 2,
                    (8, 0, (0x0000000100000019, 0x0000000200000000, 0, 0, 0, 0), _Z4, 2, 8),
                ),
                "H0_vara_ctrl_wava":          ("gaussian_q8_50pct_sync2800_ref_null", 30_000_000, 24, 16, None),
                "H0_vara_ctrl_ebch":          ("gaussian_q8_50pct_sync2800_ref_null",  3_000_000, 24, 16, None),
                "H0_vara_bulk_combine_decode":("gaussian_q8_50pct_sync2800_ref_null",  3_000_000, 24, 40, None),
                "H0_vara_ack":                ("gaussian_q8_50pct_sync2800_ref_null",  3_000_000, 24, 40, None),
                "H0_adsb_df17_repair":        ("gaussian_q8_50pct_trig3200_ref_null", 30_000_000, 24,  1, None),
                "H0_ble_s2_128":              ("gaussian_q8_null",                   3_000_000, 20,  2, None),
                "H0_rfid_epc_fm0":            ("gaussian_q8_null",                   3_000_000, 20,  2, None),
            }
            base_h0_inventory = dict(mandatory_h0_inventory)
            cand_h0_inventory = dict(mandatory_h0_inventory)
            if require_release_inventory and base_is_release_extended:
                base_h0_inventory["H0_golay_m17_public_np"] = (
                    "gaussian_q8_null", 3_145_728, 20, 1, None
                )
            if require_release_inventory and cand_is_release_extended:
                cand_h0_inventory["H0_golay_m17_public_np"] = (
                    "gaussian_q8_null", 3_145_728, 20, 1, None
                )

            def _index_alarms(
                rows: Sequence[Dict[str, str]],
                tag: str,
                side_inv: Dict[str, Tuple[str, int, int, int, Optional[CellSpecExpected]]],
            ) -> Dict[Tuple[str, str, str], Dict[str, str]]:
                idx_map: Dict[Tuple[str, str, str], Dict[str, str]] = {}
                for r in rows:
                    attempts = int(r["attempts"])
                    accepts = int(r["accepts"])
                    ack_acc = int(r["ack_accepts"])
                    unver = int(r["unverified"])
                    if attempts <= 0 or accepts != 0 or ack_acc != 0 or unver != 0:
                        errors.append(
                            f"{tag}/alarms.csv cell {r['cell']}: non-zero false/unverified accepts "
                            f"(attempts={attempts}, accepts={accepts}, ack_accepts={ack_acc}, unverified={unver})"
                        )
                    if not _is_valid_revision_sha64(r.get("sha", "")):
                        errors.append(f"{tag}/alarms.csv cell {r['cell']}: invalid/zero 64-hex sha='{r.get('sha', '')}'")
                    for hfield in ("seed_hash", "input_hash", "decisions_hash"):
                        hv = r.get(hfield, "")
                        if not _is_valid_digest_hex64(hv):
                            errors.append(f"{tag}/alarms.csv cell {r['cell']}: invalid/zero 64-hex {hfield}='{hv}'")
                    if tag == "candidate" or require_release_inventory:
                        # Two-sided provenance, policy & SHA-256 schema verification
                        if r["impl"] != "bobcat" or r["split"] != "release":
                            errors.append(f"{tag}/alarms.csv cell {r['cell']}: invalid impl='{r['impl']}' or split='{r['split']}'")
                        exp_seed = deterministic_h0_seed_hash(r["cell"], r["shard"], r["split"])
                        if r.get("seed_hash", "") != exp_seed:
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: seed_hash='{r.get('seed_hash')}' != "
                                f"deterministic sha256('B1/alarms/{r['cell']}/{r['shard']}/{r['split']}/0')='{exp_seed}'"
                            )
                        if (
                            r.get("input_hash") == r.get("decisions_hash")
                            or r.get("seed_hash") == r.get("input_hash")
                            or r.get("decisions_hash") == r.get("seed_hash")
                        ):
                            errors.append(f"{tag}/alarms.csv cell {r['cell']}: non-distinct provenance hashes")
                        fa_val = int(r["fa_bits"])
                        looks_val = int(r["looks"])
                        cal_val = int(r["calibration_id"])
                        if not (20 <= fa_val <= 60):
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: fa_bits={fa_val} outside valid H0 range [20, 60]"
                            )
                        if not (1 <= looks_val <= 65536):
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: looks={looks_val} outside valid range [1, 65536]"
                            )
                        if not (0 <= cal_val <= 0xFFFFFFFF):
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: calibration_id={cal_val} outside uint32 [0, 4294967295]"
                            )
                        inv = side_inv.get(r["cell"])
                        min_attempts = inv[1] if inv is not None else (30_000_000 if "adsb" in r["cell"].lower() else 3_000_000)
                        if attempts < min_attempts:
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: attempts={attempts} < mandatory H0 floor {min_attempts}"
                            )
                        if inv is not None:
                            req_law, _, req_fa, req_looks, req_cal_meta = inv
                            if r["law"] != req_law:
                                errors.append(f"{tag}/alarms.csv cell {r['cell']}: law='{r['law']}' != required '{req_law}'")
                            if fa_val != req_fa:
                                errors.append(
                                    f"{tag}/alarms.csv cell {r['cell']}: fa_bits={fa_val} != required policy {req_fa}"
                                )
                            if looks_val != req_looks:
                                errors.append(f"{tag}/alarms.csv cell {r['cell']}: looks={looks_val} != required {req_looks}")
                            if req_cal_meta is not None:
                                req_fam, req_lw, req_param, req_digest, req_mod, req_odds = req_cal_meta
                                if cal_val <= 0:
                                    errors.append(f"{tag}/alarms.csv cell {r['cell']}: missing calibration_id on TAIL_CELL suite")
                                elif cal_val not in active_registry:
                                    errors.append(
                                        f"{tag}/alarms.csv cell {r['cell']}: unregistered calibration_id={cal_val} (0x{cal_val:08x})"
                                    )
                                else:
                                    reg_fam, reg_lw, reg_param, reg_digest, reg_mod, reg_fa, reg_odds, reg_looks = active_registry[cal_val]
                                    exp_full = (req_fam, req_lw, req_param, req_digest, req_mod, fa_val, req_odds, looks_val)
                                    got_full = (reg_fam, reg_lw, reg_param, reg_digest, reg_mod, reg_fa, reg_odds, reg_looks)
                                    if got_full != exp_full:
                                        errors.append(
                                            f"{tag}/alarms.csv cell {r['cell']}: calibration_id=0x{cal_val:08x} "
                                            f"spec/policy mismatch (family={reg_fam}, lw={reg_lw}, param={reg_param}, "
                                            f"digest={reg_digest}, model={reg_mod}, fa={reg_fa}, odds={reg_odds}, looks={reg_looks}) != "
                                            f"expected (family={req_fam}, lw={req_lw}, param={req_param}, "
                                            f"digest={req_digest}, model={req_mod}, fa={fa_val}, odds={req_odds}, looks={looks_val})"
                                        )
                            elif cal_val != 0:
                                errors.append(f"{tag}/alarms.csv cell {r['cell']}: unexpected calibration_id={cal_val} on TAIL_ANALYTIC suite")
                        elif cal_val > 0 and cal_val not in active_registry:
                            errors.append(
                                f"{tag}/alarms.csv cell {r['cell']}: unregistered calibration_id={cal_val}"
                            )
                    key = (r["cell"], r["impl"], r["shard"])
                    if key in idx_map:
                        errors.append(f"{tag}/alarms.csv: duplicate row key {key}")
                    idx_map[key] = r
                return idx_map

            def _validate_alarms_side(
                idx_map: Dict[Tuple[str, str, str], Dict[str, str]],
                tag: str,
                side_inv: Dict[str, Tuple[str, int, int, int, Optional[CellSpecExpected]]],
                allow_grid_extras: bool,
            ) -> None:
                shards_by_cell: Dict[str, Set[str]] = {}
                for a_cell, _a_im, a_sh in idx_map:
                    shards_by_cell.setdefault(a_cell, set()).add(a_sh)
                for req_cell in side_inv:
                    if (req_cell, "bobcat", "0") not in idx_map:
                        errors.append(f"{tag}/alarms.csv: missing mandatory H0 suite '{req_cell}'")
                    elif shards_by_cell.get(req_cell) != {"0"}:
                        errors.append(
                            f"{tag}/alarms.csv {req_cell}: shard set {sorted(shards_by_cell.get(req_cell, set()))} != ['0']"
                        )
                if require_release_inventory:
                    allowed_cells = set(side_inv.keys()) | {"H0_golay_m17_public_np"}
                    if allow_grid_extras and grid is not None and "alarm_cells" in grid:
                        for g_ac in grid["alarm_cells"]:
                            allowed_cells.add(g_ac["cell"] if isinstance(g_ac, dict) else str(g_ac))
                    for a_cell, sh_set in sorted(shards_by_cell.items()):
                        if sh_set != {"0"}:
                            errors.append(
                                f"{tag}/alarms.csv {a_cell}: shard set {sorted(sh_set)} != ['0'] "
                                f"(extra or non-zero H0 shards forbidden)"
                            )
                        if a_cell not in allowed_cells:
                            errors.append(
                                f"{tag}/alarms.csv: unexpected unapproved H0 suite '{a_cell}' outside mandatory release inventory"
                            )
                pub_np_rows = [
                    (ak, ar) for ak, ar in sorted(idx_map.items()) if ak[0] == "H0_golay_m17_public_np"
                ]
                if pub_np_rows:
                    pub_sh_set = {ak[2] for ak, _ in pub_np_rows}
                    if pub_sh_set != {"0"} or len(pub_np_rows) != 1:
                        errors.append(
                            f"{tag}/alarms.csv H0_golay_m17_public_np: shard set {sorted(pub_sh_set)} "
                            f"(count={len(pub_np_rows)}) != exact single shard ['0']"
                        )
                    for ak, r_pub in pub_np_rows:
                        bad_pub_attempts = (
                            int(r_pub["attempts"]) != 3_145_728
                            if require_release_inventory
                            else int(r_pub["attempts"]) < 3_000_000
                        )
                        if (
                            ak[1] != "bobcat"
                            or ak[2] != "0"
                            or r_pub["law"] != "gaussian_q8_null"
                            or bad_pub_attempts
                            or int(r_pub["fa_bits"]) != 20
                            or int(r_pub["looks"]) != 1
                            or int(r_pub["calibration_id"]) != 0
                        ):
                            errors.append(
                                f"{tag}/alarms.csv H0_golay_m17_public_np ({ak}): invalid policy/attempts/shard "
                                f"(law={r_pub['law']}, attempts={r_pub['attempts']}, fa={r_pub['fa_bits']}, "
                                f"looks={r_pub['looks']}, cal={r_pub['calibration_id']})"
                            )
                        if require_release_inventory:
                            if r_pub["input_hash"] != PINNED_H0_M17_PUBLIC_NP_3M_INPUT_HASH:
                                errors.append(
                                    f"{tag}/alarms.csv H0_golay_m17_public_np ({ak}): input_hash {r_pub['input_hash']} != "
                                    f"pinned 128-ref-bit fixture {PINNED_H0_M17_PUBLIC_NP_3M_INPUT_HASH}"
                                )
                            if r_pub["decisions_hash"] != PINNED_H0_M17_PUBLIC_NP_3M_DECISIONS_HASH:
                                errors.append(
                                    f"{tag}/alarms.csv H0_golay_m17_public_np ({ak}): decisions_hash {r_pub['decisions_hash']} != "
                                    f"pinned 0-accept digest {PINNED_H0_M17_PUBLIC_NP_3M_DECISIONS_HASH}"
                                )

            b_a = _index_alarms(b_rows, "baseline", base_h0_inventory)
            c_a = _index_alarms(c_rows, "candidate", cand_h0_inventory)
            if require_release_inventory:
                _validate_alarms_side(b_a, "baseline", base_h0_inventory, allow_grid_extras=True)
            _validate_alarms_side(c_a, "candidate", cand_h0_inventory, allow_grid_extras=True)
            split_vara_cells = (
                "H0_vara_ctrl_wava",
                "H0_vara_ctrl_ebch",
                "H0_vara_bulk_combine_decode",
                "H0_vara_ack",
            )
            for ak, br in b_a.items():
                # Explicit migration ratchet for historical combined H0_vara_ctrl_and_ack -> 4 split VARA rows!
                if ak[0] == "H0_vara_ctrl_and_ack":
                    b_att = int(br["attempts"])
                    b_fa = int(br["fa_bits"])
                    wava_key = ("H0_vara_ctrl_wava", ak[1], ak[2])
                    if wava_key not in c_a:
                        errors.append(
                            f"alarms.csv: missing migrated H0_vara_ctrl_wava row for historical {ak}"
                        )
                    elif int(c_a[wava_key]["attempts"]) < b_att:
                        errors.append(
                            f"alarms.csv {wava_key}: migrated WAVA attempts {c_a[wava_key]['attempts']} "
                            f"< historical H0_vara_ctrl_and_ack baseline {b_att}"
                        )
                    for sc in split_vara_cells:
                        sk = (sc, ak[1], ak[2])
                        if sk not in c_a:
                            errors.append(f"alarms.csv: missing split VARA cell {sk} for historical {ak}")
                        elif int(c_a[sk]["fa_bits"]) < b_fa:
                            errors.append(
                                f"alarms.csv {sk}: candidate fa_bits {c_a[sk]['fa_bits']} < historical baseline {b_fa}"
                            )
                    continue
                if ak not in c_a:
                    errors.append(f"alarms.csv: missing baseline cell {ak} in candidate")
                    continue
                cr = c_a[ak]
                if int(cr["attempts"]) < int(br["attempts"]):
                    errors.append(f"alarms.csv {ak}: candidate attempts {cr['attempts']} < baseline {br['attempts']}")
                if int(cr["fa_bits"]) != int(br["fa_bits"]):
                    errors.append(f"alarms.csv {ak}: candidate fa_bits {cr['fa_bits']} != baseline {br['fa_bits']}")

            if grid is not None and "alarm_cells" in grid:
                cand_alm_cells = {r["cell"] for r in c_rows if r.get("impl") == "bobcat"}
                for g_ac in grid["alarm_cells"]:
                    ac_name = g_ac["cell"] if isinstance(g_ac, dict) else str(g_ac)
                    if ac_name not in cand_alm_cells:
                        errors.append(f"candidate/alarms.csv: missing --grid required alarm cell '{ac_name}'")

        elif req_name == "golden.csv":
            def _index_golden(rows: Sequence[Dict[str, str]], tag: str) -> Dict[Tuple[str, str, str, str], Dict[str, str]]:
                idx_map: Dict[Tuple[str, str, str, str], Dict[str, str]] = {}
                seen_cells: Set[str] = set()
                for r in rows:
                    if r["cell"] in seen_cells:
                        errors.append(f"{tag}/golden.csv: duplicate cell ID '{r['cell']}'")
                    seen_cells.add(r["cell"])
                    if not _is_valid_revision_sha64(r.get("sha", "")):
                        errors.append(f"{tag}/golden.csv cell {r['cell']}: invalid/zero 64-hex sha='{r.get('sha', '')}'")
                    for hfield in ("input_hash", "oracle_hash", "observed_hash"):
                        hv = r.get(hfield, "")
                        if not _is_valid_digest_hex64(hv):
                            errors.append(f"{tag}/golden.csv cell {r['cell']}: invalid/zero 64-hex {hfield}='{hv}'")
                    cases = int(r["cases"])
                    ok_c = int(r["ok"])
                    rej_c = int(r["rejected"])
                    err_c = int(r["errors"])
                    mism = int(r["mismatches"])
                    st_err = int(r["stores_on_error"])
                    allocs = int(r["allocations"])
                    if cases <= 0 or ok_c + rej_c + err_c != cases:
                        errors.append(f"{tag}/golden.csv cell {r['cell']}: ok+rejected+errors != cases")
                    if mism != 0 or st_err != 0 or allocs != 0:
                        errors.append(
                            f"{tag}/golden.csv cell {r['cell']}: mismatches={mism}, stores_on_error={st_err}, allocations={allocs}"
                        )
                    key = (r["cell"], r["impl"], r["selector"], r["binding"])
                    if key in idx_map:
                        errors.append(f"{tag}/golden.csv: duplicate row key {key}")
                    idx_map[key] = r
                return idx_map

            b_g = _index_golden(b_rows, "baseline")
            c_g = _index_golden(c_rows, "candidate")
            mandatory_fixed_gld_fsets = (
                "adsb_df17_repair",
                "ble_coded_s2_s8",
                "golay_m17_turyn",
                "ldpc_datac0_osd2",
                "mlse_fm0_128",
                "osd_ebch128_ord2",
                "qr_header_format",
                "rfid_query_epc",
                "rs1b_qr_44_28",
                "verify_quantize_posterior",
                "viterbi_wava_k9",
            )

            def _validate_golden_side(
                g_map: Dict[Tuple[str, str, str, str], Dict[str, str]],
                side_is_extended: bool,
                side_lat_auto_isas: Set[str],
                tag: str,
            ) -> None:
                for gk_s, gr_s in g_map.items():
                    if gr_s["oracle_hash"] != gr_s["observed_hash"]:
                        errors.append(
                            f"{tag}/golden.csv {gk_s}: observed_hash {gr_s['observed_hash']} != oracle_hash {gr_s['oracle_hash']}"
                        )
                    if gr_s["fixture_set"] == "vara_hf_ir_ctrl_qrn_fs" or gk_s[0].startswith("G_vara_hf_ir_ctrl_qrn_fs_"):
                        if (
                            int(gr_s["cases"]) != 512
                            or int(gr_s["ok"]) != 448
                            or int(gr_s["rejected"]) != 0
                            or int(gr_s["errors"]) != 64
                        ):
                            errors.append(
                                f"{tag}/golden.csv {gk_s}: vara_hf_ir_ctrl_qrn_fs requires exact 512/448/0/64 counts, "
                                f"got {gr_s['cases']}/{gr_s['ok']}/{gr_s['rejected']}/{gr_s['errors']}"
                            )
                        if gr_s["input_hash"] != PINNED_QRN_FS_512_INPUT_HASH:
                            errors.append(
                                f"{tag}/golden.csv {gk_s}: vara_hf_ir_ctrl_qrn_fs input_hash {gr_s['input_hash']} != "
                                f"pinned complete-fixture {PINNED_QRN_FS_512_INPUT_HASH}"
                            )
                        if (
                            gr_s["oracle_hash"] != PINNED_QRN_FS_512_ORACLE_HASH
                            or gr_s["observed_hash"] != PINNED_QRN_FS_512_ORACLE_HASH
                        ):
                            errors.append(
                                f"{tag}/golden.csv {gk_s}: vara_hf_ir_ctrl_qrn_fs 512-case digest {gr_s['observed_hash']} != "
                                f"pinned {PINNED_QRN_FS_512_ORACLE_HASH}"
                            )
                    if require_release_inventory:
                        sel_s = gr_s["selector"].strip()
                        act_s = gr_s["active"].strip()
                        if act_s not in IMPLIED_GOLDEN_ISA_LADDER:
                            errors.append(f"{tag}/golden.csv {gk_s}: invalid active ISA '{act_s}'")
                        if sel_s != "Auto":
                            if sel_s not in IMPLIED_GOLDEN_ISA_LADDER:
                                errors.append(f"{tag}/golden.csv {gk_s}: unknown ISA selector '{sel_s}'")
                            elif act_s != sel_s:
                                errors.append(
                                    f"{tag}/golden.csv {gk_s}: explicit selector '{sel_s}' resolved to mismatched active ISA '{act_s}'"
                                )
                if require_release_inventory:
                    sels_seen = {gr_s["selector"].strip() for gr_s in g_map.values()}
                    for req_sel in ("Auto", "Scalar"):
                        if req_sel not in sels_seen:
                            errors.append(f"{tag}/golden.csv: missing mandatory ISA selector '{req_sel}'")
                    auto_acts = {
                        gr_s["active"].strip()
                        for gr_s in g_map.values()
                        if gr_s["selector"].strip() == "Auto"
                    }
                    if len(auto_acts) != 1:
                        errors.append(
                            f"{tag}/golden.csv: expected single resolved Auto active ISA across Auto rows, got {sorted(auto_acts)}"
                        )
                    if len(side_lat_auto_isas) != 1 or next(iter(side_lat_auto_isas)) not in IMPLIED_GOLDEN_ISA_LADDER:
                        errors.append(
                            f"{tag}/golden.csv: missing single valid bobcat Auto active ISA in "
                            f"{tag}/latency.csv (got {sorted(side_lat_auto_isas)})"
                        )
                    if auto_acts != side_lat_auto_isas:
                        errors.append(
                            f"{tag}/golden.csv: Auto active ISA {sorted(auto_acts)} != "
                            f"{tag}/latency.csv bobcat Auto active ISA {sorted(side_lat_auto_isas)}"
                        )
                    resolved_auto_isa: Optional[str] = None
                    if len(side_lat_auto_isas) == 1 and next(iter(side_lat_auto_isas)) in IMPLIED_GOLDEN_ISA_LADDER:
                        resolved_auto_isa = next(iter(side_lat_auto_isas))
                    elif len(auto_acts) == 1 and next(iter(auto_acts)) in IMPLIED_GOLDEN_ISA_LADDER:
                        resolved_auto_isa = next(iter(auto_acts))
                    if resolved_auto_isa is not None:
                        exp_sels = set(IMPLIED_GOLDEN_ISA_LADDER[resolved_auto_isa])
                        if len(auto_acts) == 1 and next(iter(auto_acts)) in IMPLIED_GOLDEN_ISA_LADDER:
                            exp_sels |= set(IMPLIED_GOLDEN_ISA_LADDER[next(iter(auto_acts))])
                        missing_sels = sorted(exp_sels - sels_seen)
                        extra_sels = sorted(sels_seen - exp_sels)
                        if missing_sels:
                            errors.append(
                                f"{tag}/golden.csv: missing mandatory ISA selectors {missing_sels} "
                                f"implied by Auto='{resolved_auto_isa}'"
                            )
                        if extra_sels:
                            errors.append(
                                f"{tag}/golden.csv: unexpected ISA selectors {extra_sels} "
                                f"outside implied Auto='{resolved_auto_isa}' ladder"
                            )
                        sels_to_verify = sorted(exp_sels & sels_seen)
                    else:
                        sels_to_verify = sorted(sels_seen)

                    # Verify exact unstripped fixture_set directly on each canonical
                    # native row key (cell='G_<fs>_<sel>', impl='bobcat', selector=<sel>, binding='native'),
                    # require a single uniform QRN fixture_set across ALL selectors matching Scalar, and
                    # unconditionally enforce cross-selector bit-exact parity against Scalar!
                    all_qrn_fsets = ("vara_hf_ir_ctrl_qrn", "vara_hf_ir_ctrl_qrn_fs")
                    req_qrn_fsets = ("vara_hf_ir_ctrl_qrn_fs",) if side_is_extended else all_qrn_fsets
                    scalar_sigs_by_fs: Dict[str, Tuple[str, str, str, str, str, str, str]] = {}
                    for check_fs in (*mandatory_fixed_gld_fsets, *req_qrn_fsets):
                        sc_row = g_map.get((f"G_{check_fs}_Scalar", "bobcat", "Scalar", "native"))
                        if (
                            sc_row is not None
                            and sc_row["fixture_set"] == check_fs
                            and sc_row["cell"] == f"G_{check_fs}_Scalar"
                            and sc_row["impl"] == "bobcat"
                            and sc_row["selector"] == "Scalar"
                            and sc_row["binding"] == "native"
                        ):
                            scalar_sigs_by_fs[check_fs] = (
                                sc_row["cases"],
                                sc_row["ok"],
                                sc_row["rejected"],
                                sc_row["errors"],
                                sc_row["input_hash"],
                                sc_row["oracle_hash"],
                                sc_row["observed_hash"],
                            )
                    scalar_qrn_matches = [qfs for qfs in req_qrn_fsets if qfs in scalar_sigs_by_fs]
                    all_scalar_qrn_rows = [
                        qfs for qfs in all_qrn_fsets if (f"G_{qfs}_Scalar", "bobcat", "Scalar", "native") in g_map
                    ]
                    if len(scalar_qrn_matches) != 1 or len(all_scalar_qrn_rows) != 1:
                        errors.append(
                            f"{tag}/golden.csv (selector='Scalar'): expected exactly 1 canonical native QRN "
                            f"fixture_set in {list(req_qrn_fsets)}, got {scalar_qrn_matches} (all={all_scalar_qrn_rows})"
                        )
                    bundle_qrn_fs: Optional[str] = scalar_qrn_matches[0] if len(scalar_qrn_matches) == 1 else None
                    qrn_fsets_in_file = {
                        gr_s["fixture_set"]
                        for gr_s in g_map.values()
                        if gr_s["fixture_set"].startswith("vara_hf_ir_ctrl_qrn")
                        or gr_s["cell"].startswith("G_vara_hf_ir_ctrl_qrn")
                    }
                    if bundle_qrn_fs is not None and qrn_fsets_in_file != {bundle_qrn_fs}:
                        errors.append(
                            f"{tag}/golden.csv: mixed QRN fixture_sets {sorted(qrn_fsets_in_file)} "
                            f"across selectors (expected uniform '{bundle_qrn_fs}' matching Scalar)"
                        )
                    elif bundle_qrn_fs is None and len(qrn_fsets_in_file) != 1:
                        errors.append(
                            f"{tag}/golden.csv: invalid or mixed QRN fixture_sets {sorted(qrn_fsets_in_file)}"
                        )
                    if len(scalar_sigs_by_fs) >= 12 and len({sig[4] for sig in scalar_sigs_by_fs.values()}) < 12:
                        errors.append(
                            f"{tag}/golden.csv: duplicate input_hash across distinct mandatory Scalar fixture_sets"
                        )
                    for sel_k in sels_to_verify:
                        for req_fs in mandatory_fixed_gld_fsets:
                            canon_gk = (f"G_{req_fs}_{sel_k}", "bobcat", sel_k, "native")
                            canon_row = g_map.get(canon_gk)
                            if (
                                canon_row is None
                                or canon_row["fixture_set"] != req_fs
                                or canon_row["cell"] != f"G_{req_fs}_{sel_k}"
                                or canon_row["impl"] != "bobcat"
                                or canon_row["selector"] != sel_k
                                or canon_row["binding"] != "native"
                            ):
                                errors.append(
                                    f"{tag}/golden.csv (selector='{sel_k}'): missing or mismatched mandatory "
                                    f"canonical native row {canon_gk} with fixture_set='{req_fs}'"
                                )
                            elif req_fs not in scalar_sigs_by_fs:
                                errors.append(
                                    f"{tag}/golden.csv {canon_gk}: missing Scalar reference signature for "
                                    f"fixture_set='{req_fs}'"
                                )
                            else:
                                got_sig = (
                                    canon_row["cases"],
                                    canon_row["ok"],
                                    canon_row["rejected"],
                                    canon_row["errors"],
                                    canon_row["input_hash"],
                                    canon_row["oracle_hash"],
                                    canon_row["observed_hash"],
                                )
                                if got_sig != scalar_sigs_by_fs[req_fs]:
                                    errors.append(
                                        f"{tag}/golden.csv {canon_gk}: cross-ISA signature mismatch vs Scalar "
                                        f"for fixture_set='{req_fs}'"
                                    )
                        matched_qrn: List[str] = []
                        for qfs in all_qrn_fsets:
                            q_gk = (f"G_{qfs}_{sel_k}", "bobcat", sel_k, "native")
                            q_row = g_map.get(q_gk)
                            if (
                                q_row is not None
                                and q_row["fixture_set"] == qfs
                                and q_row["cell"] == f"G_{qfs}_{sel_k}"
                                and q_row["impl"] == "bobcat"
                                and q_row["selector"] == sel_k
                                and q_row["binding"] == "native"
                            ):
                                matched_qrn.append(qfs)
                        if bundle_qrn_fs is None or matched_qrn != [bundle_qrn_fs]:
                            errors.append(
                                f"{tag}/golden.csv (selector='{sel_k}'): QRN fixture_set {matched_qrn} != "
                                f"expected Scalar QRN fixture_set {[bundle_qrn_fs] if bundle_qrn_fs else list(req_qrn_fsets)}"
                            )
                        else:
                            q_gk = (f"G_{bundle_qrn_fs}_{sel_k}", "bobcat", sel_k, "native")
                            q_row = g_map[q_gk]
                            got_q_sig = (
                                q_row["cases"],
                                q_row["ok"],
                                q_row["rejected"],
                                q_row["errors"],
                                q_row["input_hash"],
                                q_row["oracle_hash"],
                                q_row["observed_hash"],
                            )
                            if got_q_sig != scalar_sigs_by_fs[bundle_qrn_fs]:
                                errors.append(
                                    f"{tag}/golden.csv {q_gk}: cross-ISA QRN signature mismatch vs Scalar "
                                    f"for fixture_set='{bundle_qrn_fs}'"
                                )

                    # R12: Enforce exact 12 canonical native rows per selector, and ban any
                    # --grid golden_cells extra row from colliding with ANY canonical G_<fs>_<sel> cell ID
                    # across all known selectors (or carrying a mismatched _<selector> cell suffix)!
                    all_known_gld_sels: Tuple[str, ...] = tuple(
                        sorted(("Auto", *IMPLIED_GOLDEN_ISA_LADDER.keys()), key=len, reverse=True)
                    )
                    reserved_canonical_gld_cells: Set[str] = {
                        f"G_{rfs}_{rsel}"
                        for rfs in (*mandatory_fixed_gld_fsets, *all_qrn_fsets)
                        for rsel in all_known_gld_sels
                    }
                    raw_grid_gld_cells: Set[str] = (
                        {g_gc["cell"] if isinstance(g_gc, dict) else str(g_gc) for g_gc in grid["golden_cells"]}
                        if (grid is not None and "golden_cells" in grid)
                        else set()
                    )
                    grid_allowed_gld_cells: Set[str] = raw_grid_gld_cells - reserved_canonical_gld_cells
                    for gk_s, gr_s in g_map.items():
                        if gk_s[0] in grid_allowed_gld_cells:
                            for ksel in all_known_gld_sels:
                                if gk_s[0].endswith(f"_{ksel}"):
                                    if gr_s["selector"] != ksel:
                                        errors.append(
                                            f"{tag}/golden.csv {gk_s}: cell suffix '_{ksel}' conflicts with "
                                            f"row selector '{gr_s['selector']}'"
                                        )
                                    break
                    all_exp_native_keys: Set[Tuple[str, str, str, str]] = set()
                    for sel_k in sels_to_verify:
                        exp_sel_keys: Set[Tuple[str, str, str, str]] = {
                            (f"G_{req_fs}_{sel_k}", "bobcat", sel_k, "native")
                            for req_fs in mandatory_fixed_gld_fsets
                        }
                        if bundle_qrn_fs is not None:
                            exp_sel_keys.add((f"G_{bundle_qrn_fs}_{sel_k}", "bobcat", sel_k, "native"))
                        all_exp_native_keys |= exp_sel_keys
                        obs_sel_native = {
                            gk_s
                            for gk_s, gr_s in g_map.items()
                            if gr_s["selector"] == sel_k and gr_s["binding"] == "native"
                        }
                        extra_sel_native = sorted(
                            gk_s
                            for gk_s in (obs_sel_native - exp_sel_keys)
                            if gk_s[0] not in grid_allowed_gld_cells
                            or gk_s[0].startswith("G_vara_hf_ir_ctrl_qrn")
                            or g_map[gk_s]["fixture_set"].startswith("vara_hf_ir_ctrl_qrn")
                            or g_map[gk_s]["fixture_set"] in mandatory_fixed_gld_fsets
                        )
                        if extra_sel_native:
                            errors.append(
                                f"{tag}/golden.csv (selector='{sel_k}'): unexpected/conflicting native rows "
                                f"{extra_sel_native} outside exact 12 canonical native rows"
                            )
                    unexpected_other_gld = sorted(
                        gk_s
                        for gk_s, gr_s in g_map.items()
                        if gk_s not in all_exp_native_keys
                        and (
                            gk_s[0] not in grid_allowed_gld_cells
                            or gk_s[0].startswith("G_vara_hf_ir_ctrl_qrn")
                            or gr_s["fixture_set"].startswith("vara_hf_ir_ctrl_qrn")
                            or gr_s["fixture_set"] in mandatory_fixed_gld_fsets
                        )
                    )
                    if unexpected_other_gld:
                        errors.append(
                            f"{tag}/golden.csv: unexpected/conflicting golden rows {unexpected_other_gld} "
                            f"outside exact canonical native inventory"
                        )

            if require_release_inventory:
                _validate_golden_side(b_g, base_is_release_extended, base_lat_auto_isas, "baseline")
            _validate_golden_side(c_g, cand_is_release_extended, cand_lat_auto_isas, "candidate")
            if not allow_cross_host:
                b_g_sels = {gr_s["selector"].strip() for gr_s in b_g.values()}
                c_g_sels = {gr_s["selector"].strip() for gr_s in c_g.values()}
                if b_g_sels != c_g_sels:
                    errors.append(
                        f"golden.csv: ISA selector set mismatch across baseline ({sorted(b_g_sels)}) "
                        f"and candidate ({sorted(c_g_sels)}) without --allow-cross-host"
                    )
                b_g_auto = {
                    gr_s["active"].strip()
                    for gr_s in b_g.values()
                    if gr_s["selector"].strip() == "Auto"
                }
                c_g_auto = {
                    gr_s["active"].strip()
                    for gr_s in c_g.values()
                    if gr_s["selector"].strip() == "Auto"
                }
                if b_g_auto and c_g_auto and b_g_auto != c_g_auto:
                    errors.append(
                        f"golden.csv: Auto active ISA changed ({sorted(b_g_auto)} -> {sorted(c_g_auto)}) "
                        f"without --allow-cross-host"
                    )
            if grid is not None and "golden_cells" in grid:
                cand_gld_cells = {r["cell"] for r in c_rows}
                for g_gc in grid["golden_cells"]:
                    gc_name = g_gc["cell"] if isinstance(g_gc, dict) else str(g_gc)
                    if gc_name not in cand_gld_cells:
                        errors.append(f"candidate/golden.csv: missing --grid required golden cell '{gc_name}'")

            for gk, br in b_g.items():
                migrated_qrn_fs = False
                target_gk = gk
                if (
                    target_gk not in c_g
                    and br["fixture_set"] == "vara_hf_ir_ctrl_qrn"
                    and gk[0].startswith("G_vara_hf_ir_ctrl_qrn_")
                ):
                    fs_cell = "G_vara_hf_ir_ctrl_qrn_fs_" + gk[0][len("G_vara_hf_ir_ctrl_qrn_"):]
                    cand_gk = (fs_cell, gk[1], gk[2], gk[3])
                    if cand_gk in c_g and c_g[cand_gk]["fixture_set"] == "vara_hf_ir_ctrl_qrn_fs":
                        target_gk = cand_gk
                        migrated_qrn_fs = True
                if target_gk not in c_g:
                    errors.append(f"golden.csv: missing baseline cell {gk} in candidate")
                    continue
                cr = c_g[target_gk]
                if cr["oracle_hash"] != cr["observed_hash"]:
                    errors.append(
                        f"golden.csv {target_gk}: observed_hash {cr['observed_hash']} != oracle_hash {cr['oracle_hash']}"
                    )
                b_cs, c_cs = int(br["cases"]), int(cr["cases"])
                if c_cs < b_cs:
                    errors.append(f"golden.csv {gk}: candidate cases {c_cs} < baseline {b_cs}")
                if b_cs > 0 and c_cs > 0:
                    if int(cr["ok"]) * b_cs < int(br["ok"]) * c_cs:
                        errors.append(f"golden.csv {gk}: accepted ok rate regressed ({cr['ok']}/{c_cs} < {br['ok']}/{b_cs})")
                    if int(cr["errors"]) * b_cs > int(br["errors"]) * c_cs:
                        errors.append(f"golden.csv {gk}: error count increased ({cr['errors']}/{c_cs} > {br['errors']}/{b_cs})")
                if migrated_qrn_fs:
                    if c_cs != 512:
                        errors.append(
                            f"golden.csv {target_gk}: migrated vara_hf_ir_ctrl_qrn_fs must preserve exact 512-case suite (got {c_cs})"
                        )
                elif cr["fixture_set"] != br["fixture_set"]:
                    errors.append(
                        f"golden.csv {gk}: unapproved fixture_set change '{br['fixture_set']}' -> '{cr['fixture_set']}'"
                    )
                elif c_cs != b_cs:
                    errors.append(
                        f"golden.csv {gk}: case-count change {b_cs} -> {c_cs} on pinned fixture_set '{br['fixture_set']}' "
                        f"is forbidden (preserve original {b_cs}-case suite and add extensions as a separate cell/fixture_set)"
                    )
                else:
                    if (
                        cr["input_hash"] != br["input_hash"]
                        or cr["oracle_hash"] != br["oracle_hash"]
                        or cr["observed_hash"] != br["observed_hash"]
                    ):
                        errors.append(
                            f"golden.csv {gk}: digest drift vs baseline "
                            f"(input {cr['input_hash']} vs {br['input_hash']}, "
                            f"oracle {cr['oracle_hash']} vs {br['oracle_hash']}, "
                            f"observed {cr['observed_hash']} vs {br['observed_hash']})"
                        )

        elif req_name == "latency.csv":
            LatMeta = Tuple[str, str, str, str, str, str]
            LatEnv = Tuple[str, str, int, int]

            def _index_latency_inventory(
                rows: Sequence[Dict[str, str]], tag: str
            ) -> Tuple[
                Dict[Tuple[str, str], Tuple[int, int]],
                Dict[Tuple[str, str], Set[int]],
                Dict[Tuple[str, str], int],
                Dict[Tuple[str, str], LatMeta],
                Dict[Tuple[str, str], Tuple[str, str]],
                Dict[Tuple[str, str], LatEnv],
                Dict[Tuple[str, str, str], List[Tuple[int, int]]],
                Dict[Tuple[str, str, str], Set[int]],
                Dict[Tuple[str, str, str], int],
                Dict[Tuple[str, str, str], LatMeta],
                Dict[Tuple[str, str, str], Tuple[str, str]],
                Dict[Tuple[str, str, str], LatEnv],
            ]:
                bc_pairs: Dict[Tuple[str, str], List[Tuple[int, int]]] = {}
                bc_blocks: Dict[Tuple[str, str], Set[int]] = {}
                bc_jobs: Dict[Tuple[str, str], int] = {}
                bc_meta: Dict[Tuple[str, str], LatMeta] = {}
                bc_out: Dict[Tuple[str, str], Tuple[str, str]] = {}
                bc_env: Dict[Tuple[str, str], LatEnv] = {}
                bc_isa: Dict[Tuple[str, str], Tuple[str, str]] = {}
                inc_pairs: Dict[Tuple[str, str, str], List[Tuple[int, int]]] = {}
                inc_blocks: Dict[Tuple[str, str, str], Set[int]] = {}
                inc_jobs: Dict[Tuple[str, str, str], int] = {}
                inc_meta: Dict[Tuple[str, str, str], LatMeta] = {}
                inc_out: Dict[Tuple[str, str, str], Tuple[str, str]] = {}
                inc_env: Dict[Tuple[str, str, str], LatEnv] = {}
                inc_isa: Dict[Tuple[str, str, str], Tuple[str, str]] = {}
                lat_bc_auto_acts: Set[str] = set()
                lat_bc_row_isas: List[Tuple[str, str, int, str, str]] = []
                mandatory_lat_cell_universe: Set[str] = (
                    set(PINNED_RELEASE_LATENCY_WORKLOADS.keys())
                    | set(MANDATORY_RELEASE_LATENCY_CELLS)
                    | set(MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS.keys())
                    | {"A_verify_64cand_cell", "A_verify_64cand_analytic"}
                )
                global_hcc: Set[Tuple[str, str, int]] = set()
                global_clks: List[int] = []

                for r in rows:
                    cache_mode = r["cache"].strip()
                    if cache_mode not in ("warm", "cold"):
                        errors.append(
                            f"{tag}/latency.csv cell {r['cell']}: invalid cache='{r['cache']}' (expected 'warm' or 'cold')"
                        )
                        continue
                    ns = int(r["ns"])
                    cyc = int(r["cycles"])
                    jobs = int(r["jobs"])
                    mig = int(r["migrations"])
                    blk = int(r["block"])
                    cpu_i = int(r["cpu"])
                    clk_i = int(r["clock_khz"])
                    host_s = r["host"].strip()
                    comp_s = r["compiler"].strip()
                    cell_s = r["cell"].strip()
                    impl_s = r["impl"].strip()
                    if not _is_valid_revision_sha64(r.get("sha", "")):
                        errors.append(f"{tag}/latency.csv cell {cell_s}: invalid/zero 64-hex sha='{r.get('sha', '')}'")
                    for hfield in ("input_hash", "output_hash", "trace_hash"):
                        hv = r.get(hfield, "")
                        if not _is_valid_digest_hex64(hv):
                            errors.append(f"{tag}/latency.csv cell {cell_s}: invalid/zero 64-hex {hfield}='{hv}'")
                    if (
                        ns <= 0
                        or cyc <= 0
                        or jobs <= 0
                        or mig != 0
                        or blk < 0
                        or cpu_i < 0
                        or clk_i <= 0
                        or not host_s
                        or not comp_s
                    ):
                        errors.append(
                            f"{tag}/latency.csv cell {cell_s} ({impl_s}, {cache_mode}): "
                            f"invalid telemetry ns={ns}, cycles={cyc}, jobs={jobs}, migrations={mig}, block={blk}, "
                            f"host='{host_s}', compiler='{comp_s}', cpu={cpu_i}, clock_khz={clk_i}"
                        )
                        continue
                    if require_release_inventory:
                        row_baseline = r["sha"].strip() == RELEASE_BASELINE_SHA64
                        exp_th = compute_latency_trace_hash(
                            cell_s, impl_s, blk, jobs, ns, cyc, baseline_v100=row_baseline
                        )
                        if r["trace_hash"].strip() != exp_th:
                            errors.append(
                                f"{tag}/latency.csv ({cell_s}, {impl_s}, block={blk}): "
                                f"trace_hash {r['trace_hash'].strip()} != expected {exp_th}"
                            )
                        if (cell_s, impl_s) in PINNED_RELEASE_LATENCY_EXECUTIONS:
                            exp_jobs, exp_bout, exp_ohash = PINNED_RELEASE_LATENCY_EXECUTIONS[(cell_s, impl_s)]
                            if (jobs, r["bytes_out"].strip(), r["output_hash"].strip()) != (
                                exp_jobs,
                                exp_bout,
                                exp_ohash,
                            ):
                                errors.append(
                                    f"{tag}/latency.csv ({cell_s}, {impl_s}, {cache_mode}): execution/output "
                                    f"(jobs={jobs}, bytes_out={r['bytes_out'].strip()}, output_hash={r['output_hash'].strip()}) != "
                                    f"pinned {(exp_jobs, exp_bout, exp_ohash)}"
                                )
                    global_hcc.add((host_s, comp_s, cpu_i))
                    global_clks.append(clk_i)
                    meta: LatMeta = (
                        r["pair"].strip(),
                        r["scope"].strip(),
                        r["profile"].strip(),
                        r["batch"].strip(),
                        r["input_bits"].strip(),
                        r["input_hash"].strip(),
                    )
                    out_sig = (r["bytes_out"].strip(), r["output_hash"].strip())
                    env_sig: LatEnv = (host_s, comp_s, cpu_i, clk_i)
                    sel_s = r["selector"].strip()
                    act_s = r["active"].strip()
                    isa_sig = (sel_s, act_s)
                    if impl_s == "bobcat":
                        k2 = (cell_s, cache_mode)
                        bset = bc_blocks.setdefault(k2, set())
                        if blk in bset:
                            errors.append(f"{tag}/latency.csv {k2} (bobcat): duplicate block {blk}")
                        bset.add(blk)
                        if k2 in bc_jobs and bc_jobs[k2] != jobs:
                            errors.append(
                                f"{tag}/latency.csv {k2} (bobcat): inconsistent block jobs {jobs} != {bc_jobs[k2]}"
                            )
                        if k2 in bc_meta and bc_meta[k2] != meta:
                            errors.append(
                                f"{tag}/latency.csv {k2} (bobcat): inconsistent block metadata {meta} != {bc_meta[k2]}"
                            )
                        if k2 in bc_out and bc_out[k2] != out_sig:
                            errors.append(
                                f"{tag}/latency.csv {k2} (bobcat): inconsistent block output {out_sig} != {bc_out[k2]}"
                            )
                        if k2 in bc_env and bc_env[k2] != env_sig:
                            errors.append(
                                f"{tag}/latency.csv {k2} (bobcat): inconsistent block environment {env_sig} != {bc_env[k2]}"
                            )
                        if k2 in bc_isa and bc_isa[k2] != isa_sig:
                            errors.append(
                                f"{tag}/latency.csv {k2} (bobcat): inconsistent block (selector, active) "
                                f"{isa_sig} != {bc_isa[k2]}"
                            )
                        if require_release_inventory:
                            if act_s not in IMPLIED_GOLDEN_ISA_LADDER:
                                errors.append(
                                    f"{tag}/latency.csv ({cell_s}, {cache_mode}, block={blk}): "
                                    f"invalid bobcat active ISA '{act_s}'"
                                )
                            if cell_s in mandatory_lat_cell_universe:
                                if sel_s != "Auto":
                                    errors.append(
                                        f"{tag}/latency.csv ({cell_s}, {cache_mode}, block={blk}): "
                                        f"mandatory bobcat row must have selector='Auto', got '{sel_s}'"
                                    )
                            elif sel_s != "Auto":
                                if sel_s not in IMPLIED_GOLDEN_ISA_LADDER:
                                    errors.append(
                                        f"{tag}/latency.csv ({cell_s}, {cache_mode}, block={blk}): "
                                        f"unknown bobcat selector '{sel_s}'"
                                    )
                                elif act_s != sel_s:
                                    errors.append(
                                        f"{tag}/latency.csv ({cell_s}, {cache_mode}, block={blk}): "
                                        f"explicit bobcat selector '{sel_s}' != active ISA '{act_s}'"
                                    )
                            if sel_s == "Auto":
                                lat_bc_auto_acts.add(act_s)
                            lat_bc_row_isas.append((cell_s, cache_mode, blk, sel_s, act_s))
                        bc_jobs[k2] = jobs
                        bc_meta[k2] = meta
                        bc_out[k2] = out_sig
                        bc_env[k2] = env_sig
                        bc_isa[k2] = isa_sig
                        bc_pairs.setdefault(k2, []).append((ns, jobs))
                    else:
                        k3 = (cell_s, cache_mode, impl_s)
                        iset = inc_blocks.setdefault(k3, set())
                        if blk in iset:
                            errors.append(f"{tag}/latency.csv {k3}: duplicate block {blk}")
                        iset.add(blk)
                        if k3 in inc_jobs and inc_jobs[k3] != jobs:
                            errors.append(
                                f"{tag}/latency.csv {k3}: inconsistent incumbent block jobs {jobs} != {inc_jobs[k3]}"
                            )
                        if k3 in inc_meta and inc_meta[k3] != meta:
                            errors.append(
                                f"{tag}/latency.csv {k3}: inconsistent incumbent block metadata {meta} != {inc_meta[k3]}"
                            )
                        if k3 in inc_out and inc_out[k3] != out_sig:
                            errors.append(
                                f"{tag}/latency.csv {k3}: inconsistent incumbent block output {out_sig} != {inc_out[k3]}"
                            )
                        if k3 in inc_env and inc_env[k3] != env_sig:
                            errors.append(
                                f"{tag}/latency.csv {k3}: inconsistent incumbent block environment {env_sig} != {inc_env[k3]}"
                            )
                        if k3 in inc_isa and inc_isa[k3] != isa_sig:
                            errors.append(
                                f"{tag}/latency.csv {k3}: inconsistent incumbent block (selector, active) "
                                f"{isa_sig} != {inc_isa[k3]}"
                            )
                        inc_jobs[k3] = jobs
                        inc_meta[k3] = meta
                        inc_out[k3] = out_sig
                        inc_env[k3] = env_sig
                        inc_isa[k3] = isa_sig
                        inc_pairs.setdefault(k3, []).append((ns, jobs))

                if require_release_inventory:
                    if len(lat_bc_auto_acts) != 1 or next(iter(lat_bc_auto_acts)) not in IMPLIED_GOLDEN_ISA_LADDER:
                        errors.append(
                            f"{tag}/latency.csv: expected exactly 1 valid bobcat Auto active ISA across mandatory rows, "
                            f"got {sorted(lat_bc_auto_acts)}"
                        )
                    else:
                        resolved_lat_isa = next(iter(lat_bc_auto_acts))
                        allowed_host_isas = set(IMPLIED_GOLDEN_ISA_LADDER[resolved_lat_isa]) - {"Auto"}
                        for rc_cell, rc_cm, rc_blk, rc_sel, rc_act in lat_bc_row_isas:
                            if rc_act not in allowed_host_isas:
                                errors.append(
                                    f"{tag}/latency.csv ({rc_cell}, {rc_cm}, block={rc_blk}): "
                                    f"bobcat active ISA '{rc_act}' (selector='{rc_sel}') incompatible with "
                                    f"resolved host Auto='{resolved_lat_isa}'"
                                )

                if len(global_hcc) > 1:
                    errors.append(
                        f"{tag}/latency.csv: mixed measurement environment (host, compiler, cpu) across rows: {sorted(global_hcc)}"
                    )
                if global_clks:
                    min_clk, max_clk = min(global_clks), max(global_clks)
                    if (max_clk - min_clk) * 50 > min_clk:
                        errors.append(
                            f"{tag}/latency.csv: >2% clock_khz spread across rows ({min_clk}..{max_clk} kHz)"
                        )
                for k2, bset in sorted(bc_blocks.items()):
                    if bset != set(range(len(bset))):
                        errors.append(
                            f"{tag}/latency.csv {k2} (bobcat): non-contiguous block IDs {sorted(bset)} "
                            f"(expected 0..{len(bset) - 1})"
                        )
                for k3, iset in sorted(inc_blocks.items()):
                    if iset != set(range(len(iset))):
                        errors.append(
                            f"{tag}/latency.csv {k3}: non-contiguous incumbent block IDs {sorted(iset)} "
                            f"(expected 0..{len(iset) - 1})"
                        )

                bc_med: Dict[Tuple[str, str], Tuple[int, int]] = {}
                for k2, pairs in bc_pairs.items():
                    ps = sorted(pairs, key=lambda x: fractions.Fraction(x[0], x[1]))
                    bc_med[k2] = ps[len(ps) // 2]
                return (
                    bc_med,
                    bc_blocks,
                    bc_jobs,
                    bc_meta,
                    bc_out,
                    bc_env,
                    inc_pairs,
                    inc_blocks,
                    inc_jobs,
                    inc_meta,
                    inc_out,
                    inc_env,
                )

            (
                base_med,
                base_bc_blocks,
                base_bc_jobs,
                base_bc_meta,
                base_bc_out,
                base_bc_env,
                _base_inc_by_impl,
                base_inc_blocks,
                base_inc_jobs,
                base_inc_meta,
                base_inc_out,
                base_inc_env,
            ) = _index_latency_inventory(b_rows, "baseline")
            (
                cand_med,
                cand_bc_blocks,
                cand_bc_jobs,
                cand_bc_meta,
                cand_bc_out,
                cand_bc_env,
                cand_inc_by_impl,
                cand_inc_blocks,
                cand_inc_jobs,
                cand_inc_meta,
                cand_inc_out,
                cand_inc_env,
            ) = _index_latency_inventory(c_rows, "candidate")
            if require_release_inventory and not allow_cross_host and base_lat_auto_isas != cand_lat_auto_isas:
                errors.append(
                    f"latency.csv: bobcat Auto active ISA changed across baseline ({sorted(base_lat_auto_isas)}) "
                    f"and candidate ({sorted(cand_lat_auto_isas)}) without --allow-cross-host"
                )

            # Parse user --floors max_ns_per_job as exact Decimal values; enforce min() across
            # ALL applicable default and user keys (global AND :warm/:cold) so overrides NEVER weaken a ceiling!
            user_abs_raw = floors.get("max_ns_per_job", {})
            user_abs_limits: Dict[str, decimal.Decimal] = {}
            if not isinstance(user_abs_raw, dict):
                errors.append("--floors 'max_ns_per_job' must be a JSON object")
            else:
                for fk, fv in user_abs_raw.items():
                    try:
                        dv = fv if isinstance(fv, decimal.Decimal) else decimal.Decimal(str(fv))
                    except Exception:
                        errors.append(f"--floors max_ns_per_job['{fk}']: invalid numeric value '{fv}'")
                        continue
                    if isinstance(fv, bool) or not dv.is_finite() or dv <= decimal.Decimal("0"):
                        errors.append(f"--floors max_ns_per_job['{fk}']: limit '{fv}' must be finite > 0")
                        continue
                    user_abs_limits[fk] = dv

            base_inc_impls: Dict[Tuple[str, str], Set[str]] = {}
            for b_cid, b_cm, b_im in base_inc_blocks:
                base_inc_impls.setdefault((b_cid, b_cm), set()).add(b_im)

            baseline_latency_cell_migrations: Dict[str, str] = {
                "A_verify_64cand_cell": "A_verify_64cand_analytic",
            }

            def _validate_latency_side_pairing_and_inventory(
                s_med: Dict[Tuple[str, str], Tuple[int, int]],
                s_bc_blocks: Dict[Tuple[str, str], Set[int]],
                s_bc_meta: Dict[Tuple[str, str], LatMeta],
                s_bc_out: Dict[Tuple[str, str], Tuple[str, str]],
                s_bc_env: Dict[Tuple[str, str], LatEnv],
                s_inc_by_impl: Dict[Tuple[str, str, str], List[Tuple[int, int]]],
                s_inc_blocks: Dict[Tuple[str, str, str], Set[int]],
                s_inc_meta: Dict[Tuple[str, str, str], LatMeta],
                s_inc_out: Dict[Tuple[str, str, str], Tuple[str, str]],
                s_inc_env: Dict[Tuple[str, str, str], LatEnv],
                s_shas: Set[str],
                side_is_extended: bool,
                tag: str,
            ) -> None:
                for (s_cid, s_cm, s_im), s_iblocks in sorted(s_inc_blocks.items()):
                    if (s_cid, s_cm) not in s_bc_blocks:
                        errors.append(
                            f"{tag}/latency.csv incumbent ({s_cid}, {s_cm}, {s_im}): missing paired 'bobcat' cell"
                        )
                        continue
                    exp_blocks = s_bc_blocks[(s_cid, s_cm)]
                    if s_iblocks != exp_blocks or exp_blocks != set(range(len(exp_blocks))):
                        errors.append(
                            f"{tag}/latency.csv incumbent ({s_cid}, {s_cm}, {s_im}): incomplete/mismatched block set "
                            f"{sorted(s_iblocks)} != bobcat blocks {sorted(exp_blocks)}"
                        )
                    if s_inc_meta[(s_cid, s_cm, s_im)] != s_bc_meta[(s_cid, s_cm)]:
                        errors.append(
                            f"{tag}/latency.csv incumbent ({s_cid}, {s_cm}, {s_im}): workload metadata "
                            f"{s_inc_meta[(s_cid, s_cm, s_im)]} != bobcat {s_bc_meta[(s_cid, s_cm)]}"
                        )
                    if (s_cid, s_cm) in s_bc_env and (s_cid, s_cm, s_im) in s_inc_env:
                        bh, bcomp, bcpu, bclk = s_bc_env[(s_cid, s_cm)]
                        ih, icomp, icpu, iclk = s_inc_env[(s_cid, s_cm, s_im)]
                        if (bh, bcomp, bcpu) != (ih, icomp, icpu) or abs(iclk - bclk) * 50 > bclk:
                            errors.append(
                                f"{tag}/latency.csv incumbent ({s_cid}, {s_cm}, {s_im}): mismatched measurement "
                                f"environment {(ih, icomp, icpu, iclk)} vs bobcat {(bh, bcomp, bcpu, bclk)}"
                            )
                if require_release_inventory:
                    for (s_cid, s_cm), s_meta in sorted(s_bc_meta.items()):
                        if s_cid in PINNED_RELEASE_LATENCY_WORKLOADS:
                            exp_w = PINNED_RELEASE_LATENCY_WORKLOADS[s_cid]
                            if s_meta != exp_w:
                                errors.append(
                                    f"{tag}/latency.csv ({s_cid}, {s_cm}): workload {s_meta} != pinned QA fixture {exp_w}"
                                )
                        if s_cid == "K_osd_qr1h_ord2":
                            b_out, o_hash = s_bc_out[(s_cid, s_cm)]
                            if b_out != "9" or o_hash != PINNED_K_OSD_QR1H_ORD2_OUTPUT_HASH:
                                errors.append(
                                    f"{tag}/latency.csv ({s_cid}, {s_cm}): invalid QR-1H OSD-2 output "
                                    f"(bytes_out={b_out}, output_hash={o_hash}; expected 9B {PINNED_K_OSD_QR1H_ORD2_OUTPUT_HASH})"
                                )
                            if (s_cid, s_cm, "ref_osd_qr1h_scalar") in s_inc_out:
                                ib_out, io_hash = s_inc_out[(s_cid, s_cm, "ref_osd_qr1h_scalar")]
                                if ib_out != "9" or io_hash != PINNED_K_OSD_QR1H_ORD2_OUTPUT_HASH:
                                    errors.append(
                                        f"{tag}/latency.csv ({s_cid}, {s_cm}, ref_osd_qr1h_scalar): invalid QR-1H OSD-2 output"
                                    )
                    for req_cid in MANDATORY_RELEASE_LATENCY_CELLS:
                        if (req_cid, "warm") not in s_med:
                            errors.append(f"{tag}/latency.csv: missing mandatory release cell ('{req_cid}', 'warm')")
                    ver_cid_s: Optional[str] = None
                    if ("A_verify_64cand_analytic", "warm") in s_med:
                        ver_cid_s = "A_verify_64cand_analytic"
                    elif ("A_verify_64cand_cell", "warm") in s_med:
                        ver_cid_s = "A_verify_64cand_cell"
                    else:
                        errors.append(
                            f"{tag}/latency.csv: missing mandatory verifier cell "
                            "('A_verify_64cand_analytic' or 'A_verify_64cand_cell', 'warm')"
                        )
                    for req_cid, req_im in MANDATORY_RELEASE_LATENCY_INCUMBENTS.items():
                        if (req_cid, "warm", req_im) not in s_inc_by_impl:
                            errors.append(
                                f"{tag}/latency.csv: missing mandatory incumbent '{req_im}' for ('{req_cid}', 'warm')"
                            )
                    if ver_cid_s is not None and (ver_cid_s, "warm", "ref_verifier_scalar") not in s_inc_by_impl:
                        errors.append(
                            f"{tag}/latency.csv: missing mandatory incumbent 'ref_verifier_scalar' for ('{ver_cid_s}', 'warm')"
                        )
                    if side_is_extended or (s_shas and s_shas != {RELEASE_BASELINE_SHA64}):
                        for extended_cid, extended_im in MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS.items():
                            if (extended_cid, "warm") not in s_med:
                                errors.append(
                                    f"{tag}/latency.csv: missing mandatory extended cell ('{extended_cid}', 'warm')"
                                )
                            if (extended_cid, "warm", extended_im) not in s_inc_by_impl:
                                errors.append(
                                    f"{tag}/latency.csv: missing mandatory incumbent '{extended_im}' for ('{extended_cid}', 'warm')"
                                )

            if require_release_inventory:
                _validate_latency_side_pairing_and_inventory(
                    base_med,
                    base_bc_blocks,
                    base_bc_meta,
                    base_bc_out,
                    base_bc_env,
                    _base_inc_by_impl,
                    base_inc_blocks,
                    base_inc_meta,
                    base_inc_out,
                    base_inc_env,
                    b_shas,
                    base_is_release_extended,
                    "baseline",
                )
            _validate_latency_side_pairing_and_inventory(
                cand_med,
                cand_bc_blocks,
                cand_bc_meta,
                cand_bc_out,
                cand_bc_env,
                cand_inc_by_impl,
                cand_inc_blocks,
                cand_inc_meta,
                cand_inc_out,
                cand_inc_env,
                c_shas,
                cand_is_release_extended,
                "candidate",
            )

            # Unconditional baseline incumbent presence, block count, jobs, output_hash,
            # workload metadata, and cross-revision environment/clock parity!
            for (b_cid, b_cm), b_ims in sorted(base_inc_impls.items()):
                eff_cid = b_cid
                if (eff_cid, b_cm) not in cand_med and b_cid in baseline_latency_cell_migrations:
                    mig_cid = baseline_latency_cell_migrations[b_cid]
                    if (mig_cid, b_cm) in cand_med:
                        eff_cid = mig_cid
                for req_im in sorted(b_ims):
                    if (eff_cid, b_cm, req_im) not in cand_inc_by_impl:
                        errors.append(
                            f"candidate/latency.csv: missing baseline incumbent '{req_im}' for ({eff_cid}, {b_cm})"
                        )
                        continue
                    b_iblk = base_inc_blocks[(b_cid, b_cm, req_im)]
                    c_iblk = cand_inc_blocks[(eff_cid, b_cm, req_im)]
                    if len(c_iblk) < len(b_iblk):
                        errors.append(
                            f"candidate/latency.csv incumbent ({eff_cid}, {b_cm}, {req_im}): "
                            f"block count {len(c_iblk)} < baseline {len(b_iblk)}"
                        )
                    if cand_inc_jobs[(eff_cid, b_cm, req_im)] != base_inc_jobs[(b_cid, b_cm, req_im)]:
                        errors.append(
                            f"candidate/latency.csv incumbent ({eff_cid}, {b_cm}, {req_im}): jobs "
                            f"{cand_inc_jobs[(eff_cid, b_cm, req_im)]} != baseline {base_inc_jobs[(b_cid, b_cm, req_im)]}"
                        )
                    if cand_inc_out[(eff_cid, b_cm, req_im)] != base_inc_out[(b_cid, b_cm, req_im)]:
                        errors.append(
                            f"candidate/latency.csv incumbent ({eff_cid}, {b_cm}, {req_im}): deterministic output drift vs baseline "
                            f"{cand_inc_out[(eff_cid, b_cm, req_im)]} != {base_inc_out[(b_cid, b_cm, req_im)]}"
                        )
                    if not allow_cross_host and (b_cid, b_cm, req_im) in base_inc_env and (eff_cid, b_cm, req_im) in cand_inc_env:
                        bih, bicomp, bicpu, biclk = base_inc_env[(b_cid, b_cm, req_im)]
                        cih, cicomp, cicpu, ciclk = cand_inc_env[(eff_cid, b_cm, req_im)]
                        if (cih, cicomp, cicpu) != (bih, bicomp, bicpu) or abs(ciclk - biclk) * 50 > biclk:
                            errors.append(
                                f"candidate/latency.csv incumbent ({eff_cid}, {b_cm}, {req_im}): cross-revision environment/clock "
                                f"drift {(cih, cicomp, cicpu, ciclk)} vs baseline {(bih, bicomp, bicpu, biclk)}"
                            )
                    if eff_cid == b_cid:
                        if cand_inc_meta[(eff_cid, b_cm, req_im)] != base_inc_meta[(b_cid, b_cm, req_im)]:
                            errors.append(
                                f"candidate/latency.csv incumbent ({eff_cid}, {b_cm}, {req_im}): metadata drift vs baseline "
                                f"{cand_inc_meta[(eff_cid, b_cm, req_im)]} != {base_inc_meta[(b_cid, b_cm, req_im)]}"
                            )

            # Enforce full QA-owned release cell, incumbent, and pinned workload inventory (/04 & /03 & )!
            mandatory_inc_lookup: Dict[str, str] = dict(MANDATORY_RELEASE_LATENCY_INCUMBENTS)
            mandatory_inc_lookup.update(MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS)
            mandatory_inc_lookup["A_verify_64cand_cell"] = "ref_verifier_scalar"
            mandatory_inc_lookup["A_verify_64cand_analytic"] = "ref_verifier_scalar"


            if grid is not None:
                if "min_blocks" in grid:
                    req_min_b = int(grid["min_blocks"])
                    for (g_cid, g_cm), bset in sorted(cand_bc_blocks.items()):
                        if len(bset) < req_min_b:
                            errors.append(
                                f"candidate/latency.csv ({g_cid}, {g_cm}): block count {len(bset)} < --grid min_blocks {req_min_b}"
                            )
                if "latency_cells" in grid:
                    for g_lc in grid["latency_cells"]:
                        if isinstance(g_lc, str):
                            if (g_lc, "warm") not in cand_med and (g_lc, "cold") not in cand_med:
                                errors.append(f"candidate/latency.csv: missing --grid required latency cell '{g_lc}'")
                        elif isinstance(g_lc, dict):
                            lc_name = str(g_lc["cell"])
                            lc_cache = str(g_lc.get("cache", "warm"))
                            if (lc_name, lc_cache) not in cand_med:
                                errors.append(
                                    f"candidate/latency.csv: missing --grid required latency cell ('{lc_name}', '{lc_cache}')"
                                )
                            if "incumbent" in g_lc:
                                lc_inc = str(g_lc["incumbent"])
                                if require_release_inventory and lc_name in mandatory_inc_lookup and lc_inc != mandatory_inc_lookup[lc_name]:
                                    errors.append(
                                        f"latency.csv --grid cell '{lc_name}': incumbent '{lc_inc}' "
                                        f"conflicts with mandatory QA incumbent '{mandatory_inc_lookup[lc_name]}'"
                                    )
                                if (lc_name, lc_cache, lc_inc) not in cand_inc_by_impl:
                                    errors.append(
                                        f"candidate/latency.csv: missing --grid required incumbent '{lc_inc}' for ('{lc_name}', '{lc_cache}')"
                                    )
                            if "max_ns_per_job" in g_lc:
                                raw_gl = g_lc["max_ns_per_job"]
                                g_lim = raw_gl if isinstance(raw_gl, decimal.Decimal) else decimal.Decimal(str(raw_gl))
                                k_lim = f"{lc_name}:{lc_cache}" if "cache" in g_lc else lc_name
                                user_abs_limits[k_lim] = (
                                    min(user_abs_limits[k_lim], g_lim) if k_lim in user_abs_limits else g_lim
                                )

            mr_num, mr_den = max_reg_pct.as_integer_ratio()
            for (cid, cache_mode), (b_ns, b_jobs) in base_med.items():
                target_cid = cid
                if (target_cid, cache_mode) not in cand_med and cid in baseline_latency_cell_migrations:
                    migrated_cid = baseline_latency_cell_migrations[cid]
                    if (migrated_cid, cache_mode) in cand_med:
                        target_cid = migrated_cid
                if (target_cid, cache_mode) not in cand_med:
                    errors.append(f"latency.csv: missing baseline (cell='{cid}', cache='{cache_mode}') in candidate")
                    continue
                if len(cand_bc_blocks[(target_cid, cache_mode)]) < len(base_bc_blocks[(cid, cache_mode)]):
                    errors.append(
                        f"latency.csv cell {target_cid} ({cache_mode}): candidate blocks "
                        f"{len(cand_bc_blocks[(target_cid, cache_mode)])} < baseline {len(base_bc_blocks[(cid, cache_mode)])}"
                    )
                if cand_bc_jobs[(target_cid, cache_mode)] != base_bc_jobs[(cid, cache_mode)]:
                    errors.append(
                        f"latency.csv cell {target_cid} ({cache_mode}): bobcat jobs "
                        f"{cand_bc_jobs[(target_cid, cache_mode)]} != baseline {base_bc_jobs[(cid, cache_mode)]}"
                    )
                if not allow_cross_host and (cid, cache_mode) in base_bc_env and (target_cid, cache_mode) in cand_bc_env:
                    bh, bcomp, bcpu, bclk = base_bc_env[(cid, cache_mode)]
                    ch, ccomp, ccpu, cclk = cand_bc_env[(target_cid, cache_mode)]
                    if (ch, ccomp, ccpu) != (bh, bcomp, bcpu) or abs(cclk - bclk) * 50 > bclk:
                        errors.append(
                            f"latency.csv cell {target_cid} ({cache_mode}): cross-revision environment/clock drift "
                            f"{(ch, ccomp, ccpu, cclk)} vs baseline {(bh, bcomp, bcpu, bclk)}"
                        )
                if target_cid == cid:
                    if cand_bc_meta[(target_cid, cache_mode)] != base_bc_meta[(cid, cache_mode)]:
                        errors.append(
                            f"latency.csv cell {cid} ({cache_mode}): bobcat workload metadata drift vs baseline "
                            f"{cand_bc_meta[(target_cid, cache_mode)]} != {base_bc_meta[(cid, cache_mode)]}"
                        )
                    if cand_bc_out[(target_cid, cache_mode)] != base_bc_out[(cid, cache_mode)]:
                        errors.append(
                            f"latency.csv cell {cid} ({cache_mode}): bobcat deterministic output drift vs baseline "
                            f"{cand_bc_out[(target_cid, cache_mode)]} != {base_bc_out[(cid, cache_mode)]}"
                        )
                else:
                    bm = base_bc_meta[(cid, cache_mode)]
                    cm = cand_bc_meta[(target_cid, cache_mode)]
                    if (cm[1], cm[3], cm[4], cm[5]) != (bm[1], bm[3], bm[4], bm[5]):
                        errors.append(
                            f"latency.csv migrated cell {cid}->{target_cid} ({cache_mode}): fixture input/batch drift "
                            f"{cm} vs {bm}"
                        )
                    if cand_bc_out[(target_cid, cache_mode)][0] != base_bc_out[(cid, cache_mode)][0]:
                        errors.append(
                            f"latency.csv migrated cell {cid}->{target_cid} ({cache_mode}): bobcat bytes_out drift vs baseline"
                        )
                c_ns, c_jobs = cand_med[(target_cid, cache_mode)]
                if c_ns * b_jobs * (100 * mr_den) > b_ns * c_jobs * (100 * mr_den + mr_num):
                    errors.append(f"latency.csv cell {cid} ({cache_mode}): candidate regressed > {max_reg_pct}% vs baseline")

            rev_latency_migrations: Dict[str, str] = {v: k for k, v in baseline_latency_cell_migrations.items()}
            for (cid, cache_mode), (c_ns, c_jobs) in cand_med.items():
                candidate_keys = [cid, f"{cid}:{cache_mode}"]
                if cid in rev_latency_migrations:
                    leg_cid = rev_latency_migrations[cid]
                    candidate_keys.extend([leg_cid, f"{leg_cid}:{cache_mode}"])
                applicable_limits: List[decimal.Decimal] = []
                if require_release_inventory:
                    for fk in candidate_keys:
                        if fk in DEFAULT_RELEASE_MAX_NS_PER_JOB:
                            applicable_limits.append(DEFAULT_RELEASE_MAX_NS_PER_JOB[fk])
                for fk in candidate_keys:
                    if fk in user_abs_limits:
                        applicable_limits.append(user_abs_limits[fk])
                if applicable_limits:
                    lim_ns = min(applicable_limits)
                    lim_num, lim_den = lim_ns.as_integer_ratio()
                    if c_ns * lim_den > lim_num * c_jobs:
                        errors.append(
                            f"latency.csv cell {cid} ({cache_mode}): {c_ns / c_jobs:.4f} ns exceeds ceiling {lim_ns} ns"
                        )
                for req_im_key, inc_pairs in cand_inc_by_impl.items():
                    if req_im_key[0] == cid and req_im_key[1] == cache_mode:
                        inc_sorted = sorted(inc_pairs, key=lambda x: fractions.Fraction(x[0], x[1]))
                        inc_ns, inc_jobs = inc_sorted[len(inc_sorted) // 2]
                        if c_ns * inc_jobs > inc_ns * c_jobs:
                            errors.append(
                                f"latency.csv cell {cid} ({cache_mode}): slower than incumbent {req_im_key[2]} "
                                f"({c_ns/c_jobs:.1f} > {inc_ns/inc_jobs:.1f} ns)"
                            )

    # Cross-file revision SHA consistency across candidate CSVs:
    # 1) latency.csv, quality.csv, and golden.csv are produced by a single full matrix run and must share 1 SHA;
    # 2) whenever latency.csv is freshly generated vs baseline (cand_sha != base_sha), alarms.csv must match it too.
    core3 = ("latency.csv", "quality.csv", "golden.csv")
    if require_release_inventory and all(len(base_file_shas.get(k, set())) == 1 for k in core3):
        b_core3_shas = {next(iter(base_file_shas[k])) for k in core3}
        if len(b_core3_shas) > 1:
            errors.append(
                f"baseline/{core3}: mismatched revision SHAs across core matrix CSVs ({sorted(b_core3_shas)})"
            )
        elif (
            base_is_release_extended
            and len(base_file_shas.get("alarms.csv", set())) == 1
            and base_file_shas["alarms.csv"] != base_file_shas["latency.csv"]
        ):
            errors.append(
                f"baseline/alarms.csv: release_extended revision SHA {sorted(base_file_shas['alarms.csv'])} != "
                f"baseline/latency.csv SHA {sorted(base_file_shas['latency.csv'])}"
            )
    if all(len(cand_file_shas.get(k, set())) == 1 for k in core3):
        core3_shas = {next(iter(cand_file_shas[k])) for k in core3}
        if len(core3_shas) > 1:
            errors.append(
                f"candidate/{core3}: mismatched revision SHAs across core matrix CSVs ({sorted(core3_shas)})"
            )
        elif (
            len(cand_file_shas.get("alarms.csv", set())) == 1
            and (cand_is_release_extended or cand_file_shas["latency.csv"] != base_file_shas.get("latency.csv", set()))
            and cand_file_shas["alarms.csv"] != cand_file_shas["latency.csv"]
        ):
            errors.append(
                f"candidate/alarms.csv: revision SHA {sorted(cand_file_shas['alarms.csv'])} != "
                f"freshly generated candidate/latency.csv SHA {sorted(cand_file_shas['latency.csv'])}"
            )

    if expected_h0_sha is not None:
        norm_exp = expected_h0_sha.strip().lower()
        if len(norm_exp) == 40 and re.fullmatch(r"[0-9a-f]{40}", norm_exp):
            norm_exp = norm_exp + ("0" * 24)
        if not re.fullmatch(r"[0-9a-f]{64}", norm_exp):
            errors.append(f"Invalid --expected-h0-sha {expected_h0_sha} (expected 40-hex or 64-hex SHA)")
        elif cand_file_shas.get("alarms.csv", set()) != {norm_exp}:
            errors.append(
                f"candidate/alarms.csv: revision SHA {sorted(cand_file_shas.get('alarms.csv', set()))} != "
                f"--expected-h0-sha [{norm_exp}]"
            )

    return errors


def run_selftest(repo_root: Path) -> int:
    failures: List[str] = []
    checks_run = 0

    def expect(cond: bool, msg: str) -> None:
        nonlocal checks_run
        checks_run += 1
        if not cond:
            failures.append(msg)

    expect(
        deterministic_quality_seed_hash("P_rs1b_qr44", 350, EXTENDED_SPLIT)
        == "0e9ae6d0fc3506598c61ca9e1c9cf8b953ee5a127047c407844c32e5c7866014",
        "extended quality seed domain changed",
    )
    try:
        deterministic_quality_seed_hash("P_rs1b_qr44", 350, "invalid")
    except ValueError:
        pass
    else:
        expect(False, "unknown quality split accepted")

    for macro in ("WIN32_LEAN_AND_MEAN", "NOMINMAX"):
        expect(_classify_pp_conditional("ifndef", macro, True) == "MAYBE_LIVE",
               f"Windows header guard must be visible for {macro}")
    expect(_classify_pp_conditional("ifndef", "NOT_A_BOB_CAT_PLATFORM", True) == "UNSUPPORTED",
           "unrecognized platform guard accepted")
    for expr in ("defined(__SIZEOF_INT128__)", "__SIZEOF_INT128__ == 16"):
        expect(_classify_pp_conditional("if", expr, True) == "MAYBE_LIVE",
               f"both target widths must remain reachable for {expr}")

    base_files = load_repo_files_for_source_check(repo_root)
    exports = base_files["abi/exports.txt"].split()
    macho = "".join(f"0000000000001000 T _{name}\n" for name in exports)
    expect(macho_exports_match(macho, exports), "valid Mach-O BOBCAT_2.0 export set rejected")
    expect(not macho_exports_match(macho + "0000000000001010 D _extra\n", exports),
           "unexpected Mach-O data export accepted")
    sd_exports = base_files["abi/soft_decision_exports.txt"].split()
    sd_macho = "".join(f"0000000000001000 T _{name}\n" for name in sd_exports)
    expect(macho_exports_match(sd_macho, sd_exports), "valid Mach-O BOBCAT_2.0 export set rejected")
    clean_errs = check_source_map(base_files)
    expect(not clean_errs, f"Clean BOBCAT_2.0 repository failed check_source_map: {clean_errs}")

    # Negative source mutations across BOBCAT_2.0 (every single mutation must independently force errors!)
    mutations: List[Tuple[str, Callable[[Dict[str, str]], None], Tuple[str, ...]]] = [
        ("AGENTS.md anchor tamper", lambda m: m.__setitem__("AGENTS.md", m["AGENTS.md"] + "\ndrift\n"),
            ("AGENTS.md Spec Anchor drift vs scripts/anchor.json",)),
        ("anchor.json abi_export_count drift 26->50", lambda m: m.__setitem__(
            "scripts/anchor.json", m["scripts/anchor.json"].replace('"abi_export_count": 26', '"abi_export_count": 50', 1)),
            ("AGENTS.md Spec Anchor export count mismatch vs scripts/anchor.json",)),
        ("A1 soft_decision.h struct alignment/field drift vs abi/layout.json", lambda m: m.__setitem__(
            "include/bobcat/soft_decision.h",
            m["include/bobcat/soft_decision.h"].replace(
                "uint32_t profile, algorithm, uap, flags, copies;",
                "uint32_t profile, algorithm, uap, flags, copies, extra;",
                1)),
            ("abi/layout.json layout drift on 'bobcat_golay_short_params_t'",)),
        ("A1 abi/layout.json offset tamper vs soft_decision.h", lambda m: m.__setitem__(
            "abi/layout.json",
            m["abi/layout.json"].replace('"coset_mask": 24', '"coset_mask": 32', 1)),
            ("abi/layout.json layout drift on 'bobcat_golay_short_params_t'",)),
        ("A1 reachability.json byte_offset_lp64 drift", lambda m: m.__setitem__(
            "scripts/reachability.json",
            m["scripts/reachability.json"].replace('"byte_offset_lp64": 16', '"byte_offset_lp64": 24', 1)),
            ("byte_offset_lp64=24 != derived LP64 offset 16",)),
        ("A1 reachability.json table_slot_index drift", lambda m: m.__setitem__(
            "scripts/reachability.json",
            m["scripts/reachability.json"].replace('"table_slot_index": 2', '"table_slot_index": 99', 1)),
            ("table_slot_index=99 != expected 2",)),
        ("namespace active vs unused::invoke unqualified callgraph collision", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke();",
                1)
            + "\nnamespace active { void invoke() {} }\nnamespace unused { static void invoke() { const bobcat::KernelTable *tbl = nullptr; tbl->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u); } }\n"),
            ("UNREACHABLE KERNEL SLOT",)),
        ("ambiguous multi-TU qualified callgraph target rejected", lambda m: (
            m.__setitem__("src/soft_decision/verify/api.cpp",
                m["src/soft_decision/verify/api.cpp"].replace(
                    "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                    "ambig_ns::dispatch_accum(tbl);",
                    1)
                + "\nnamespace ambig_ns { void dispatch_accum(const bobcat::KernelTable *tbl) { (void)tbl; } }\n"),
            m.__setitem__("src/soft_decision/verify/posterior.cpp",
                m["src/soft_decision/verify/posterior.cpp"]
                + "\nnamespace ambig_ns { void dispatch_accum(const bobcat::KernelTable *tbl) { tbl->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u); } }\n")),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("anonymous-namespace collision active::invoke vs active::<anon>::invoke", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\nvoid invoke(const bobcat::KernelTable *) {}\nnamespace {\n[[maybe_unused]] static void invoke(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("same-namespace static overload collision active::invoke(KernelTable*) vs static invoke(int)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\nvoid invoke(const bobcat::KernelTable *) {}\n[[maybe_unused]] static void invoke(int) {\n    const bobcat::KernelTable *t = nullptr;\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("anonymous-namespace distinct-arity decoy invoke(KernelTable*, int)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\nvoid invoke(const bobcat::KernelTable *) {}\nnamespace {\n[[maybe_unused]] static void invoke(const bobcat::KernelTable *t, int) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("forward-declaration default-arg overload active::invoke(KernelTable*, int=0) vs static invoke(const void*)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\nvoid invoke(const bobcat::KernelTable *, int = 0);\nvoid invoke(const bobcat::KernelTable *, int) {}\nstatic void invoke(const void *p) {\n    const auto *t = static_cast<const bobcat::KernelTable *>(p);\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("sole string-literal call active::invoke(\"x\") vs static invoke()", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                'active::invoke("x");',
                1)
            + "\nnamespace active {\nvoid invoke(const char *) {}\nstatic void invoke() {\n    const bobcat::KernelTable *t = nullptr;\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("noexcept(true) & parenthesized declarator void (invoke)(KernelTable*) noexcept(true) vs static invoke(const void*)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\nvoid (invoke)(const bobcat::KernelTable *) noexcept(true) {}\nstatic void invoke(const void *p) {\n    const auto *t = static_cast<const bobcat::KernelTable *>(p);\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("defaulted template<class T = int> void invoke(KernelTable*) vs static invoke(KernelTable*, int)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\ntemplate<class T = int>\nvoid invoke(const bobcat::KernelTable *) {}\nstatic void invoke(const bobcat::KernelTable *t, int) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("C++20 requires & trailing return type template<bool B = (1 > 0)> auto invoke(...) -> decltype(0) requires (true)", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "active::invoke(tbl);",
                1)
            + "\nnamespace active {\n[[maybe_unused]] template<bool B = (1 > 0)>\nauto invoke(const bobcat::KernelTable *) -> decltype(0) requires (true) { return 0; }\nstatic void invoke(const bobcat::KernelTable *t, int) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("AMBIGUOUS CALLGRAPH EDGE", "UNREACHABLE KERNEL SLOT")),
        ("extern \"C\" \"++\" concatenated string literal overload rejected as public root", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "(void)tbl;",
                1)
            + '\nextern "C" "++" void bobcat_llr_accumulate(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n'),
            ("Adjacent concatenated string literals in extern linkage specification are forbidden", "shadows exported BOBCAT_2.0 C ABI symbol 'bobcat_llr_accumulate'", "UNREACHABLE KERNEL SLOT")),
        ("inline namespace detail shadow of public root bobcat_llr_accumulate", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "(void)tbl;",
                1)
            + "\ninline namespace detail {\nvoid bobcat_llr_accumulate(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("shadows exported BOBCAT_2.0 C ABI symbol 'bobcat_llr_accumulate'", "UNREACHABLE KERNEL SLOT")),
        ("non-extern-C global C++ overload shadow of public root bobcat_llr_accumulate", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "(void)tbl;",
                1)
            + "\nvoid bobcat_llr_accumulate(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n"),
            ("shadows exported BOBCAT_2.0 C ABI symbol 'bobcat_llr_accumulate'", "UNREACHABLE KERNEL SLOT")),
        ("extern \"C\" inside inline namespace detail rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "(void)tbl;",
                1)
            + "\ninline namespace detail {\nextern \"C\" void bobcat_llr_accumulate_fake(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n}\n"),
            ("inside a C++ namespace/type scope is forbidden", "UNREACHABLE KERNEL SLOT")),
        ("static function in .hpp header rejected as public C ABI root", lambda m: (
            m.__setitem__("src/soft_decision/verify/api.cpp",
                m["src/soft_decision/verify/api.cpp"].replace(
                    "bobcat_status_t bobcat_llr_accumulate(",
                    "bobcat_status_t bobcat_llr_accumulate_renamed(",
                    1)),
            m.__setitem__("src/soft_decision/verify/internal.hpp",
                m["src/soft_decision/verify/internal.hpp"]
                + "\nstatic inline void bobcat_llr_accumulate(const bobcat::KernelTable *t) { (void)bobcat_llr_accumulate_renamed; (void)t; }\n")),
            ("src/soft_decision/verify/internal.hpp: function 'bobcat_llr_accumulate' shadows exported BOBCAT_2.0 C ABI symbol", "must have exactly 1 global extern \"C\" definition in src/, found 0")),
        ("extern \"C\" inline function in .hpp header rejected as public C ABI root", lambda m: (
            m.__setitem__("src/soft_decision/verify/api.cpp",
                m["src/soft_decision/verify/api.cpp"].replace(
                    "bobcat_status_t bobcat_llr_accumulate(",
                    "bobcat_status_t bobcat_llr_accumulate_renamed(",
                    1)),
            m.__setitem__("src/soft_decision/verify/internal.hpp",
                m["src/soft_decision/verify/internal.hpp"]
                + '\nextern "C" inline void bobcat_llr_accumulate(const bobcat::KernelTable *t) { (void)t; }\n')),
            ("src/soft_decision/verify/internal.hpp: function 'bobcat_llr_accumulate' shadows exported BOBCAT_2.0 C ABI symbol", "must have exactly 1 global extern \"C\" definition in src/, found 0")),
        ("extern \"C++\" function inside extern \"C\" { ... } block rejected as public root", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"]
                .replace("bobcat_status_t bobcat_llr_accumulate(", 'extern "C++" bobcat_status_t bobcat_llr_accumulate(', 1)),
            ("shadows exported BOBCAT_2.0 C ABI symbol 'bobcat_llr_accumulate'", "must have exactly 1 global extern \"C\" definition in src/, found 0")),
        ("#define UNUSED_C extern \"C\" before plain C++ function does not grant C linkage", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "(void)tbl;",
                1)
            + '\n#define UNUSED_C extern "C"\nvoid bobcat_llr_accumulate(const bobcat::KernelTable *t) {\n    t->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u);\n}\n'),
            ("Macro 'UNUSED_C' aliasing 'extern' linkage is forbidden", "shadows exported BOBCAT_2.0 C ABI symbol 'bobcat_llr_accumulate'", "UNREACHABLE KERNEL SLOT")),
        ("comment containing '{}' inside KernelTable before unregistered '= nullptr' slot", lambda m: m.__setitem__(
            "src/soft_decision/kernels/table.hpp",
            m["src/soft_decision/kernels/table.hpp"].replace(
                '#include "verify/slots.inc"',
                '#include "verify/slots.inc"\n    // Optional slots use {} initialization.\n    void (*hidden)(void) noexcept = nullptr;',
                1)),
            ("Unsupported trailing tokens / multi-declarator / initializer", "slot declaration mismatch")),
        ("comment containing '{}' inside KernelTable before unregistered plain slot", lambda m: m.__setitem__(
            "src/soft_decision/kernels/table.hpp",
            m["src/soft_decision/kernels/table.hpp"].replace(
                '#include "verify/slots.inc"',
                '#include "verify/slots.inc"\n    // Optional slots use {} initialization.\n    void (*hidden)(void) noexcept;',
                1)),
            ("slot declaration mismatch",)),
        ("BOBCAT_STANDALONE_ADAPTER conditional with live #elif '= nullptr' slot in KernelTable", lambda m: m.__setitem__(
            "src/soft_decision/kernels/table.hpp",
            m["src/soft_decision/kernels/table.hpp"].replace(
                '#include "verify/slots.inc"',
                '#include "verify/slots.inc"\n#if defined(BOBCAT_STANDALONE_ADAPTER)\n#elif defined(__cplusplus)\n    void (*hidden)(void) noexcept = nullptr;\n#endif',
                1)),
            ("Unsupported preprocessor directive", "slot declaration mismatch")),
        ("BOBCAT_STANDALONE_ADAPTER conditional with live #elif plain slot in KernelTable", lambda m: m.__setitem__(
            "src/soft_decision/kernels/table.hpp",
            m["src/soft_decision/kernels/table.hpp"].replace(
                '#include "verify/slots.inc"',
                '#include "verify/slots.inc"\n#if defined(BOBCAT_STANDALONE_ADAPTER)\n#elif defined(__cplusplus)\n    void (*hidden)(void) noexcept;\n#endif',
                1)),
            ("Unsupported preprocessor directive", "slot declaration mismatch")),
        ("BOBCAT_STANDALONE_ADAPTER conditional with #elif in general C++ source", lambda m: m.__setitem__(
            "src/soft_decision/verify/cell_registry.hpp",
            m["src/soft_decision/verify/cell_registry.hpp"].replace(
                "#if defined(BOBCAT_STANDALONE_ADAPTER)",
                "#if defined(BOBCAT_STANDALONE_ADAPTER)\n#elif defined(__cplusplus)",
                1)),
            ("unsupported '#elif' on dead '#if 0' / 'BOBCAT_STANDALONE_ADAPTER' conditional",)),
        ("compound dead conditional '#if 0 && 0' around sole slot invocation rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#if 0 && 0\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#endif",
                1)),
            ("DEAD KERNEL SLOT", "UNREACHABLE KERNEL SLOT")),
        ("'#if defined BOBCAT_STANDALONE_ADAPTER' without parens + #elif rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#if defined BOBCAT_STANDALONE_ADAPTER\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#elif defined(__cplusplus)\n    (void)tbl;\n#endif",
                1)),
            ("unsupported '#elif' on dead '#if 0' / 'BOBCAT_STANDALONE_ADAPTER' conditional", "DEAD KERNEL SLOT", "UNREACHABLE KERNEL SLOT")),
        ("'#if 1 ... #else' dead else branch around sole slot invocation rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#if 1\n    (void)tbl;\n#else\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#endif",
                1)),
            ("DEAD KERNEL SLOT", "UNREACHABLE KERNEL SLOT")),
        ("unknown macro '#ifdef BOBCAT_UNKNOWN_DEAD_FLAG' rejected fail-closed", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#ifdef BOBCAT_UNKNOWN_DEAD_FLAG\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#endif",
                1)),
            ("unsupported or malformed preprocessor conditional directive",)),
        ("platform-conditional '#if defined(__APPLE__)' around slot call rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#if defined(__APPLE__)\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#endif",
                1)),
            ("KernelTable slot invocation inside preprocessor conditional block is forbidden",)),
        ("platform-conditional '#if defined(__SIZEOF_INT128__)' around slot call rejected", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace(
                "tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);",
                "#if defined(__SIZEOF_INT128__)\n    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);\n#endif",
                1)),
            ("KernelTable slot invocation inside preprocessor conditional block is forbidden",)),
        ("R3 Part A alignas(64) qualifier on KernelTable slot", lambda m: m.__setitem__(
            "src/soft_decision/verify/slots.inc",
            m["src/soft_decision/verify/slots.inc"].replace(
                "void (*llr_accumulate)(",
                "alignas(64) void (*llr_accumulate)(",
                1)),
            ("Unsupported alignas(...) qualifier in KernelTable member",)),
        ("R3 Part A comma-declared function pointer slot in KernelTable", lambda m: m.__setitem__(
            "src/soft_decision/verify/slots.inc",
            m["src/soft_decision/verify/slots.inc"].replace(
                "size_t len) noexcept;",
                "size_t len) noexcept, (*extra_slot)(void) noexcept;",
                1)),
            ("Unsupported trailing tokens / multi-declarator / initializer",)),
        ("Part 1 soft_decision.h multi-pointer declarator 'const void *first, *data;'", lambda m: m.__setitem__(
            "include/bobcat/soft_decision.h",
            m["include/bobcat/soft_decision.h"].replace(
                "const void *data;",
                "const void *first, *data;",
                1)),
            ("abi/layout.json layout drift on 'bobcat_osd_params_t'",)),
        ("Part 1 direct KernelTable slot moved before #include slots.inc", lambda m: (
            m.__setitem__("src/soft_decision/verify/slots.inc", m["src/soft_decision/verify/slots.inc"].replace(
                "void (*llr_finalize_i8)(const int16_t *accum, int8_t *out_llr, size_t len) noexcept;", "")),
            m.__setitem__("src/soft_decision/kernels/table.hpp", m["src/soft_decision/kernels/table.hpp"].replace(
                '#include "verify/slots.inc"',
                'void (*llr_finalize_i8)(const int16_t *accum, int8_t *out_llr, size_t len) noexcept;\n    #include "verify/slots.inc"',
                1))),
            ("KernelTable (src/soft_decision/kernels/table.hpp) slot declaration mismatch",)),
        ("Part 1 malformed array declarator in KernelTable leading field", lambda m: m.__setitem__(
            "src/soft_decision/kernels/table.hpp",
            m["src/soft_decision/kernels/table.hpp"].replace(
                "struct KernelTable {",
                "struct KernelTable {\n    uint32_t bad_arr[MAX_N];",
                1)),
            ("malformed declarator 'bad_arr[MAX_N]'",)),
        ("Part 1 multi-root bobcat_ble_encode path broken while bobcat_ble_decode intact", lambda m: m.__setitem__(
            "src/soft_decision/core/deferred/ble.cpp",
            m["src/soft_decision/core/deferred/ble.cpp"].replace(
                "bobcat::wireless::ble_encode_entry(",
                "(BOBCAT_ERR_INVALID_ARG); (void)(",
                1)),
            ("UNREACHABLE KERNEL SLOT: 'WirelessKernelTable::reverse_bytes_lsb_msb'",)),
        ("A1 slot moved into unreferenced dead helper in internal_caller", lambda m: m.__setitem__(
            "src/soft_decision/verify/api.cpp",
            m["src/soft_decision/verify/api.cpp"].replace("tbl->llr_accumulate(", "(void)(")
            + "\nstatic void dead_orphan_accum(const bobcat::KernelTable *tbl) noexcept { tbl->llr_accumulate(nullptr, nullptr, nullptr, 0u, 0u); }\n"),
            ("UNREACHABLE KERNEL SLOT: 'KernelTable::llr_accumulate'",)),
        ("duplicate anchor heading", lambda m: m.__setitem__(
            "AGENTS.md", m["AGENTS.md"] + "\n### Repo Spec Anchor (Compaction-Proof — Edit Only on Explicit User Instruction)\n"),
            ("AGENTS.md must contain exactly 1 column-0 '### Repo Spec Anchor",)),
        ("extra FEC version node", lambda m: m.__setitem__(
            "src/fec/bobcat.map", m["src/fec/bobcat.map"] + "\nUNEXPECTED {};\n"),
            ("src/fec/bobcat.map: expected only the BOBCAT_2.0 version node",)),
        ("extra Soft Decision version node", lambda m: m.__setitem__(
            "src/soft_decision/bobcat_soft_decision.map", m["src/soft_decision/bobcat_soft_decision.map"] + "\nUNEXPECTED {};\n"),
            ("src/soft_decision/bobcat_soft_decision.map: expected only the BOBCAT_2.0 version node",)),
        ("missing export in src/fec/bobcat.map", lambda m: m.__setitem__(
            "src/fec/bobcat.map", m["src/fec/bobcat.map"].replace("bobcat_decode_soft;", "")),
            ("4-way BOBCAT_2.0 ABI symbol mismatch (expected 26): header=26, map=25",)),
        ("missing export in src/soft_decision/bobcat_soft_decision.map", lambda m: m.__setitem__(
            "src/soft_decision/bobcat_soft_decision.map", m["src/soft_decision/bobcat_soft_decision.map"].replace("bobcat_verify;", "")),
            ("4-way Soft Decision BOBCAT_2.0 ABI symbol mismatch (expected 67): header=67, map=66",)),
        ("wildcard in bobcat_soft_decision.map global", lambda m: m.__setitem__(
            "src/soft_decision/bobcat_soft_decision.map", m["src/soft_decision/bobcat_soft_decision.map"].replace("bobcat_verify;", "bobcat_*;")),
            ("src/soft_decision/bobcat_soft_decision.map: forbidden wildcard in global section",)),
        ("bare enum in soft_decision.h struct", lambda m: m.__setitem__(
            "include/bobcat/soft_decision.h",
            m["include/bobcat/soft_decision.h"].replace("uint32_t accepted,", "bobcat_status_t accepted,")),
            ("include/bobcat/soft_decision.h: forbidden bare enum inside public struct",)),
        ("PGO default ON in CMakeLists", lambda m: m.__setitem__(
            "CMakeLists.txt",
            m["CMakeLists.txt"].replace('option(BOBCAT_ENABLE_PGO "Enable Profile-Guided Optimization (OFF by default per AGENTS.md)" OFF)',
                                        'option(BOBCAT_ENABLE_PGO "bad" ON)')),
            ("CMakeLists.txt: BOBCAT_ENABLE_PGO must default to OFF",)),
        ("-flto in CMakeLists", lambda m: m.__setitem__("CMakeLists.txt", m["CMakeLists.txt"] + "\nadd_compile_options(-flto)\n"),
            ("CMake configuration contains forbidden -flto",)),
        ("malloc in src/fec/api.cpp", lambda m: m.__setitem__(
            "src/fec/api.cpp", m["src/fec/api.cpp"] + "\nvoid *bad_fec_fn() { return malloc(16); }\n"),
            ("src/fec/api.cpp: forbidden allocator/exception/float/STL construct 'malloc('",)),
        ("malloc in src/soft_decision/core/api.cpp", lambda m: m.__setitem__(
            "src/soft_decision/core/api.cpp", m["src/soft_decision/core/api.cpp"] + "\nvoid *bad_fn() { return malloc(16); }\n"),
            ("src/soft_decision/core/api.cpp: forbidden allocator/exception/float/STL construct 'malloc('",)),
        ("float in src/soft_decision/verify/posterior.cpp", lambda m: m.__setitem__(
            "src/soft_decision/verify/posterior.cpp", m["src/soft_decision/verify/posterior.cpp"] + "\nstatic float bad_f = 0.0f;\n"),
            ("src/soft_decision/verify/posterior.cpp: forbidden allocator/exception/float/STL construct 'float'",)),
        ("dead slot in slots.inc", lambda m: m.__setitem__(
            "src/soft_decision/verify/slots.inc", m["src/soft_decision/verify/slots.inc"] + "\nvoid (*dead_slot)(void) noexcept;\n"),
            ("KernelTable (src/soft_decision/kernels/table.hpp) slot declaration mismatch",)),
        ("#if 0 caller hiding score_terms", lambda m: m.__setitem__(
            "src/soft_decision/verify/posterior.cpp",
            "#if 0\n" + m["src/soft_decision/verify/posterior.cpp"] + "\n#endif\n"),
            ("UNREACHABLE KERNEL SLOT",)),
        ("nullptr slot in FecKernelTable shared TU body", lambda m: m.__setitem__(
            "src/fec/detail/fec_tu_body.inl",
            m["src/fec/detail/fec_tu_body.inl"].replace("&layer2_impl::boxplus_q4_array_impl", "nullptr")),
            ("kTuKernelTable contains forbidden null slot 'nullptr'",)),
        ("nullptr slot in AVX2 KernelTable", lambda m: m.__setitem__(
            "src/soft_decision/kernels/bobcat_kernels_avx2.cpp",
            m["src/soft_decision/kernels/bobcat_kernels_avx2.cpp"].replace("&k_avx2::score_terms_impl", "nullptr")),
            ("kTableAvx2 contains forbidden null slot 'nullptr'",)),
        ("missing &kTableNeonV80 in dispatch", lambda m: m.__setitem__(
            "src/soft_decision/core/dispatch.cpp",
            m["src/soft_decision/core/dispatch.cpp"].replace("&kTableNeonV80", "&kTableScalar")),
            ("src/soft_decision/core/dispatch.cpp: missing dispatch reference to &kTableNeonV80",)),
        ("removed BOBCAT_V_TIE guard in commit.cpp", lambda m: m.__setitem__(
            "src/soft_decision/core/commit.cpp",
            m["src/soft_decision/core/commit.cpp"].replace("BOBCAT_V_TIE", "0u")),
            ("src/soft_decision/core/commit.cpp missing mandatory VTC guard 'BOBCAT_V_TIE'",)),
        ("dead slot in M3-B VaraKernelTable", lambda m: m.__setitem__(
            "src/soft_decision/vara_hf/kernels.hpp",
            m["src/soft_decision/vara_hf/kernels.hpp"].replace("struct VaraKernelTable {", "struct VaraKernelTable {\n    void (*dead_vara_slot)(void) noexcept;")),
            ("VaraKernelTable (src/soft_decision/vara_hf/kernels.hpp) slot declaration mismatch",)),
        ("nullptr slot in M3-A LdpcKernelTable AVX-512", lambda m: m.__setitem__(
            "src/soft_decision/ldpc/ldpc_kernels_avx512.cpp",
            m["src/soft_decision/ldpc/ldpc_kernels_avx512.cpp"].replace("k_avx512::pack_le64_to_msb", "nullptr")),
            ("kLdpcTableAvx512 contains forbidden null slot 'nullptr'",)),
        ("missing &osd_kernels_neon_v80() in M2 OSD dispatch", lambda m: m.__setitem__(
            "src/soft_decision/osd/dispatch.cpp",
            m["src/soft_decision/osd/dispatch.cpp"].replace("&osd_kernels_neon_v80()", "&osd_kernels_scalar()")),
            ("src/soft_decision/osd/dispatch.cpp: missing dispatch reference to &osd_kernels_neon_v80()",)),
        ("#if 0 caller hiding M3-B adsb_count_valid_sums", lambda m: m.__setitem__(
            "src/soft_decision/wireless/engine.cpp",
            "#if 0\n" + m["src/soft_decision/wireless/engine.cpp"] + "\n#endif\n"),
            ("DEAD KERNEL SLOT: 'WirelessKernelTable::adsb_count_valid_sums'",)),
        ("unregistered 11th RogueKernelTable in src/", lambda m: m.__setitem__(
            "src/soft_decision/core/api.cpp",
            m["src/soft_decision/core/api.cpp"] + "\nstruct RogueKernelTable { void (*fn)(void) noexcept; };\n"),
            ("unregistered kernel dispatch table struct 'RogueKernelTable'",)),
        ("Fixtures.lean kLogAddFloorTree leaf j=1 drift vs logadd.inc", lambda m: m.__setitem__(
            "proofs/bobcat_bounds/BobcatBounds/Fixtures.lean",
            m["proofs/bobcat_bounds/BobcatBounds/Fixtures.lean"].replace(
                "(NatTree.leaf 65408)", "(NatTree.leaf 65407)", 1)),
            ("Fixtures.lean vs src/soft_decision/generated/logadd.inc mismatch at kLogAddFloorQ16[1]",)),
        ("Fixtures.lean kLogAddFlBlk128 leaf j=8192 drift vs logadd.inc", lambda m: m.__setitem__(
            "proofs/bobcat_bounds/BobcatBounds/Fixtures.lean",
            m["proofs/bobcat_bounds/BobcatBounds/Fixtures.lean"].replace(
                "def kLogAddFlBlk128 : NatTree := (NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node (NatTree.leaf 0)",
                "def kLogAddFlBlk128 : NatTree := (NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node ((NatTree.node (NatTree.leaf 2)",
                1)),
            ("Fixtures.lean vs src/soft_decision/generated/logadd.inc mismatch at kLogAddFloorQ16[8192]",)),
        ("src/soft_decision/generated/logadd.inc kLogAddFloorQ16 drift vs Fixtures.lean", lambda m: m.__setitem__(
            "src/soft_decision/generated/logadd.inc",
            m["src/soft_decision/generated/logadd.inc"].replace("65408u,", "65407u,", 1)),
            ("Fixtures.lean vs src/soft_decision/generated/logadd.inc mismatch at kLogAddFloorQ16[1]",)),
        ("Fixtures.lean kLogAddCeilQ16 formula drift vs logadd.inc", lambda m: m.__setitem__(
            "proofs/bobcat_bounds/BobcatBounds/Fixtures.lean",
            m["proofs/bobcat_bounds/BobcatBounds/Fixtures.lean"].replace(
                "kLogAddFloorQ16 j + 1", "kLogAddFloorQ16 j + 2", 1)),
            ("Fixtures.lean: 'kLogAddCeilQ16' definition drifted",)),
        ("Defs.lean qrnPilotScaleQ20 P=9 drift vs src/soft_decision/vara_hf/engine.cpp", lambda m: m.__setitem__(
            "proofs/bobcat_bounds/BobcatBounds/Defs.lean",
            m["proofs/bobcat_bounds/BobcatBounds/Defs.lean"].replace(
                "| 9 => 1910338", "| 9 => 2304885", 1)),
            ("Defs.lean vs src/soft_decision/vara_hf/engine.cpp mismatch at kQrnPilotScaleQ20[9]",)),
        ("src/soft_decision/vara_hf/engine.cpp kQrnPilotScaleQ20[9] drift vs Defs.lean", lambda m: m.__setitem__(
            "src/soft_decision/vara_hf/engine.cpp",
            m["src/soft_decision/vara_hf/engine.cpp"].replace("1910338u,", "2304885u,", 1)),
            ("Defs.lean vs src/soft_decision/vara_hf/engine.cpp mismatch at kQrnPilotScaleQ20[9]",)),
    ]

    for label, mut_fn, req_subs in mutations:
        expect(len(req_subs) >= 1, f"Mutation '{label}' must declare >= 1 required diagnostic substring")
        cloned = dict(base_files)
        mut_fn(cloned)
        m_errs = check_source_map(cloned)
        expect(bool(m_errs), f"Mutation '{label}' did NOT trigger check_source_map failure!")
        joined_errs = "\n".join(m_errs)
        for req_sub in req_subs:
            expect(
                req_sub in joined_errs,
                f"Mutation '{label}' missing expected diagnostic '{req_sub}'; got: {m_errs}",
            )

    # CSV matrix positive & negative checks
    h64 = "a" * 64
    h64_b = "b" * 64
    lat_hdr = ",".join(LATENCY_COLS)
    qual_hdr = ",".join(QUALITY_COLS)
    alm_hdr = ",".join(ALARMS_COLS)
    gld_hdr = ",".join(GOLDEN_COLS)

    lat_row_ok = f"c1,p1,bobcat,{h64},ripper,gcc13,Auto,AVX512_GFNI,A,verify2,1,warm,0,0,1000,200000,640000,128,32,250,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
    lat_inc_ok = f"c1,p1,oracle,{h64},ripper,gcc13,Scalar,Scalar,A,verify2,1,warm,0,0,1000,300000,960000,128,32,350,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
    h64_c = "c" * 64
    qual_row_ok = f"c1,p1,bobcat,{h64},release,{h64},300,0,1000,990,10,0,990,0,128000,1000,{h64},{h64_c}"
    qual_ref_ok = f"c1,p1,ref_c1,{h64},release,{h64},300,0,1000,900,100,0,900,0,128000,1000,{h64},{'e'*64}"
    h64_d = "d" * 64
    _z4 = (0, 0, 0, 0)
    mock_reg: Dict[int, CellRegEntry] = {
        101: (1, 0, (0x0000002c0000001c, 0x0000011d00000000, 0x0000000100000000, 0x0000000100000000, 0, 0), _z4, 1, 20, 8, 2),
        102: (3, 0, (0x0000000100000001, 0, 0, 0, 0, 0), _z4, 1, 20, 8, 2),
        103: (7, 0, (0x0000000300000080, 0x0000004000000001, 0, 0, 0, 0), _z4, 1, 20, 8, 2),
        104: (8, 0, (0x0000001100000010, 0, 0, 0, 0, 0), _z4, 1, 20, 8, 2),
        105: (8, 0, (0x0000000100000019, 0x0000000200000000, 0, 0, 0, 0), _z4, 2, 20, 8, 2),
        # Same-family decoys for negative tests:
        202: (3, 0, (0x0000000100000001, 0, 0, 0, 0, 0), _z4, 1, 20, 6, 2),  # M17 odds 8->6
        203: (7, 0, (0x0000000300000080, 0x0000004000000002, 0, 0, 0, 0), _z4, 1, 20, 8, 2),  # eBCH OSD-1->OSD-2
        204: (8, 0, (0x0000000100000019, 0x0000000200000000, 0, 0, 0, 0), _z4, 1, 20, 8, 2),  # DATAC0/16->FT8/25
        205: (8, 0, (0x0000001100000010, 0, 0, 0, 0, 0), _z4, 2, 20, 8, 2),  # FT8->DATAC0 REF
    }
    mandatory_specs = [
        ("H0_rs1b_soft_qr44",           "gaussian_q8_null",                     3145728,  2, 20, 101),
        ("H0_qr_header_format",         "gaussian_q8_null",                     3145728,  2, 20, 0),
        ("H0_golay_m17_cell",           "gaussian_q8_null",                     3145728,  2, 20, 102),
        ("H0_wava_k9_128",              "gaussian_q8_null",                     3145728,  2, 20, 0),
        ("H0_mlse_fm0_128",             "gaussian_q8_null",                     3145728,  2, 20, 0),
        ("H0_osd_ebch128_ord1",         "gaussian_q8_null",                     3145728,  2, 20, 103),
        ("H0_ldpc_ft8_folded",          "gaussian_q8_null",                     3145728,  2, 20, 0),
        ("H0_ldpc_datac0_bp",           "gaussian_q8_null",                     3145728,  2, 20, 104),
        ("H0_ldpc_ft8_impulsive_qrn",   "impulsive_5pct_12x_null",              3145728,  2, 20, 0),
        ("H0_ldpc_ft8_ref_dcbias",      "dc_biased_data_unbiased_ref_null",     3145728,  2, 20, 105),
        ("H0_vara_ctrl_wava",           "gaussian_q8_50pct_sync2800_ref_null", 50331648, 16, 24, 0),
        ("H0_vara_ctrl_ebch",           "gaussian_q8_50pct_sync2800_ref_null",  3145728, 16, 24, 0),
        ("H0_vara_bulk_combine_decode", "gaussian_q8_50pct_sync2800_ref_null",  3145728, 40, 24, 0),
        ("H0_vara_ack",                 "gaussian_q8_50pct_sync2800_ref_null",  3145728, 40, 24, 0),
        ("H0_adsb_df17_repair",         "gaussian_q8_50pct_trig3200_ref_null", 50331648,  1, 24, 0),
        ("H0_ble_s2_128",               "gaussian_q8_null",                     3145728,  2, 20, 0),
        ("H0_rfid_epc_fm0",             "gaussian_q8_null",                     3145728,  2, 20, 0),
    ]
    alm_rows_ok_list = [
        f"{cn},bobcat,{h64},release,{lw},{deterministic_h0_seed_hash(cn)},0,{att},{lk},0,0,0,{fa},{cid},{h64_c},{h64_d}"
        for (cn, lw, att, lk, fa, cid) in mandatory_specs
    ]
    alm_row_ok = f"c1,bobcat,{h64},release,gaussian_q8_null,{deterministic_h0_seed_hash('c1')},0,3000000,1,0,0,0,20,0,{h64_c},{h64_d}"
    alm_full_ok = "\n".join(alm_rows_ok_list + [alm_row_ok])
    gld_row_ok = f"c1,bobcat,{h64},Auto,AVX512_GFNI,native,m0,70656,60000,10000,656,0,0,0,{h64},{h64},{h64}"

    good_bundle = {
        "latency.csv": f"{lat_hdr}\n{lat_row_ok}\n{lat_inc_ok}\n",
        "quality.csv": f"{qual_hdr}\n{qual_row_ok}\n{qual_ref_ok}\n",
        "alarms.csv": f"{alm_hdr}\n{alm_full_ok}\n",
        "golden.csv": f"{gld_hdr}\n{gld_row_ok}\n",
    }
    floors = {"max_ns_per_job": {"c1": 300}}
    eval_mock = lambda b, c, fl, mr: evaluate_csv_bundle(b, c, fl, mr, mock_reg, require_release_inventory=False)
    expect(not eval_mock(good_bundle, good_bundle, floors, decimal.Decimal("5")),
           "Valid CSV bundle falsely failed")

    # Negative CSV mutations (18 checks)
    expect(bool(eval_mock(good_bundle, good_bundle, floors, decimal.Decimal("5.1"))),
           "max-regression-pct > 5 was not rejected")
    expect(bool(eval_mock(good_bundle, good_bundle, floors, decimal.Decimal("NaN"))),
           "max-regression-pct NaN was not rejected cleanly")
    expect(bool(eval_mock(good_bundle, good_bundle, floors, decimal.Decimal("Infinity"))),
           "max-regression-pct Infinity was not rejected cleanly")

    bad_reg = dict(good_bundle)
    bad_reg["latency.csv"] = f"{lat_hdr}\n" + lat_row_ok.replace(",200000,", ",215000,") + f"\n{lat_inc_ok}\n"
    expect(bool(eval_mock(good_bundle, bad_reg, floors, decimal.Decimal("5"))),
           "7.5% latency regression was not rejected")

    bad_inc = dict(good_bundle)
    bad_inc["latency.csv"] = f"{lat_hdr}\n{lat_row_ok}\n" + lat_inc_ok.replace(",300000,", ",180000,") + "\n"
    expect(bool(eval_mock(good_bundle, bad_inc, floors, decimal.Decimal("5"))),
           "Slower-than-incumbent cell was not rejected")

    bad_cache_swap = dict(good_bundle)
    bad_cache_swap["latency.csv"] = f"{lat_hdr}\n" + lat_row_ok.replace(",warm,", ",cold,") + f"\n{lat_inc_ok.replace(',warm,', ',cold,')}\n"
    expect(bool(eval_mock(good_bundle, bad_cache_swap, floors, decimal.Decimal("5"))),
           "Re-pairing warm baseline with cold candidate in latency.csv was not rejected")

    lat_cold_base = lat_row_ok.replace(",warm,", ",cold,").replace(",200000,", ",250000,")
    both_cache_base = dict(good_bundle)
    both_cache_base["latency.csv"] = f"{lat_hdr}\n{lat_row_ok}\n{lat_cold_base}\n{lat_inc_ok}\n"
    both_cache_bad_cold = dict(both_cache_base)
    both_cache_bad_cold["latency.csv"] = (
        f"{lat_hdr}\n{lat_row_ok}\n" + lat_cold_base.replace(",250000,", ",280000,") + f"\n{lat_inc_ok}\n"
    )
    expect(bool(eval_mock(both_cache_base, both_cache_bad_cold, {"max_ns_per_job": {"c1:warm": 300, "c1:cold": 300}}, decimal.Decimal("5"))),
           "12% cold-cache latency regression masked by warm-cache row was not rejected")

    bad_alm = dict(good_bundle)
    bad_alm["alarms.csv"] = good_bundle["alarms.csv"].replace(",3000000,1,0,0,0,", ",3000000,1,1,0,0,")
    expect(bool(eval_mock(good_bundle, bad_alm, floors, decimal.Decimal("5"))),
           "1 false alarm in alarms.csv was not rejected")

    bad_alm_shrunk = dict(good_bundle)
    bad_alm_shrunk["alarms.csv"] = good_bundle["alarms.csv"].replace(",3000000,", ",1000000,")
    expect(bool(eval_mock(good_bundle, bad_alm_shrunk, floors, decimal.Decimal("5"))),
           "Shrunk attempts vs baseline in alarms.csv was not rejected")

    bad_alm_missing = dict(good_bundle)
    bad_alm_missing["alarms.csv"] = good_bundle["alarms.csv"].replace("c1,bobcat,", "c2,bobcat,", 1)
    expect(bool(eval_mock(good_bundle, bad_alm_missing, floors, decimal.Decimal("5"))),
           "Deleted baseline cell in alarms.csv was not rejected")

    under_alm_500k = dict(good_bundle)
    under_alm_500k["alarms.csv"] = good_bundle["alarms.csv"].replace(",3000000,", ",500000,")
    expect(bool(eval_mock(under_alm_500k, under_alm_500k, floors, decimal.Decimal("5"))),
           "Under-powered 500k-trial alarms.csv was not rejected by mandatory 3M H0 floor")

    adsb_base = dict(good_bundle)
    adsb_base["alarms.csv"] = good_bundle["alarms.csv"].replace(
        f"H0_adsb_df17_repair,bobcat,{h64},release,gaussian_q8_50pct_trig3200_ref_null,{deterministic_h0_seed_hash('H0_adsb_df17_repair')},0,50331648,",
        f"H0_adsb_df17_repair,bobcat,{h64},release,gaussian_q8_50pct_trig3200_ref_null,{deterministic_h0_seed_hash('H0_adsb_df17_repair')},0,29999999,",
    )
    expect(bool(eval_mock(adsb_base, adsb_base, floors, decimal.Decimal("5"))),
           "Under-powered <30M ADS-B alarms.csv was not rejected by mandatory 30M H0 floor")
    expect(not eval_mock(adsb_base, good_bundle, floors, decimal.Decimal("5")),
           "Valid >=30M ADS-B candidate against historical <30M baseline falsely failed")

    # self-tests: missing mandatory H0 suite, zero/bad provenance SHA, wrong law/looks, missing cal_id
    bad_missing_mandatory = dict(good_bundle)
    bad_missing_mandatory["alarms.csv"] = "\n".join(
        ln for ln in good_bundle["alarms.csv"].splitlines() if not ln.startswith("H0_vara_ack,")
    ) + "\n"
    expect(bool(eval_mock(bad_missing_mandatory, bad_missing_mandatory, floors, decimal.Decimal("5"))),
           "Missing mandatory H0_vara_ack suite was not rejected")

    bad_zero_sha = dict(good_bundle)
    bad_zero_sha["alarms.csv"] = good_bundle["alarms.csv"].replace(f"H0_ble_s2_128,bobcat,{h64},", f"H0_ble_s2_128,bobcat,{'0'*64},")
    expect(bool(eval_mock(good_bundle, bad_zero_sha, floors, decimal.Decimal("5"))),
           "All-zero SHA provenance in alarms.csv was not rejected")

    bad_looks = dict(good_bundle)
    bad_looks["alarms.csv"] = good_bundle["alarms.csv"].replace(f"H0_vara_bulk_combine_decode,bobcat,{h64},release,gaussian_q8_50pct_sync2800_ref_null,{deterministic_h0_seed_hash('H0_vara_bulk_combine_decode')},0,3145728,40,",
                                                                 f"H0_vara_bulk_combine_decode,bobcat,{h64},release,gaussian_q8_50pct_sync2800_ref_null,{deterministic_h0_seed_hash('H0_vara_bulk_combine_decode')},0,3145728,16,")
    expect(bool(eval_mock(good_bundle, bad_looks, floors, decimal.Decimal("5"))),
           "Wrong looks policy on mandatory H0 suite was not rejected")

    bad_cal0 = dict(good_bundle)
    bad_cal0["alarms.csv"] = good_bundle["alarms.csv"].replace(",20,101,", ",20,0,")
    expect(bool(eval_mock(good_bundle, bad_cal0, floors, decimal.Decimal("5"))),
           "Missing calibration_id on mandatory TAIL_CELL H0 suite was not rejected")

    bad_fack = dict(good_bundle)
    bad_fack["quality.csv"] = f"{qual_hdr}\n" + qual_row_ok.replace(",990,0,", ",990,1,") + f"\n{qual_ref_ok}\n"
    expect(bool(eval_mock(good_bundle, bad_fack, floors, decimal.Decimal("5"))),
           "1 false ACK in quality.csv was not rejected")

    bad_qual_reg = dict(good_bundle)
    bad_qual_reg["quality.csv"] = f"{qual_hdr}\n" + qual_row_ok.replace(",1000,990,10,0,990,0,", ",1000,950,50,0,950,0,") + f"\n{qual_ref_ok}\n"
    expect(bool(eval_mock(good_bundle, bad_qual_reg, floors, decimal.Decimal("5"))),
           "Correct-frame sensitivity regression vs baseline in quality.csv was not rejected")

    bad_qual_wrong = dict(good_bundle)
    bad_qual_wrong["quality.csv"] = f"{qual_hdr}\n" + qual_row_ok.replace(",1000,990,10,0,990,0,", ",1000,990,9,1,990,0,") + f"\n{qual_ref_ok}\n"
    expect(bool(eval_mock(good_bundle, bad_qual_wrong, floors, decimal.Decimal("5"))),
           "Undetected wrong-frame increase vs baseline in quality.csv was not rejected")

    bad_qual_missing = dict(good_bundle)
    bad_qual_missing["quality.csv"] = f"{qual_hdr}\n" + qual_row_ok.replace("c1,", "c_other,", 1) + f"\n{qual_ref_ok.replace('c1,', 'c_other,', 1)}\n"
    expect(bool(eval_mock(good_bundle, bad_qual_missing, floors, decimal.Decimal("5"))),
           "Deleted baseline row in quality.csv was not rejected")

    zero_sweep_rows = "\n".join(
        f"c_{s},p_broken,{im},{h64},release,{h64},{s},0,450,0,450,0,0,0,57600,450,{h64},{h64_c}"
        for s in (100, 200, 300) for im in ("bobcat", "ref_broken")
    )
    bad_zero_sweep = dict(good_bundle)
    bad_zero_sweep["quality.csv"] = f"{qual_hdr}\n{qual_row_ok}\n{qual_ref_ok}\n{zero_sweep_rows}\n"
    expect(bool(eval_mock(bad_zero_sweep, bad_zero_sweep, floors, decimal.Decimal("5"))),
           "All-zero-correct 3-point broken quality sweep was not rejected")

    bad_store = dict(good_bundle)
    bad_store["golden.csv"] = f"{gld_hdr}\n" + gld_row_ok.replace(",0,0,0,", ",0,1,0,") + "\n"
    expect(bool(eval_mock(good_bundle, bad_store, floors, decimal.Decimal("5"))),
           "stores_on_error=1 in golden.csv was not rejected")

    bad_gld_missing = dict(good_bundle)
    bad_gld_missing["golden.csv"] = f"{gld_hdr}\n" + gld_row_ok.replace("c1,", "c2,", 1) + "\n"
    expect(bool(eval_mock(good_bundle, bad_gld_missing, floors, decimal.Decimal("5"))),
           "Deleted baseline cell in golden.csv was not rejected")

    bad_gld_hash = dict(good_bundle)
    bad_gld_hash["golden.csv"] = f"{gld_hdr}\n" + gld_row_ok[:-64] + h64_b + "\n"
    expect(bool(eval_mock(good_bundle, bad_gld_hash, floors, decimal.Decimal("5"))),
           "Drifted observed_hash vs baseline in golden.csv was not rejected")

    bad_gld_fset = dict(good_bundle)
    bad_gld_fset["golden.csv"] = f"{gld_hdr}\n" + gld_row_ok.replace(",native,m0,", ",native,m1,", 1)[:-64] + h64_b + "\n"
    expect(bool(eval_mock(good_bundle, bad_gld_fset, floors, decimal.Decimal("5"))),
           "Unapproved fixture_set change masking digest drift in golden.csv was not rejected")

    qrn_gld_base = dict(good_bundle)
    qrn_gld_base["golden.csv"] = (
        f"{gld_hdr}\nG_vara_hf_ir_ctrl_qrn_Auto,bobcat,{h64},Auto,AVX512_GFNI,native,vara_hf_ir_ctrl_qrn,"
        f"512,448,0,64,0,0,0,{h64},{h64_b},{h64_b}\n"
    )
    qrn_fs_in_hash = PINNED_QRN_FS_512_INPUT_HASH
    qrn_fs_hash = PINNED_QRN_FS_512_ORACLE_HASH
    qrn_gld_cand = dict(good_bundle)
    qrn_gld_cand["golden.csv"] = (
        f"{gld_hdr}\nG_vara_hf_ir_ctrl_qrn_fs_Auto,bobcat,{h64},Auto,AVX512_GFNI,native,vara_hf_ir_ctrl_qrn_fs,"
        f"512,448,0,64,0,0,0,{qrn_fs_in_hash},{qrn_fs_hash},{qrn_fs_hash}\n"
    )
    expect(not eval_mock(qrn_gld_base, qrn_gld_cand, floors, decimal.Decimal("5")),
           "valid vara_hf_ir_ctrl_qrn -> vara_hf_ir_ctrl_qrn_fs 512-case migration falsely failed")
    qrn_gld_bad = dict(good_bundle)
    qrn_gld_bad["golden.csv"] = qrn_gld_cand["golden.csv"].replace(qrn_fs_hash, h64_c)
    expect(bool(eval_mock(qrn_gld_base, qrn_gld_bad, floors, decimal.Decimal("5"))),
           "wrong 512-case digest on vara_hf_ir_ctrl_qrn_fs migration was not rejected")
    qrn_gld_bad_in = dict(good_bundle)
    qrn_gld_bad_in["golden.csv"] = qrn_gld_cand["golden.csv"].replace(qrn_fs_in_hash, h64)
    expect(bool(eval_mock(qrn_gld_base, qrn_gld_bad_in, floors, decimal.Decimal("5"))),
           "regression: unpinned/l0-only input_hash on vara_hf_ir_ctrl_qrn_fs was not rejected")
    qrn_gld_bad_513 = dict(good_bundle)
    qrn_gld_bad_513["golden.csv"] = (
        f"{gld_hdr}\nG_vara_hf_ir_ctrl_qrn_fs_Auto,bobcat,{h64},Auto,AVX512_GFNI,native,vara_hf_ir_ctrl_qrn_fs,"
        f"513,449,0,64,0,0,0,{h64_c},{h64_d},{h64_d}\n"
    )
    expect(bool(eval_mock(qrn_gld_base, qrn_gld_bad_513, floors, decimal.Decimal("5"))),
           "regression: 513-case extension bypassing 512-case QRN digest pin was not rejected")


    # self-test: historical combined H0_vara_ctrl_and_ack (50,331,648) vs shrunk H0_vara_ctrl_wava (30,000,000) MUST fail!
    hist_vara_base = dict(good_bundle)
    hist_vara_row = (
        f"H0_vara_ctrl_and_ack,bobcat,{h64},release,gaussian_q8_null,"
        f"{deterministic_h0_seed_hash('H0_vara_ctrl_and_ack')},0,50331648,40,0,0,0,24,0,{h64_c},{h64_d}"
    )
    hist_vara_base["alarms.csv"] = "\n".join(
        [ln for ln in good_bundle["alarms.csv"].splitlines() if not ln.startswith("H0_vara_")] + [hist_vara_row]
    ) + "\n"
    expect(not eval_mock(hist_vara_base, good_bundle, floors, decimal.Decimal("5")),
           "Valid 4-way split VARA candidate (>=50.33M WAVA) against historical H0_vara_ctrl_and_ack falsely failed")
    shrunk_vara_cand = dict(good_bundle)
    shrunk_vara_cand["alarms.csv"] = good_bundle["alarms.csv"].replace(
        f"H0_vara_ctrl_wava,bobcat,{h64},release,gaussian_q8_50pct_sync2800_ref_null,{deterministic_h0_seed_hash('H0_vara_ctrl_wava')},0,50331648,",
        f"H0_vara_ctrl_wava,bobcat,{h64},release,gaussian_q8_50pct_sync2800_ref_null,{deterministic_h0_seed_hash('H0_vara_ctrl_wava')},0,30000000,",
    )
    expect(bool(eval_mock(hist_vara_base, shrunk_vara_cand, floors, decimal.Decimal("5"))),
           "regression: H0_vara_ctrl_wava shrunk from 50,331,648 to 30,000,000 vs historical H0_vara_ctrl_and_ack was not rejected")

    # self-tests: mismatched SHAs, swapped seed_hash, cross-family cal_id, cal_id>UINT32_MAX, fa_bits=61,
    # malformed hex hash, H0 ack_accepts=1, H0 unverified=1, and A_verify_64cand_cell -> A_verify_64cand_analytic migration
    bad_mixed_sha = dict(good_bundle)
    bad_mixed_sha["alarms.csv"] = good_bundle["alarms.csv"].replace(
        f"H0_ble_s2_128,bobcat,{h64},", f"H0_ble_s2_128,bobcat,{'e'*64},", 1
    )
    expect(bool(eval_mock(good_bundle, bad_mixed_sha, floors, decimal.Decimal("5"))),
           "Mixed revision SHAs across alarms.csv rows were not rejected")

    bad_swapped_seed = dict(good_bundle)
    bad_swapped_seed["alarms.csv"] = good_bundle["alarms.csv"].replace(
        deterministic_h0_seed_hash("H0_ble_s2_128"),
        deterministic_h0_seed_hash("H0_rfid_epc_fm0"),
    )
    expect(bool(eval_mock(good_bundle, bad_swapped_seed, floors, decimal.Decimal("5"))),
           "Swapped suite seed_hash in alarms.csv was not rejected")

    bad_cross_fam_cal = dict(good_bundle)
    bad_cross_fam_cal["alarms.csv"] = good_bundle["alarms.csv"].replace(",20,101,", ",20,102,", 1)
    expect(bool(eval_mock(good_bundle, bad_cross_fam_cal, floors, decimal.Decimal("5"))),
           "Cross-family calibration_id swap (Golay ID on RS1B suite) was not rejected")

    bad_cal_u32 = dict(good_bundle)
    bad_cal_u32["alarms.csv"] = good_bundle["alarms.csv"].replace(",20,101,", ",20,4294967296,", 1)
    expect(bool(eval_mock(good_bundle, bad_cal_u32, floors, decimal.Decimal("5"))),
           "Out-of-range calibration_id=4294967296 (> UINT32_MAX) was not rejected")

    bad_fa61 = dict(good_bundle)
    bad_fa61["alarms.csv"] = good_bundle["alarms.csv"].replace(",0,0,0,24,0,", ",0,0,0,61,0,", 1)
    expect(bool(eval_mock(good_bundle, bad_fa61, floors, decimal.Decimal("5"))),
           "Out-of-range fa_bits=61 (> 60) in alarms.csv was not rejected")

    bad_malformed_hex = dict(good_bundle)
    bad_malformed_hex["alarms.csv"] = good_bundle["alarms.csv"].replace(h64_c, "g" * 64, 1)
    expect(bool(eval_mock(good_bundle, bad_malformed_hex, floors, decimal.Decimal("5"))),
           "Malformed non-hex 64-char input_hash in alarms.csv was not rejected")

    bad_h0_ack = dict(good_bundle)
    bad_h0_ack["alarms.csv"] = good_bundle["alarms.csv"].replace(",3000000,1,0,0,0,", ",3000000,1,0,1,0,")
    expect(bool(eval_mock(good_bundle, bad_h0_ack, floors, decimal.Decimal("5"))),
           "1 false ack_accepts in alarms.csv was not rejected")

    bad_h0_unver = dict(good_bundle)
    bad_h0_unver["alarms.csv"] = good_bundle["alarms.csv"].replace(",3000000,1,0,0,0,", ",3000000,1,0,0,1,")
    expect(bool(eval_mock(good_bundle, bad_h0_unver, floors, decimal.Decimal("5"))),
           "1 unverified accept in alarms.csv was not rejected")

    leg_ver_base = dict(good_bundle)
    leg_ver_base["latency.csv"] = good_bundle["latency.csv"].replace("c1,", "A_verify_64cand_cell,")
    mig_ver_cand = dict(good_bundle)
    mig_ver_cand["latency.csv"] = good_bundle["latency.csv"].replace("c1,", "A_verify_64cand_analytic,")
    expect(not eval_mock(leg_ver_base, mig_ver_cand, {}, decimal.Decimal("5")),
           "Documented A_verify_64cand_cell -> A_verify_64cand_analytic latency migration falsely failed")

    # Migrated A_verify_64cand_analytic must still enforce configured A_verify_64cand_cell abs_limits!
    expect(bool(eval_mock(leg_ver_base, mig_ver_cand, {"max_ns_per_job": {"A_verify_64cand_cell": 150}}, decimal.Decimal("5"))),
           "regression: over-floor migrated A_verify_64cand_analytic escaped A_verify_64cand_cell abs_limits")

    # Same-family substitution negative tests (M17 odds 8->6, eBCH OSD-1->OSD-2, DATAC0->FT8, FT8->DATAC0)
    for desc, orig_id, decoy_id in (
        ("M17 odds 8->6", 102, 202),
        ("eBCH OSD-1->OSD-2", 103, 203),
        ("DATAC0/16->FT8/25", 104, 204),
        ("FT8->DATAC0 REF", 105, 205),
    ):
        bad_sf = dict(good_bundle)
        bad_sf["alarms.csv"] = good_bundle["alarms.csv"].replace(f",20,{orig_id},", f",20,{decoy_id},", 1)
        expect(bool(eval_mock(good_bundle, bad_sf, floors, decimal.Decimal("5"))),
               f"regression: same-family substitution {desc} was not rejected!")

    # exhaustive check against live src/generated/cell_bounds.inc: 0 of 160 wrong IDs admitted on any TAIL_CELL suite!
    real_reg = _default_registered_cells()
    if real_reg:
        real_ids = {
            "H0_rs1b_soft_qr44": 0x57e62290,
            "H0_golay_m17_cell": 0x177de961,
            "H0_osd_ebch128_ord1": 0x8459be5b,
            "H0_ldpc_datac0_bp": 0x37310079,
            "H0_ldpc_ft8_ref_dcbias": 0x52c6f17a,
        }
        real_alm_text = good_bundle["alarms.csv"]
        for tok, rid in ((101, 0x57e62290), (102, 0x177de961), (103, 0x8459be5b), (104, 0x37310079), (105, 0x52c6f17a)):
            real_alm_text = real_alm_text.replace(f",20,{tok},", f",20,{rid},", 1)
        real_bundle = dict(good_bundle)
        real_bundle["alarms.csv"] = real_alm_text
        expect(not evaluate_csv_bundle(real_bundle, real_bundle, floors, decimal.Decimal("5"), real_reg, require_release_inventory=False),
               "Real cell_bounds.inc H0 bundle falsely failed")
        admitted_wrong = 0
        for s_name, good_rid in real_ids.items():
            for cand_rid in real_reg:
                if cand_rid == good_rid:
                    continue
                mut_b = dict(real_bundle)
                mut_b["alarms.csv"] = real_alm_text.replace(f",20,{good_rid},", f",20,{cand_rid},", 1)
                if not evaluate_csv_bundle(real_bundle, mut_b, floors, decimal.Decimal("5"), real_reg, require_release_inventory=False):
                    admitted_wrong += 1
        expect(admitted_wrong == 0,
               f"regression: {admitted_wrong} wrong calibration_ids from cell_bounds.inc admitted!")

    # decisions_hash == seed_hash & --expected-h0-sha mismatch must fail
    bad_dec_seed = dict(good_bundle)
    ble_seed = deterministic_h0_seed_hash("H0_ble_s2_128")
    bad_dec_seed["alarms.csv"] = good_bundle["alarms.csv"].replace(
        f"{ble_seed},0,3145728,2,0,0,0,20,0,{h64_c},{h64_d}",
        f"{ble_seed},0,3145728,2,0,0,0,20,0,{h64_c},{ble_seed}",
        1,
    )
    expect(bool(eval_mock(good_bundle, bad_dec_seed, floors, decimal.Decimal("5"))),
           "regression: decisions_hash == seed_hash in alarms.csv was not rejected")
    expect(bool(evaluate_csv_bundle(good_bundle, good_bundle, floors, decimal.Decimal("5"), mock_reg, expected_h0_sha="f" * 40, require_release_inventory=False)),
           "regression: mismatched --expected-h0-sha was not rejected")
    expect(not evaluate_csv_bundle(good_bundle, good_bundle, floors, decimal.Decimal("5"), mock_reg, expected_h0_sha=h64, require_release_inventory=False),
           "Valid --expected-h0-sha falsely failed")

    # Full release-inventory self-tests on BOTH results/*.csv AND a synthetic extended release_extended bundle
    res_dir = repo_root / "results"
    if all((res_dir / fn).is_file() for fn in ("latency.csv", "quality.csv", "alarms.csv", "golden.csv")):
        rel_base = {
            fn: (res_dir / fn).read_text(encoding="utf-8")
            for fn in ("latency.csv", "quality.csv", "alarms.csv", "golden.csv")
        }

        def _mutate_csv_rows(csv_text: str, cols: Sequence[str], fn_mut: Callable[[Dict[str, str]], bool]) -> str:
            parsed, perr = _parse_csv_strict(csv_text, cols, "mut")
            assert not perr
            buf = io.StringIO()
            w = csv.writer(buf, lineterminator="\n")
            w.writerow(list(cols))
            for r in parsed:
                rc = dict(r)
                if fn_mut(rc):
                    w.writerow([rc[c] for c in cols])
            return buf.getvalue()

        def _equalize_pair_fer(q_text: str, target_pair: str) -> str:
            parsed, perr = _parse_csv_strict(q_text, QUALITY_COLS, "eq")
            assert not perr
            bc_map = {
                (r["snr_cdb"], r["shard"]): r
                for r in parsed
                if r["pair"] == target_pair and r["impl"] == "bobcat"
            }
            buf = io.StringIO()
            w = csv.writer(buf, lineterminator="\n")
            w.writerow(list(QUALITY_COLS))
            for r in parsed:
                rc = dict(r)
                if rc["pair"] == target_pair and rc["impl"] != "bobcat":
                    src = bc_map[(rc["snr_cdb"], rc["shard"])]
                    for fld in ("correct", "rejected", "wrong", "acks"):
                        rc[fld] = src[fld]
                    rc["decisions_hash"] = hashlib.sha256(
                        f"eq_fer/{target_pair}/{rc['impl']}/{rc['snr_cdb']}/{rc['shard']}".encode("ascii")
                    ).hexdigest()
                w.writerow([rc[c] for c in QUALITY_COLS])
            return buf.getvalue()

        def _sync_lat_trace_hash(r: Dict[str, str]) -> bool:
            r["trace_hash"] = compute_latency_trace_hash(
                r["cell"].strip(),
                r["impl"].strip(),
                int(r["block"]),
                int(r["jobs"]),
                int(r["ns"]),
                int(r["cycles"]),
                baseline_v100=(r["sha"].strip() == RELEASE_BASELINE_SHA64),
            )
            return True

        def _build_synthetic_release_extended_bundle(src_bundle: Dict[str, str]) -> Dict[str, str]:
            extended_sha = "7" * 64
            lat_rows, lerr = _parse_csv_strict(src_bundle["latency.csv"], LATENCY_COLS, "extended_lat")
            assert not lerr
            existing_lat_cells = {r["cell"] for r in lat_rows}
            tmpl_blocks = [dict(r) for r in lat_rows if r["cell"] == "A_ldpc_ft8_bp25" and r["impl"] == "bobcat"]
            assert tmpl_blocks
            out_lat: List[Dict[str, str]] = []
            for r in lat_rows:
                rc = dict(r)
                rc["sha"] = extended_sha
                if rc["cell"] == "A_verify_64cand_cell":
                    rc["cell"] = "A_verify_64cand_analytic"
                    rc["pair"] = "L_verify_64_analytic"
                    rc["profile"] = "verify_64cand_analytic"
                    if rc["impl"] == "bobcat":
                        rc["output_hash"] = PINNED_RELEASE_LATENCY_EXECUTIONS[
                            ("A_verify_64cand_analytic", "bobcat")
                        ][2]
                _sync_lat_trace_hash(rc)
                out_lat.append(rc)

            extended_extra_specs = [
                ("A_rs1b_cimbar_155_125_clean_b1", "L_rs_155_clean_b1", "ref_rs_bm_scalar", "A", "rs_155_125_clean", "1", "1240", 672000, 2300000),
                ("A_rs1b_cimbar_155_125_clean_b64", "L_rs_155_clean_b64", "ref_rs_bm_scalar", "A", "rs_155_125_clean", "64", "1240", 1800000, 9600000),
                ("A_rs1b_soft_cimbar_155_125", "L_rs_soft_155", "ref_rs_chase64_scalar", "A", "rs_chase64_155_125_12weakbits", "1", "1240", 3260000, 6000000),
                ("K_golay_turyn_ml", "L_k_golay_turyn", "ref_golay_ml4096_scalar", "K", "k_turyn_ml_24_12", "1", "24", 432000, 2500000),
                ("K_osd_qr1h_ord2", "L_k_osd_qr1h_o2", "ref_osd_qr1h_scalar", "K", "k_qr1h_208_72_osd2", "1", "208", 4464000, 1840000),
                ("A_ldpc_ft8_bp25_multi", "L_ldpc_ft8_bp_multi", "ref_ft8_bp25_float", "A", "ldpc_ft8_bp25_multi", "1", "174", 1260000, 4500000),
            ]
            for cid, pid, inc_im, sc, prof, bsz, ibits, bc_ns, inc_ns in extended_extra_specs:
                if cid in existing_lat_cells:
                    continue
                ih = PINNED_RELEASE_LATENCY_WORKLOADS[cid][5]
                bc_jobs, bc_bout, oh_b = PINNED_RELEASE_LATENCY_EXECUTIONS[(cid, "bobcat")]
                inc_jobs, inc_bout, oh_i = PINNED_RELEASE_LATENCY_EXECUTIONS[(cid, inc_im)]
                for tb in tmpl_blocks:
                    rb = dict(tb)
                    rb.update({
                        "cell": cid, "pair": pid, "impl": "bobcat", "sha": extended_sha,
                        "scope": sc, "profile": prof, "batch": bsz, "jobs": str(bc_jobs),
                        "ns": str(bc_ns), "input_bits": ibits, "bytes_out": bc_bout,
                        "input_hash": ih, "output_hash": oh_b,
                    })
                    _sync_lat_trace_hash(rb)
                    ri = dict(rb)
                    ri.update({
                        "impl": inc_im, "selector": "Scalar", "active": "Scalar",
                        "jobs": str(inc_jobs), "ns": str(inc_ns), "bytes_out": inc_bout,
                        "output_hash": oh_i,
                    })
                    _sync_lat_trace_hash(ri)
                    out_lat.append(rb)
                    out_lat.append(ri)
            lbuf = io.StringIO()
            lw = csv.writer(lbuf, lineterminator="\n")
            lw.writerow(list(LATENCY_COLS))
            for r in out_lat:
                lw.writerow([r[c] for c in LATENCY_COLS])

            # Quality: rewrite to release_extended with deterministic seeds, inject the exact MSK80 replay
            # counts (+0.253 dB >= 0.20 dB), extend P_ldpc_datac0 to 500..550 cdb (matching extended
            # bench_bobcat.cpp:4415), and synthesize P_golay_m17_search & P_golay_m17_public_np if absent!
            q_rows, qerr = _parse_csv_strict(src_bundle["quality.csv"], QUALITY_COLS, "extended_qual")
            assert not qerr
            existing_q_pairs = {r["pair"] for r in q_rows}
            existing_dc0_snrs = {int(r["snr_cdb"]) for r in q_rows if r["pair"] == "P_ldpc_datac0"}
            msk_replay = {
                200: (2900, 3400), 250: (1400, 1950),
                300: (401, 827), 350: (67, 166), 400: (5, 23), 450: (0, 0), 500: (0, 1),
                550: (0, 0), 600: (0, 0),
            }
            out_q: List[Dict[str, str]] = []
            m17_rows: List[Dict[str, str]] = []
            dc0_450_rows: List[Dict[str, str]] = []
            for r in q_rows:
                rc = dict(r)
                rc["sha"] = extended_sha
                rc["split"] = EXTENDED_SPLIT
                snr_i = int(rc["snr_cdb"])
                rc["seed_hash"] = deterministic_quality_seed_hash(rc["pair"], snr_i, EXTENDED_SPLIT, rc["shard"])
                if rc["pair"] == "P_ldpc_msk80" and snr_i in msk_replay:
                    fr_i = int(rc["frames"])
                    eb, er = msk_replay[snr_i]
                    err_cnt = eb if rc["impl"] == "bobcat" else er
                    if err_cnt <= fr_i:
                        rc["correct"] = str(fr_i - err_cnt)
                        rc["rejected"] = str(err_cnt)
                        rc["wrong"] = "0"
                        rc["acks"] = str(fr_i - err_cnt)
                        rc["decisions_hash"] = hashlib.sha256(
                            f"extended_qdec/P_ldpc_msk80/{rc['impl']}/{snr_i}".encode("ascii")
                        ).hexdigest()
                if rc["pair"] == "P_golay_m17":
                    m17_rows.append(dict(rc))
                if rc["pair"] == "P_ldpc_datac0" and snr_i == 450:
                    dc0_450_rows.append(dict(rc))
                out_q.append(rc)

            for extra_dc0_snr in (500, 550):
                if extra_dc0_snr in existing_dc0_snrs:
                    continue
                for dr in dc0_450_rows:
                    ndr = dict(dr)
                    ndr["snr_cdb"] = str(extra_dc0_snr)
                    ndr["cell"] = f"P_ldpc_datac0_{extra_dc0_snr}"
                    ndr["seed_hash"] = deterministic_quality_seed_hash(
                        "P_ldpc_datac0", extra_dc0_snr, EXTENDED_SPLIT, ndr["shard"]
                    )
                    ndr["input_hash"] = hashlib.sha256(
                        f"extended_qin/P_ldpc_datac0/{extra_dc0_snr}/{ndr['shard']}".encode("ascii")
                    ).hexdigest()
                    ndr["decisions_hash"] = hashlib.sha256(
                        f"extended_qdec/P_ldpc_datac0/{ndr['impl']}/{extra_dc0_snr}".encode("ascii")
                    ).hexdigest()
                    ndr["correct"] = ndr["frames"]
                    ndr["rejected"] = "0"
                    ndr["wrong"] = "0"
                    ndr["acks"] = ndr["frames"]
                    ndr["false_acks"] = "0"
                    out_q.append(ndr)

            synth_m17_errs = {
                "P_golay_m17_search": {
                    150: 371, 200: 197, 250: 94, 300: 52, 350: 24, 400: 8, 450: 6,
                    500: 0, 550: 0, 600: 0, 650: 0, 700: 0, 750: 0,
                },
                "P_golay_m17_public_np": {
                    150: 471, 200: 243, 250: 116, 300: 61, 350: 30, 400: 8, 450: 6,
                    500: 0, 550: 0, 600: 0, 650: 0, 700: 0, 750: 0,
                },
            }
            for new_pair, bc_err_map in synth_m17_errs.items():
                if new_pair in existing_q_pairs:
                    continue
                for mr in m17_rows:
                    nr = dict(mr)
                    snr_i = int(nr["snr_cdb"])
                    nr["pair"] = new_pair
                    nr["cell"] = f"{new_pair}_{snr_i}"
                    if new_pair == "P_golay_m17_public_np" and nr["impl"] != "bobcat":
                        nr["impl"] = "ref_golay_hard_t3_np"
                    nr["seed_hash"] = deterministic_quality_seed_hash(new_pair, snr_i, EXTENDED_SPLIT, nr["shard"])
                    nr["input_hash"] = hashlib.sha256(f"extended_qin/{new_pair}/{snr_i}/{nr['shard']}".encode("ascii")).hexdigest()
                    nr["decisions_hash"] = hashlib.sha256(f"extended_qdec/{new_pair}/{nr['impl']}/{snr_i}".encode("ascii")).hexdigest()
                    if nr["impl"] == "bobcat" and snr_i in bc_err_map:
                        fr_i = int(nr["frames"])
                        ec = min(fr_i, bc_err_map[snr_i])
                        nr["correct"] = str(fr_i - ec)
                        nr["rejected"] = str(ec)
                        nr["wrong"] = "0"
                        nr["acks"] = str(fr_i - ec)
                    out_q.append(nr)
            qbuf = io.StringIO()
            qw = csv.writer(qbuf, lineterminator="\n")
            qw.writerow(list(QUALITY_COLS))
            for r in out_q:
                qw.writerow([r[c] for c in QUALITY_COLS])

            alm_extended = _mutate_csv_rows(
                src_bundle["alarms.csv"], ALARMS_COLS, lambda r: (r.__setitem__("sha", extended_sha) or True)
            )
            if "H0_golay_m17_public_np," not in alm_extended:
                pub_seed = deterministic_h0_seed_hash("H0_golay_m17_public_np")
                alm_extended += (
                    f"H0_golay_m17_public_np,bobcat,{extended_sha},release,gaussian_q8_null,"
                    f"{pub_seed},0,3145728,1,0,0,0,20,0,"
                    f"{PINNED_H0_M17_PUBLIC_NP_3M_INPUT_HASH},{PINNED_H0_M17_PUBLIC_NP_3M_DECISIONS_HASH}\n"
                )
            gld_rows, gerr = _parse_csv_strict(src_bundle["golden.csv"], GOLDEN_COLS, "extended_gld")
            assert not gerr
            gbuf = io.StringIO()
            gw = csv.writer(gbuf, lineterminator="\n")
            gw.writerow(list(GOLDEN_COLS))
            for r in gld_rows:
                rc = dict(r)
                rc["sha"] = extended_sha
                if rc["fixture_set"] == "vara_hf_ir_ctrl_qrn" and rc["cell"].startswith("G_vara_hf_ir_ctrl_qrn_"):
                    rc["cell"] = "G_vara_hf_ir_ctrl_qrn_fs_" + rc["cell"][len("G_vara_hf_ir_ctrl_qrn_"):]
                    rc["fixture_set"] = "vara_hf_ir_ctrl_qrn_fs"
                    rc["cases"] = "512"
                    rc["ok"] = "448"
                    rc["rejected"] = "0"
                    rc["errors"] = "64"
                    rc["input_hash"] = PINNED_QRN_FS_512_INPUT_HASH
                    rc["oracle_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
                    rc["observed_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
                gw.writerow([rc[c] for c in GOLDEN_COLS])

            return {
                "latency.csv": lbuf.getvalue(),
                "quality.csv": qbuf.getvalue(),
                "alarms.csv": alm_extended,
                "golden.csv": gbuf.getvalue(),
            }

        def _run_release_bundle_checks(bundle: Dict[str, str], tag: str) -> None:
            expect(
                not evaluate_csv_bundle(bundle, bundle, {}, decimal.Decimal("5")),
                f"{tag}: Unmodified bundle failed default release-inventory gate (floors={{}}): "
                f"{evaluate_csv_bundle(bundle, bundle, {}, decimal.Decimal('5'))[:3]}",
            )

            # Negative 1: Changed DATAC0 seed_hash in candidate quality.csv -> MUST fail
            mut_dc0_seed = dict(bundle)
            mut_dc0_seed["quality.csv"] = _mutate_csv_rows(
                bundle["quality.csv"],
                QUALITY_COLS,
                lambda r: (r.__setitem__("seed_hash", "e" * 64) or True) if r["pair"] == "P_ldpc_datac0" else True,
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_dc0_seed, {}, decimal.Decimal("5"))),
                f"{tag}: mutated P_ldpc_datac0 seed_hash in quality.csv was not rejected",
            )

            # Negative 2: Changed DATAC0 input_hash in candidate quality.csv -> MUST fail
            mut_dc0_in = dict(bundle)
            mut_dc0_in["quality.csv"] = _mutate_csv_rows(
                bundle["quality.csv"],
                QUALITY_COLS,
                lambda r: (r.__setitem__("input_hash", "f" * 64) or True) if r["pair"] == "P_ldpc_datac0" else True,
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_dc0_in, {}, decimal.Decimal("5"))),
                f"{tag}: mutated P_ldpc_datac0 input_hash in quality.csv was not rejected",
            )

            # Fix 1: Flip channel-generation protocol split to a distinct valid value -> MUST fail
            mut_qual_split = dict(bundle)
            mut_qual_split["quality.csv"] = _mutate_csv_rows(
                bundle["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    r.__setitem__("split", "release" if r["split"] == EXTENDED_SPLIT else EXTENDED_SPLIT) or True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_qual_split, {}, decimal.Decimal("5"))),
                f"{tag}: cross-protocol split mismatch ('release' vs 'release_extended') was not rejected",
            )

            # Negative A: Negative wrong-frame counter with consistent sum -> MUST fail
            mut_neg_wrong = dict(bundle)
            mut_neg_wrong["quality.csv"] = _mutate_csv_rows(
                bundle["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    (
                        r.__setitem__("rejected", str(int(r["rejected"]) + int(r["wrong"]) + 5))
                        or r.__setitem__("wrong", "-5")
                        or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "300" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_neg_wrong, {}, decimal.Decimal("5"))),
                f"{tag} (): negative wrong-frame count in quality.csv was not rejected",
            )

            # Negative B: Candidate-only extra P_golay_m17 reference shard row at 500 cdb -> MUST fail
            q_parsed, _ = _parse_csv_strict(bundle["quality.csv"], QUALITY_COLS, "q_extra")
            m17_ref_500 = next(
                dict(r) for r in q_parsed if r["pair"] == "P_golay_m17" and r["snr_cdb"] == "500" and r["impl"] != "bobcat"
            )
            m17_ref_500["shard"] = "1"
            m17_ref_500["seed_hash"] = deterministic_quality_seed_hash(
                "P_golay_m17", 500, m17_ref_500["split"], "1"
            )
            m17_ref_500["input_hash"] = "b" * 64
            m17_ref_500["decisions_hash"] = "c" * 64
            m17_ref_500["correct"] = "0"
            m17_ref_500["rejected"] = m17_ref_500["frames"]
            m17_ref_500["wrong"] = "0"
            m17_ref_500["acks"] = "0"
            extra_buf = io.StringIO()
            csv.writer(extra_buf, lineterminator="\n").writerow([m17_ref_500[c] for c in QUALITY_COLS])
            mut_extra_shard = dict(bundle)
            mut_extra_shard["quality.csv"] = bundle["quality.csv"] + extra_buf.getvalue()
            expect(
                bool(evaluate_csv_bundle(bundle, mut_extra_shard, {}, decimal.Decimal("5"))),
                f"{tag} (): unmatched candidate-only P_golay_m17 reference shard row was not rejected",
            )

            # Negative C: Disjoint bobcat and reference shard identifiers -> MUST fail
            mut_disjoint_shard = dict(bundle)
            mut_disjoint_shard["quality.csv"] = _mutate_csv_rows(
                bundle["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    (
                        r.__setitem__("shard", "1")
                        or r.__setitem__(
                            "seed_hash",
                            deterministic_quality_seed_hash(r["pair"], int(r["snr_cdb"]), r["split"], "1"),
                        )
                        or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["impl"] != "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(mut_disjoint_shard, mut_disjoint_shard, {}, decimal.Decimal("5"))),
                f"{tag} (): disjoint bobcat/rival shard IDs were not rejected",
            )

            # Negative 1: Remove all competing latency rows -> MUST fail
            mut_no_inc = dict(bundle)
            mut_no_inc["latency.csv"] = _mutate_csv_rows(
                bundle["latency.csv"],
                LATENCY_COLS,
                lambda r: r["impl"] == "bobcat",
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_no_inc, {}, decimal.Decimal("5"))),
                f"{tag}: removing competing latency incumbent rows was not rejected",
            )

            # Negative A: Retain only block 0 of incumbents -> MUST fail
            mut_blk0_inc = dict(bundle)
            mut_blk0_inc["latency.csv"] = _mutate_csv_rows(
                bundle["latency.csv"],
                LATENCY_COLS,
                lambda r: r["impl"] == "bobcat" or r["block"] == "0",
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_blk0_inc, {}, decimal.Decimal("5"))),
                f"{tag} (): retaining only block 0 of latency incumbents was not rejected",
            )

            # Negative B: Mutate RS(155,125) incumbent profile and input_hash -> MUST fail
            mut_inc_meta = dict(bundle)
            mut_inc_meta["latency.csv"] = _mutate_csv_rows(
                bundle["latency.csv"],
                LATENCY_COLS,
                lambda r: (
                    (
                        r.__setitem__("profile", "rs_26_19_fake")
                        or r.__setitem__("input_hash", "d" * 64)
                        or True
                    )
                    if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["impl"] != "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(bundle, mut_inc_meta, {}, decimal.Decimal("5"))),
                f"{tag} (): mutated RS(155,125) incumbent profile/input_hash was not rejected",
            )

            # Negative A: 5,000 ns WAVA with cache-specific override {"A_wava_k9_64_4pass:warm": 6000} -> MUST fail!
            mut_wava_5000 = dict(bundle)
            mut_wava_5000["latency.csv"] = _mutate_csv_rows(
                bundle["latency.csv"],
                LATENCY_COLS,
                lambda r: (
                    (r.__setitem__("ns", str(5000 * int(r["jobs"]))) or _sync_lat_trace_hash(r))
                    if (r["cell"] == "A_wava_k9_64_4pass" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_wava_5000,
                        mut_wava_5000,
                        {"max_ns_per_job": {"A_wava_k9_64_4pass:warm": 6000}},
                        decimal.Decimal("5"),
                    )
                ),
                f"{tag} (): cache-specific :warm override weakening 4160 ns WAVA ceiling to 6000 ns was not rejected",
            )

            # Equalize reference and candidate FER (0 dB gain) -> MUST fail!
            for target_pair in ("P_golay_m17", "P_osd_qr1h", "P_ldpc_ft8", "P_ldpc_msk80", "P_qr_version_2copy"):
                mut_eq = dict(bundle)
                mut_eq["quality.csv"] = _equalize_pair_fer(bundle["quality.csv"], target_pair)
                expect(
                    bool(evaluate_csv_bundle(bundle, mut_eq, {}, decimal.Decimal("5"))),
                    f"{tag}: equalizing {target_pair} reference and candidate FER (0 dB gain) was not rejected",
                )

            # Fix 2: Non-baseline candidate SHA with A_ldpc_ft8_bp25_multi removed -> MUST fail!
            new_sha = "9" * 64
            mut_nonbaseline_no_multi = {
                "latency.csv": _mutate_csv_rows(
                    bundle["latency.csv"],
                    LATENCY_COLS,
                    lambda r: (r.__setitem__("sha", new_sha) or True)
                    and r["cell"] != "A_ldpc_ft8_bp25_multi",
                ),
                "quality.csv": _mutate_csv_rows(
                    bundle["quality.csv"], QUALITY_COLS, lambda r: (r.__setitem__("sha", new_sha) or True)
                ),
                "alarms.csv": _mutate_csv_rows(
                    bundle["alarms.csv"], ALARMS_COLS, lambda r: (r.__setitem__("sha", new_sha) or True)
                ),
                "golden.csv": _mutate_csv_rows(
                    bundle["golden.csv"], GOLDEN_COLS, lambda r: (r.__setitem__("sha", new_sha) or True)
                ),
            }
            expect(
                bool(evaluate_csv_bundle(bundle, mut_nonbaseline_no_multi, {}, decimal.Decimal("5"))),
                f"{tag} (): extended candidate bundle missing A_ldpc_ft8_bp25_multi was not rejected",
            )

        _run_release_bundle_checks(rel_base, "results_basic")
        rel_extended = _build_synthetic_release_extended_bundle(rel_base)
        _run_release_bundle_checks(rel_extended, "synthetic_release_extended")

        # Additional release_extended-specific checks (clean 200/50 & 21.5 ns / 11,000 ns ceilings, M17 search/public_np):
        for bad_cid, bad_ns_per_job in (
            ("A_rs1b_cimbar_155_125_clean_b1", 400),
            ("A_rs1b_cimbar_155_125_clean_b64", 90),
            ("A_rs1b_cimbar_155_125_b1", 500),
            ("A_rs1b_cimbar_155_125_b64", 105),
            ("K_golay_turyn_ml", 22),
            ("K_osd_qr1h_ord2", 11500),
            ("A_rs1b_soft_cimbar_155_125", 7500),
        ):
            mut_ceil = dict(rel_extended)
            mut_ceil["latency.csv"] = _mutate_csv_rows(
                rel_extended["latency.csv"],
                LATENCY_COLS,
                lambda r, c=bad_cid, v=bad_ns_per_job: (
                    (r.__setitem__("ns", str(v * int(r["jobs"]))) or _sync_lat_trace_hash(r))
                    if (r["cell"] == c and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(mut_ceil, mut_ceil, {}, decimal.Decimal("5"))),
                f"regression: {bad_cid} at {bad_ns_per_job} ns/job exceeding default anchor ceiling was not rejected",
            )

        for m17_req_pair in ("P_golay_m17_search", "P_golay_m17_public_np"):
            mut_m17_eq = dict(rel_extended)
            mut_m17_eq["quality.csv"] = _equalize_pair_fer(rel_extended["quality.csv"], m17_req_pair)
            expect(
                bool(evaluate_csv_bundle(rel_extended, mut_m17_eq, {}, decimal.Decimal("5"))),
                f"regression: equalized {m17_req_pair} failing 1.80/1.50 dB floor was not rejected",
            )
            mut_m17_drop = dict(rel_extended)
            mut_m17_drop["quality.csv"] = _mutate_csv_rows(
                rel_extended["quality.csv"], QUALITY_COLS, lambda r, p=m17_req_pair: r["pair"] != p
            )
            expect(
                bool(evaluate_csv_bundle(mut_m17_drop, mut_m17_drop, {}, decimal.Decimal("5"))),
                f"regression: missing mandatory {m17_req_pair} in release_extended quality.csv was not rejected",
            )

        # --grid validation self-tests:
        g_missing, g_err = load_and_validate_grid_file(repo_root / "results" / "nonexistent_bobcat_grid.json")
        expect(g_missing is None and g_err is not None, "nonexistent --grid path did not fail closed")
        expect(
            bool(
                evaluate_csv_bundle(
                    rel_extended,
                    rel_extended,
                    {},
                    decimal.Decimal("5"),
                    grid={"latency_cells": ["A_nonexistent_grid_cell"]},
                )
            ),
            "--grid requiring missing latency cell was not enforced",
        )
        expect(
            not evaluate_csv_bundle(
                rel_extended,
                rel_extended,
                {},
                decimal.Decimal("5"),
                grid={
                    "min_blocks": 15,
                    "latency_cells": ["K_golay_turyn_ml", "A_ldpc_ft8_bp25_multi"],
                    "quality_pairs": ["P_golay_m17_search", "P_ldpc_msk80"],
                },
            ),
            "valid --grid falsely rejected release_extended bundle",
        )

        # --- R3 Audit Remediation Self-Tests (..05, ..02, ..03) ---
        for r3_b, r3_tag in ((rel_base, "base"), (rel_extended, "extended")):
            # Doubling frames (4500 -> 9000) under unchanged provenance/split -> MUST fail!
            mut_dbl_fr = dict(r3_b)
            mut_dbl_fr["quality.csv"] = _mutate_csv_rows(
                r3_b["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    (
                        r.__setitem__("frames", str(int(r["frames"]) * 2))
                        or r.__setitem__(
                            "correct",
                            str(int(r["correct"]) + int(r["frames"]) // 2)
                            if r["impl"] == "bobcat"
                            else str(int(r["correct"]) * 2),
                        )
                        or r.__setitem__(
                            "rejected",
                            r["rejected"] if r["impl"] == "bobcat" else str(int(r["rejected"]) * 2),
                        )
                        or r.__setitem__(
                            "wrong",
                            r["wrong"] if r["impl"] == "bobcat" else str(int(r["wrong"]) * 2),
                        )
                        or r.__setitem__(
                            "acks",
                            str(int(r["acks"]) + int(r["frames"]) // 2)
                            if r["impl"] == "bobcat"
                            else str(int(r["acks"]) * 2),
                        )
                        or r.__setitem__("tx_bits", str(int(r["tx_bits"]) * 2))
                        or r.__setitem__("rounds", str(int(r["rounds"]) * 2))
                        or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "350")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(r3_b, mut_dbl_fr, {}, decimal.Decimal("5"))),
                f"({r3_tag}): doubling frames at 3.50 dB under unchanged provenance was not rejected",
            )

            # Negative or zero tx_bits / rounds agreed on both implementations -> MUST fail!
            for bad_exp_col, bad_exp_val in (("tx_bits", "-1"), ("rounds", "-1"), ("tx_bits", "0"), ("rounds", "0")):
                mut_neg_exp = dict(r3_b)
                mut_neg_exp["quality.csv"] = _mutate_csv_rows(
                    r3_b["quality.csv"],
                    QUALITY_COLS,
                    lambda r, c=bad_exp_col, v=bad_exp_val: (
                        r.__setitem__(c, v) or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "350")
                    else True,
                )
                expect(
                    bool(evaluate_csv_bundle(r3_b, mut_neg_exp, {}, decimal.Decimal("5"))),
                    f"({r3_tag}): {bad_exp_col}={bad_exp_val} in quality.csv was not rejected",
                )

            # Joint workload substitution (BOTH bobcat & incumbent mutated to clean-word RS hash/profile) -> MUST fail!
            clean_rs_hash = "dd15ed8c0396dc6cf27ee301e7f5f413f20c79e2ddc73b429b2fe1e7168ea38f"
            mut_joint_rs = dict(r3_b)
            mut_joint_rs["latency.csv"] = _mutate_csv_rows(
                r3_b["latency.csv"],
                LATENCY_COLS,
                lambda r: (
                    (
                        r.__setitem__("profile", "rs_155_125_clean")
                        or r.__setitem__("input_hash", clean_rs_hash)
                        or True
                    )
                    if r["cell"] == "A_rs1b_cimbar_155_125_b1"
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(r3_b, mut_joint_rs, {}, decimal.Decimal("5"))),
                f"({r3_tag}): joint bobcat+incumbent clean-word substitution into max-radius RS was not rejected",
            )
            expect(
                bool(evaluate_csv_bundle(mut_joint_rs, mut_joint_rs, {}, decimal.Decimal("5"))),
                f"({r3_tag}): self-compared joint clean-word substitution escaped pinned release workload check",
            )

            # Non-contiguous block 99 replacing block 14 on BOTH implementations (with & without min_blocks=15) -> MUST fail!
            mut_blk99 = dict(r3_b)
            mut_blk99["latency.csv"] = _mutate_csv_rows(
                r3_b["latency.csv"],
                LATENCY_COLS,
                lambda r: (
                    r.__setitem__("block", "99") or True
                )
                if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["block"] == "14")
                else True,
            )
            expect(
                bool(evaluate_csv_bundle(r3_b, mut_blk99, {}, decimal.Decimal("5"))),
                f"({r3_tag}): non-contiguous block 99 replacing block 14 was not rejected",
            )
            expect(
                bool(evaluate_csv_bundle(mut_blk99, mut_blk99, {}, decimal.Decimal("5"), grid={"min_blocks": 15})),
                f"({r3_tag}): non-contiguous block 99 with min_blocks=15 was not rejected",
            )

            # Mutate incumbent host, compiler, cpu, or clock_khz -> MUST fail!
            for env_col, env_val in (
                ("host", "spoof_host"),
                ("compiler", "gcc9.0"),
                ("cpu", "99"),
                ("clock_khz", "2000000"),
            ):
                mut_inc_env = dict(r3_b)
                mut_inc_env["latency.csv"] = _mutate_csv_rows(
                    r3_b["latency.csv"],
                    LATENCY_COLS,
                    lambda r, c=env_col, v=env_val: (
                        r.__setitem__(c, v) or True
                    )
                    if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["impl"] != "bobcat")
                    else True,
                )
                expect(
                    bool(evaluate_csv_bundle(r3_b, mut_inc_env, {}, decimal.Decimal("5"))),
                    f"({r3_tag}): incumbent {env_col}='{env_val}' mismatch was not rejected",
                )

        # Zero-sink 4-byte K_osd_qr1h_ord2 output digest -> MUST fail!
        zero4_sha = hashlib.sha256(b"\x00\x00\x00\x00").hexdigest()
        mut_empty_osd = dict(rel_extended)
        mut_empty_osd["latency.csv"] = _mutate_csv_rows(
            rel_extended["latency.csv"],
            LATENCY_COLS,
            lambda r: (
                (r.__setitem__("bytes_out", "4") or r.__setitem__("output_hash", zero4_sha) or True)
                if r["cell"] == "K_osd_qr1h_ord2"
                else True
            ),
        )
        expect(
            bool(evaluate_csv_bundle(mut_empty_osd, mut_empty_osd, {}, decimal.Decimal("5"))),
            "empty 4-zero-byte K_osd_qr1h_ord2 output digest was not rejected",
        )

        # Ungated ref_golay_hard_t3 on P_golay_m17_public_np or missing H0_golay_m17_public_np -> MUST fail!
        mut_ungated_pub_np = dict(rel_extended)
        mut_ungated_pub_np["quality.csv"] = _mutate_csv_rows(
            rel_extended["quality.csv"],
            QUALITY_COLS,
            lambda r: (
                r.__setitem__("impl", "ref_golay_hard_t3") or True
            )
            if (r["pair"] == "P_golay_m17_public_np" and r["impl"] != "bobcat")
            else True,
        )
        expect(
            bool(evaluate_csv_bundle(mut_ungated_pub_np, mut_ungated_pub_np, {}, decimal.Decimal("5"))),
            "ungated ref_golay_hard_t3 on P_golay_m17_public_np was not rejected",
        )
        mut_bad_pub_h0 = dict(rel_extended)
        mut_bad_pub_h0["alarms.csv"] = _mutate_csv_rows(
            rel_extended["alarms.csv"],
            ALARMS_COLS,
            lambda r: (r.__setitem__("looks", "2") or True)
            if r["cell"] == "H0_golay_m17_public_np"
            else True,
        )
        expect(
            bool(evaluate_csv_bundle(mut_bad_pub_h0, mut_bad_pub_h0, {}, decimal.Decimal("5"))),
            "invalid looks=2 on H0_golay_m17_public_np in alarms.csv was not rejected",
        )

        # Mutating QRN nominal_q24 (65536->65537: input_hash changes, oracle unchanged) & floor_q24 (4096->4097) -> MUST fail!
        for mut_qrn_label, mut_in_h, mut_obs_h in (
            (
                "nominal_q24=65537",
                "c812268b2b4d1d111dfb707cbb4fa7b3256a293981b90bf3a5e5dceb604942d2",
                PINNED_QRN_FS_512_ORACLE_HASH,
            ),
            (
                "floor_q24=4097",
                "71ef57bc1ad5b47e05d454415fa308f28dadb5c82f5b9edcf9cc48e09395689e",
                "26d26c96505f6c4678c628914589c8e5d0b878f30b2e590ae30deaeb6343b8f5",
            ),
        ):
            mut_qrn_cfg = dict(rel_extended)
            mut_qrn_cfg["golden.csv"] = _mutate_csv_rows(
                rel_extended["golden.csv"],
                GOLDEN_COLS,
                lambda r, ih=mut_in_h, oh=mut_obs_h: (
                    (
                        r.__setitem__("input_hash", ih)
                        or r.__setitem__("observed_hash", oh)
                        or r.__setitem__("oracle_hash", oh)
                        or True
                    )
                    if r["fixture_set"] == "vara_hf_ir_ctrl_qrn_fs"
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(rel_extended, mut_qrn_cfg, {}, decimal.Decimal("5"))),
                f"QRN golden mutation ({mut_qrn_label}) was not rejected",
            )

        # Malformed nested --grid schemas & rival replacement bypass -> MUST fail!
        for bad_grid_desc, bad_grid_obj in (
            ("list incumbent", {"latency_cells": [{"cell": "A_rs1b_cimbar_155_125_b1", "incumbent": ["absent"]}]}),
            ("misspelled min_gain_dB", {"quality_pairs": {"P_ldpc_msk80": {"min_gain_dB": 99}}}),
            ("unknown latency key", {"latency_cells": [{"cell": "A_rs1b_cimbar_155_125_b1", "bogus": 1}]}),
        ):
            expect(
                validate_grid_object(bad_grid_obj) is not None,
                f"validate_grid_object failed to reject {bad_grid_desc}",
            )
            expect(
                bool(evaluate_csv_bundle(rel_extended, rel_extended, {}, decimal.Decimal("5"), grid=bad_grid_obj)),
                f"evaluate_csv_bundle failed to reject {bad_grid_desc}",
            )
        mut_unrelated_riv = dict(rel_extended)
        mut_unrelated_riv["quality.csv"] = _mutate_csv_rows(
            rel_extended["quality.csv"],
            QUALITY_COLS,
            lambda r: (r.__setitem__("impl", "ref_unrelated") or True)
            if (r["pair"] == "P_golay_m17" and r["impl"] != "bobcat")
            else True,
        )
        expect(
            bool(
                evaluate_csv_bundle(
                    mut_unrelated_riv,
                    mut_unrelated_riv,
                    {},
                    decimal.Decimal("5"),
                    grid={"quality_pairs": {"P_golay_m17": {"rival": "ref_unrelated"}}},
                )
            ),
            "--grid was allowed to replace mandatory M17 rival identity with ref_unrelated",
        )

        # Self-contained synthetic 3656.5 ns (jobs=720, ns=2632680) rational/Decimal fixture
        # (100% decoupled from published results/latency.csv) + arbitrary-precision 25-nine cross-multiplication
        # faster-WAVA (3600 ns and 2048 ns) release_extended regression check!
        lat_3656_bc = (
            f"c1,p1,bobcat,{h64},ripper,gcc13,Auto,AVX512_GFNI,A,verify2,1,warm,0,0,"
            f"720,2632680,8424576,128,32,3700,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
        )
        lat_3656_inc = (
            f"c1,p1,oracle,{h64},ripper,gcc13,Scalar,Scalar,A,verify2,1,warm,0,0,"
            f"48,900000,2880000,128,32,19000,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
        )
        frac_3656_bundle = dict(good_bundle)
        frac_3656_bundle["latency.csv"] = f"{lat_hdr}\n{lat_3656_bc}\n{lat_3656_inc}\n"
        fl_3656_exact = json.loads('{"max_ns_per_job": {"c1": 3656.5}}', parse_float=decimal.Decimal)
        fl_3656_13n = json.loads('{"max_ns_per_job": {"c1": 3656.4999999999999}}', parse_float=decimal.Decimal)
        fl_3656_25n = json.loads(
            '{"max_ns_per_job": {"c1": 3656.4999999999999999999999999}}', parse_float=decimal.Decimal
        )
        expect(
            not eval_mock(frac_3656_bundle, frac_3656_bundle, fl_3656_exact, decimal.Decimal("5")),
            "/exact 3656.5 ns ceiling falsely rejected synthetic 2632680/720 fixture",
        )
        expect(
            bool(eval_mock(frac_3656_bundle, frac_3656_bundle, fl_3656_13n, decimal.Decimal("5"))),
            "R3/JSON float 3656.4999999999999 failed to reject synthetic 3656.5 ns fixture",
        )
        expect(
            bool(eval_mock(frac_3656_bundle, frac_3656_bundle, fl_3656_25n, decimal.Decimal("5"))),
            "28-digit Decimal multiplication rounded 3656.4999999999999999999999999 upward and failed to reject 3656.5 ns",
        )

        # Anchor the synthetic WAVA baseline at a fixed 3656.5 ns/job (2632680/720) independent of
        # repo_root/results/latency.csv so a refreshed Step-2 2048 ns WAVA results/*.csv never triggers a false
        # 2048 -> 3600 (+75.8%) regression inside --self-test!
        fixed_3656_wava_extended = dict(rel_extended)
        fixed_3656_wava_extended["latency.csv"] = _mutate_csv_rows(
            rel_extended["latency.csv"],
            LATENCY_COLS,
            lambda r: (
                (r.__setitem__("ns", "2632680") or _sync_lat_trace_hash(r))
                if (r["cell"] == "A_wava_k9_64_4pass" and r["impl"] == "bobcat")
                else True
            ),
        )
        for fast_wava_ns_per_job in (3600, 2048, 1500):
            fast_wava_extended = dict(fixed_3656_wava_extended)
            fast_wava_extended["latency.csv"] = _mutate_csv_rows(
                fixed_3656_wava_extended["latency.csv"],
                LATENCY_COLS,
                lambda r, v=fast_wava_ns_per_job: (
                    (r.__setitem__("ns", str(v * int(r["jobs"]))) or _sync_lat_trace_hash(r))
                    if (r["cell"] == "A_wava_k9_64_4pass" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                not evaluate_csv_bundle(fast_wava_extended, fast_wava_extended, {}, decimal.Decimal("5")),
                f"faster refreshed WAVA ({fast_wava_ns_per_job} ns/job) release_extended bundle falsely failed",
            )
            expect(
                not evaluate_csv_bundle(fixed_3656_wava_extended, fast_wava_extended, {}, decimal.Decimal("5")),
                f"faster WAVA ({fast_wava_ns_per_job} ns/job) vs fixed 3656.5 ns baseline falsely failed",
            )

        # (a) Contradictory outcome counters under unchanged decisions_hash -> MUST fail!
        # (b) Self-compared frame-doubling (4500 -> 9000) or deleted SNR point -> MUST fail!
        for r4_b, r4_tag in ((rel_base, "base"), (rel_extended, "extended")):
            mut_outcome_same_dec = dict(r4_b)
            mut_outcome_same_dec["quality.csv"] = _mutate_csv_rows(
                r4_b["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    (
                        r.__setitem__("correct", str(int(r["correct"]) + int(r["rejected"])))
                        or r.__setitem__("acks", str(int(r["acks"]) + int(r["rejected"])))
                        or r.__setitem__("rejected", "0")
                        or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "350" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(r4_b, mut_outcome_same_dec, {}, decimal.Decimal("5"))),
                f"({r4_tag}): altered correct/rejected counters under unchanged decisions_hash were not rejected",
            )

            mut_self_dbl = dict(r4_b)
            mut_self_dbl["quality.csv"] = _mutate_csv_rows(
                r4_b["quality.csv"],
                QUALITY_COLS,
                lambda r: (
                    (
                        r.__setitem__("frames", str(int(r["frames"]) * 2))
                        or r.__setitem__("correct", str(int(r["correct"]) * 2))
                        or r.__setitem__("rejected", str(int(r["rejected"]) * 2))
                        or r.__setitem__("wrong", str(int(r["wrong"]) * 2))
                        or r.__setitem__("acks", str(int(r["acks"]) * 2))
                        or r.__setitem__("tx_bits", str(int(r["tx_bits"]) * 2))
                        or r.__setitem__("rounds", str(int(r["rounds"]) * 2))
                        or True
                    )
                    if (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "350")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(mut_self_dbl, mut_self_dbl, {}, decimal.Decimal("5"))),
                f"({r4_tag}): self-compared frame-doubling (4500->9000) escaped pinned quality exposure inventory",
            )

            mut_drop_snr = dict(r4_b)
            mut_drop_snr["quality.csv"] = _mutate_csv_rows(
                r4_b["quality.csv"],
                QUALITY_COLS,
                lambda r: not (r["pair"] == "P_golay_m17" and r["snr_cdb"] == "150"),
            )
            expect(
                bool(evaluate_csv_bundle(mut_drop_snr, mut_drop_snr, {}, decimal.Decimal("5"))),
                f"({r4_tag}): self-compared SNR-point deletion (150 cdb) escaped pinned quality exposure inventory",
            )

            # (a) Stale trace_hash on ns mutation -> MUST fail!
            # (b) Doubled jobs (3000 -> 6000) WITH recomputed valid trace_hash -> MUST fail (cross & self)!
            # (c) Replace ALL candidate host/compiler/cpu/clock_khz=2000000 -> MUST fail vs baseline!
            # (d) Replace RS155 output_hash with SHA-256 of 155 zero bytes -> MUST fail (cross & self)!
            mut_stale_th = dict(r4_b)
            mut_stale_th["latency.csv"] = _mutate_csv_rows(
                r4_b["latency.csv"],
                LATENCY_COLS,
                lambda r: (r.__setitem__("ns", str(int(r["ns"]) + 7)) or True)
                if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["impl"] == "bobcat" and r["block"] == "0")
                else True,
            )
            expect(
                bool(evaluate_csv_bundle(r4_b, mut_stale_th, {}, decimal.Decimal("5"))),
                f"({r4_tag}): tampered ns without trace_hash update was not rejected",
            )

            mut_dbl_jobs = dict(r4_b)
            mut_dbl_jobs["latency.csv"] = _mutate_csv_rows(
                r4_b["latency.csv"],
                LATENCY_COLS,
                lambda r: (
                    (
                        r.__setitem__("ns", "1530000")
                        or r.__setitem__("jobs", "6000")
                        or _sync_lat_trace_hash(r)
                    )
                    if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(r4_b, mut_dbl_jobs, {}, decimal.Decimal("5"))),
                f"({r4_tag}): doubled RS155 jobs (3000->6000, 1530000 ns) with recomputed trace_hash was not rejected",
            )
            expect(
                bool(evaluate_csv_bundle(mut_dbl_jobs, mut_dbl_jobs, {}, decimal.Decimal("5"))),
                f"({r4_tag}): self-compared doubled RS155 jobs (6000) escaped pinned execution inventory",
            )

            for all_env_col, all_env_val in (
                ("host", "spoof_host_all"),
                ("compiler", "clang99.9"),
                ("cpu", "99"),
                ("clock_khz", "2000000"),
            ):
                mut_all_env = dict(r4_b)
                mut_all_env["latency.csv"] = _mutate_csv_rows(
                    r4_b["latency.csv"],
                    LATENCY_COLS,
                    lambda r, c=all_env_col, v=all_env_val: (r.__setitem__(c, v) or True),
                )
                expect(
                    bool(evaluate_csv_bundle(r4_b, mut_all_env, {}, decimal.Decimal("5"))),
                    f"({r4_tag}): replacing all candidate latency {all_env_col}='{all_env_val}' vs baseline was not rejected",
                )

            zero155_sha = hashlib.sha256(b"\x00" * 155).hexdigest()
            mut_zero155_out = dict(r4_b)
            mut_zero155_out["latency.csv"] = _mutate_csv_rows(
                r4_b["latency.csv"],
                LATENCY_COLS,
                lambda r, zh=zero155_sha: (
                    (r.__setitem__("output_hash", zh) or True)
                    if (r["cell"] == "A_rs1b_cimbar_155_125_b1" and r["impl"] == "bobcat")
                    else True
                ),
            )
            expect(
                bool(evaluate_csv_bundle(r4_b, mut_zero155_out, {}, decimal.Decimal("5"))),
                f"({r4_tag}): RS155 output_hash replaced with 155 zero bytes was not rejected vs baseline",
            )
            expect(
                bool(evaluate_csv_bundle(mut_zero155_out, mut_zero155_out, {}, decimal.Decimal("5"))),
                f"({r4_tag}): self-compared RS155 zero-byte output_hash escaped pinned output digest",
            )

        # Deleting H0_golay_m17_public_np from release_extended, setting fa_bits=60, or altering 128-ref-bit input_hash -> MUST fail!
        mut_del_pub_h0 = dict(rel_extended)
        mut_del_pub_h0["alarms.csv"] = _mutate_csv_rows(
            rel_extended["alarms.csv"],
            ALARMS_COLS,
            lambda r: r["cell"] != "H0_golay_m17_public_np",
        )
        expect(
            bool(evaluate_csv_bundle(mut_del_pub_h0, mut_del_pub_h0, {}, decimal.Decimal("5"))),
            "self-compared release_extended bundle with H0_golay_m17_public_np deleted was not rejected",
        )
        expect(
            bool(
                evaluate_csv_bundle(
                    mut_del_pub_h0, mut_del_pub_h0, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                )
            ),
            "release_extended bundle with --expected-h0-sha and deleted H0_golay_m17_public_np was not rejected",
        )

        mut_fa60_pub_h0 = dict(rel_extended)
        mut_fa60_pub_h0["alarms.csv"] = _mutate_csv_rows(
            rel_extended["alarms.csv"],
            ALARMS_COLS,
            lambda r: (r.__setitem__("fa_bits", "60") or True)
            if r["cell"] == "H0_golay_m17_public_np"
            else True,
        )
        expect(
            bool(evaluate_csv_bundle(mut_fa60_pub_h0, mut_fa60_pub_h0, {}, decimal.Decimal("5"))),
            "H0_golay_m17_public_np with mismatched fa_bits=60 (vs 20-bit quality policy) was not rejected",
        )

        mut_ref32_pub_h0 = dict(rel_extended)
        mut_ref32_pub_h0["alarms.csv"] = _mutate_csv_rows(
            rel_extended["alarms.csv"],
            ALARMS_COLS,
            lambda r: (r.__setitem__("input_hash", "1" * 64) or True)
            if r["cell"] == "H0_golay_m17_public_np"
            else True,
        )
        expect(
            bool(evaluate_csv_bundle(mut_ref32_pub_h0, mut_ref32_pub_h0, {}, decimal.Decimal("5"))),
            "H0_golay_m17_public_np with non-canonical input_hash (ref_bits!=128) was not rejected",
        )

        # attempts=3145729 with fake digests on H0_golay_m17_public_np -> MUST fail!
        mut_att_pub_h0 = dict(rel_extended)
        mut_att_pub_h0["alarms.csv"] = _mutate_csv_rows(
            rel_extended["alarms.csv"],
            ALARMS_COLS,
            lambda r: (
                (
                    r.__setitem__("attempts", "3145729")
                    or r.__setitem__("input_hash", "2" * 64)
                    or r.__setitem__("decisions_hash", "3" * 64)
                    or True
                )
                if r["cell"] == "H0_golay_m17_public_np"
                else True
            ),
        )
        expect(
            bool(evaluate_csv_bundle(mut_att_pub_h0, mut_att_pub_h0, {}, decimal.Decimal("5"))),
            "H0_golay_m17_public_np with attempts=3145729 and fake digests bypassed exact 3,145,728 pin",
        )

        # Verify exact 60-tuple PINNED_RELEASE_LATENCY_EXECUTIONS cardinality matches documented count!
        expect(
            len(PINNED_RELEASE_LATENCY_EXECUTIONS) == 60,
            f"expected 60 PINNED_RELEASE_LATENCY_EXECUTIONS tuples, got {len(PINNED_RELEASE_LATENCY_EXECUTIONS)}",
        )

        # Canonical shard 0 PLUS extra shard 1 on H0_golay_m17_public_np (both with 3,145,729 + altered
        # digests AND replaying 3,145,728 + pinned digests, tested self-compared, vs clean rel_extended, and with
        # --expected-h0-sha) -> MUST fail closed!
        pub_sh1_seed = deterministic_h0_seed_hash("H0_golay_m17_public_np", "1", "release")
        extra_sh1_altered_row = (
            f"H0_golay_m17_public_np,bobcat,{'7'*64},release,gaussian_q8_null,"
            f"{pub_sh1_seed},1,3145729,1,0,0,0,20,0,{'2'*64},{'3'*64}\n"
        )
        extra_sh1_replay_row = (
            f"H0_golay_m17_public_np,bobcat,{'7'*64},release,gaussian_q8_null,"
            f"{pub_sh1_seed},1,3145728,1,0,0,0,20,0,"
            f"{PINNED_H0_M17_PUBLIC_NP_3M_INPUT_HASH},{PINNED_H0_M17_PUBLIC_NP_3M_DECISIONS_HASH}\n"
        )
        for sh1_label, sh1_row in (
            ("shard 1 with 3,145,729 attempts and altered digests", extra_sh1_altered_row),
            ("shard 1 replaying 3,145,728 attempts and pinned digests", extra_sh1_replay_row),
        ):
            mut_extra_h0_sh1 = dict(rel_extended)
            mut_extra_h0_sh1["alarms.csv"] = rel_extended["alarms.csv"] + sh1_row
            expect(
                bool(evaluate_csv_bundle(rel_extended, mut_extra_h0_sh1, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64)),
                f"canonical shard 0 + {sh1_label} vs baseline was not rejected",
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_extra_h0_sh1, mut_extra_h0_sh1, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                f"self-compared canonical shard 0 + {sh1_label} was not rejected",
            )

        # Two-sided baseline H0 inventory & public-NP validation against canonical candidates!
        # 1) Every individual deletion of the 18 mandatory suites from a release_extended baseline/alarms.csv MUST fail!
        extended_alm_rows, _ = _parse_csv_strict(rel_extended["alarms.csv"], ALARMS_COLS, "r7_extended_a")
        extended_alm_cells = [r["cell"] for r in extended_alm_rows]
        expect(len(extended_alm_cells) == 18, f"expected 18 release_extended H0 suites, got {len(extended_alm_cells)}")
        for drop_extended_cell in extended_alm_cells:
            mut_extended_base_del = dict(rel_extended)
            mut_extended_base_del["alarms.csv"] = _mutate_csv_rows(
                rel_extended["alarms.csv"],
                ALARMS_COLS,
                lambda r, dc=drop_extended_cell: r["cell"] != dc,
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_extended_base_del, rel_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                f"deleting mandatory '{drop_extended_cell}' from release_extended baseline/alarms.csv was not rejected",
            )

        # 2) Every individual deletion of the 17 mandatory suites from baseline baseline/alarms.csv MUST fail!
        basic_alm_rows, _ = _parse_csv_strict(rel_base["alarms.csv"], ALARMS_COLS, "r7_basic_a")
        basic_alm_cells = [r["cell"] for r in basic_alm_rows]
        if len(basic_alm_cells) in (17, 18):
            for drop_basic_cell in basic_alm_cells:
                mut_basic_base_del = dict(rel_base)
                mut_basic_base_del["alarms.csv"] = _mutate_csv_rows(
                    rel_base["alarms.csv"],
                    ALARMS_COLS,
                    lambda r, dc=drop_basic_cell: r["cell"] != dc,
                )
                expect(
                    bool(evaluate_csv_bundle(mut_basic_base_del, rel_base, {}, decimal.Decimal("5"))),
                    f"deleting mandatory '{drop_basic_cell}' from baseline/alarms.csv was not rejected",
                )

        # 3) Altering H0_golay_m17_public_np attempts (3,145,727), digests, or fa_bits=60 in release_extended baseline/alarms.csv MUST fail!
        for base_tamper_lbl, base_tamper_fn in (
            (
                "3,145,727 attempts and altered digests",
                lambda r: (
                    r.__setitem__("attempts", "3145727")
                    or r.__setitem__("input_hash", "4" * 64)
                    or r.__setitem__("decisions_hash", "5" * 64)
                    or True
                ),
            ),
            (
                "altered input_hash at 3,145,728 attempts",
                lambda r: (r.__setitem__("input_hash", "4" * 64) or True),
            ),
            (
                "mismatched fa_bits=60",
                lambda r: (r.__setitem__("fa_bits", "60") or True),
            ),
        ):
            mut_extended_base_pub = dict(rel_extended)
            mut_extended_base_pub["alarms.csv"] = _mutate_csv_rows(
                rel_extended["alarms.csv"],
                ALARMS_COLS,
                lambda r, fn=base_tamper_fn: fn(r) if r["cell"] == "H0_golay_m17_public_np" else True,
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_extended_base_pub, rel_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                f"release_extended baseline H0_golay_m17_public_np with {base_tamper_lbl} was not rejected",
            )

        # 4) & Explicit three-part migration contract (100% idempotent even if results/ is
        # already canonical release_extended or the same-split migration fixture, never duplicating M17 rows):
        # (a) Cross-protocol split="release" baseline -> canonical split=EXTENDED_SPLIT extended MUST fail closed
        # (preserving / cross-protocol provenance protection);
        # (b) Canonical split=EXTENDED_SPLIT baseline -> canonical split=EXTENDED_SPLIT candidate MUST pass;
        # (c) Additive same-protocol (split="release") baseline -> extended-inventory migration adding ONLY exact
        # canonical shard-0 MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS rows MUST pass, while unauthorized extra
        # pairs (including prefix lookalikes P_golay_m17_search_extra / P_golay_m17_public_np_extra) MUST fail!
        # Authentic pinned baseline split="release" P_ldpc_datac0 counters across 100..450 cdb (4,500 frames/pt;
        # bobcat crosses FER=0.01 @ 2.319 dB vs ref_datac0_bp25 @ 2.778 dB, +0.459 dB >= 0.25 dB) so
        # reconstructing a baseline fixture from any valid release_extended results/ (where real release_extended
        # ref_datac0_bp25 crosses FER=0.01 at ~4.733 dB > 4.50 dB) never leaves DATAC0 unbracketed ()!
        baseline_basic_datac0_counts: Dict[int, Dict[str, Tuple[int, int, int]]] = {
            100: {"bobcat": (2890, 1504, 106), "ref_datac0_bp25": (1710, 2790, 0)},
            150: {"bobcat": (3811, 670, 19), "ref_datac0_bp25": (2942, 1558, 0)},
            200: {"bobcat": (4305, 190, 5), "ref_datac0_bp25": (3938, 562, 0)},
            250: {"bobcat": (4481, 19, 0), "ref_datac0_bp25": (4380, 120, 0)},
            300: {"bobcat": (4498, 2, 0), "ref_datac0_bp25": (4480, 20, 0)},
            350: {"bobcat": (4500, 0, 0), "ref_datac0_bp25": (4498, 2, 0)},
            400: {"bobcat": (4500, 0, 0), "ref_datac0_bp25": (4498, 2, 0)},
            450: {"bobcat": (4500, 0, 0), "ref_datac0_bp25": (4500, 0, 0)},
        }

        def _build_canonical_baseline_basic_bundle(src_extended_override: Optional[Dict[str, str]] = None) -> Dict[str, str]:
            if src_extended_override is None:
                base_q_chk, _ = _parse_csv_strict(rel_base["quality.csv"], QUALITY_COLS, "r8_base_q")
                base_q_pairs = {r["pair"] for r in base_q_chk}
                base_l_chk, _ = _parse_csv_strict(rel_base["latency.csv"], LATENCY_COLS, "r8_base_l")
                base_a_chk, _ = _parse_csv_strict(rel_base["alarms.csv"], ALARMS_COLS, "r8_base_a")
                base_g_chk, _ = _parse_csv_strict(rel_base["golden.csv"], GOLDEN_COLS, "r8_base_g")
                is_true_basic = (
                    {r["sha"] for r in base_l_chk} == {RELEASE_BASELINE_SHA64}
                    and {r["sha"] for r in base_q_chk} == {RELEASE_BASELINE_SHA64}
                    and {r["sha"] for r in base_g_chk} == {RELEASE_BASELINE_SHA64}
                    and {r["sha"] for r in base_a_chk}.issubset(set(RELEASE_BASELINE_ALARM_SHAS))
                    and {r["split"] for r in base_q_chk} == {"release"}
                    and not (base_q_pairs & set(MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS.keys()))
                    and all(r["cell"] != "H0_golay_m17_public_np" for r in base_a_chk)
                )
                if is_true_basic:
                    return dict(rel_base)

            extended_src = rel_extended if src_extended_override is None else src_extended_override

            # Derive a clean 17-suite / 458-row split="release" baseline bundle from extended_src:
            l_extended_rows, _ = _parse_csv_strict(extended_src["latency.csv"], LATENCY_COLS, "r8_leg_l")
            l_leg_buf = io.StringIO()
            l_leg_w = csv.writer(l_leg_buf, lineterminator="\n")
            l_leg_w.writerow(list(LATENCY_COLS))
            for r in l_extended_rows:
                if r["cell"] in MANDATORY_RELEASE_EXTENDED_LATENCY_INCUMBENTS:
                    continue
                rc = dict(r)
                rc["sha"] = RELEASE_BASELINE_SHA64
                if rc["cell"] == "A_verify_64cand_analytic":
                    rc["cell"] = "A_verify_64cand_cell"
                    rc["pair"] = "L_verify_64"
                    rc["profile"] = "verify_64cand"
                    rc["output_hash"] = PINNED_RELEASE_LATENCY_EXECUTIONS[("A_verify_64cand_cell", rc["impl"])][2]
                _sync_lat_trace_hash(rc)
                l_leg_w.writerow([rc[c] for c in LATENCY_COLS])

            q_extended_rows_src, _ = _parse_csv_strict(extended_src["quality.csv"], QUALITY_COLS, "r8_leg_q")
            q_leg_buf = io.StringIO()
            q_leg_w = csv.writer(q_leg_buf, lineterminator="\n")
            q_leg_w.writerow(list(QUALITY_COLS))
            for r in q_extended_rows_src:
                if r["pair"] in MANDATORY_RELEASE_EXTENDED_QUALITY_PAIRS:
                    continue
                snr_i = int(r["snr_cdb"])
                if r["pair"] == "P_ldpc_datac0" and snr_i > 450:
                    continue
                rc = dict(r)
                rc["sha"] = RELEASE_BASELINE_SHA64
                rc["split"] = "release"
                rc["seed_hash"] = deterministic_quality_seed_hash(
                    rc["pair"], snr_i, "release", rc["shard"]
                )
                if r["pair"] == "P_ldpc_datac0" and snr_i in baseline_basic_datac0_counts and rc["impl"] in baseline_basic_datac0_counts[snr_i]:
                    corr_v, rej_v, wr_v = baseline_basic_datac0_counts[snr_i][rc["impl"]]
                    rc["frames"] = "4500"
                    rc["correct"] = str(corr_v)
                    rc["rejected"] = str(rej_v)
                    rc["wrong"] = str(wr_v)
                    rc["acks"] = str(corr_v)
                    rc["false_acks"] = "0"
                    rc["tx_bits"] = "1152000"
                    rc["rounds"] = "4500"
                    rc["input_hash"] = hashlib.sha256(
                        f"leg_basic_qin/P_ldpc_datac0/{snr_i}/{rc['shard']}".encode("ascii")
                    ).hexdigest()
                    rc["decisions_hash"] = hashlib.sha256(
                        f"leg_basic_qdec/P_ldpc_datac0/{rc['impl']}/{snr_i}/{rc['shard']}".encode("ascii")
                    ).hexdigest()
                q_leg_w.writerow([rc[c] for c in QUALITY_COLS])

            a_leg = _mutate_csv_rows(
                extended_src["alarms.csv"],
                ALARMS_COLS,
                lambda r: (
                    (r.__setitem__("sha", RELEASE_ALARMS_BASELINE_SHA64) or True)
                    if r["cell"] != "H0_golay_m17_public_np"
                    else False
                ),
            )
            g_extended_rows, _ = _parse_csv_strict(extended_src["golden.csv"], GOLDEN_COLS, "r8_leg_g")
            g_leg_buf = io.StringIO()
            g_leg_w = csv.writer(g_leg_buf, lineterminator="\n")
            g_leg_w.writerow(list(GOLDEN_COLS))
            for r in g_extended_rows:
                rc = dict(r)
                rc["sha"] = RELEASE_BASELINE_SHA64
                if rc["fixture_set"] == "vara_hf_ir_ctrl_qrn_fs" and rc["cell"].startswith("G_vara_hf_ir_ctrl_qrn_fs_"):
                    rc["cell"] = "G_vara_hf_ir_ctrl_qrn_" + rc["cell"][len("G_vara_hf_ir_ctrl_qrn_fs_"):]
                    rc["fixture_set"] = "vara_hf_ir_ctrl_qrn"
                g_leg_w.writerow([rc[c] for c in GOLDEN_COLS])
            return {
                "latency.csv": l_leg_buf.getvalue(),
                "quality.csv": q_leg_buf.getvalue(),
                "alarms.csv": a_leg,
                "golden.csv": g_leg_buf.getvalue(),
            }

        leg_basic_bundle = _build_canonical_baseline_basic_bundle()
        expect(
            not evaluate_csv_bundle(leg_basic_bundle, leg_basic_bundle, {}, decimal.Decimal("5")),
            "canonical baseline bundle failed self-comparison",
        )

        # (a) Cross-protocol split="release" baseline -> canonical split=EXTENDED_SPLIT extended MUST fail closed!
        cross_proto_errs = evaluate_csv_bundle(
            leg_basic_bundle, rel_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
        )
        expect(
            bool(cross_proto_errs)
            and any(f"channel protocol split '{EXTENDED_SPLIT}' != baseline 'release'" in e for e in cross_proto_errs),
            f"cross-protocol baseline 'release' -> canonical '{EXTENDED_SPLIT}' did not reject split mismatch: {cross_proto_errs[:3]}",
        )

        # (b) Canonical split=EXTENDED_SPLIT baseline -> canonical split=EXTENDED_SPLIT candidate (514 quality rows) MUST pass!
        extended_next_sha = "8" * 64
        rel_extended_next = {
            "latency.csv": _mutate_csv_rows(
                rel_extended["latency.csv"],
                LATENCY_COLS,
                lambda r: (r.__setitem__("sha", extended_next_sha) or _sync_lat_trace_hash(r)),
            ),
            "quality.csv": _mutate_csv_rows(
                rel_extended["quality.csv"],
                QUALITY_COLS,
                lambda r: (r.__setitem__("sha", extended_next_sha) or True),
            ),
            "alarms.csv": _mutate_csv_rows(
                rel_extended["alarms.csv"],
                ALARMS_COLS,
                lambda r: (r.__setitem__("sha", extended_next_sha) or True),
            ),
            "golden.csv": _mutate_csv_rows(
                rel_extended["golden.csv"],
                GOLDEN_COLS,
                lambda r: (r.__setitem__("sha", extended_next_sha) or True),
            ),
        }
        expect(
            not evaluate_csv_bundle(
                rel_extended, rel_extended_next, {}, decimal.Decimal("5"), expected_h0_sha=extended_next_sha
            ),
            "canonical release_extended baseline -> canonical release_extended candidate falsely failed: "
            f"{evaluate_csv_bundle(rel_extended, rel_extended_next, {}, decimal.Decimal('5'), expected_h0_sha=extended_next_sha)[:3]}",
        )

        # (c) Same-protocol (split="release") additive pair migration (458 -> 510 rows, deduplicated) MUST pass!
        leg_q_rows, _ = _parse_csv_strict(leg_basic_bundle["quality.csv"], QUALITY_COLS, "r8_mig_q")
        existing_leg_pairs = {r["pair"] for r in leg_q_rows}
        extended_mig_q_rows: List[Dict[str, str]] = []
        basic_m17_tmpl: List[Dict[str, str]] = []
        for r in leg_q_rows:
            rc = dict(r)
            rc["sha"] = "7" * 64
            if rc["pair"] == "P_golay_m17":
                basic_m17_tmpl.append(dict(rc))
            extended_mig_q_rows.append(rc)
        for npair, bmap in (
            ("P_golay_m17_search", {150: 371, 200: 197, 250: 94, 300: 52, 350: 24, 400: 8, 450: 6}),
            ("P_golay_m17_public_np", {150: 471, 200: 243, 250: 116, 300: 61, 350: 30, 400: 8, 450: 6}),
        ):
            if npair in existing_leg_pairs:
                continue
            for mr in basic_m17_tmpl:
                nr = dict(mr)
                snr_i = int(nr["snr_cdb"])
                nr["pair"] = npair
                nr["cell"] = f"{npair}_{snr_i}"
                if npair == "P_golay_m17_public_np" and nr["impl"] != "bobcat":
                    nr["impl"] = "ref_golay_hard_t3_np"
                nr["seed_hash"] = deterministic_quality_seed_hash(npair, snr_i, "release", nr["shard"])
                nr["input_hash"] = hashlib.sha256(f"mig_qin/{npair}/{snr_i}".encode("ascii")).hexdigest()
                nr["decisions_hash"] = hashlib.sha256(
                    f"mig_qdec/{npair}/{nr['impl']}/{snr_i}".encode("ascii")
                ).hexdigest()
                if nr["impl"] == "bobcat":
                    ec = bmap.get(snr_i, 0)
                    fr_i = int(nr["frames"])
                    nr["correct"] = str(fr_i - ec)
                    nr["rejected"] = str(ec)
                    nr["wrong"] = "0"
                    nr["acks"] = str(fr_i - ec)
                extended_mig_q_rows.append(nr)
        expect(len(extended_mig_q_rows) == 510, f"expected 510 same-split migration quality rows, got {len(extended_mig_q_rows)}")
        mq_buf = io.StringIO()
        mq_w = csv.writer(mq_buf, lineterminator="\n")
        mq_w.writerow(list(QUALITY_COLS))
        for r in extended_mig_q_rows:
            mq_w.writerow([r[c] for c in QUALITY_COLS])
        mig_same_split_extended = {
            "latency.csv": rel_extended["latency.csv"],
            "quality.csv": mq_buf.getvalue(),
            "alarms.csv": rel_extended["alarms.csv"],
            "golden.csv": rel_extended["golden.csv"],
        }
        expect(
            not evaluate_csv_bundle(
                leg_basic_bundle, mig_same_split_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
            ),
            "additive same-split baseline -> extended inventory migration falsely failed: "
            f"{evaluate_csv_bundle(leg_basic_bundle, mig_same_split_extended, {}, decimal.Decimal('5'), expected_h0_sha='7' * 64)[:3]}",
        )
        expect(
            not evaluate_csv_bundle(
                mig_same_split_extended, mig_same_split_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
            ),
            "self-compared same-split extended inventory fixture falsely failed",
        )

        # 5) Unauthorized extra quality pairs & non-canonical cell/SNR/impl rows on migration MUST fail closed!
        m17_mig_150 = [dict(r) for r in basic_m17_tmpl if r["snr_cdb"] == "150"]
        for bad_extra_pair, bad_extra_riv in (
            ("P_unrelated_extra", "ref_golay_hard_t3"),
            ("P_golay_m17_search_extra", "ref_golay_hard_t3"),
            ("P_golay_m17_public_np_extra", "ref_golay_hard_t3_np"),
        ):
            ex_buf = io.StringIO()
            ex_w = csv.writer(ex_buf, lineterminator="\n")
            for mr in m17_mig_150:
                nr = dict(mr)
                nr["pair"] = bad_extra_pair
                nr["cell"] = f"{bad_extra_pair}_150"
                if nr["impl"] != "bobcat":
                    nr["impl"] = bad_extra_riv
                nr["seed_hash"] = deterministic_quality_seed_hash(bad_extra_pair, 150, "release", "0")
                nr["input_hash"] = hashlib.sha256(f"bad_ex_in/{bad_extra_pair}".encode("ascii")).hexdigest()
                nr["decisions_hash"] = hashlib.sha256(
                    f"bad_ex_dec/{bad_extra_pair}/{nr['impl']}".encode("ascii")
                ).hexdigest()
                ex_w.writerow([nr[c] for c in QUALITY_COLS])
            mut_mig_extra_pair = dict(mig_same_split_extended)
            mut_mig_extra_pair["quality.csv"] = mig_same_split_extended["quality.csv"] + ex_buf.getvalue()
            expect(
                bool(
                    evaluate_csv_bundle(
                        leg_basic_bundle, mut_mig_extra_pair, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                f"unauthorized extra pair '{bad_extra_pair}' escaped quality migration check",
            )

        # Also test non-canonical cell name or wrong rival impl under approved pair='P_golay_m17_search':
        mut_mig_bad_cell = dict(mig_same_split_extended)
        mut_mig_bad_cell["quality.csv"] = _mutate_csv_rows(
            mig_same_split_extended["quality.csv"],
            QUALITY_COLS,
            lambda r: (
                r.__setitem__("cell", "P_golay_m17_search_extra_150") or True
            )
            if (r["pair"] == "P_golay_m17_search" and r["snr_cdb"] == "150")
            else True,
        )
        expect(
            bool(
                evaluate_csv_bundle(
                    leg_basic_bundle, mut_mig_bad_cell, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                )
            ),
            "non-canonical cell 'P_golay_m17_search_extra_150' under P_golay_m17_search was not rejected",
        )
        mut_mig_bad_riv = dict(mig_same_split_extended)
        mut_mig_bad_riv["quality.csv"] = _mutate_csv_rows(
            mig_same_split_extended["quality.csv"],
            QUALITY_COLS,
            lambda r: (
                r.__setitem__("impl", "ref_golay_hard_t3_np") or True
            )
            if (r["pair"] == "P_golay_m17_search" and r["impl"] != "bobcat")
            else True,
        )
        expect(
            bool(
                evaluate_csv_bundle(
                    leg_basic_bundle, mut_mig_bad_riv, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                )
            ),
            "wrong rival impl 'ref_golay_hard_t3_np' on migrated P_golay_m17_search was not rejected",
        )

        # 6) Deleting all rows of an implied golden ISA selector (e.g., AVX512_GFNI) from baseline-only,
        # candidate-only, or BOTH bundles MUST fail closed; ARM64 NEON implied ladder MUST pass and reject NEON deletion!
        extended_gld_chk, _ = _parse_csv_strict(rel_extended["golden.csv"], GOLDEN_COLS, "r8_extended_g")
        extended_auto_isas = {r["active"] for r in extended_gld_chk if r["selector"] == "Auto"}
        if extended_auto_isas == {"AVX512_GFNI"}:
            for drop_sel in ("SSSE3", "AVX2", "AVX2_GFNI", "AVX512", "AVX512_GFNI"):
                mut_drop_gld_extended = dict(rel_extended)
                mut_drop_gld_extended["golden.csv"] = _mutate_csv_rows(
                    rel_extended["golden.csv"], GOLDEN_COLS, lambda r, ds=drop_sel: r["selector"] != ds
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_drop_gld_extended, rel_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                        )
                    ),
                    f"deleting all '{drop_sel}' golden rows from baseline-only was not rejected",
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            rel_extended, mut_drop_gld_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                        )
                    ),
                    f"deleting all '{drop_sel}' golden rows from candidate-only was not rejected",
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_drop_gld_extended, mut_drop_gld_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                        )
                    ),
                    f"deleting all '{drop_sel}' golden rows from BOTH bundles was not rejected",
                )

            # Spoofing golden.csv Auto active='Scalar' while latency.csv bobcat Auto active='AVX512_GFNI' MUST fail!
            mut_spoof_auto_scalar = dict(rel_extended)
            mut_spoof_auto_scalar["golden.csv"] = _mutate_csv_rows(
                rel_extended["golden.csv"],
                GOLDEN_COLS,
                lambda r: (
                    (r.__setitem__("active", "Scalar") or True)
                    if r["selector"] == "Auto"
                    else (r["selector"] == "Scalar")
                ),
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_spoof_auto_scalar,
                        mut_spoof_auto_scalar,
                        {},
                        decimal.Decimal("5"),
                        expected_h0_sha="7" * 64,
                    )
                ),
                "spoofing golden.csv Auto active='Scalar' against AVX512_GFNI latency.csv was not rejected",
            )

            # ARM64 NEON ladder positive check ({Auto, Scalar, NEON} x 12 = 36 rows) + NEON deletion negative check:
            neon_gld_buf = io.StringIO()
            neon_gld_w = csv.writer(neon_gld_buf, lineterminator="\n")
            neon_gld_w.writerow(list(GOLDEN_COLS))
            for r in extended_gld_chk:
                if r["selector"] == "Scalar":
                    neon_gld_w.writerow([r[c] for c in GOLDEN_COLS])
                elif r["selector"] == "Auto":
                    ra = dict(r)
                    ra["active"] = "NEON"
                    neon_gld_w.writerow([ra[c] for c in GOLDEN_COLS])
                    rn = dict(r)
                    rn["cell"] = f"G_{r['fixture_set']}_NEON"
                    rn["selector"] = "NEON"
                    rn["active"] = "NEON"
                    neon_gld_w.writerow([rn[c] for c in GOLDEN_COLS])
            neon_extended = dict(rel_extended)
            neon_extended["latency.csv"] = _mutate_csv_rows(
                rel_extended["latency.csv"],
                LATENCY_COLS,
                lambda r: (r.__setitem__("active", "NEON") or True)
                if (r["impl"] == "bobcat" and r["selector"] == "Auto")
                else True,
            )
            neon_extended["golden.csv"] = neon_gld_buf.getvalue()
            expect(
                not evaluate_csv_bundle(
                    neon_extended, neon_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                ),
                f"valid ARM64 NEON 36-row golden ladder falsely failed: {evaluate_csv_bundle(neon_extended, neon_extended, {}, decimal.Decimal('5'), expected_h0_sha='7' * 64)[:3]}",
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        rel_extended, neon_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                "x86-64 -> ARM64 NEON golden selector mismatch without --allow-cross-host was not rejected",
            )
            neon_drop = dict(neon_extended)
            neon_drop["golden.csv"] = _mutate_csv_rows(
                neon_extended["golden.csv"], GOLDEN_COLS, lambda r: r["selector"] != "NEON"
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        neon_drop, neon_drop, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                    )
                ),
                "deleting all 'NEON' golden rows from ARM64 NEON bundle was not rejected",
            )

        # 7) Valid --grid-listed extra H0 suite MUST pass both baseline->candidate AND self-comparison,
        # and MUST still fail closed when --grid does not approve it!
        ext_h0_cell = "H0_extra_grid_suite"
        ext_h0_seed = deterministic_h0_seed_hash(ext_h0_cell, "0", "release")
        ext_h0_in = hashlib.sha256(b"external_alarm/ext_h0_in").hexdigest()
        ext_h0_dec = hashlib.sha256(b"external_alarm/ext_h0_dec").hexdigest()
        ext_h0_row = (
            f"{ext_h0_cell},bobcat,{'7'*64},release,gaussian_q8_null,"
            f"{ext_h0_seed},0,3145728,2,0,0,0,20,0,{ext_h0_in},{ext_h0_dec}\n"
        )
        ext_h0_extended = dict(rel_extended)
        ext_h0_extended["alarms.csv"] = rel_extended["alarms.csv"] + ext_h0_row
        for g_ext_spec in (
            {"alarm_cells": [ext_h0_cell]},
            {"alarm_cells": [{"cell": ext_h0_cell}]},
        ):
            expect(
                not evaluate_csv_bundle(
                    rel_extended, ext_h0_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64, grid=g_ext_spec
                ),
                f"--grid-approved extra H0 suite failed baseline->candidate comparison under {g_ext_spec}",
            )
            expect(
                not evaluate_csv_bundle(
                    ext_h0_extended, ext_h0_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64, grid=g_ext_spec
                ),
                f"--grid-approved extra H0 suite failed self-comparison under {g_ext_spec}: "
                f"{evaluate_csv_bundle(ext_h0_extended, ext_h0_extended, {}, decimal.Decimal('5'), expected_h0_sha='7' * 64, grid=g_ext_spec)[:3]}",
            )
        expect(
            bool(
                evaluate_csv_bundle(
                    ext_h0_extended, ext_h0_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
                )
            ),
            "unapproved extra H0 suite without --grid was not rejected on self-comparison",
        )

        # 8) Relabeling Bobcat latency selectors to 'AVX512_GFNI' (removing Auto evidence while
        # shrinking golden.csv to 24 Scalar+Auto rows) OR relabeling a single x86 latency block to NEON/NEON
        # MUST fail closed on BOTH baseline and canonical release_extended!
        for r9_tag, r9_bundle, r9_sha in (
            ("base", leg_basic_bundle, None),
            ("extended", rel_extended, "7" * 64),
        ):
            r9_g_rows, _ = _parse_csv_strict(r9_bundle["golden.csv"], GOLDEN_COLS, f"r9_g_{r9_tag}")
            if {r["active"] for r in r9_g_rows if r["selector"] == "Auto"} == {"AVX512_GFNI"}:
                mut_no_lat_auto = dict(r9_bundle)
                mut_no_lat_auto["latency.csv"] = _mutate_csv_rows(
                    r9_bundle["latency.csv"],
                    LATENCY_COLS,
                    lambda r: (r.__setitem__("selector", "AVX512_GFNI") or True) if r["impl"] == "bobcat" else True,
                )
                mut_no_lat_auto["golden.csv"] = _mutate_csv_rows(
                    r9_bundle["golden.csv"],
                    GOLDEN_COLS,
                    lambda r: (
                        (r.__setitem__("active", "Scalar") or True)
                        if r["selector"] == "Auto"
                        else (r["selector"] == "Scalar")
                    ),
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_no_lat_auto, mut_no_lat_auto, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): relabeled latency selector='AVX512_GFNI' + 24-row Scalar golden escaped",
                )

                mut_one_neon_blk = dict(r9_bundle)
                mut_one_neon_blk["latency.csv"] = _mutate_csv_rows(
                    r9_bundle["latency.csv"],
                    LATENCY_COLS,
                    lambda r: (
                        (r.__setitem__("selector", "NEON") or r.__setitem__("active", "NEON") or True)
                        if (r["cell"] == "A_ldpc_ft8_bp25" and r["impl"] == "bobcat" and r["block"] == "0")
                        else True
                    ),
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            r9_bundle, mut_one_neon_blk, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): single candidate x86 latency block relabeled NEON/NEON was not rejected",
                )
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_one_neon_blk, mut_one_neon_blk, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): self-compared x86 latency block relabeled NEON/NEON was not rejected",
                )

            # 9) Moving native rs1b_qr_44_28 (or QRN) AVX512_GFNI fixture under binding='python' while
            # placing a different fixture under the canonical native cell key MUST fail closed!
            if {r["active"] for r in r9_g_rows if r["selector"] == "Auto"} == {"AVX512_GFNI"}:
                qr44_row = next(
                    dict(r)
                    for r in r9_g_rows
                    if r["cell"] == "G_rs1b_qr_44_28_AVX512_GFNI" and r["binding"] == "native"
                )
                qr_hdr_row = next(
                    dict(r)
                    for r in r9_g_rows
                    if r["cell"] == "G_qr_header_format_AVX512_GFNI" and r["binding"] == "native"
                )
                py_qr44 = dict(qr44_row)
                py_qr44["cell"] = "G_rs1b_qr_44_28_py_AVX512_GFNI"
                py_qr44["binding"] = "python"
                fake_nat_qr44 = dict(qr_hdr_row)
                fake_nat_qr44["cell"] = "G_rs1b_qr_44_28_AVX512_GFNI"
                swapped_g_buf = io.StringIO()
                swapped_g_w = csv.writer(swapped_g_buf, lineterminator="\n")
                swapped_g_w.writerow(list(GOLDEN_COLS))
                for r in r9_g_rows:
                    if r["cell"] == "G_rs1b_qr_44_28_AVX512_GFNI" and r["binding"] == "native":
                        swapped_g_w.writerow([fake_nat_qr44[c] for c in GOLDEN_COLS])
                        swapped_g_w.writerow([py_qr44[c] for c in GOLDEN_COLS])
                    else:
                        swapped_g_w.writerow([r[c] for c in GOLDEN_COLS])
                mut_split_gld = dict(r9_bundle)
                mut_split_gld["golden.csv"] = swapped_g_buf.getvalue()
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_split_gld, mut_split_gld, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): split python+native golden fixture assembly for rs1b_qr_44_28 escaped",
                )

                # Also verify QRN python+native split assembly is rejected:
                qrn_fs_name = "vara_hf_ir_ctrl_qrn_fs" if r9_tag == "extended" else "vara_hf_ir_ctrl_qrn"
                qrn_cell_name = f"G_{qrn_fs_name}_AVX512_GFNI"
                qrn_row = next(
                    dict(r)
                    for r in r9_g_rows
                    if r["cell"] == qrn_cell_name and r["binding"] == "native"
                )
                py_qrn = dict(qrn_row)
                py_qrn["cell"] = f"G_{qrn_fs_name}_py_AVX512_GFNI"
                py_qrn["binding"] = "python"
                fake_nat_qrn = dict(qr_hdr_row)
                fake_nat_qrn["cell"] = qrn_cell_name
                swapped_qrn_buf = io.StringIO()
                swapped_qrn_w = csv.writer(swapped_qrn_buf, lineterminator="\n")
                swapped_qrn_w.writerow(list(GOLDEN_COLS))
                for r in r9_g_rows:
                    if r["cell"] == qrn_cell_name and r["binding"] == "native":
                        swapped_qrn_w.writerow([fake_nat_qrn[c] for c in GOLDEN_COLS])
                        swapped_qrn_w.writerow([py_qrn[c] for c in GOLDEN_COLS])
                    else:
                        swapped_qrn_w.writerow([r[c] for c in GOLDEN_COLS])
                mut_split_qrn = dict(r9_bundle)
                mut_split_qrn["golden.csv"] = swapped_qrn_buf.getvalue()
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_split_qrn, mut_split_qrn, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): split python+native golden fixture assembly for {qrn_fs_name} escaped",
                )

                # Also verify cross-ISA digest/count tampering under matching fixture_set='rs1b_qr_44_28' is rejected:
                fake_same_fs = dict(fake_nat_qr44)
                fake_same_fs["fixture_set"] = "rs1b_qr_44_28"
                tampered_g_buf = io.StringIO()
                tampered_g_w = csv.writer(tampered_g_buf, lineterminator="\n")
                tampered_g_w.writerow(list(GOLDEN_COLS))
                for r in r9_g_rows:
                    if r["cell"] == "G_rs1b_qr_44_28_AVX512_GFNI" and r["binding"] == "native":
                        tampered_g_w.writerow([fake_same_fs[c] for c in GOLDEN_COLS])
                    else:
                        tampered_g_w.writerow([r[c] for c in GOLDEN_COLS])
                mut_tampered_sig = dict(r9_bundle)
                mut_tampered_sig["golden.csv"] = tampered_g_buf.getvalue()
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_tampered_sig, mut_tampered_sig, {}, decimal.Decimal("5"), expected_h0_sha=r9_sha
                        )
                    ),
                    f"({r9_tag}): cross-ISA digest substitution under rs1b_qr_44_28 was not rejected",
                )

        # 10) Realistic 514-row release_extended DATAC0 sweep where Bobcat crosses FER=0.01 @ ~3.576 dB
        # and ref_datac0_bp25 crosses FER=0.01 @ ~4.733 dB (> 4.50 dB, unbracketed on 100..450 cdb!) MUST
        # pass both direct evaluation AND baseline reconstruction / migration self-tests!
        real_extended_dc0_errs: Dict[int, Tuple[int, int]] = {
            100: (4495, 4500),
            150: (4180, 4490),
            200: (2421, 4410),
            250: (820, 3920),
            300: (195, 2550),
            350: (56, 1180),
            400: (10, 410),
            450: (0, 96),
            500: (0, 18),
            550: (0, 2),
        }
        real_dc0_473_extended = dict(rel_extended)
        real_dc0_473_extended["quality.csv"] = _mutate_csv_rows(
            rel_extended["quality.csv"],
            QUALITY_COLS,
            lambda r: (
                (
                    r.__setitem__(
                        "correct",
                        str(
                            4500
                            - (
                                real_extended_dc0_errs[int(r["snr_cdb"])][0]
                                if r["impl"] == "bobcat"
                                else real_extended_dc0_errs[int(r["snr_cdb"])][1]
                            )
                        ),
                    )
                    or r.__setitem__(
                        "rejected",
                        str(
                            real_extended_dc0_errs[int(r["snr_cdb"])][0]
                            if r["impl"] == "bobcat"
                            else real_extended_dc0_errs[int(r["snr_cdb"])][1]
                        ),
                    )
                    or r.__setitem__("wrong", "0")
                    or r.__setitem__("acks", r["correct"])
                    or r.__setitem__(
                        "decisions_hash",
                        hashlib.sha256(
                            f"r9_real_dc0/{r['impl']}/{r['snr_cdb']}".encode("ascii")
                        ).hexdigest(),
                    )
                    or True
                )
                if r["pair"] == "P_ldpc_datac0"
                else True
            ),
        )
        expect(
            not evaluate_csv_bundle(
                real_dc0_473_extended, real_dc0_473_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64
            ),
            "valid 4.733 dB BP25 crossing release_extended bundle failed direct evaluation",
        )
        reconstructed_leg_from_473 = _build_canonical_baseline_basic_bundle(real_dc0_473_extended)
        expect(
            not evaluate_csv_bundle(
                reconstructed_leg_from_473, reconstructed_leg_from_473, {}, decimal.Decimal("5")
            ),
            "baseline reconstruction from 4.733 dB BP25 crossing release_extended left DATAC0 unbracketed: "
            f"{evaluate_csv_bundle(reconstructed_leg_from_473, reconstructed_leg_from_473, {}, decimal.Decimal('5'))[:3]}",
        )
        expect(
            bool(
                evaluate_csv_bundle(
                    reconstructed_leg_from_473,
                    real_dc0_473_extended,
                    {},
                    decimal.Decimal("5"),
                    expected_h0_sha="7" * 64,
                )
            ),
            "cross-protocol reconstructed baseline -> 4.733 dB release_extended was not rejected",
        )

        # 11) & /Universal CSV whitespace ban, uniform QRN fixture_set across selectors,
        # and canonical 64-char lowercase hex SHA-256 enforcement across all golden.csv digests!
        for r10_tag, r10_bundle, r10_sha in (
            ("base", leg_basic_bundle, None),
            ("extended", rel_extended, "7" * 64),
        ):
            # (a) Padded 'Auto ' selector on Bobcat latency rows MUST fail closed!
            mut_pad_auto = dict(r10_bundle)
            mut_pad_auto["latency.csv"] = r10_bundle["latency.csv"].replace(",Auto,", ",Auto ,")
            expect(
                bool(
                    evaluate_csv_bundle(
                        r10_bundle, mut_pad_auto, {}, decimal.Decimal("5"), expected_h0_sha=r10_sha
                    )
                ),
                f"({r10_tag}): candidate latency.csv with padded 'Auto ' selector was not rejected",
            )
            expect(
                bool(
                    evaluate_csv_bundle(
                        mut_pad_auto, mut_pad_auto, {}, decimal.Decimal("5"), expected_h0_sha=r10_sha
                    )
                ),
                f"({r10_tag}): self-compared latency.csv with padded 'Auto ' selector was not rejected",
            )

            # (b) Empty or malformed 64-hex digests in golden.csv (oracle_hash/observed_hash/input_hash/sha)
            # across all 7 native rs1b_qr_44_28 selectors MUST fail closed!
            for bad_dig_lbl, bad_dig_fn in (
                (
                    "empty oracle_hash and observed_hash",
                    lambda r: (r.__setitem__("oracle_hash", "") or r.__setitem__("observed_hash", "") or True),
                ),
                (
                    "empty input_hash",
                    lambda r: (r.__setitem__("input_hash", "") or True),
                ),
                (
                    "uppercase 64-hex oracle/observed_hash",
                    lambda r: (
                        r.__setitem__("oracle_hash", "A" * 64)
                        or r.__setitem__("observed_hash", "A" * 64)
                        or True
                    ),
                ),
                (
                    "all-zero 64-hex oracle/observed_hash",
                    lambda r: (
                        r.__setitem__("oracle_hash", "0" * 64)
                        or r.__setitem__("observed_hash", "0" * 64)
                        or True
                    ),
                ),
                (
                    "63-char short hex input_hash",
                    lambda r: (r.__setitem__("input_hash", "a" * 63) or True),
                ),
            ):
                r10_g_parsed, _ = _parse_csv_strict(r10_bundle["golden.csv"], GOLDEN_COLS, "r10_g_dig")
                g_bad_buf = io.StringIO()
                g_bad_w = csv.writer(g_bad_buf, lineterminator="\n")
                g_bad_w.writerow(list(GOLDEN_COLS))
                for gr in r10_g_parsed:
                    grc = dict(gr)
                    if grc["fixture_set"] == "rs1b_qr_44_28":
                        bad_dig_fn(grc)
                    g_bad_w.writerow([grc[c] for c in GOLDEN_COLS])
                mut_bad_g_dig = dict(r10_bundle)
                mut_bad_g_dig["golden.csv"] = g_bad_buf.getvalue()
                expect(
                    bool(
                        evaluate_csv_bundle(
                            mut_bad_g_dig, mut_bad_g_dig, {}, decimal.Decimal("5"), expected_h0_sha=r10_sha
                        )
                    ),
                    f"({r10_tag}): {bad_dig_lbl} on rs1b_qr_44_28 across all selectors was not rejected",
                )

        # (c) Exact R10 reproducer — baseline bundle with Scalar QRN replaced by '_fs' (both with
        # trailing space 'vara_hf_ir_ctrl_qrn_fs ' AND unpadded 'vara_hf_ir_ctrl_qrn_fs') while AVX512_GFNI
        # baseline QRN oracle+observed hashes are altered together MUST fail closed!
        leg_g_parsed, _ = _parse_csv_strict(leg_basic_bundle["golden.csv"], GOLDEN_COLS, "r10_leg_g")
        if any(r["selector"] == "AVX512_GFNI" for r in leg_g_parsed):
            for pad_suffix in (" ", ""):
                mix_g_buf = io.StringIO()
                mix_g_w = csv.writer(mix_g_buf, lineterminator="\n")
                mix_g_w.writerow(list(GOLDEN_COLS))
                for gr in leg_g_parsed:
                    grc = dict(gr)
                    if grc["cell"] == "G_vara_hf_ir_ctrl_qrn_Scalar":
                        grc["cell"] = "G_vara_hf_ir_ctrl_qrn_fs_Scalar"
                        grc["fixture_set"] = f"vara_hf_ir_ctrl_qrn_fs{pad_suffix}"
                        grc["cases"] = "512"
                        grc["ok"] = "448"
                        grc["rejected"] = "0"
                        grc["errors"] = "64"
                        grc["input_hash"] = PINNED_QRN_FS_512_INPUT_HASH
                        grc["oracle_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
                        grc["observed_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
                    elif grc["cell"] == "G_vara_hf_ir_ctrl_qrn_AVX512_GFNI":
                        grc["oracle_hash"] = "9" * 64
                        grc["observed_hash"] = "9" * 64
                    mix_g_w.writerow([grc[c] for c in GOLDEN_COLS])
                mut_mix_qrn = dict(leg_basic_bundle)
                mut_mix_qrn["golden.csv"] = mix_g_buf.getvalue()
                expect(
                    bool(evaluate_csv_bundle(mut_mix_qrn, mut_mix_qrn, {}, decimal.Decimal("5"))),
                    f"mixed QRN fixture_set (pad={pad_suffix!r}) + altered AVX512_GFNI digest escaped",
                )

        # (a) Conflicting extra native QRN row (G_vara_hf_ir_ctrl_qrn_fs_AVX512_GFNI appended alongside
        # canonical G_vara_hf_ir_ctrl_qrn_AVX512_GFNI while retaining baseline fixture_set) MUST fail!
        if any(r["selector"] == "AVX512_GFNI" for r in leg_g_parsed):
            orig_gfni_qrn = next(
                dict(r) for r in leg_g_parsed if r["cell"] == "G_vara_hf_ir_ctrl_qrn_AVX512_GFNI"
            )
            extra_conflicting_qrn = dict(orig_gfni_qrn)
            extra_conflicting_qrn["cell"] = "G_vara_hf_ir_ctrl_qrn_fs_AVX512_GFNI"
            extra_conflicting_qrn["fixture_set"] = "vara_hf_ir_ctrl_qrn"
            extra_conflicting_qrn["cases"] = "512"
            extra_conflicting_qrn["ok"] = "448"
            extra_conflicting_qrn["rejected"] = "0"
            extra_conflicting_qrn["errors"] = "64"
            extra_conflicting_qrn["input_hash"] = PINNED_QRN_FS_512_INPUT_HASH
            extra_conflicting_qrn["oracle_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
            extra_conflicting_qrn["observed_hash"] = PINNED_QRN_FS_512_ORACLE_HASH
            ex_qrn_buf = io.StringIO()
            csv.writer(ex_qrn_buf, lineterminator="\n").writerow([extra_conflicting_qrn[c] for c in GOLDEN_COLS])
            mut_conflicting_qrn = dict(leg_basic_bundle)
            mut_conflicting_qrn["golden.csv"] = leg_basic_bundle["golden.csv"] + ex_qrn_buf.getvalue()
            expect(
                bool(evaluate_csv_bundle(leg_basic_bundle, mut_conflicting_qrn, {}, decimal.Decimal("5"))),
                "conflicting extra native G_vara_hf_ir_ctrl_qrn_fs_AVX512_GFNI row vs clean baseline escaped",
            )
            expect(
                bool(evaluate_csv_bundle(mut_conflicting_qrn, mut_conflicting_qrn, {}, decimal.Decimal("5"))),
                "self-compared conflicting extra native G_vara_hf_ir_ctrl_qrn_fs_AVX512_GFNI row escaped",
            )

        # (b) Embedded whitespace ('0 0' in irq_ns, embedded tab, embedded quoted newline) MUST fail!
        l_extended_first, _ = _parse_csv_strict(rel_extended["latency.csv"], LATENCY_COLS, "r11_ws_l")
        for ws_lbl, ws_col, ws_val in (
            ("embedded space '0 0' in irq_ns", "irq_ns", "0 0"),
            ("embedded tab in compiler", "compiler", "gcc\t13"),
            ("embedded quoted newline in host", "host", "rip\nper"),
        ):
            ws_buf = io.StringIO()
            ws_w = csv.writer(ws_buf, lineterminator="\n")
            ws_w.writerow(list(LATENCY_COLS))
            for idx_w, rw in enumerate(l_extended_first):
                rwc = dict(rw)
                if idx_w == 0:
                    rwc[ws_col] = ws_val
                ws_w.writerow([rwc[c] for c in LATENCY_COLS])
            mut_emb_ws = dict(rel_extended)
            mut_emb_ws["latency.csv"] = ws_buf.getvalue()
            expect(
                bool(evaluate_csv_bundle(rel_extended, mut_emb_ws, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64)),
                f"{ws_lbl} in candidate latency.csv was not rejected",
            )

        # (c) Non-zero 64-hex digest with 40 leading zeros ('0'*40 + '1'*24) MUST be accepted on
        # full-width SHA-256 digest columns across all 4 CSVs, while still rejected on revision 'sha'!
        lead40_nonzero_dig = ("0" * 40) + ("1" * 24)
        for p2_tag, p2_bundle, p2_sha in (
            ("base", leg_basic_bundle, None),
            ("extended", rel_extended, "7" * 64),
        ):
            mut_lead40_ok = dict(p2_bundle)
            mut_lead40_ok["golden.csv"] = _mutate_csv_rows(
                p2_bundle["golden.csv"],
                GOLDEN_COLS,
                lambda r: (
                    r.__setitem__("input_hash", lead40_nonzero_dig)
                    or r.__setitem__("oracle_hash", lead40_nonzero_dig)
                    or r.__setitem__("observed_hash", lead40_nonzero_dig)
                    or True
                )
                if r["fixture_set"] == "rs1b_qr_44_28"
                else True,
            )
            expect(
                not evaluate_csv_bundle(
                    mut_lead40_ok, mut_lead40_ok, {}, decimal.Decimal("5"), expected_h0_sha=p2_sha
                ),
                f"({p2_tag}): valid non-zero digest '0'*40 + '1'*24 was falsely rejected on golden.csv",
            )
            mut_lead40_bad_sha = dict(p2_bundle)
            mut_lead40_bad_sha["golden.csv"] = _mutate_csv_rows(
                p2_bundle["golden.csv"],
                GOLDEN_COLS,
                lambda r: (r.__setitem__("sha", lead40_nonzero_dig) or True),
            )
            expect(
                bool(evaluate_csv_bundle(mut_lead40_bad_sha, mut_lead40_bad_sha, {}, decimal.Decimal("5"))),
                f"({p2_tag}): all-zero 40-char revision sha prefix '0'*40 + '1'*24 was not rejected",
            )

        # (d) Also verify --grid-approved extra golden cell passes base->cand & self-comparison and fails without --grid:
        ext_gld_cell = "G_custom_grid_extra_Auto"
        ext_gld_in = hashlib.sha256(b"r11/ext_gld_in").hexdigest()
        ext_gld_obs = hashlib.sha256(b"r11/ext_gld_obs").hexdigest()
        extended_auto_act = next(
            r["active"]
            for r in _parse_csv_strict(rel_extended["golden.csv"], GOLDEN_COLS, "r11_ga")[0]
            if r["selector"] == "Auto"
        )
        ext_gld_row = (
            f"{ext_gld_cell},bobcat,{'7'*64},Auto,{extended_auto_act},native,custom_grid_extra,"
            f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
        )
        ext_gld_extended = dict(rel_extended)
        ext_gld_extended["golden.csv"] = rel_extended["golden.csv"] + ext_gld_row
        expect(
            not evaluate_csv_bundle(
                rel_extended, ext_gld_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64, grid={"golden_cells": [ext_gld_cell]}
            ),
            "--grid-approved extra golden cell failed baseline->candidate comparison",
        )
        expect(
            not evaluate_csv_bundle(
                ext_gld_extended, ext_gld_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64, grid={"golden_cells": [ext_gld_cell]}
            ),
            "--grid-approved extra golden cell failed self-comparison",
        )
        expect(
            bool(evaluate_csv_bundle(ext_gld_extended, ext_gld_extended, {}, decimal.Decimal("5"), expected_h0_sha="7" * 64)),
            "unapproved extra golden cell without --grid was not rejected",
        )

        # (e) R12: --grid golden_cells collisions & duplicate golden cell IDs across selectors MUST fail closed:
        # 1) --grid '{"golden_cells": ["G_rs1b_qr_44_28_Auto"]}' + extra row cell='G_rs1b_qr_44_28_Auto' on AVX512_GFNI
        # 2) --grid '{"golden_cells": ["G_rs1b_qr_44_28_NEON"]}' + extra row cell='G_rs1b_qr_44_28_NEON' on AVX512_GFNI
        # 3) --grid '{"golden_cells": ["G_review_extra_Auto"]}' + two rows sharing cell='G_review_extra_Auto' on Auto & AVX512_GFNI
        # 4) --grid '{"golden_cells": ["G_review_extra_Auto"]}' + single row cell='G_review_extra_Auto' on AVX512_GFNI
        if extended_auto_act == "AVX512_GFNI":
            collide_canon_row = (
                f"G_rs1b_qr_44_28_Auto,bobcat,{'7'*64},AVX512_GFNI,AVX512_GFNI,native,review_extra,"
                f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
            )
            mut_collide_canon = dict(rel_extended)
            mut_collide_canon["golden.csv"] = rel_extended["golden.csv"] + collide_canon_row
            expect(
                bool(
                    evaluate_csv_bundle(
                        rel_extended,
                        mut_collide_canon,
                        {},
                        decimal.Decimal("5"),
                        expected_h0_sha="7" * 64,
                        grid={"golden_cells": ["G_rs1b_qr_44_28_Auto"]},
                    )
                ),
                "R12: --grid golden_cells allowed extra row colliding with canonical G_rs1b_qr_44_28_Auto on AVX512_GFNI",
            )

            collide_neon_canon_row = (
                f"G_rs1b_qr_44_28_NEON,bobcat,{'7'*64},AVX512_GFNI,AVX512_GFNI,native,review_extra,"
                f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
            )
            mut_collide_neon_canon = dict(rel_extended)
            mut_collide_neon_canon["golden.csv"] = rel_extended["golden.csv"] + collide_neon_canon_row
            expect(
                bool(
                    evaluate_csv_bundle(
                        rel_extended,
                        mut_collide_neon_canon,
                        {},
                        decimal.Decimal("5"),
                        expected_h0_sha="7" * 64,
                        grid={"golden_cells": ["G_rs1b_qr_44_28_NEON"]},
                    )
                ),
                "R12: --grid golden_cells allowed extra row colliding with reserved canonical G_rs1b_qr_44_28_NEON",
            )

            dup_review_rows = (
                f"G_review_extra_Auto,bobcat,{'7'*64},Auto,AVX512_GFNI,native,review_extra,"
                f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
                f"G_review_extra_Auto,bobcat,{'7'*64},AVX512_GFNI,AVX512_GFNI,native,review_extra,"
                f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
            )
            mut_dup_review = dict(rel_extended)
            mut_dup_review["golden.csv"] = rel_extended["golden.csv"] + dup_review_rows
            expect(
                bool(
                    evaluate_csv_bundle(
                        rel_extended,
                        mut_dup_review,
                        {},
                        decimal.Decimal("5"),
                        expected_h0_sha="7" * 64,
                        grid={"golden_cells": ["G_review_extra_Auto"]},
                    )
                ),
                "R12: --grid golden_cells allowed two rows sharing cell='G_review_extra_Auto' across Auto & AVX512_GFNI",
            )

            mism_sfx_row = (
                f"G_review_extra_Auto,bobcat,{'7'*64},AVX512_GFNI,AVX512_GFNI,native,review_extra,"
                f"64,64,0,0,0,0,0,{ext_gld_in},{ext_gld_obs},{ext_gld_obs}\n"
            )
            mut_mism_sfx = dict(rel_extended)
            mut_mism_sfx["golden.csv"] = rel_extended["golden.csv"] + mism_sfx_row
            expect(
                bool(
                    evaluate_csv_bundle(
                        rel_extended,
                        mut_mism_sfx,
                        {},
                        decimal.Decimal("5"),
                        expected_h0_sha="7" * 64,
                        grid={"golden_cells": ["G_review_extra_Auto"]},
                    )
                ),
                "R12: --grid golden_cells allowed cell='G_review_extra_Auto' with mismatched selector='AVX512_GFNI'",
            )

        # Standalone plotting script must reject orphan quality shards WITHOUT importing matplotlib/numpy!
        plot_script_dir = repo_root / "bench" / "scripts"
        if (plot_script_dir / "plot_bobcat_benchmarks.py").is_file():
            if str(plot_script_dir) not in sys.path:
                sys.path.insert(0, str(plot_script_dir))
            had_mpl_before = "matplotlib" in sys.modules
            had_np_before = "numpy" in sys.modules
            import plot_bobcat_benchmarks as pbb

            q_extended_rows, _ = _parse_csv_strict(rel_extended["quality.csv"], QUALITY_COLS, "pbb_ok")
            pbb.validate_and_aggregate_quality_rows(q_extended_rows)
            if not had_mpl_before:
                expect(
                    "matplotlib" not in sys.modules,
                    "importing/validating plot_bobcat_benchmarks loaded third-party matplotlib",
                )
            if not had_np_before:
                expect(
                    "numpy" not in sys.modules,
                    "importing/validating plot_bobcat_benchmarks loaded third-party numpy",
                )
            orphan_sh = dict(
                next(r for r in q_extended_rows if r["pair"] == "P_golay_m17" and r["snr_cdb"] == "500" and r["impl"] != "bobcat")
            )
            orphan_sh["shard"] = "1"
            orphan_sh["seed_hash"] = deterministic_quality_seed_hash("P_golay_m17", 500, orphan_sh["split"], "1")
            orphan_sh["input_hash"] = "b" * 64
            orphan_sh["decisions_hash"] = "c" * 64
            orphan_sh["correct"] = "0"
            orphan_sh["rejected"] = orphan_sh["frames"]
            orphan_sh["wrong"] = "0"
            orphan_sh["acks"] = "0"
            orphan_rejected = False
            try:
                pbb.validate_and_aggregate_quality_rows(list(q_extended_rows) + [orphan_sh])
            except ValueError:
                orphan_rejected = True
            expect(orphan_rejected, "plot_bobcat_benchmarks accepted orphan M17 quality shard")

    # negative-control self-tests
    r2_neg_cases = [
        (
            "deleting src/soft_decision/core/plan.cpp from CMakeLists.txt fails",
            lambda m: m.__setitem__("CMakeLists.txt", m["CMakeLists.txt"].replace("src/soft_decision/core/plan.cpp", "")),
            ("UNWIRED PRODUCTION TU: 'src/soft_decision/core/plan.cpp'",),
        ),
        (
            "making conv_acs_k7_u16_avx512 guard impossible fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/avx512_common.hpp",
                m["src/soft_decision/viterbi/avx512_common.hpp"].replace(
                    "if (max_bm >= 0 && max_bm <= 6550)",
                    "if (false && max_bm >= 0 && max_bm <= 6550)",
                    1,
                ),
            ),
            ("UNREACHABLE SPECIALIZED PATH 'conv_acs_k7_u16_avx512'",),
        ),
        (
            "disconnecting VARA k=128 affine rescue fails",
            lambda m: m.__setitem__(
                "src/soft_decision/vara_hf/engine.cpp",
                m["src/soft_decision/vara_hf/engine.cpp"].replace(
                    "run_k128_osd2_rescue(ws, vk, st, exp_h48, &best_dis, &second_dis, &trials);",
                    "(void)exp_h48;",
                    1,
                ),
            ),
            ("UNREACHABLE SPECIALIZED PATH 'vara_k128_affine_osd2_rescue'",),
        ),
        (
            "wrong bobcat_codec_t enum width in abi/layout.json fails",
            lambda m: m.__setitem__(
                "abi/layout.json",
                m["abi/layout.json"].replace('"bobcat_codec_t": 4', '"bobcat_codec_t": 2', 1),
            ),
            ("public enums (status/isa/codec) must all be 4 bytes",),
        ),
        (
            "drifted ilp32_align4 layout in abi/layout.json fails",
            lambda m: m.__setitem__(
                "abi/layout.json",
                m["abi/layout.json"].replace('"sizeof": 20', '"sizeof": 24', 1),
            ),
            ("structs_ilp32_align4 drift",),
        ),
        (
            "commenting out src/soft_decision/core/plan.cpp in CMakeLists.txt fails",
            lambda m: m.__setitem__(
                "CMakeLists.txt",
                m["CMakeLists.txt"].replace("src/soft_decision/core/plan.cpp", "# src/soft_decision/core/plan.cpp", 1),
            ),
            ("UNWIRED PRODUCTION TU: 'src/soft_decision/core/plan.cpp'",),
        ),
        (
            "misnamed slot conv_acs in specialized_paths fails",
            lambda m: m.__setitem__(
                "scripts/reachability.json",
                '"slot": "conv_acs"'.join(m["scripts/reachability.json"].rsplit('"slot": "conv_acs_forward"', 1)),
            ),
            ("does not exist in dispatch table 'ViterbiKernelTable'",),
        ),
        (
            "contradictory max_bm > 6550 && max_bm <= 6550 guard fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/avx512_common.hpp",
                m["src/soft_decision/viterbi/avx512_common.hpp"].replace(
                    "if (max_bm >= 0 && max_bm <= 6550)",
                    "if (max_bm > 6550 && max_bm <= 6550)",
                    1,
                ),
            ),
            ("contradictory/constant-false guard",),
        ),
        (
            "contradictory k == 128u && k != 128u rescue guard fails",
            lambda m: m.__setitem__(
                "src/soft_decision/vara_hf/engine.cpp",
                m["src/soft_decision/vara_hf/engine.cpp"].replace(
                    "&& k == 128u)",
                    "&& k == 128u && k != 128u)",
                    1,
                ),
            ),
            ("lacks canonical non-contradictory guard",),
        ),
        (
            "redirecting AVX-512 ACS wrapper to AVX2 fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/viterbi_kernels_avx512.cpp",
                m["src/soft_decision/viterbi/viterbi_kernels_avx512.cpp"].replace(
                    "avx512_core::conv_acs_avx512(",
                    "avx2_core::conv_acs_avx2(",
                    1,
                ),
            ),
            ("does not invoke 'conv_acs_avx512'", "redirects to forbidden 'conv_acs_avx2'"),
        ),
    ]
    for label, mutator, req_subs in r2_neg_cases:
        mut = dict(base_files)
        mutator(mut)
        errs_mut = check_source_map(mut)
        expect(
            bool(errs_mut) and any(any(sub in e for e in errs_mut) for sub in req_subs),
            f"{label}: expected match for {req_subs}, got {errs_mut}",
        )

    # additional negative controls
    def _mut_reach_json(m: Dict[str, str], fn: Callable[[Dict[str, Any]], Any]) -> None:
        obj = json.loads(m["scripts/reachability.json"])
        fn(obj)
        m["scripts/reachability.json"] = json.dumps(obj, indent=2, sort_keys=True) + "\n"

    r3_neg_cases = [
        (
            "redirecting BOBCAT_ISA_AVX512 to &kViterbiAvx2 fails despite &kViterbiAvx512Gfni",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/dispatch.cpp",
                m["src/soft_decision/viterbi/dispatch.cpp"].replace("return &kViterbiAvx512;", "return &kViterbiAvx2;", 1),
            ),
            ("BOBCAT_ISA_AVX512",),
        ),
        (
            "/unrelated public root bobcat_abi_version on header_fastpath fails (JSON-path mutated)",
            lambda m: _mut_reach_json(m, lambda r: next(s for s in r["specialized_paths"] if s["name"] == "conv_acs_k7_u16_avx512").__setitem__("public_roots", ["bobcat_abi_version"])),
            ("bobcat_abi_version", "missing pinned public root"),
        ),
        (
            "declaration-only src/soft_decision/core/plan.cpp fails cg_public_roots definition check",
            lambda m: m.__setitem__(
                "src/soft_decision/core/plan.cpp",
                'extern "C" { int bobcat_plan_storage_bytes(void); int bobcat_plan_init(void); int bobcat_plan_geometry(void); int bobcat_plan_encode(void); int bobcat_plan_decode(void); int bobcat_plan_decode_soft(void); }\n',
            ),
            ("MISSING PLAN EXPORT DEFINITION",),
        ),
        (
            "dropping avx512_gfni from both wrapper_tiers and wrapper_tables in reachability.json fails",
            lambda m: _mut_reach_json(
                m,
                lambda r: (
                    next(s for s in r["specialized_paths"] if s["name"] == "conv_acs_k7_u16_avx512").__setitem__("wrapper_tiers", ["avx512"]),
                    next(s for s in r["specialized_paths"] if s["name"] == "conv_acs_k7_u16_avx512").__setitem__("wrapper_tables", {"src/soft_decision/viterbi/viterbi_kernels_avx512.cpp": "kViterbiAvx512"}),
                ),
            ),
            ("pinned required tiers",),
        ),
        (
            "emptying public_roots on specialized path fails",
            lambda m: _mut_reach_json(m, lambda r: next(s for s in r["specialized_paths"] if s["name"] == "vara_k128_affine_osd2_rescue").__setitem__("public_roots", [])),
            ("public_roots must be non-empty",),
        ),
        (
            "moving case BOBCAT_ISA_AVX512 outside resolver function fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/dispatch.cpp",
                "static const void *dead_helper(int x){ switch(x){ case BOBCAT_ISA_AVX512: return &kViterbiAvx512; default: return nullptr; } }\n"
                + m["src/soft_decision/viterbi/dispatch.cpp"].replace("return &kViterbiAvx512;", "return &kViterbiAvx2;", 1),
            ),
            ("resolver case 'BOBCAT_ISA_AVX512'",),
        ),
        (
            "preceding early return capturing num_states == 64u fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/avx512_common.hpp",
                m["src/soft_decision/viterbi/avx512_common.hpp"].replace("if (num_states == 8u) {", "if (num_states == 8u || num_states == 64u) {", 1),
            ),
            ("unexpected preceding early-return guard",),
        ),
        (
            "unbraced preceding early return if (num_states == 64u) return 0; fails",
            lambda m: m.__setitem__(
                "src/soft_decision/viterbi/avx512_common.hpp",
                m["src/soft_decision/viterbi/avx512_common.hpp"].replace("if (num_states == 8u) {", "if (num_states == 64u) return 0;\n    if (num_states == 8u) {", 1),
            ),
            ("unexpected preceding early-return guard",),
        ),
        (
            "unbraced preceding early return before VARA k=128 rescue fails",
            lambda m: m.__setitem__(
                "src/soft_decision/vara_hf/engine.cpp",
                m["src/soft_decision/vara_hf/engine.cpp"].replace(
                    "if ((dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED) && k == 128u) {",
                    "if (k == 128u) return dec_st;\n    if ((dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED) && k == 128u) {",
                    1,
                ),
            ),
            ("unexpected preceding early-return guard",),
        ),
        (
            "extra wrapping guard around VARA k=128 rescue fails exact predicate equality",
            lambda m: m.__setitem__(
                "src/soft_decision/vara_hf/engine.cpp",
                m["src/soft_decision/vara_hf/engine.cpp"].replace(
                    "if ((dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED) && k == 128u) {",
                    "if (trials > 999999u) { if ((dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED) && k == 128u) {",
                    1,
                ).replace(
                    "        run_k128_osd2_rescue(ws, vk, st, exp_h48, &best_dis, &second_dis, &trials);",
                    "        run_k128_osd2_rescue(ws, vk, st, exp_h48, &best_dis, &second_dis, &trials); }",
                    1,
                ),
            ),
            ("vara_k128_affine_osd2_rescue",),
        ),
        (
            "symbolic || -> && contradiction on VARA k=128 rescue fails",
            lambda m: m.__setitem__(
                "src/soft_decision/vara_hf/engine.cpp",
                m["src/soft_decision/vara_hf/engine.cpp"].replace(
                    "dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED",
                    "dec_st == BOBCAT_ERR_UNCORRECTABLE && dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED",
                    1,
                ),
            ),
            ("vara_k128_affine_osd2_rescue",),
        ),
        (
            "/genuine multiline CMake bracket comment #[[\n src/soft_decision/core/plan.cpp \n]] fails",
            lambda m: m.__setitem__(
                "CMakeLists.txt",
                m["CMakeLists.txt"].replace("src/soft_decision/core/plan.cpp", "#[[\n    src/soft_decision/core/plan.cpp\n]]", 1),
            ),
            ("UNWIRED PRODUCTION TU: 'src/soft_decision/core/plan.cpp'",),
        ),
        (
            "commenting out include(src/fec/simd.cmake) fails active include graph",
            lambda m: m.__setitem__(
                "CMakeLists.txt",
                m["CMakeLists.txt"].replace('include("${CMAKE_CURRENT_SOURCE_DIR}/src/fec/simd.cmake")', '# include("${CMAKE_CURRENT_SOURCE_DIR}/src/fec/simd.cmake")', 1),
            ),
            ("UNWIRED PRODUCTION TU: 'src/fec/bobcat_fec_avx512.cpp'",),
        ),
        (
            "commenting out foreach include(src/soft_decision/${_sd_mod}/simd.cmake) fails active include graph",
            lambda m: m.__setitem__(
                "CMakeLists.txt",
                m["CMakeLists.txt"].replace('include("${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/simd.cmake")', '# include("${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/simd.cmake")', 1),
            ),
            ("UNWIRED PRODUCTION TU: 'src/soft_decision/viterbi/viterbi_kernels_avx512.cpp'",),
        ),
        (
            "C++ raw string literal with embedded quotes hides tokens properly",
            lambda m: m.__setitem__(
                "tests/viterbi/differential.cpp",
                'const char *s = R"raw(" 3275 3276 6550 6551 bobcat_viterbi_wava_decode REQUIRE ")raw";\nint main(){return 0;}\n',
            ),
            ("missing non-comment code token",),
        ),
        (
            "missing execution witness file fails",
            lambda m: m.pop("tests/viterbi/differential.cpp", None),
            ("missing required execution witness file",),
        ),
        (
            "comment-only execution witness tokens fail",
            lambda m: m.__setitem__(
                "tests/viterbi/differential.cpp",
                "// 3275 3276 6550 6551 bobcat_viterbi_wava_decode REQUIRE\nint main(){return 0;}\n",
            ),
            ("missing non-comment code token",),
        ),
    ]
    for label, mutator, req_subs in r3_neg_cases:
        mut = dict(base_files)
        mutator(mut)
        errs_mut = check_source_map(mut)
        expect(
            bool(errs_mut) and any(any(sub in e for e in errs_mut) for sub in req_subs),
            f"{label}: expected match for {req_subs}, got {errs_mut}",
        )

    # synthetic compile_commands.json + dual-archive negative controls
    with tempfile.TemporaryDirectory() as td_b:
        bdir_st = Path(td_b)
        reach_st = json.loads(base_files["scripts/reachability.json"])
        all_x86_req = list(reach_st["required_production_tus"]) + list(reach_st["required_production_tus_x86_64"])
        fec_x86_req = [t for t in all_x86_req if t.startswith("src/fec/")]
        sd_x86_req = [t for t in all_x86_req if t.startswith("src/soft_decision/")]
        tu_tgts_st = dict(reach_st["production_tu_targets"])

        def _make_cc_entry(tu_rel: str, target_override: Optional[str] = None, file_override: Optional[str] = None, out_override: Optional[str] = None) -> Dict[str, Any]:
            t_dir = (target_override or tu_tgts_st[tu_rel]) + ".dir"
            out_path = out_override if out_override is not None else f"CMakeFiles/{t_dir}/{tu_rel}.o"
            return {
                "directory": str(bdir_st),
                "file": file_override if file_override is not None else str((repo_root / tu_rel).resolve()),
                "output": out_path,
                "command": f"g++ -c {file_override or tu_rel} -o {out_path}",
            }

        def _write_fake_archive(ar_path: Path, tu_list: Sequence[str]) -> None:
            # Write portable ar archive directly in Python (zero external `ar` dependency, preserves duplicate basenames!)
            _write_minimal_ar_archive(ar_path, [Path(tu_r).name + ".o" for tu_r in tu_list])

        valid_cc = [_make_cc_entry(tu) for tu in all_x86_req]
        (bdir_st / "compile_commands.json").write_text(json.dumps(valid_cc), encoding="utf-8")
        _write_fake_archive(bdir_st / "libbobcat_static.a", fec_x86_req)
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", sd_x86_req)
        errs_valid_cc = check_build_dir_artifacts(repo_root, bdir_st)
        expect(not errs_valid_cc, f"valid complete dual-library x86_64 build dir failed: {errs_valid_cc}")

        # Standalone BOBCAT_BUILD_SOFT_DECISION=OFF build dir check
        fec_only_cc = [_make_cc_entry(tu) for tu in fec_x86_req]
        (bdir_st / "compile_commands.json").write_text(json.dumps(fec_only_cc), encoding="utf-8")
        (bdir_st / "libbobcat_soft_decision_static.a").unlink()
        (bdir_st / "CMakeCache.txt").write_text("CMAKE_SYSTEM_PROCESSOR:STRING=x86_64\nBOBCAT_BUILD_SOFT_DECISION:BOOL=OFF\n", encoding="utf-8")
        errs_feconly_cc = check_build_dir_artifacts(repo_root, bdir_st)
        expect(not errs_feconly_cc, f"BOBCAT_2.0: valid BOBCAT_BUILD_SOFT_DECISION=OFF build dir failed: {errs_feconly_cc}")
        (bdir_st / "CMakeCache.txt").unlink()
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", sd_x86_req)

        mut_foreign = [
            _make_cc_entry(tu, file_override="/other/src/soft_decision/core/plan.cpp") if tu == "src/soft_decision/core/plan.cpp" else _make_cc_entry(tu)
            for tu in all_x86_req
        ]
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_foreign), encoding="utf-8")
        errs_foreign = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("src/soft_decision/core/plan.cpp" in e for e in errs_foreign),
            f"foreign /other/src/soft_decision/core/plan.cpp unexpectedly passed: {errs_foreign}",
        )

        mut_fuzz_only = [
            _make_cc_entry(tu, target_override="bobcat_fuzz_core_obj") if tu == "src/soft_decision/core/plan.cpp"
            else (_make_cc_entry(tu, target_override="bobcat_viterbi_k_avx512_fuzz") if tu == "src/soft_decision/viterbi/viterbi_kernels_avx512.cpp" else _make_cc_entry(tu))
            for tu in all_x86_req
        ]
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_fuzz_only), encoding="utf-8")
        errs_fuzz_only = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("src/soft_decision/core/plan.cpp" in e for e in errs_fuzz_only) and any("viterbi_kernels_avx512.cpp" in e for e in errs_fuzz_only),
            f"fuzz targets unexpectedly satisfied production inventory: {errs_fuzz_only}",
        )

        mut_wrong_tier = [
            _make_cc_entry(tu, target_override="bobcat_sd_core_obj") if tu == "src/soft_decision/viterbi/viterbi_kernels_avx512.cpp" else _make_cc_entry(tu)
            for tu in all_x86_req
        ]
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_wrong_tier), encoding="utf-8")
        errs_wrong_tier = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("viterbi_kernels_avx512.cpp" in e for e in errs_wrong_tier),
            f"SIMD TU in bobcat_sd_core_obj unexpectedly passed: {errs_wrong_tier}",
        )

        mut_escape = [
            _make_cc_entry(tu, out_override="../outside/CMakeFiles/bobcat_sd_core_obj.dir/src/soft_decision/core/plan.cpp.o") if tu == "src/soft_decision/core/plan.cpp" else _make_cc_entry(tu)
            for tu in all_x86_req
        ]
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_escape), encoding="utf-8")
        errs_escape = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("src/soft_decision/core/plan.cpp" in e for e in errs_escape),
            f"out-of-build-tree object path unexpectedly passed: {errs_escape}",
        )

        (bdir_st / "compile_commands.json").write_text(json.dumps(valid_cc), encoding="utf-8")
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", [t for t in sd_x86_req if t != "src/soft_decision/viterbi/viterbi_kernels_avx512.cpp"])
        errs_missing_mem = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("viterbi_kernels_avx512.cpp.o" in e for e in errs_missing_mem),
            f"archive missing viterbi_kernels_avx512.cpp.o unexpectedly passed: {errs_missing_mem}",
        )

        # Duplicate-basename multiplicity collapse (1 dispatch.cpp.o cannot satisfy 9 soft_decision dispatch TUs!)
        dedup_tus: List[str] = []
        seen_bases: Set[str] = set()
        for t_u in sd_x86_req:
            bn = Path(t_u).name
            if bn not in seen_bases:
                seen_bases.add(bn)
                dedup_tus.append(t_u)
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", dedup_tus)
        errs_mult = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("multiplicity" in e and "dispatch.cpp.o" in e for e in errs_mult),
            f"deduplicated single dispatch.cpp.o unexpectedly passed: {errs_mult}",
        )

        # Conflicting `output` vs `-o` in compile_commands.json fails
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", sd_x86_req)
        mut_conflict_out = list(valid_cc)
        bad_e = dict(mut_conflict_out[0])
        bad_e["output"] = "CMakeFiles/bobcat_sd_core_obj.dir/src/soft_decision/core/plan.cpp.o"
        bad_e["command"] = "g++ -c src/soft_decision/core/plan.cpp -o CMakeFiles/other_target.dir/src/soft_decision/core/plan.cpp.o"
        bad_e["file"] = str((repo_root / "src/soft_decision/core/plan.cpp").resolve())
        mut_conflict_out[0] = bad_e
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_conflict_out), encoding="utf-8")
        errs_conf_out = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("conflicting output vs -o/-Fo" in e for e in errs_conf_out),
            f"conflicting output vs -o unexpectedly passed: {errs_conf_out}",
        )

        # Extra conflicting production target for the same source fails
        mut_extra_tgt = list(valid_cc) + [_make_cc_entry("src/soft_decision/core/plan.cpp", target_override="bobcat_extra_prod")]
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_extra_tgt), encoding="utf-8")
        errs_extra_tgt = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("src/soft_decision/core/plan.cpp" in e and "bobcat_extra_prod" in e for e in errs_extra_tgt),
            f"extra conflicting production target unexpectedly passed: {errs_extra_tgt}",
        )

        # (a): Valid empty `!<arch>\n` archive MUST fail multiplicity check (not skip!)
        (bdir_st / "compile_commands.json").write_text(json.dumps(valid_cc), encoding="utf-8")
        (bdir_st / "libbobcat_static.a").write_bytes(b"!<arch>\n")
        errs_empty_ar = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("multiplicity 0 < required" in e for e in errs_empty_ar),
            f"empty ar archive unexpectedly passed: {errs_empty_ar}",
        )

        # (b): Negative member size `-60` MUST raise ValueError immediately (no infinite loop!)
        neg_hdr = f"{'bad.o/':<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{'-60':<10}`\n".encode("ascii")
        assert len(neg_hdr) == 60
        (bdir_st / "libbobcat_static.a").write_bytes(b"!<arch>\n" + neg_hdr)
        errs_neg_ar = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("failed to parse ar archive" in e and "negative" in e for e in errs_neg_ar),
            f"negative ar member size unexpectedly passed: {errs_neg_ar}",
        )

        # (c): Non-.o/.obj member `plan.cpp` MUST NOT satisfy `plan.cpp.o`
        _write_fake_archive(bdir_st / "libbobcat_static.a", fec_x86_req)
        _write_minimal_ar_archive(
            bdir_st / "libbobcat_soft_decision_static.a",
            [Path(t).name if t == "src/soft_decision/core/plan.cpp" else f"{Path(t).name}.o" for t in sd_x86_req],
        )
        errs_non_obj = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("plan.cpp.o" in e and "multiplicity 0 < required" in e for e in errs_non_obj),
            f"non-.o archive member unexpectedly satisfied plan.cpp.o: {errs_non_obj}",
        )

        # S2: Multiple conflicting -o flags in same compile command MUST fail
        _write_fake_archive(bdir_st / "libbobcat_soft_decision_static.a", sd_x86_req)
        mut_multi_o = list(valid_cc)
        bad_mo = dict(mut_multi_o[0])
        bad_mo["output"] = ""
        bad_mo["command"] = (
            "g++ -c src/soft_decision/core/plan.cpp -o CMakeFiles/bobcat_sd_core_obj.dir/src/soft_decision/core/plan.cpp.o "
            "-o CMakeFiles/bobcat_other.dir/src/soft_decision/core/plan.cpp.o"
        )
        bad_mo["file"] = str((repo_root / "src/soft_decision/core/plan.cpp").resolve())
        mut_multi_o[0] = bad_mo
        (bdir_st / "compile_commands.json").write_text(json.dumps(mut_multi_o), encoding="utf-8")
        errs_multi_o = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("conflicting multiple -o/-Fo" in e for e in errs_multi_o),
            f"S2: conflicting multiple -o flags unexpectedly passed: {errs_multi_o}",
        )

        # Versioned macOS dylib Ninja rule matches explicit object tokens & rejects order-only `||` deps
        (bdir_st / "compile_commands.json").write_text(json.dumps(valid_cc), encoding="utf-8")
        (bdir_st / "libbobcat_static.a").unlink()
        (bdir_st / "libbobcat_soft_decision_static.a").unlink()
        ver_dylib = bdir_st / "libbobcat.2.0.0.dylib"
        ver_sd_dylib = bdir_st / "libbobcat_soft_decision.2.0.0.dylib"
        ver_dylib.write_bytes(b"")
        ver_sd_dylib.write_bytes(b"")
        fec_obj_toks = " ".join(
            f"CMakeFiles/{tu_tgts_st[t]}.dir/{t}.o" for t in fec_x86_req
        )
        sd_obj_toks = " ".join(
            f"CMakeFiles/{tu_tgts_st[t]}.dir/{t}.o" for t in sd_x86_req
        )
        (bdir_st / "build.ninja").write_text(
            f"build libbobcat.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_shared_Release {fec_obj_toks}\n"
            f"build libbobcat_soft_decision.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_soft_decision_shared_Release {sd_obj_toks}\n",
            encoding="utf-8",
        )
        errs_ver_dylib = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            not any("link manifest" in e or "link inputs missing" in e for e in errs_ver_dylib),
            f"versioned macOS dylib Ninja rule falsely rejected: {errs_ver_dylib}",
        )
        # Moving src/soft_decision/core/plan.cpp.o after order-only `||` MUST fail link-input check
        plan_obj_tok = f"CMakeFiles/{tu_tgts_st['src/soft_decision/core/plan.cpp']}.dir/src/soft_decision/core/plan.cpp.o"
        rest_sd_obj_toks = " ".join(
            f"CMakeFiles/{tu_tgts_st[t]}.dir/{t}.o" for t in sd_x86_req if t != "src/soft_decision/core/plan.cpp"
        )
        (bdir_st / "build.ninja").write_text(
            f"build libbobcat.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_shared_Release {fec_obj_toks}\n"
            f"build libbobcat_soft_decision.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_soft_decision_shared_Release {rest_sd_obj_toks} || {plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_oo_dep = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("link inputs missing" in e and "src/soft_decision/core/plan.cpp.o" in e for e in errs_oo_dep),
            f"/S2: Ninja order-only dep unexpectedly satisfied link inputs: {errs_oo_dep}",
        )
        # Build-tree escaping ./../ object path in link.txt and ../ in build.ninja MUST fail!
        (bdir_st / "build.ninja").write_text(
            f"build libbobcat.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_shared_Release {fec_obj_toks}\n"
            f"build libbobcat_soft_decision.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_soft_decision_shared_Release {rest_sd_obj_toks} ../{plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_ninja_esc = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("link inputs missing" in e and "src/soft_decision/core/plan.cpp.o" in e for e in errs_ninja_esc),
            f"Ninja ../ escaped object path unexpectedly satisfied link inputs: {errs_ninja_esc}",
        )
        (bdir_st / "build.ninja").unlink()
        fec_link_txt_st = bdir_st / "CMakeFiles" / "bobcat_shared.dir" / "link.txt"
        fec_link_txt_st.parent.mkdir(parents=True, exist_ok=True)
        fec_link_txt_st.write_text(f"g++ -shared -o libbobcat.2.0.0.dylib {fec_obj_toks}\n", encoding="utf-8")
        link_txt_st = bdir_st / "CMakeFiles" / "bobcat_soft_decision_shared.dir" / "link.txt"
        link_txt_st.parent.mkdir(parents=True, exist_ok=True)
        link_txt_st.write_text(
            f"g++ -shared -o libbobcat_soft_decision.2.0.0.dylib {rest_sd_obj_toks} ./../{plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_link_esc = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("link inputs missing" in e and "src/soft_decision/core/plan.cpp.o" in e for e in errs_link_esc),
            f"link.txt ./../ escaped object path unexpectedly satisfied link inputs: {errs_link_esc}",
        )
        link_txt_st.write_text(
            f"g++ -shared -o libbobcat_soft_decision.2.0.0.dylib {rest_sd_obj_toks} ./{plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_link_ok = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            not any("link manifest" in e or "link inputs missing" in e for e in errs_link_ok),
            f"valid in-tree ./CMakeFiles/... object in link.txt falsely rejected: {errs_link_ok}",
        )
        # Linker flag token ending in .o (-Wl,...plan.cpp.o) and unresolved Ninja $var MUST NOT satisfy link inputs!
        link_txt_st.write_text(
            f"g++ -shared -o libbobcat_soft_decision.2.0.0.dylib {rest_sd_obj_toks} -Wl,--foo={plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_flag_o = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("link inputs missing" in e and "src/soft_decision/core/plan.cpp.o" in e for e in errs_flag_o),
            f"linker flag ending in .o unexpectedly satisfied link inputs: {errs_flag_o}",
        )
        link_txt_st.unlink()
        fec_link_txt_st.unlink()
        (bdir_st / "build.ninja").write_text(
            f"build libbobcat.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_shared_Release {fec_obj_toks}\n"
            f"build libbobcat_soft_decision.2.0.0.dylib: CXX_SHARED_LIBRARY_LINKER__bobcat_soft_decision_shared_Release {rest_sd_obj_toks} $out/{plan_obj_tok}\n",
            encoding="utf-8",
        )
        errs_ninja_var = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("link inputs missing" in e and "src/soft_decision/core/plan.cpp.o" in e for e in errs_ninja_var),
            f"unresolved Ninja $var token unexpectedly satisfied link inputs: {errs_ninja_var}",
        )
        (bdir_st / "build.ninja").unlink()
        ver_dylib.unlink()
        ver_sd_dylib.unlink()

        errs_no_art = check_build_dir_artifacts(repo_root, bdir_st)
        expect(
            any("missing built production library artifact" in e for e in errs_no_art),
            f"build dir with no library artifact unexpectedly passed: {errs_no_art}",
        )

    # verify_elf_dynsyms enforces exact 26-symbol BOBCAT_2.0 & 67-symbol BOBCAT_2.0 manifests & rejects leaks
    exp_exports_st = {
        ln.strip() for ln in (repo_root / "abi/exports.txt").read_text(encoding="utf-8").splitlines() if ln.strip()
    }
    clean_dyn_lines = [
        "Symbol table '.dynsym' contains 26 entries:",
        "   Num:    Value          Size Type    Bind   Vis      Ndx Name",
        "     0: 0000000000000000     0 NOTYPE  LOCAL  DEFAULT  UND ",
        "     1: 0000000000000000     0 OBJECT  GLOBAL DEFAULT  ABS BOBCAT_2.0",
        "     2: 0000000000010000     0 NOTYPE  GLOBAL DEFAULT   25 _end",
    ]
    for idx_e, sym_e in enumerate(sorted(exp_exports_st), start=3):
        clean_dyn_lines.append(f"  {idx_e:4d}: 0000000000001000    32 FUNC    GLOBAL DEFAULT   14 {sym_e}@@BOBCAT_2.0")
    expect(
        verify_elf_dynsyms("\n".join(clean_dyn_lines), exp_exports_st, "libbobcat.so", version_node="BOBCAT_2.0") == [],
        "clean 26-symbol BOBCAT_2.0 dynsym table unexpectedly failed",
    )
    exp_sd_exports_st = {
        ln.strip() for ln in (repo_root / "abi/soft_decision_exports.txt").read_text(encoding="utf-8").splitlines() if ln.strip()
    }
    clean_sd_dyn_lines = [
        "Symbol table '.dynsym' contains 70 entries:",
        "   Num:    Value          Size Type    Bind   Vis      Ndx Name",
        "     0: 0000000000000000     0 NOTYPE  LOCAL  DEFAULT  UND ",
        "     1: 0000000000000000     0 OBJECT  GLOBAL DEFAULT  ABS BOBCAT_2.0",
        "     2: 0000000000010000     0 NOTYPE  GLOBAL DEFAULT   25 _end",
    ]
    for idx_e, sym_e in enumerate(sorted(exp_sd_exports_st), start=3):
        clean_sd_dyn_lines.append(f"  {idx_e:4d}: 0000000000001000    32 FUNC    GLOBAL DEFAULT   14 {sym_e}@@BOBCAT_2.0")
    expect(
        verify_elf_dynsyms("\n".join(clean_sd_dyn_lines), exp_sd_exports_st, "libbobcat_soft_decision.so", version_node="BOBCAT_2.0") == [],
        "clean 67-symbol BOBCAT_2.0 dynsym table unexpectedly failed",
    )
    leaked_dyn = "\n".join(clean_dyn_lines + [
        "    99: 0000000000002000    16 FUNC    GLOBAL DEFAULT   14 bobcat_unversioned_leak",
    ])
    expect(
        any("bobcat_unversioned_leak" in e for e in verify_elf_dynsyms(leaked_dyn, exp_exports_st, "libbobcat.so")),
        "unversioned global FUNC leak unexpectedly passed",
    )
    weak_dyn = "\n".join(clean_dyn_lines + [
        "    99: 0000000000002000    16 OBJECT  WEAK   DEFAULT   14 stray_weak_obj",
    ])
    expect(
        any("stray_weak_obj" in e for e in verify_elf_dynsyms(weak_dyn, exp_exports_st, "libbobcat.so")),
        "stray WEAK global object unexpectedly passed",
    )
    # GNU UNIQUE binding and versioned linker-data symbols (_end@@BOBCAT_2.0) MUST be rejected!
    unique_dyn = "\n".join(clean_dyn_lines + [
        "    99: 0000000000002000    16 OBJECT  UNIQUE DEFAULT   24 _ZZN6bobcat3fooEvE5cache",
    ])
    expect(
        any("_ZZN6bobcat3fooEvE5cache" in e for e in verify_elf_dynsyms(unique_dyn, exp_exports_st, "libbobcat.so")),
        "GNU UNIQUE defined dynamic symbol unexpectedly passed",
    )
    ver_end_dyn = "\n".join(clean_dyn_lines + [
        "    99: 0000000000010000     0 NOTYPE  GLOBAL DEFAULT   25 _end@@BOBCAT_2.0",
    ])
    expect(
        any("_end@@BOBCAT_2.0" in e for e in verify_elf_dynsyms(ver_end_dyn, exp_exports_st, "libbobcat.so")),
        "versioned _end@@BOBCAT_2.0 linker-data symbol unexpectedly passed",
    )
    unnamed_dyn = "\n".join(clean_dyn_lines + [
        "    99: 0000000000002000    16 FUNC    GLOBAL DEFAULT   14 ",
    ])
    expect(
        any("unexpected defined dynamic symbol ''" in e for e in verify_elf_dynsyms(unnamed_dyn, exp_exports_st, "libbobcat.so")),
        "unnamed defined GLOBAL dynamic symbol unexpectedly passed",
    )

    # S2: Unbraced `if (num_states == 64u) return {};` early return caught on AVX-512 K=7 path
    mut_braced_ret = dict(base_files)
    mut_braced_ret["src/soft_decision/viterbi/avx512_common.hpp"] = mut_braced_ret["src/soft_decision/viterbi/avx512_common.hpp"].replace(
        "if (num_states == 8u) {",
        "if (num_states == 64u) return {};\n    if (num_states == 8u) {",
        1,
    )
    expect(
        any("unexpected preceding early-return guard" in e for e in check_source_map(mut_braced_ret)),
        "S2: unbraced `if (num_states == 64u) return {};` unexpectedly passed",
    )

    if failures:
        raise RuntimeError("verify_perf_gates.py self-test failed:\n  - " + "\n  - ".join(failures))
    return checks_run


def main(argv: Optional[Sequence[str]] = None) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    try:
        selftest_count = run_selftest(repo_root)
    except Exception as exc:
        print(f"SELF-TEST FAILURE: {exc}", file=sys.stderr)
        return 1

    ap = argparse.ArgumentParser(description="BOBCAT_2.0 Spec-Anchor, 10-Table Reachability & CSV Ratchet Verifier.")
    ap.add_argument("--check-source", type=Path, default=None, help="Verify source tree against Spec Anchor & 53/53 reachability.")
    ap.add_argument("--build-dir", type=Path, default=None, help="Optional CMake build directory to cross-check.")
    ap.add_argument("--baseline-dir", type=Path, default=None)
    ap.add_argument("--candidate-dir", type=Path, default=None)
    ap.add_argument("--grid", type=Path, default=None)
    ap.add_argument("--floors", type=Path, default=None)
    ap.add_argument("--milestone", type=str, default="BOBCAT_2.0")
    ap.add_argument("--max-regression-pct", type=str, default="5")
    ap.add_argument("--expected-h0-sha", type=str, default=None, help="Optional expected 40-hex or 64-hex revision SHA for candidate alarms.csv.")
    ap.add_argument("--allow-cross-host", action="store_true", help="Explicitly permit cross-host/compiler/CPU/clock latency comparison (fail-closed OFF by default).")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--selftest-only", action="store_true")
    args = ap.parse_args(argv)

    grid_obj: Optional[Dict[str, Any]] = None
    if args.grid is not None:
        grid_obj, grid_err = load_and_validate_grid_file(args.grid)
        if grid_err is not None:
            print(f"ERROR: {grid_err}", file=sys.stderr)
            return 2

    if args.selftest_only or (
        args.self_test
        and args.check_source is None
        and args.baseline_dir is None
        and args.candidate_dir is None
    ):
        print(
            f"PASS: verify_perf_gates.py self-tests ({selftest_count} in-memory Spec-Anchor, "
            "10-table/53-slot dead-slot, VTC & CSV ratchet checks) passed."
        )
        return 0

    if args.check_source is None and args.baseline_dir is None and args.candidate_dir is None:
        print("ERROR: specify --check-source DIR and/or --baseline-dir / --candidate-dir", file=sys.stderr)
        return 2

    errors: List[str] = []
    summaries: List[str] = []

    if args.check_source is not None:
        sdir = args.check_source.resolve()
        if not sdir.is_dir():
            print(f"ERROR: invalid --check-source {sdir}", file=sys.stderr)
            return 2
        fmap = load_repo_files_for_source_check(sdir)
        errors.extend(check_source_map(fmap))
        if args.build_dir is not None:
            bdir = args.build_dir.resolve()
            if not bdir.is_dir():
                print(f"ERROR: invalid --build-dir {bdir}", file=sys.stderr)
                return 2
            errors.extend(check_build_dir_artifacts(sdir, bdir))
        summaries.append(
            "Spec Anchor, 26+67-symbol dual 4-way ABI (BOBCAT_2.0), "
            "zero-alloc/zero-float source, VTC, 8193-entry Fixtures.lean==logadd.inc parity & "
            "53/53 KernelTable reachability across 10 tables (71/71 ISA TUs) verified"
        )

    if args.baseline_dir is not None or args.candidate_dir is not None:
        if args.baseline_dir is None or args.candidate_dir is None:
            print("ERROR: both --baseline-dir and --candidate-dir are required for CSV mode", file=sys.stderr)
            return 2
        try:
            max_reg = decimal.Decimal(args.max_regression_pct)
        except Exception:
            print(f"ERROR: invalid --max-regression-pct '{args.max_regression_pct}'", file=sys.stderr)
            return 2
        floors_obj: Dict[str, Any] = {}
        if args.floors is not None:
            if not args.floors.is_file():
                print(f"ERROR: missing --floors {args.floors}", file=sys.stderr)
                return 2
            try:
                parsed_fl = json.loads(args.floors.read_text(encoding="utf-8"), parse_float=decimal.Decimal)
            except Exception as exc:
                print(f"ERROR: malformed JSON in --floors {args.floors}: {exc}", file=sys.stderr)
                return 2
            if not isinstance(parsed_fl, dict):
                print(f"ERROR: --floors {args.floors} must be a JSON object", file=sys.stderr)
                return 2
            floors_obj = parsed_fl

        b_csvs: Dict[str, str] = {}
        c_csvs: Dict[str, str] = {}
        for cname in ("latency.csv", "quality.csv", "alarms.csv", "golden.csv"):
            bp = args.baseline_dir / cname
            cp = args.candidate_dir / cname
            if bp.is_file():
                b_csvs[cname] = bp.read_text(encoding="utf-8")
            if cp.is_file():
                c_csvs[cname] = cp.read_text(encoding="utf-8")
        errors.extend(
            evaluate_csv_bundle(
                b_csvs,
                c_csvs,
                floors_obj,
                max_reg,
                expected_h0_sha=args.expected_h0_sha,
                grid=grid_obj,
                allow_cross_host=args.allow_cross_host,
            )
        )
        summaries.append(f"CSV matrix verified (milestone={args.milestone}, max_regression_pct={max_reg}%)")

    if errors:
        for e in errors:
            print(f"GATE VIOLATION: {e}", file=sys.stderr)
        return 1

    if args.self_test:
        summaries.insert(0, f"{selftest_count}/{selftest_count} self-tests passed")
    print("PASS: " + "; ".join(summaries) + ".")
    return 0


if __name__ == "__main__":
    sys.exit(main())
