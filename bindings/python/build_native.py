#!/usr/bin/env python3
# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""CMake native shared-library builder for catid/bobcat Python bindings.

Uses the exact root CMakeLists.txt object graph so per-TU SIMD isolation,
-fno-exceptions/-fno-rtti/-fno-lto flags, and the 67-symbol BOBCAT_1.0 ELF
version script are preserved identically. Strips any poisoned host aggregate
flags (-march=native, -mcpu=native, -mtune=native, -flto*, -fexceptions,
-frtti) from the environment before invoking CMake.
"""

from __future__ import annotations

import argparse
import os
import pathlib
import shlex
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent

_BANNED_FLAG_PREFIXES = (
    "-march=native",
    "-mcpu=native",
    "-mtune=native",
    "-flto",
    "-fexceptions",
    "-fcxx-exceptions",
    "-frtti",
    "-ffast-math",
    "-Ofast",
)

_NON_RELEASE_CONFIG_DIRS = frozenset({"debug", "relwithdebinfo", "minsizerel", "cmakefiles"})


def resolve_csrc_root() -> pathlib.Path:
    staged = HERE / "_csrc"
    if (staged / "CMakeLists.txt").is_file():
        return staged
    repo_root = HERE.parent.parent
    if (repo_root / "CMakeLists.txt").is_file() and (repo_root / "include" / "bobcat" / "bobcat.h").is_file():
        return repo_root
    raise FileNotFoundError("Could not locate Bobcat CMakeLists.txt (neither _csrc/ nor repo root)")


def _join_flags_for_platform(tokens: list[str], *, posix: bool) -> str:
    if not tokens:
        return ""
    if posix:
        return " ".join(shlex.quote(tok) for tok in tokens)
    return subprocess.list2cmdline(tokens)


def sanitize_flag_tokens(tokens: list[str]) -> list[str]:
    kept: list[str] = []
    for tok in tokens:
        if any(tok == p or tok.startswith(p + "=") for p in _BANNED_FLAG_PREFIXES):
            continue
        kept.append(tok)
    return kept


def _split_windows_cmdline(raw: str) -> list[str]:
    """Windows CommandLineToArgvW-compatible tokenizer preserving attached quotes and backslashes."""
    tokens: list[str] = []
    cur: list[str] = []
    in_quotes = False
    in_token = False
    i = 0
    n = len(raw)
    while i < n:
        ch = raw[i]
        if ch in (" ", "\t", "\r", "\n") and not in_quotes:
            if in_token:
                tokens.append("".join(cur))
                cur = []
                in_token = False
            i += 1
            continue
        in_token = True
        if ch == "\\":
            bs_count = 0
            while i < n and raw[i] == "\\":
                bs_count += 1
                i += 1
            if i < n and raw[i] == '"':
                cur.append("\\" * (bs_count // 2))
                if bs_count % 2 == 1:
                    cur.append('"')
                else:
                    in_quotes = not in_quotes
                i += 1
            else:
                cur.append("\\" * bs_count)
            continue
        if ch == '"':
            if in_quotes and i + 1 < n and raw[i + 1] == '"':
                cur.append('"')
                i += 2
            else:
                in_quotes = not in_quotes
                i += 1
            continue
        cur.append(ch)
        i += 1
    if in_token:
        tokens.append("".join(cur))
    return tokens


def _split_cmd_tokens(raw: str, *, posix: bool) -> list[str]:
    if posix:
        return shlex.split(raw, posix=True)
    return _split_windows_cmdline(raw)


def sanitize_flag_string(raw: str, *, posix: bool | None = None) -> str:
    use_posix = (os.name != "nt") if posix is None else posix
    toks = _split_cmd_tokens(raw, posix=use_posix)
    return _join_flags_for_platform(sanitize_flag_tokens(toks), posix=use_posix)


def clean_cmake_env() -> dict[str, str]:
    env = dict(os.environ)
    for var in ("CFLAGS", "CXXFLAGS", "LDFLAGS"):
        if var in env:
            cleaned = sanitize_flag_string(env[var])
            if cleaned:
                env[var] = cleaned
            else:
                env.pop(var, None)
    return env


_KNOWN_COMPILER_LAUNCHERS = {
    "ccache",
    "sccache",
    "distcc",
    "icecc",
    "buildcache",
    "clcache",
    "env",
}


def _extract_compiler_binary(raw: str, *, posix: bool) -> str:
    raw = raw.strip()
    if not raw:
        return ""
    if pathlib.Path(raw).exists():
        return raw
    toks = _split_cmd_tokens(raw, posix=posix)
    idx = 0
    while idx < len(toks):
        base = pathlib.Path(toks[idx]).name.lower()
        if base.endswith(".exe"):
            base = base[:-4]
        if base in _KNOWN_COMPILER_LAUNCHERS:
            idx += 1
            if base == "env":
                while idx < len(toks) and ("=" in toks[idx] and not toks[idx].startswith("-")):
                    idx += 1
            continue
        return toks[idx]
    return ""


def resolve_windows_clang_cl(env: dict[str, str] | None = None) -> str:
    """Resolve Windows compiler selection once for both CMake and setuptools.

    - Validates BOTH CC and CXX completely (never short-circuiting on CC before inspecting CXX).
    - Explicitly rejects native MSVC cl.exe in either CC or CXX.
    - Rejects mixed clang-cl + non-clang-cl CC/CXX pairs.
    - Returns "" for pure non-MSVC toolchains (e.g. MinGW-w64 gcc/g++).
    - Falls back to PATH clang-cl only when neither CC nor CXX was explicitly set.
    """
    src_env = os.environ if env is None else env
    parsed_vars: list[tuple[str, str, str, str]] = []
    for var in ("CC", "CXX"):
        raw = src_env.get(var, "").strip()
        if not raw:
            continue
        cc_bin = _extract_compiler_binary(raw, posix=False)
        base = pathlib.Path(cc_bin).name.lower()
        if base in ("cl", "cl.exe"):
            raise RuntimeError(
                f"Explicit native MSVC {var}={raw!r} cannot enforce BOBCAT_1.0 per-TU ISA isolation "
                "(-mno-sse/-mno-sse2 baseline). Use clang-cl or MinGW-w64 GCC/Clang."
            )
        parsed_vars.append((var, raw, cc_bin, base))
    saw_explicit = bool(parsed_vars)
    resolved_clang_cl = ""
    resolved_clang_cl_norm = ""
    saw_non_clang_cl = False
    for var, raw, cc_bin, base in parsed_vars:
        if "clang-cl" in base:
            found = shutil.which(cc_bin) or (cc_bin if pathlib.Path(cc_bin).is_file() else "")
            if not found:
                raise RuntimeError(f"Requested {var}={raw!r} (clang-cl) was not found on PATH or disk.")
            abs_found = os.path.abspath(found)
            norm_found = os.path.normcase(abs_found)
            if not resolved_clang_cl:
                resolved_clang_cl = abs_found
                resolved_clang_cl_norm = norm_found
            elif norm_found != resolved_clang_cl_norm:
                same_target = False
                try:
                    same_target = os.path.samefile(resolved_clang_cl, abs_found)
                except OSError:
                    same_target = False
                if not same_target:
                    raise RuntimeError(
                        "Conflicting Windows clang-cl installations between CC and CXX: "
                        f"{resolved_clang_cl!r} vs {abs_found!r}. Point both CC and CXX to the same clang-cl."
                    )
        else:
            saw_non_clang_cl = True
    if resolved_clang_cl and saw_non_clang_cl:
        raise RuntimeError(
            "Mixed Windows toolchain: CC and CXX must both target clang-cl or both target MinGW-w64 GCC/Clang."
        )
    if resolved_clang_cl:
        return resolved_clang_cl
    if saw_explicit:
        return ""
    return shutil.which("clang-cl") or ""


def _split_compiler_env(
    env: dict[str, str],
    env_var: str,
    cmake_compiler_var: str,
    cmake_launcher_var: str,
    flags_env_var: str | None = None,
    *,
    posix: bool | None = None,
) -> list[str]:
    raw = env.get(env_var, "").strip()
    if not raw or pathlib.Path(raw).exists():
        return []
    use_posix = (os.name != "nt") if posix is None else posix
    toks = _split_cmd_tokens(raw, posix=use_posix)
    if len(toks) <= 1:
        return []

    launchers: list[str] = []
    idx = 0
    while idx < len(toks):
        tok = toks[idx]
        base = pathlib.Path(tok).name.lower()
        if base.endswith(".exe"):
            base = base[:-4]
        if base in _KNOWN_COMPILER_LAUNCHERS:
            launchers.append(tok)
            idx += 1
            if base == "env":
                while idx < len(toks) and ("=" in toks[idx] and not toks[idx].startswith("-")):
                    launchers.append(toks[idx])
                    idx += 1
            continue
        break

    if idx >= len(toks):
        return []

    compiler = toks[idx]
    extra_args = toks[idx + 1 :]
    if not launchers and not extra_args:
        return []

    env.pop(env_var, None)
    defs: list[str] = [f"-D{cmake_compiler_var}={compiler}"]
    if launchers:
        defs.append(f"-D{cmake_launcher_var}=" + ";".join(launchers))
    if extra_args:
        cleaned_toks = sanitize_flag_tokens(extra_args)
        cleaned_extra = _join_flags_for_platform(cleaned_toks, posix=use_posix)
        if cleaned_extra:
            target_flags_var = flags_env_var or ("CFLAGS" if env_var == "CC" else "CXXFLAGS")
            prev = env.get(target_flags_var, "").strip()
            env[target_flags_var] = f"{prev} {cleaned_extra}".strip() if prev else cleaned_extra
    return defs


def shared_lib_filename() -> str:
    if sys.platform == "darwin":
        return "_libbobcat.dylib"
    if os.name == "nt":
        return "_libbobcat.dll"
    return "_libbobcat.so"


def soft_decision_shared_lib_filename() -> str:
    if sys.platform == "darwin":
        return "_libbobcat_soft_decision.dylib"
    if os.name == "nt":
        return "_libbobcat_soft_decision.dll"
    return "_libbobcat_soft_decision.so"


def _find_cmake_shared_output(build_dir: pathlib.Path, *, soft_decision: bool = False) -> pathlib.Path:
    stem = "bobcat_soft_decision" if soft_decision else "bobcat"
    if sys.platform == "darwin":
        names = (f"lib{stem}.dylib",)
    elif os.name == "nt":
        names = (f"{stem}.dll", f"lib{stem}.dll")
    else:
        names = (f"lib{stem}.so",)

    # Prefer exact Release subdirectory (multi-config generators) and direct build root (single-config).
    for sub in (
        build_dir / "Release",
        build_dir / "bin" / "Release",
        build_dir / "lib" / "Release",
        build_dir,
        build_dir / "bin",
        build_dir / "lib",
    ):
        for name in names:
            cand = sub / name
            if cand.is_file():
                return cand

    # Fallback scan strictly excluding non-Release configurations and CMake scratch dirs.
    release_matches: list[pathlib.Path] = []
    for name in names:
        for cand in sorted(build_dir.rglob(name)):
            if not cand.is_file():
                continue
            rel_parts = {p.lower() for p in cand.relative_to(build_dir).parts[:-1]}
            if rel_parts & _NON_RELEASE_CONFIG_DIRS:
                continue
            release_matches.append(cand)
    if len(release_matches) == 1:
        return release_matches[0]
    if len(release_matches) > 1:
        exact_rel = [p for p in release_matches if "release" in {x.lower() for x in p.relative_to(build_dir).parts[:-1]}]
        if len(exact_rel) == 1:
            return exact_rel[0]
        raise RuntimeError(f"Ambiguous Bobcat shared library outputs under {build_dir}: {release_matches}")
    raise FileNotFoundError(f"Built Release Bobcat shared library not found under {build_dir}")


_WINDOWS_COMPILER_PATH_GENERATORS = frozenset({
    "ninja",
    "ninja multi-config",
    "nmake makefiles",
    "nmake makefiles jom",
    "unix makefiles",
    "mingw makefiles",
    "msys makefiles",
})


_VS_MAJOR_GENERATORS = {
    "18": "Visual Studio 18 2026",
    "17": "Visual Studio 17 2022",
    "16": "Visual Studio 16 2019",
    "15": "Visual Studio 15 2017",
}


def _detect_windows_vs_generator(env: dict[str, str]) -> str:
    ver = env.get("VisualStudioVersion", "").strip()
    major = ver.split(".", 1)[0] if ver else ""
    if major in _VS_MAJOR_GENERATORS:
        return _VS_MAJOR_GENERATORS[major]
    return ""


def _strip_compiler_path_defs(defs: list[str]) -> list[str]:
    return [
        d for d in defs
        if not d.startswith("-DCMAKE_C_COMPILER=") and not d.startswith("-DCMAKE_CXX_COMPILER=")
    ]


def _configure_windows_clang_cl_cmake_defs(
    env: dict[str, str],
    extra_cmake_defs: list[str],
    win_clang_cl: str,
    *,
    has_ninja: bool | None = None,
) -> list[str]:
    """Select Windows CMake generator/toolset flags cleanly for clang-cl (R4-P1-04, R5-P1-04, R5-P2-03)."""
    defs = _strip_compiler_path_defs(list(extra_cmake_defs))
    gen_env = env.get("CMAKE_GENERATOR", "").strip()
    gen_low = gen_env.lower()
    ninja_avail = bool(shutil.which("ninja")) if has_ninja is None else has_ninja
    if not gen_env:
        if ninja_avail:
            defs.extend(["-G", "Ninja"])
            defs.append(f"-DCMAKE_C_COMPILER={win_clang_cl}")
            defs.append(f"-DCMAKE_CXX_COMPILER={win_clang_cl}")
            env.pop("CC", None)
            env.pop("CXX", None)
        else:
            vs_gen = _detect_windows_vs_generator(env)
            if vs_gen:
                defs.extend(["-G", vs_gen, "-T", "ClangCL"])
                env.pop("CC", None)
                env.pop("CXX", None)
            elif shutil.which("nmake"):
                defs.extend([
                    "-G", "NMake Makefiles",
                    f"-DCMAKE_C_COMPILER={win_clang_cl}",
                    f"-DCMAKE_CXX_COMPILER={win_clang_cl}",
                ])
                env.pop("CC", None)
                env.pop("CXX", None)
            else:
                raise RuntimeError(
                    "Cannot select a Windows CMake generator for clang-cl: neither Ninja, "
                    "VisualStudioVersion, nor nmake was detected. Install Ninja or set CMAKE_GENERATOR."
                )
    elif gen_low.startswith("visual studio"):
        env.pop("CC", None)
        env.pop("CXX", None)
        defs.extend(["-T", "ClangCL"])
    elif gen_low in _WINDOWS_COMPILER_PATH_GENERATORS:
        # R5-P1-04: Normalize BOTH C and C++ compilers to the shared resolved clang-cl path while
        # preserving any -DCMAKE_{C,CXX}_COMPILER_LAUNCHER entries already in defs.
        defs.append(f"-DCMAKE_C_COMPILER={win_clang_cl}")
        defs.append(f"-DCMAKE_CXX_COMPILER={win_clang_cl}")
        env.pop("CC", None)
        env.pop("CXX", None)
    else:
        raise RuntimeError(
            f"Unsupported Windows CMAKE_GENERATOR={gen_env!r} with clang-cl; "
            "use Ninja, Ninja Multi-Config, NMake Makefiles, or a Visual Studio generator."
        )
    return defs


def _compute_cfg_sig(root: pathlib.Path, extra_cmake_defs: list[str], env: dict[str, str]) -> str:
    import hashlib
    import json

    cfg_sig_payload = json.dumps(
        {
            "root": str(root),
            "defs": extra_cmake_defs,
            "CC": env.get("CC", ""),
            "CXX": env.get("CXX", ""),
            "CFLAGS": env.get("CFLAGS", ""),
            "CXXFLAGS": env.get("CXXFLAGS", ""),
            "LDFLAGS": env.get("LDFLAGS", ""),
            "CMAKE_GENERATOR": env.get("CMAKE_GENERATOR", ""),
            "CMAKE_GENERATOR_TOOLSET": env.get("CMAKE_GENERATOR_TOOLSET", ""),
            "CMAKE_GENERATOR_PLATFORM": env.get("CMAKE_GENERATOR_PLATFORM", ""),
            "CMAKE_C_COMPILER_LAUNCHER": env.get("CMAKE_C_COMPILER_LAUNCHER", ""),
            "CMAKE_CXX_COMPILER_LAUNCHER": env.get("CMAKE_CXX_COMPILER_LAUNCHER", ""),
        },
        sort_keys=True,
    ).encode("utf-8")
    return hashlib.sha256(cfg_sig_payload).hexdigest()


_BOBCAT_OWNED_MARKER = ".bobcat_build_owned"


def _write_text_atomic(dst: pathlib.Path, content: str) -> None:
    """Atomically write a text file using a unique temp file in the destination directory (R5-P2-04)."""
    fd, tmp_name = tempfile.mkstemp(
        dir=str(dst.parent),
        prefix=f"{dst.name}.",
        suffix=".tmp",
    )
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            fh.write(content)
        os.replace(tmp_name, dst)
    except Exception:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def _prepare_build_dir_for_sig(bdir: pathlib.Path, cfg_sig: str) -> tuple[pathlib.Path, pathlib.Path]:
    """Return an isolated Bobcat-owned build subdirectory keyed by cfg_sig (R5-P0-01, R5-P1-01).

    Never deletes or iterates over sibling files in a caller-supplied --build-dir, and never
    silently ignores removal failures when resetting a Bobcat-owned subdirectory.
    """
    active_bdir = bdir / f".bobcat-build-{cfg_sig[:16]}"
    marker_file = active_bdir / _BOBCAT_OWNED_MARKER
    sig_file = active_bdir / ".bobcat_cfg_sig"
    if active_bdir.exists():
        if not active_bdir.is_dir() or not marker_file.is_file():
            raise RuntimeError(
                f"Refusing to modify unmanaged path {active_bdir} (missing {_BOBCAT_OWNED_MARKER})."
            )
        prev_sig = sig_file.read_text(encoding="utf-8").strip() if sig_file.is_file() else ""
        if prev_sig != cfg_sig:
            # Fail loudly if a locked DLL or permission error prevents clean reset (no ignore_errors=True).
            shutil.rmtree(active_bdir)
            active_bdir.mkdir(parents=True, exist_ok=True)
            _write_text_atomic(marker_file, "bobcat-python-cmake-build\n")
    else:
        active_bdir.mkdir(parents=True, exist_ok=True)
        _write_text_atomic(marker_file, "bobcat-python-cmake-build\n")
    return active_bdir, sig_file


def build_shared_lib(
    csrc_root: pathlib.Path | None = None,
    build_dir: pathlib.Path | None = None,
    out_dir: pathlib.Path | None = None,
    resolved_win_clang_cl: str | None = None,
) -> pathlib.Path:
    root = (csrc_root or resolve_csrc_root()).resolve()
    bdir = (build_dir or (HERE / "build" / "cmake_native")).resolve()
    odir = (out_dir or (HERE / "bobcat")).resolve()

    bdir.mkdir(parents=True, exist_ok=True)
    odir.mkdir(parents=True, exist_ok=True)

    env = clean_cmake_env()
    extra_cmake_defs: list[str] = []
    if os.name == "nt":
        win_clang_cl = (
            resolve_windows_clang_cl(env)
            if resolved_win_clang_cl is None
            else resolved_win_clang_cl
        )
    else:
        win_clang_cl = ""
    extra_cmake_defs.extend(_split_compiler_env(env, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER"))
    extra_cmake_defs.extend(_split_compiler_env(env, "CXX", "CMAKE_CXX_COMPILER", "CMAKE_CXX_COMPILER_LAUNCHER"))

    if os.name == "nt" and win_clang_cl:
        extra_cmake_defs = _configure_windows_clang_cl_cmake_defs(env, extra_cmake_defs, win_clang_cl)

    cfg_sig = _compute_cfg_sig(root, extra_cmake_defs, env)
    active_bdir, sig_file = _prepare_build_dir_for_sig(bdir, cfg_sig)

    cfg_cmd = [
        "cmake",
        "-S",
        str(root),
        "-B",
        str(active_bdir),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DBOBCAT_BUILD_SHARED=ON",
        "-DBOBCAT_BUILD_SOFT_DECISION=ON",
        "-DBOBCAT_BUILD_TESTS=OFF",
        *extra_cmake_defs,
    ]
    subprocess.run(cfg_cmd, env=env, check=True)
    _write_text_atomic(sig_file, cfg_sig + "\n")

    jobs = env.get("CMAKE_BUILD_PARALLEL_LEVEL")
    if not jobs:
        try:
            jobs = str(len(os.sched_getaffinity(0)))
        except (AttributeError, OSError):
            jobs = str(os.cpu_count() or 4)
    bld_cmd = [
        "cmake",
        "--build",
        str(active_bdir),
        "--config",
        "Release",
        "--target",
        "bobcat_shared",
        "bobcat_soft_decision_shared",
        "-j",
        jobs,
    ]
    subprocess.run(bld_cmd, env=env, check=True)

    built_so = _find_cmake_shared_output(active_bdir, soft_decision=False)
    dst = odir / shared_lib_filename()
    shutil.copy2(built_so, dst)

    built_sd_so = _find_cmake_shared_output(active_bdir, soft_decision=True)
    dst_sd = odir / soft_decision_shared_lib_filename()
    shutil.copy2(built_sd_so, dst_sd)
    return dst


def main() -> int:
    ap = argparse.ArgumentParser(description="Build _libbobcat shared library via CMake.")
    ap.add_argument("--build-dir", type=pathlib.Path, default=None)
    ap.add_argument("--out-dir", type=pathlib.Path, default=None)
    args = ap.parse_args()
    dst = build_shared_lib(build_dir=args.build_dir, out_dir=args.out_dir)
    print(f"Built {dst}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
