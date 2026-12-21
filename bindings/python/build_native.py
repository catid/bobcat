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
    for name in names:
        direct = build_dir / name
        if direct.is_file():
            return direct
    for name in names:
        matches = sorted(build_dir.rglob(name))
        if matches:
            return matches[0]
    raise FileNotFoundError(f"Built Bobcat shared library not found under {build_dir}")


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
    cfg_cmd = [
        "cmake",
        "-S",
        str(root),
        "-B",
        str(bdir),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DBOBCAT_BUILD_SHARED=ON",
        "-DBOBCAT_BUILD_TESTS=OFF",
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
