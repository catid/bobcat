# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Self-contained setuptools build for bobcat-fec (_libbobcat.so + _libbobcat_ext)."""

from __future__ import annotations

import os
import pathlib
import platform
import shlex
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
    "-mno-fma",
    "-mno-f16c",
    "-mno-aes",
    "-mno-pclmul",
    "-mno-vaes",
    "-mno-vpclmulqdq",
    "-mno-bmi",
    "-mno-bmi2",
    "-mno-lzcnt",
    "-mno-popcnt",
    "-mno-movbe",
    "-mno-adx",
]

_ARM64_BASELINE_FLAGS = [
    "-mcpu=generic" if sys.platform in ("darwin", "ios") else "-mno-outline-atomics",
    "-march=armv8-a+nosimd+nocrypto",
    "-mgeneral-regs-only",
]


def _scrub_compiler_tokens(tokens: list[str]) -> list[str]:
    expanded: list[str] = []
    for idx, tok in enumerate(tokens):
        if idx == 0 and " " in tok and not pathlib.Path(tok).exists():
            expanded.extend(shlex.split(tok))
        else:
            expanded.append(tok)
    out: list[str] = []
    for tok in expanded:
        if any(
            tok == p or tok.startswith(p + "=")
            for p in ("-march=native", "-mcpu=native", "-mtune=native", "-flto", "-ffast-math", "-Ofast")
        ):
            continue
        out.append(tok)
    return out


def _compiler_probe_prefix(compiler_so: list[str]) -> list[str]:
    prefix: list[str] = []
    for tok in compiler_so:
        if tok.startswith(("-Wl,", "-l", "-L")) or tok in ("-shared", "-bundle"):
            continue
        prefix.append(tok)
    return prefix or ["cc"]


def _require_c_flags(
    compiler_cmd: list[str],
    mandatory_flags: list[str],
    scratch_dir: pathlib.Path,
    *,
    is_clang_cl: bool = False,
) -> list[str]:
    scratch_dir.mkdir(parents=True, exist_ok=True)
    probe_c = scratch_dir / "_flag_probe.c"
    probe_o = scratch_dir / ("_flag_probe.obj" if is_clang_cl else "_flag_probe.o")
    probe_c.write_text("int bobcat_py_probe(void) { return 0; }\n", encoding="utf-8")
    if is_clang_cl:
        cmd = [*compiler_cmd, *mandatory_flags, "/WX", "/c", str(probe_c), f"/Fo{probe_o}"]
    else:
        cmd = [*compiler_cmd, *mandatory_flags, "-Werror", "-c", str(probe_c), "-o", str(probe_o)]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if res.returncode != 0:
        detail = (res.stderr or res.stdout or "").strip()
        raise RuntimeError(
            f"Compiler {compiler_cmd!r} failed mandatory BOBCAT_1.0 baseline flags {mandatory_flags!r}: {detail}"
        )
    return list(mandatory_flags)


_MSVC_LTO_FLAG_TOKENS = {"/gl", "-gl", "/ltcg", "-ltcg", "/clang:-flto", "-flto"}


def _scrub_msvc_lto_flags(flags: list[str]) -> list[str]:
    out: list[str] = []
    for tok in flags:
        low = tok.strip().lower()
        if low in _MSVC_LTO_FLAG_TOKENS or low.startswith("/ltcg:") or low.startswith("-ltcg:") or low.startswith("/clang:-flto=") or low.startswith("-flto="):
            continue
        out.append(tok)
    return out


def _resolve_requested_clang_cl(env: dict[str, str] | None = None) -> str:
    return build_native.resolve_windows_clang_cl(env)


