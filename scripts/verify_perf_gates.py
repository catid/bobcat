#!/usr/bin/env python3
"""Machine-checked BOBCAT_1.0 Repo Spec Anchor, KernelTable Liveness/Reachability,
Zero-Alloc/Zero-Float Wire Source Gate & Full-Matrix CSV Performance/Integrity Ratchet."""

from __future__ import annotations

import argparse
import csv
import decimal
import hashlib
import io
import json
import re
import shutil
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


def strip_c_comments_and_strings(text: str) -> str:
    """Remove C/C++ comments, string/char literals, and #if 0 ... #endif dead blocks."""
    out: List[str] = []
    i = 0
    n = len(text)
    while i < n:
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
            out.append(" ")
            i += 1
            while i < n and text[i] != q:
                if text[i] == "\\" and i + 1 < n:
                    i += 2
                else:
                    if text[i] == "\n":
                        out.append("\n")
                    i += 1
            i += 1
        else:
            out.append(text[i])
            i += 1
    cleaned = "".join(out)

    # Strip #if 0 ... #endif blocks (tracking nesting depth)
    lines_out: List[str] = []
    if0_depth = 0
    nested_if = 0
    for ln in cleaned.splitlines():
        s = ln.strip()
        if if0_depth == 0:
            if re.match(r"^#\s*if\s+0\b", s):
                if0_depth = 1
                nested_if = 0
                lines_out.append("")
                continue
            lines_out.append(ln)
        else:
            if re.match(r"^#\s*if(?:def|ndef)?\b", s):
                nested_if += 1
            elif re.match(r"^#\s*endif\b", s):
                if nested_if > 0:
                    nested_if -= 1
                else:
                    if0_depth = 0
            elif re.match(r"^#\s*(?:else|elif)\b", s) and nested_if == 0:
                # Conservative: only #else on #if 0 becomes live
                if re.match(r"^#\s*else\b", s):
                    if0_depth = 0
            lines_out.append("")
    return "\n".join(lines_out)


