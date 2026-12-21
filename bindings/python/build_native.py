#!/usr/bin/env python3
# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""CMake native shared-library builder for catid/bobcat Python bindings.

Uses the exact root CMakeLists.txt object graph so per-TU SIMD isolation,
-fno-exceptions/-fno-rtti/-fno-lto flags, and the 60-symbol BOBCAT_1.0 ELF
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


def sanitize_flag_string(raw: str) -> str:
    kept = []
    for tok in shlex.split(raw):
        if any(tok == p or tok.startswith(p + "=") for p in _BANNED_FLAG_PREFIXES):
            continue
        kept.append(tok)
    return " ".join(kept)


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


def _split_compiler_env(
    env: dict[str, str],
    env_var: str,
    cmake_compiler_var: str,
    cmake_launcher_var: str,
    flags_env_var: str | None = None,
) -> list[str]:
    raw = env.get(env_var, "").strip()
    if not raw or pathlib.Path(raw).exists():
        return []
    toks = shlex.split(raw, posix=(os.name != "nt"))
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
        cleaned_extra = sanitize_flag_string(" ".join(extra_args))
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


def _find_cmake_shared_output(build_dir: pathlib.Path) -> pathlib.Path:
    if sys.platform == "darwin":
        names = ("libbobcat.dylib",)
    elif os.name == "nt":
        names = ("bobcat.dll", "libbobcat.dll")
    else:
        names = ("libbobcat.so",)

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


def build_shared_lib(
    csrc_root: pathlib.Path | None = None,
    build_dir: pathlib.Path | None = None,
    out_dir: pathlib.Path | None = None,
) -> pathlib.Path:
    root = (csrc_root or resolve_csrc_root()).resolve()
    bdir = (build_dir or (HERE / "build" / "cmake_native")).resolve()
    odir = (out_dir or (HERE / "bobcat")).resolve()

    bdir.mkdir(parents=True, exist_ok=True)
    odir.mkdir(parents=True, exist_ok=True)

    env = clean_cmake_env()
    extra_cmake_defs: list[str] = []
    extra_cmake_defs.extend(_split_compiler_env(env, "CC", "CMAKE_C_COMPILER", "CMAKE_C_COMPILER_LAUNCHER"))
    extra_cmake_defs.extend(_split_compiler_env(env, "CXX", "CMAKE_CXX_COMPILER", "CMAKE_CXX_COMPILER_LAUNCHER"))

    if os.name == "nt" and "CC" not in env and "CXX" not in env and not extra_cmake_defs:
        clang_cl = shutil.which("clang-cl")
        if clang_cl and not (bdir / "CMakeCache.txt").exists():
            if shutil.which("ninja"):
                extra_cmake_defs.extend([
                    "-G",
                    "Ninja",
                    f"-DCMAKE_C_COMPILER={clang_cl}",
                    f"-DCMAKE_CXX_COMPILER={clang_cl}",
                ])
            elif "CMAKE_GENERATOR" not in env:
                extra_cmake_defs.extend(["-T", "ClangCL"])

    cfg_cmd = [
        "cmake",
        "-S",
        str(root),
        "-B",
        str(bdir),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DBOBCAT_BUILD_SHARED=ON",
        "-DBOBCAT_BUILD_TESTS=OFF",
        *extra_cmake_defs,
    ]
    subprocess.run(cfg_cmd, env=env, check=True)

    jobs = env.get("CMAKE_BUILD_PARALLEL_LEVEL")
    if not jobs:
        try:
            jobs = str(len(os.sched_getaffinity(0)))
        except (AttributeError, OSError):
            jobs = str(os.cpu_count() or 4)
    bld_cmd = [
        "cmake",
        "--build",
        str(bdir),
        "--config",
        "Release",
        "--target",
        "bobcat_shared",
        "-j",
        jobs,
    ]
    subprocess.run(bld_cmd, env=env, check=True)

    built_so = _find_cmake_shared_output(bdir)
    dst = odir / shared_lib_filename()
    shutil.copy2(built_so, dst)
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