def _configure_msvc_clang_cl(
    compiler_obj: object,
    env: dict[str, str] | None = None,
    resolved_clang_cl: str | None = None,
) -> tuple[bool, str]:
    init_fn = getattr(compiler_obj, "initialize", None)
    if callable(init_fn) and not getattr(compiler_obj, "initialized", False):
        init_fn()
    requested_clang_cl = (
        _resolve_requested_clang_cl(env)
        if resolved_clang_cl is None
        else resolved_clang_cl
    )
    cc_exe = str(getattr(compiler_obj, "cc", "") or "")
    base = pathlib.Path(cc_exe).name.lower()
    is_clang = "clang-cl" in base
    if requested_clang_cl:
        cc_exe = requested_clang_cl
        setattr(compiler_obj, "cc", cc_exe)
        is_clang = True
    elif not is_clang and cc_exe:
        try:
            res = subprocess.run([cc_exe, "--version"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            if res.returncode == 0 and "clang" in (res.stdout + res.stderr).lower():
                is_clang = True
        except OSError:
            pass
    if is_clang:
        # R3-P0-02: Mutate option lists IN PLACE so setuptools' cached _ldflags references stay scrubbed!
        for attr in (
            "compile_options",
            "compile_options_debug",
            "ldflags_shared",
            "ldflags_shared_debug",
            "ldflags_exe",
            "ldflags_exe_debug",
            "ldflags_static",
            "ldflags_static_debug",
        ):
            cur = getattr(compiler_obj, attr, None)
            if isinstance(cur, list):
                cur[:] = _scrub_msvc_lto_flags(cur)
        cached_ldflags = getattr(compiler_obj, "_ldflags", None)
        if isinstance(cached_ldflags, dict):
            for val in cached_ldflags.values():
                if isinstance(val, list):
                    val[:] = _scrub_msvc_lto_flags(val)
    return is_clang, cc_exe


class BobcatBuildExt(build_ext):
    def run(self) -> None:
        super().run()
        if self.inplace:
            for fname in (
                build_native.shared_lib_filename(),
                build_native.soft_decision_shared_lib_filename(),
            ):
                build_lib_pkg = pathlib.Path(self.build_lib) / "bobcat" / fname
                src_pkg_dst = HERE / "bobcat" / fname
                if build_lib_pkg.is_file():
                    shutil.copy2(build_lib_pkg, src_pkg_dst)

    def build_extension(self, ext: Extension) -> None:
        csrc_root = build_native.resolve_csrc_root()
        build_temp = pathlib.Path(self.build_temp).resolve()
        cmake_bdir = build_temp / "cmake_bobcat"
        ext_fullpath = pathlib.Path(self.get_ext_fullpath(ext.name)).resolve()
        ext_pkg_dir = ext_fullpath.parent

        win_clang_cl = build_native.resolve_windows_clang_cl() if os.name == "nt" else None
        build_native.build_shared_lib(
            csrc_root=csrc_root,
            build_dir=cmake_bdir,
            out_dir=ext_pkg_dir,
            resolved_win_clang_cl=win_clang_cl,
        )

        ext.include_dirs.append(str(csrc_root / "include"))

        if hasattr(self.compiler, "compiler_so") and isinstance(self.compiler.compiler_so, list):
            self.compiler.compiler_so = _scrub_compiler_tokens(list(self.compiler.compiler_so))
        if hasattr(self.compiler, "linker_so") and isinstance(self.compiler.linker_so, list):
            self.compiler.linker_so = _scrub_compiler_tokens(list(self.compiler.linker_so))

        mach = platform.machine().lower()
        if os.name == "nt" and getattr(self.compiler, "compiler_type", "") == "msvc":
            is_clang_cl, cc_exe = _configure_msvc_clang_cl(self.compiler, resolved_clang_cl=win_clang_cl)
            if not is_clang_cl:
                raise RuntimeError(
                    "Native MSVC cl.exe cannot enforce BOBCAT_1.0 per-TU ISA isolation "
                    "(-mno-sse/-mno-sse2 baseline). Build with clang-cl (set CC=clang-cl CXX=clang-cl) "
                    "or MinGW-w64 GCC/Clang."
                )
            cl_flags = ["/std:c11", "/O2", "/DNDEBUG", "/W4", "/WX", "/clang:-fno-lto"]
            if mach in ("x86_64", "amd64"):
                cl_flags.extend(f"/clang:{f}" for f in _X86_BASELINE_FLAGS)
            elif mach in ("aarch64", "arm64", "arm64e"):
                cl_flags.extend(f"/clang:{f}" for f in _ARM64_BASELINE_FLAGS)
            opt_attr = "compile_options_debug" if self.debug else "compile_options"
            base_opts = list(getattr(self.compiler, opt_attr, []) or [])
            _require_c_flags([cc_exe], base_opts + cl_flags, build_temp, is_clang_cl=True)
            ext.extra_compile_args.extend(cl_flags)
        else:
            raw_cc = list(getattr(self.compiler, "compiler_so", ["cc"]))
            cc_cmd = _compiler_probe_prefix(_scrub_compiler_tokens(raw_cc))
            mandatory = [
                "-std=c11",
                "-O3",
                "-DNDEBUG",
                "-fno-lto",
                "-fvisibility=hidden",
                "-Wall",
                "-Wextra",
                "-Werror",
            ]
            if mach in ("x86_64", "amd64"):
                mandatory.extend(_X86_BASELINE_FLAGS)
            elif mach in ("aarch64", "arm64", "arm64e"):
                mandatory.extend(_ARM64_BASELINE_FLAGS)

            ext.extra_compile_args.extend(_require_c_flags(cc_cmd, mandatory, build_temp))

            if sys.platform != "darwin" and os.name != "nt":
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
    for exp_name in ("exports.txt", "soft_decision_exports.txt"):
        exports_src = repo_root / "abi" / exp_name
        if exports_src.is_file():
            (stage_dir / "abi").mkdir(parents=True, exist_ok=True)
            shutil.copy2(exports_src, stage_dir / "abi" / exp_name)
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