def check_source_map(files: Dict[str, str]) -> List[str]:
    """Pure in-memory source & Spec-Anchor auditor (supports zero-disk self-tests)."""
    errors: List[str] = []

    required_files = (
        "AGENTS.md",
        "CMakeLists.txt",
        "cmake/BobcatISA.cmake",
        "include/bobcat/bobcat.h",
        "src/bobcat.map",
        "abi/exports.txt",
        "abi/layout.json",
        "scripts/anchor.json",
        "scripts/reachability.json",
        "src/kernels/table.hpp",
        "src/core/dispatch.cpp",
        "src/core/commit.cpp",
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

    # 2. 4-Way Frozen 50-Symbol BOBCAT_1.0 ABI check
    hdr_clean = strip_c_comments_and_strings(files["include/bobcat/bobcat.h"])
    hdr_decls = re.findall(r"\bBOBCAT_API\b[^;{}]*?\b(bobcat_[A-Za-z0-9_]+)\s*\(", hdr_clean, flags=re.S)
    if len(hdr_decls) != 50 or len(set(hdr_decls)) != 50:
        errors.append(f"include/bobcat/bobcat.h: expected 50 unique BOBCAT_API functions, got {len(hdr_decls)}")

    # Ensure zero bare enum fields inside public structs in bobcat.h
    for sm in re.finditer(r"typedef\s+struct\s+[A-Za-z0-9_]+\s*\{([^}]*)\}", hdr_clean, flags=re.S):
        body = sm.group(1)
        if re.search(r"\bbobcat_(?:status|isa)_t\b", body):
            errors.append("include/bobcat/bobcat.h: forbidden bare enum inside public struct")

    map_txt = files["src/bobcat.map"]
    m_blk = re.search(r"BOBCAT_1\.0\s*\{([^}]*)\}", map_txt, flags=re.S)
    map_syms: List[str] = []
    if not m_blk:
        errors.append("src/bobcat.map: missing BOBCAT_1.0 version node")
    else:
        in_glob = False
        saw_local_star = False
        for raw_ln in m_blk.group(1).splitlines():
            s = raw_ln.split("#", 1)[0].strip()
            if not s:
                continue
            if s == "global:":
                in_glob = True
                continue
            if s == "local:" or s.startswith("local:"):
                in_glob = False
                if "*" in s:
                    saw_local_star = True
                continue
            if not in_glob and s == "*;":
                saw_local_star = True
                continue
            if in_glob:
                if "*" in s or "?" in s:
                    errors.append(f"src/bobcat.map: forbidden wildcard in global section: {s}")
                elif s.endswith(";"):
                    map_syms.append(s[:-1].strip())
        if not saw_local_star:
            errors.append("src/bobcat.map: missing 'local: *;' visibility barrier")

    exp_txt_syms = [ln.strip() for ln in files["abi/exports.txt"].splitlines() if ln.strip()]
    if set(hdr_decls) != set(map_syms) or set(hdr_decls) != set(exp_txt_syms) or len(exp_txt_syms) != 50:
        errors.append(
            f"4-way ABI symbol mismatch: header={len(set(hdr_decls))}, map={len(set(map_syms))}, exports.txt={len(set(exp_txt_syms))}"
        )

    try:
        layout = json.loads(files["abi/layout.json"])
        if layout.get("abi_version") != 0x00010000:
            errors.append("abi/layout.json: abi_version != 0x00010000")
        enums_l = layout.get("enums", {})
        if enums_l.get("bobcat_status_t") != 4 or enums_l.get("bobcat_isa_t") != 4:
            errors.append("abi/layout.json: public enums must be 4 bytes")
        if len(layout.get("structs", {})) != 23:
            errors.append(f"abi/layout.json: expected 23 public structs, got {len(layout.get('structs', {}))}")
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
        m_bad = FORBIDDEN_SRC_ALLOC_RE.search(stripped)
        if m_bad:
            errors.append(f"{path_k}: forbidden allocator/exception/float/STL construct '{m_bad.group(0).strip()}'")

    # 5. KernelTable Slot Liveness & Non-Test Production Reachability Gate
    try:
        reach = json.loads(files["scripts/reachability.json"])
    except Exception as exc:
        return errors + [f"scripts/reachability.json: invalid JSON: {exc}"]

    ms = str(reach.get("active_milestone", ""))
    expected_slot_count = reach.get("milestone_slot_counts", {}).get(ms)
    slot_entries = reach.get("slots", [])
    if expected_slot_count is None or len(slot_entries) != expected_slot_count:
        errors.append(f"scripts/reachability.json: slot count {len(slot_entries)} != milestone {ms} count {expected_slot_count}")

    # Collect declared slots in order from included slots.inc files referenced by src/kernels/table.hpp
    tbl_clean = strip_c_comments_and_strings(files["src/kernels/table.hpp"])
    inc_paths = re.findall(r'#\s*include\s+"([^"]+slots\.inc)"', files["src/kernels/table.hpp"])
    if not inc_paths:
        errors.append("src/kernels/table.hpp: no slots.inc included in KernelTable")
    declared_slots: List[str] = []
    for inc_rel in inc_paths:
        full_inc = f"src/{inc_rel}"
        if full_inc not in files:
            errors.append(f"src/kernels/table.hpp includes missing {full_inc}")
            continue
        inc_clean = strip_c_comments_and_strings(files[full_inc])
        for sm in re.finditer(r"\(\s*\*\s*([A-Za-z0-9_]+)\s*\)\s*\(", inc_clean):
            declared_slots.append(sm.group(1))
    # Also check any direct function pointer fields inside table.hpp itself
    for sm in re.finditer(r"\(\s*\*\s*([A-Za-z0-9_]+)\s*\)\s*\(", tbl_clean):
        declared_slots.append(sm.group(1))

    reach_slot_names = [str(e.get("slot", "")) for e in slot_entries]
    if declared_slots != reach_slot_names:
        errors.append(f"KernelTable slot declaration mismatch: declared={declared_slots} vs reachability.json={reach_slot_names}")

    # Verify all 7 concrete per-ISA KernelTable TUs define all slots with non-null pointers
    disp_clean = strip_c_comments_and_strings(files["src/core/dispatch.cpp"])
    for tier in EXPECTED_TIERS:
        ktu = f"src/kernels/bobcat_kernels_{tier}.cpp"
        tsym = EXPECTED_TABLE_SYMBOLS[tier]
        if ktu not in files:
            errors.append(f"Missing per-ISA kernel TU: {ktu}")
            continue
        ktu_clean = strip_c_comments_and_strings(files[ktu])
        m_init = re.search(rf"\bKernelTable\s+{tsym}\s*=\s*\{{([^}}]*)\}}", ktu_clean, flags=re.S)
        if not m_init:
            errors.append(f"{ktu}: missing 'KernelTable {tsym} = {{ ... }}' definition")
        else:
            items = [it.strip() for it in m_init.group(1).split(",") if it.strip()]
            if len(items) != len(declared_slots):
                errors.append(f"{ktu}: {tsym} initializes {len(items)} slot(s), expected {len(declared_slots)}")
            for it in items:
                if it in ("nullptr", "NULL", "0"):
                    errors.append(f"{ktu}: {tsym} contains forbidden null slot '{it}'")
        if f"&{tsym}" not in disp_clean:
            errors.append(f"src/core/dispatch.cpp: missing dispatch reference to &{tsym}")

        # Verify each active module's kernels/<tier>.inl exists and defines *_impl functions
        for se in slot_entries:
            mod_name = str(se.get("module", ""))
            slot_name = str(se.get("slot", ""))
            inl_p = f"src/{mod_name}/kernels/{tier}.inl"
            if inl_p not in files:
                errors.append(f"Missing tier kernel body {inl_p} for slot '{slot_name}'")
            else:
                inl_clean = strip_c_comments_and_strings(files[inl_p])
                if not re.search(rf"\b{re.escape(slot_name)}_impl\s*\(", inl_clean):
                    errors.append(f"{inl_p}: missing definition of '{slot_name}_impl'")

    # Verify >= 1 live non-test, non-#if-0, non-self production caller for EVERY slot in src/
    prod_non_kernel: Dict[str, str] = {
        pk: strip_c_comments_and_strings(cv)
        for pk, cv in files.items()
        if pk.startswith("src/") and not pk.startswith("src/kernels/") and pk.endswith(".cpp")
    }
    for se in slot_entries:
        slot_name = str(se.get("slot", ""))
        call_re = re.compile(rf"(?:\.|->)\s*{re.escape(slot_name)}\s*\(")
        live_callers = [pk for pk, body in sorted(prod_non_kernel.items()) if call_re.search(body)]
        if not live_callers:
            errors.append(f"DEAD KERNEL SLOT: '{slot_name}' has 0 live non-test production callers in src/")
        for req_root in se.get("public_roots", []):
            # Verify public root exists in production src/ and either calls slot directly or calls internal helper
            found_root = any(re.search(rf"\b{re.escape(req_root)}\s*\(", body) for body in prod_non_kernel.values())
            if not found_root:
                errors.append(f"Public root '{req_root}' for slot '{slot_name}' not defined in src/")

    # 6. Verify-Then-Commit (VTC) structural check in src/core/commit.cpp
    commit_clean = strip_c_comments_and_strings(files["src/core/commit.cpp"])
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
            errors.append(f"src/core/commit.cpp missing mandatory VTC guard '{req_vtc}'")

    return errors


def load_repo_files_for_source_check(source_dir: Path) -> Dict[str, str]:
    out: Dict[str, str] = {}
    for rel in ("AGENTS.md", "CMakeLists.txt", "src/bobcat.map", "abi/exports.txt", "abi/layout.json",
                "scripts/anchor.json", "scripts/reachability.json"):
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


def check_build_dir_artifacts(source_dir: Path, build_dir: Path) -> List[str]:
    errors: List[str] = []
    cc_path = build_dir / "compile_commands.json"
    if not cc_path.is_file():
        return [f"{build_dir}: missing compile_commands.json"]
    try:
        entries = json.loads(cc_path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{cc_path}: invalid JSON: {exc}"]

    compiled_files = {Path(str(e.get("file", ""))).name for e in entries if isinstance(e, dict)}
    for req_cpp in ("api.cpp", "dispatch.cpp", "commit.cpp", "posterior.cpp", "calibration.cpp", "bobcat_kernels_scalar.cpp"):
        if req_cpp not in compiled_files:
            errors.append(f"{cc_path}: missing required production TU '{req_cpp}'")

    so_cands = sorted(build_dir.glob("libbobcat.so*"))
    if so_cands:
        readelf_bin = shutil.which("readelf")
        if not readelf_bin:
            errors.append("readelf missing; cannot verify libbobcat.so exports")
        else:
            dyn = subprocess.run([readelf_bin, "--dyn-syms", "-W", str(so_cands[0])],
                                 check=True, capture_output=True, text=True).stdout
            found = set(re.findall(r"FUNC\s+GLOBAL\s+DEFAULT\s+\d+\s+(bobcat_[A-Za-z0-9_]+)@@BOBCAT_1\.0\b", dyn))
            expected = {ln.strip() for ln in (source_dir / "abi/exports.txt").read_text(encoding="utf-8").splitlines() if ln.strip()}
            if found != expected:
                errors.append(f"{so_cands[0]}: dynamic @@BOBCAT_1.0 exports {len(found)} != expected {len(expected)}")
    return errors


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
        out.append(dict(zip(expected_cols, r)))
    return out, errs


def evaluate_csv_bundle(
    base_csvs: Dict[str, str],
    cand_csvs: Dict[str, str],
    floors: Dict[str, Any],
    max_reg_pct: decimal.Decimal,
) -> List[str]:
    errors: List[str] = []
    if max_reg_pct < decimal.Decimal("0") or max_reg_pct > decimal.Decimal("5"):
        return [f"--max-regression-pct {max_reg_pct} outside [0, 5]"]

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

        if req_name == "quality.csv":
            for r in c_rows:
                frames = int(r["frames"])
                corr = int(r["correct"])
                rej = int(r["rejected"])
                wrong = int(r["wrong"])
                acks = int(r["acks"])
                f_acks = int(r["false_acks"])
                if frames <= 0 or corr + rej + wrong != frames:
                    errors.append(f"quality.csv cell {r['cell']}: correct+rejected+wrong != frames")
                if f_acks > 0 or not (0 <= f_acks <= acks <= frames):
                    errors.append(f"quality.csv cell {r['cell']}: invalid false_acks={f_acks} / acks={acks}")

        elif req_name == "alarms.csv":
            for r in c_rows:
                attempts = int(r["attempts"])
                accepts = int(r["accepts"])
                ack_acc = int(r["ack_accepts"])
                unver = int(r["unverified"])
                if attempts <= 0 or accepts != 0 or ack_acc != 0 or unver != 0:
                    errors.append(
                        f"alarms.csv cell {r['cell']}: non-zero false/unverified accepts "
                        f"(attempts={attempts}, accepts={accepts}, ack_accepts={ack_acc}, unverified={unver})"
                    )

        elif req_name == "golden.csv":
            for r in c_rows:
                cases = int(r["cases"])
                ok_c = int(r["ok"])
                rej_c = int(r["rejected"])
                err_c = int(r["errors"])
                mism = int(r["mismatches"])
                st_err = int(r["stores_on_error"])
                allocs = int(r["allocations"])
                if cases <= 0 or ok_c + rej_c + err_c != cases:
                    errors.append(f"golden.csv cell {r['cell']}: ok+rejected+errors != cases")
                if mism != 0 or st_err != 0 or allocs != 0:
                    errors.append(
                        f"golden.csv cell {r['cell']}: mismatches={mism}, stores_on_error={st_err}, allocations={allocs}"
                    )

        elif req_name == "latency.csv":
            def med_ns_per_job(rows: Sequence[Dict[str, str]], impl_filter: str) -> Dict[str, Tuple[int, int]]:
                by_cell: Dict[str, List[Tuple[int, int]]] = {}
                for r in rows:
                    if r["impl"] != impl_filter:
                        continue
                    ns = int(r["ns"])
                    jobs = int(r["jobs"])
                    mig = int(r["migrations"])
                    if ns <= 0 or jobs <= 0 or mig != 0:
                        errors.append(f"latency.csv cell {r['cell']}: invalid ns={ns}, jobs={jobs}, migrations={mig}")
                        continue
                    by_cell.setdefault(r["cell"], []).append((ns, jobs))
                res: Dict[str, Tuple[int, int]] = {}
                for cid, pairs in by_cell.items():
                    pairs_sorted = sorted(pairs, key=lambda x: decimal.Decimal(x[0]) / decimal.Decimal(x[1]))
                    res[cid] = pairs_sorted[len(pairs_sorted) // 2]
                return res

            base_med = med_ns_per_job(b_rows, "bobcat")
            cand_med = med_ns_per_job(c_rows, "bobcat")
            abs_limits = floors.get("max_ns_per_job", {})

            # Check incumbent >= 1.00x dominance on paired cells
            inc_by_cell: Dict[str, List[Tuple[int, int]]] = {}
            for r in c_rows:
                if r["impl"] != "bobcat":
                    inc_by_cell.setdefault(r["cell"], []).append((int(r["ns"]), int(r["jobs"])))

            for cid, (b_ns, b_jobs) in base_med.items():
                if cid not in cand_med:
                    errors.append(f"latency.csv: missing baseline cell '{cid}' in candidate")
                    continue
                c_ns, c_jobs = cand_med[cid]
                # Cross-multiplied integer regression check: c_ns / c_jobs <= (1 + max_reg_pct/100) * (b_ns / b_jobs)
                scale_num = int((decimal.Decimal("100") + max_reg_pct) * decimal.Decimal("1000"))
                if c_ns * b_jobs * 100000 > b_ns * c_jobs * scale_num:
                    errors.append(f"latency.csv cell {cid}: candidate regressed > {max_reg_pct}% vs baseline")

            for cid, (c_ns, c_jobs) in cand_med.items():
                if cid in abs_limits:
                    lim_ns = int(abs_limits[cid])
                    if c_ns > lim_ns * c_jobs:
                        errors.append(f"latency.csv cell {cid}: {c_ns / c_jobs:.1f} ns exceeds floor {lim_ns} ns")
                if cid in inc_by_cell:
                    # Must beat or tie fastest incumbent (c_ns / c_jobs <= inc_ns / inc_jobs)
                    for inc_ns, inc_jobs in inc_by_cell[cid]:
                        if c_ns * inc_jobs > inc_ns * c_jobs:
                            errors.append(f"latency.csv cell {cid}: slower than incumbent ({c_ns/c_jobs:.1f} > {inc_ns/inc_jobs:.1f} ns)")

    return errors


def run_selftest(repo_root: Path) -> None:
    failures: List[str] = []

    def expect(cond: bool, msg: str) -> None:
        if not cond:
            failures.append(msg)

    base_files = load_repo_files_for_source_check(repo_root)
    clean_errs = check_source_map(base_files)
    expect(not clean_errs, f"Clean M0 repository failed check_source_map: {clean_errs}")

    # Negative source mutations (every single mutation must independently force errors!)
    mutations: List[Tuple[str, Callable[[Dict[str, str]], None]]] = [
        ("AGENTS.md anchor tamper", lambda m: m.__setitem__("AGENTS.md", m["AGENTS.md"] + "\ndrift\n")),
        ("duplicate anchor heading", lambda m: m.__setitem__(
            "AGENTS.md", m["AGENTS.md"] + "\n### Repo Spec Anchor (Compaction-Proof — Edit Only on Explicit User Instruction)\n")),
        ("missing export in bobcat.map", lambda m: m.__setitem__(
            "src/bobcat.map", m["src/bobcat.map"].replace("bobcat_verify;", ""))),
        ("wildcard in bobcat.map global", lambda m: m.__setitem__(
            "src/bobcat.map", m["src/bobcat.map"].replace("bobcat_verify;", "bobcat_*;"))),
        ("bare enum in bobcat.h struct", lambda m: m.__setitem__(
            "include/bobcat/bobcat.h",
            m["include/bobcat/bobcat.h"].replace("uint32_t accepted,", "bobcat_status_t accepted,"))),
        ("PGO default ON in CMakeLists", lambda m: m.__setitem__(
            "CMakeLists.txt",
            m["CMakeLists.txt"].replace('option(BOBCAT_ENABLE_PGO "Enable Profile-Guided Optimization (OFF by default per AGENTS.md)" OFF)',
                                        'option(BOBCAT_ENABLE_PGO "bad" ON)'))),
        ("-flto in CMakeLists", lambda m: m.__setitem__("CMakeLists.txt", m["CMakeLists.txt"] + "\nadd_compile_options(-flto)\n")),
        ("malloc in src/core/api.cpp", lambda m: m.__setitem__(
            "src/core/api.cpp", m["src/core/api.cpp"] + "\nvoid *bad_fn() { return malloc(16); }\n")),
        ("float in src/verify/posterior.cpp", lambda m: m.__setitem__(
            "src/verify/posterior.cpp", m["src/verify/posterior.cpp"] + "\nstatic float bad_f = 0.0f;\n")),
        ("dead slot in slots.inc", lambda m: m.__setitem__(
            "src/verify/slots.inc", m["src/verify/slots.inc"] + "\nvoid (*dead_slot)(void) noexcept;\n")),
        ("#if 0 caller hiding score_terms", lambda m: m.__setitem__(
            "src/verify/posterior.cpp",
            "#if 0\n" + m["src/verify/posterior.cpp"] + "\n#endif\n")),
        ("nullptr slot in AVX2 KernelTable", lambda m: m.__setitem__(
            "src/kernels/bobcat_kernels_avx2.cpp",
            m["src/kernels/bobcat_kernels_avx2.cpp"].replace("&k_avx2::score_terms_impl", "nullptr"))),
        ("missing &kTableNeonV80 in dispatch", lambda m: m.__setitem__(
            "src/core/dispatch.cpp",
            m["src/core/dispatch.cpp"].replace("&kTableNeonV80", "&kTableScalar"))),
        ("removed BOBCAT_V_TIE guard in commit.cpp", lambda m: m.__setitem__(
            "src/core/commit.cpp",
            m["src/core/commit.cpp"].replace("BOBCAT_V_TIE", "0u"))),
    ]

    for label, mut_fn in mutations:
        cloned = dict(base_files)
        mut_fn(cloned)
        m_errs = check_source_map(cloned)
        expect(bool(m_errs), f"Mutation '{label}' did NOT trigger check_source_map failure!")

    # CSV matrix positive & negative checks
    h64 = "a" * 64
    lat_hdr = ",".join(LATENCY_COLS)
    qual_hdr = ",".join(QUALITY_COLS)
    alm_hdr = ",".join(ALARMS_COLS)
    gld_hdr = ",".join(GOLDEN_COLS)

    lat_row_ok = f"c1,p1,bobcat,{h64},ripper,gcc13,Auto,AVX512_GFNI,A,verify2,1,warm,0,0,1000,200000,640000,128,32,250,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
    lat_inc_ok = f"c1,p1,oracle,{h64},ripper,gcc13,Scalar,Scalar,A,verify2,1,warm,0,0,1000,300000,960000,128,32,350,0,0,0,0,45000,3200000,{h64},{h64},{h64}"
    qual_row_ok = f"c1,p1,bobcat,{h64},release,{h64},300,0,1000,990,10,0,990,0,128000,1000,{h64},{h64}"
    alm_row_ok = f"c1,bobcat,{h64},release,sign,{h64},0,3000000,1,0,0,0,20,0,{h64},{h64}"
    gld_row_ok = f"c1,bobcat,{h64},Auto,AVX512_GFNI,native,m0,70656,60000,10000,656,0,0,0,{h64},{h64},{h64}"

    good_bundle = {
        "latency.csv": f"{lat_hdr}\n{lat_row_ok}\n{lat_inc_ok}\n",
        "quality.csv": f"{qual_hdr}\n{qual_row_ok}\n",
        "alarms.csv": f"{alm_hdr}\n{alm_row_ok}\n",
        "golden.csv": f"{gld_hdr}\n{gld_row_ok}\n",
    }
    floors = {"max_ns_per_job": {"c1": 300}}
    expect(not evaluate_csv_bundle(good_bundle, good_bundle, floors, decimal.Decimal("5")),
           "Valid CSV bundle falsely failed")

    # Negative CSV mutations
    expect(bool(evaluate_csv_bundle(good_bundle, good_bundle, floors, decimal.Decimal("5.1"))),
           "max-regression-pct > 5 was not rejected")

    bad_reg = dict(good_bundle)
    bad_reg["latency.csv"] = f"{lat_hdr}\n" + lat_row_ok.replace(",200000,", ",215000,") + f"\n{lat_inc_ok}\n"
    expect(bool(evaluate_csv_bundle(good_bundle, bad_reg, floors, decimal.Decimal("5"))),
           "7.5% latency regression was not rejected")

    bad_inc = dict(good_bundle)
    bad_inc["latency.csv"] = f"{lat_hdr}\n{lat_row_ok}\n" + lat_inc_ok.replace(",300000,", ",180000,") + "\n"
    expect(bool(evaluate_csv_bundle(good_bundle, bad_inc, floors, decimal.Decimal("5"))),
           "Slower-than-incumbent cell was not rejected")

    bad_alm = dict(good_bundle)
    bad_alm["alarms.csv"] = f"{alm_hdr}\n" + alm_row_ok.replace(",3000000,1,0,0,0,", ",3000000,1,1,0,0,") + "\n"
    expect(bool(evaluate_csv_bundle(good_bundle, bad_alm, floors, decimal.Decimal("5"))),
           "1 false alarm in alarms.csv was not rejected")

    bad_fack = dict(good_bundle)
    bad_fack["quality.csv"] = f"{qual_hdr}\n" + qual_row_ok.replace(",990,0,", ",990,1,") + "\n"
    expect(bool(evaluate_csv_bundle(good_bundle, bad_fack, floors, decimal.Decimal("5"))),
           "1 false ACK in quality.csv was not rejected")

    bad_store = dict(good_bundle)
    bad_store["golden.csv"] = f"{gld_hdr}\n" + gld_row_ok.replace(",0,0,0,", ",0,1,0,") + "\n"
    expect(bool(evaluate_csv_bundle(good_bundle, bad_store, floors, decimal.Decimal("5"))),
           "stores_on_error=1 in golden.csv was not rejected")

    if failures:
        raise RuntimeError("verify_perf_gates.py self-test failed:\n  - " + "\n  - ".join(failures))


def main(argv: Optional[Sequence[str]] = None) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    try:
        run_selftest(repo_root)
    except Exception as exc:
        print(f"SELF-TEST FAILURE: {exc}", file=sys.stderr)
        return 1

    ap = argparse.ArgumentParser(description="BOBCAT_1.0 Spec-Anchor, Reachability & CSV Ratchet Verifier.")
    ap.add_argument("--check-source", type=Path, default=None, help="Verify source tree against Spec Anchor & reachability.")
    ap.add_argument("--build-dir", type=Path, default=None, help="Optional CMake build directory to cross-check.")
    ap.add_argument("--baseline-dir", type=Path, default=None)
    ap.add_argument("--candidate-dir", type=Path, default=None)
    ap.add_argument("--grid", type=Path, default=None)
    ap.add_argument("--floors", type=Path, default=None)
    ap.add_argument("--milestone", type=str, default="M0")
    ap.add_argument("--max-regression-pct", type=str, default="5")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--selftest-only", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest_only or (
        args.self_test
        and args.check_source is None
        and args.baseline_dir is None
        and args.candidate_dir is None
    ):
        print("PASS: verify_perf_gates.py self-tests (22 in-memory Spec-Anchor, dead-slot, VTC & CSV ratchet checks) passed.")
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
        summaries.append("Spec Anchor, 50-symbol 4-way ABI, zero-alloc/zero-float source, VTC & 2/2 KernelTable reachability verified")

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
            floors_obj = json.loads(args.floors.read_text(encoding="utf-8"))

        b_csvs: Dict[str, str] = {}
        c_csvs: Dict[str, str] = {}
        for cname in ("latency.csv", "quality.csv", "alarms.csv", "golden.csv"):
            bp = args.baseline_dir / cname
            cp = args.candidate_dir / cname
            if bp.is_file():
                b_csvs[cname] = bp.read_text(encoding="utf-8")
            if cp.is_file():
                c_csvs[cname] = cp.read_text(encoding="utf-8")
        errors.extend(evaluate_csv_bundle(b_csvs, c_csvs, floors_obj, max_reg))
        summaries.append(f"CSV matrix verified (milestone={args.milestone}, max_regression_pct={max_reg}%)")

    if errors:
        for e in errors:
            print(f"GATE VIOLATION: {e}", file=sys.stderr)
        return 1

    if args.self_test:
        summaries.insert(0, "22/22 self-tests passed")
    print("PASS: " + "; ".join(summaries) + ".")
    return 0


if __name__ == "__main__":
    sys.exit(main())
