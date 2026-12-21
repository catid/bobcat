# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Self-contained setuptools build for bobcat-fec (_libbobcat.so + _libbobcat_ext)."""

from __future__ import annotations

import os
import pathlib
import platform
import shutil
import subprocess
import sys

from setuptools import Extension, setup
from setuptools.command.build_ext import build_ext
from setuptools.command.sdist import sdist as _sdist

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_native  # noqa: E402

_X86_BASELINE_FLAGS = [
    "-march=x86-64",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-mno-ssse3",
    "-mno-sse4.1",
    "-mno-sse4.2",
    "-mno-avx",
    "-mno-avx2",
    "-mno-avx512f",
    "-mno-gfni",
    "-mno-pclmul",
    "-mno-aes",
    "-mno-vpclmulqdq",
    "-mno-vaes",
    "-mno-bmi",
    "-mno-bmi2",
    "-mno-lzcnt",
    "-mno-popcnt",
    "-mno-fma",
    "-mno-f16c",
    "-mno-movbe",
    "-mno-adx",
    "-mno-abm",
]

_ARM64_BASELINE_FLAGS = [
    "-march=armv8-a+nofp+nosimd",
    "-mgeneral-regs-only",
    "-mno-outline-atomics",
]


def _probe_c_flags(compiler_cmd: list[str], candidate_flags: list[str], scratch_dir: pathlib.Path) -> list[str]:
    scratch_dir.mkdir(parents=True, exist_ok=True)
    probe_c = scratch_dir / "_flag_probe.c"
    probe_o = scratch_dir / "_flag_probe.o"
    probe_c.write_text("int bobcat_py_probe(void) { return 0; }\n", encoding="utf-8")
    supported: list[str] = []
    for flag in candidate_flags:
        cmd = [*compiler_cmd, *supported, flag, "-Werror", "-c", str(probe_c), "-o", str(probe_o)]
        res = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if res.returncode == 0:
            supported.append(flag)
    return supported


def _scrub_compiler_tokens(tokens: list[str]) -> list[str]:
    out: list[str] = []
    for tok in tokens:
        if any(
            tok == p or tok.startswith(p + "=")
            for p in ("-march=native", "-mcpu=native", "-mtune=native", "-flto", "-ffast-math", "-Ofast")
        ):
            continue
        out.append(tok)
    return out


class BobcatBuildExt(build_ext):
    def run(self) -> None:
        super().run()
        if self.inplace:
            build_lib_pkg = pathlib.Path(self.build_lib) / "bobcat" / build_native.shared_lib_filename()
            src_pkg_dst = HERE / "bobcat" / build_native.shared_lib_filename()
            if build_lib_pkg.is_file():
                shutil.copy2(build_lib_pkg, src_pkg_dst)

    def build_extension(self, ext: Extension) -> None:
        csrc_root = build_native.resolve_csrc_root()
        build_temp = pathlib.Path(self.build_temp).resolve()
        cmake_bdir = build_temp / "cmake_bobcat"
        ext_fullpath = pathlib.Path(self.get_ext_fullpath(ext.name)).resolve()
        ext_pkg_dir = ext_fullpath.parent

        build_native.build_shared_lib(
            csrc_root=csrc_root,
            build_dir=cmake_bdir,
            out_dir=ext_pkg_dir,
        )

        ext.include_dirs.append(str(csrc_root / "include"))

        if hasattr(self.compiler, "compiler_so") and isinstance(self.compiler.compiler_so, list):
            self.compiler.compiler_so = _scrub_compiler_tokens(list(self.compiler.compiler_so))
        if hasattr(self.compiler, "linker_so") and isinstance(self.compiler.linker_so, list):
            self.compiler.linker_so = _scrub_compiler_tokens(list(self.compiler.linker_so))

        if os.name == "nt":
            if getattr(self.compiler, "compiler_type", "") == "msvc":
                ext.extra_compile_args.extend(["/std:c11", "/O2", "/DNDEBUG", "/W4"])
        else:
            cc_cmd = list(getattr(self.compiler, "compiler_so", ["cc"]))[:1]
            common = [
                "-std=c11",
                "-O3",
                "-DNDEBUG",
                "-fno-lto",
                "-fvisibility=hidden",
                "-Wall",
                "-Wextra",
                "-Werror",
            ]
            ext.extra_compile_args.extend(_probe_c_flags(cc_cmd, common, build_temp))

            mach = platform.machine().lower()
            if mach in ("x86_64", "amd64"):
                ext.extra_compile_args.extend(_probe_c_flags(cc_cmd, _X86_BASELINE_FLAGS, build_temp))
            elif mach in ("aarch64", "arm64") and sys.platform != "darwin":
                ext.extra_compile_args.extend(_probe_c_flags(cc_cmd, _ARM64_BASELINE_FLAGS, build_temp))

            if sys.platform != "darwin":
                ver_map = build_temp / "bobcat_py_ext.map"
                ver_map.write_text(
                    "{\n  global:\n    PyInit__libbobcat_ext;\n  local:\n    *;\n};\n",
                    encoding="utf-8",
                )
                ext.extra_link_args.extend([
                    "-fno-lto",
                    f"-Wl,--version-script={ver_map}",
                    "-Wl,--exclude-libs,ALL",
                ])
                ext.libraries.append("pthread")

        super().build_extension(ext)


def _stage_csrc(repo_root: pathlib.Path, stage_dir: pathlib.Path) -> None:
    if stage_dir.exists():
        shutil.rmtree(stage_dir)
    stage_dir.mkdir(parents=True, exist_ok=True)
    ignore = shutil.ignore_patterns("*.o", "*.a", "*.so", "*.dylib", "*.dll", "*.su", "*.pyc", "__pycache__")
    shutil.copy2(repo_root / "CMakeLists.txt", stage_dir / "CMakeLists.txt")
    for dname in ("cmake", "include", "src"):
        src_d = repo_root / dname
        if src_d.is_dir():
            shutil.copytree(src_d, stage_dir / dname, ignore=ignore)


class BobcatSdist(_sdist):
    def run(self) -> None:
        stage_dir = HERE / "_csrc"
        created = False
        if not (stage_dir / "CMakeLists.txt").is_file():
            root = build_native.resolve_csrc_root()
            if root != stage_dir:
                _stage_csrc(root, stage_dir)
                created = True
        try:
            super().run()
        finally:
            if created and stage_dir.exists():
                shutil.rmtree(stage_dir, ignore_errors=True)


setup(
    ext_modules=[
        Extension(
            name="bobcat._libbobcat_ext",
            sources=["bobcat/_libbobcat_ext.c"],
            language="c",
        )
    ],
    cmdclass={"build_ext": BobcatBuildExt, "sdist": BobcatSdist},
)
