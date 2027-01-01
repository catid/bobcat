#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Verify the complete Windows x64 release compilation database."""

import json
from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[1]
TAIL = "aes pclmul vaes vpclmulqdq bmi bmi2 lzcnt popcnt movbe adx".split()


def flags(target):
    result = {"-march=x86-64", *("-mno-" + name for name in TAIL)}
    result.add("-mgfni" if target.endswith("_gfni") else "-mno-gfni")
    if target in ("bobcat_sd_core_obj", "bobcat_fec_core_obj"):
        result.update("-mno-" + f for f in "mmx sse sse2 ssse3 sse4.1 sse4.2 avx avx2 avx512f fma f16c".split())
    elif target.endswith("_ssse3"):
        result.update(("-mssse3", "-mno-sse4.1", "-mno-sse4.2", "-mno-avx", "-mno-avx2", "-mno-avx512f"))
    elif target.endswith(("_avx2", "_avx2_gfni")):
        result.update(("-mavx2", "-mno-fma", "-mno-f16c", "-mno-avx512f"))
    elif target.endswith(("_avx512", "_avx512_gfni")):
        result.update(("-mavx512f", "-mavx512bw", "-mavx512vl", "-mno-avx512dq"))
        if target == "bobcat_fec_k_avx512":
            result.add("-mprefer-vector-width=256")
    else:
        raise ValueError(f"Unexpected production target {target}")
    return result


def check(entries, manifest):
    expected = {src: manifest["production_tu_targets"][src] for group in
                ("required_production_tus", "required_production_tus_x86_64") for src in manifest[group]}
    seen = set()
    production_dirs = {f"CMakeFiles/{target}.dir/" for target in expected.values()}
    for record in entries:
        # Check the target even for generated sources outside the checkout.
        args = record.get("arguments") or re.findall(r'(?:[^\s"]|"[^"]*")+', record["command"])
        tokens = [re.sub(r'^-clang:', '/clang:', arg.replace('"', '')) for arg in args]
        outputs = [record["output"]] if record.get("output") else []
        for i, token in enumerate(tokens):
            if token.startswith(("/Fo", "-Fo")):
                outputs.append(token[3:] or tokens[i + 1])
        path = Path(record["directory"]) / record["file"]
        try:
            src = path.resolve().relative_to(ROOT).as_posix()
        except ValueError:
            src = None
        if not src or not src.startswith("src/"):
            if any(d in out.replace("\\", "/") for out in outputs for d in production_dirs):
                raise ValueError(f"Unexpected production source {path}")
            continue
        if src not in expected or src in seen:
            raise ValueError(f"Unexpected or duplicate release source {src}")
        seen.add(src)
        target = expected[src]
        for token in tokens:
            if token == "/clang:" or token.startswith("-m") or token.lower().startswith(("/arch:", "-arch:")):
                raise ValueError(f"{src} has invalid compiler switch {token}")
        if not outputs or any(f"CMakeFiles/{target}.dir/" not in out.replace("\\", "/") for out in outputs):
            raise ValueError(f"{src} must compile into {target}, got {outputs}")
        actual = {t[7:] for t in tokens if t.startswith("/clang:-m")}
        required = flags(target)
        if actual != required:
            raise ValueError(f"{src} missing {sorted(required - actual)}, unexpected {sorted(actual - required)}")
    if seen != expected.keys():
        raise ValueError(f"Missing production sources {sorted(expected.keys() - seen)}")
    return len(seen)


def self_test():
    src = "src/fec/api.cpp"
    target = "bobcat_fec_core_obj"
    manifest = {"production_tu_targets": {src: target}, "required_production_tus": [src],
                "required_production_tus_x86_64": []}
    output = f"CMakeFiles\\{target}.dir\\api.cpp.obj"
    args = ["clang-cl", "/Fo" + output] + ["/clang:" + f for f in sorted(flags(target))]
    entry = {"directory": str(ROOT), "file": src, "arguments": args}
    check([entry], manifest)
    check([{"directory": str(ROOT), "file": src, "command": " ".join(args)}], manifest)
    check([dict(entry, arguments=[a.replace("/clang:", "-clang:") for a in args])], manifest)
    for invalid in ([], [entry, entry],
                    [entry, dict(entry, file="tests/generated.cpp")],
                    [entry, dict(entry, file="../generated.cpp")],
                    [dict(entry, arguments=args + ["-clang:-mavx"])], [dict(entry, output="wrong.obj")],
                    [dict(entry, arguments=args[:-1])], [dict(entry, arguments=args + ["/clang:"])],
                    [dict(entry, arguments=args + ["/arch:AVX"])],
                    [dict(entry, arguments=args + ["/clang:-mavx512f"])]):
        try:
            check(invalid, manifest)
        except ValueError:
            continue
        raise ValueError("Invalid clang-cl test fixture passed")


if __name__ == "__main__":
    self_test()
    data = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    inventory = json.loads((ROOT / "scripts/reachability.json").read_text(encoding="utf-8"))
    print(f"Verified {check(data, inventory)} Windows x64 translation units and ISA flags")
