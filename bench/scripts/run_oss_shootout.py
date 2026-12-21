#!/usr/bin/env python3
# Bobcat (BOBCAT_1.0) — Out-of-Tree License-Isolated Real SIMD & OSS Competitor Shootout Runner
# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

"""
Executes all 20 Bobcat vs. OSS competitor benchmark workloads on a pinned CPU core
(default: ripper core 58), verifies 100% bit-exact decoded payload SHA-256 parity
across all 64 frames per workload, enforces p99_ns >= median_ns over 512 single-call
rdtscp samples, and writes results/oss_competitors.csv.

Supports --bobcat-build-dir so libbobcat.so can be re-evaluated in ~5 seconds
without rebuilding out-of-tree competitors.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
from typing import Any


HEX40_RE = re.compile(r"^[0-9a-f]{40}$")

# Ordered benchmark plan:
# Each entry is (workload, [(adapter_bin, variant_or_none, is_primary_bobcat_b1), ...])
WORKLOAD_PLAN: list[tuple[str, list[tuple[str, str | None, bool]]]] = [
    (
        "viterbi_k7_1024_soft",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-libcorrect", None, False),
        ],
    ),
    (
        "wava_k9_64_soft",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-libcorrect", None, False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-aff3ct", "b1", False),
        ],
    ),
    (
        "ldpc_ft8_174_91_clean",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-ft8-lib", "bp", False),
            ("bobcat-bench-ft8-lib", "ldpc", False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_ft8_174_91_noisy",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-ft8-lib", "bp", False),
            ("bobcat-bench-ft8-lib", "ldpc", False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_datac0_256_112_clean",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-codec2", None, False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_datac0_256_112_noisy",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-codec2", None, False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_hra112_224_112_clean",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-codec2", None, False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_hra112_224_112_noisy",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-codec2", None, False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_tc128_128_64_clean",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "ldpc_tc128_128_64_noisy",
        [
            ("bobcat-bench-bobcat", "bp25", True),
            ("bobcat-bench-bobcat", "osd", False),
            ("bobcat-bench-aff3ct", "b1", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "golay_m17_24_12_soft",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-libm17", None, False),
            ("bobcat-bench-aff3ct", None, False),
        ],
    ),
    (
        "ebch_128_64_soft",
        [
            ("bobcat-bench-bobcat", "osd2", True),
            ("bobcat-bench-bobcat", "osd3", False),
            ("bobcat-bench-aff3ct", "chase", False),
            ("bobcat-bench-aff3ct", "inter", False),
        ],
    ),
    (
        "qr_format_30_5",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-zxing", None, False),
            ("bobcat-bench-quirc", None, False),
        ],
    ),
    (
        "rs_qr_26_19_hard",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-bobcat", "b64", False),
            ("bobcat-bench-zxing", None, False),
            ("bobcat-bench-quirc", None, False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-libcorrect", None, False),
        ],
    ),
    (
        "rs_qr_44_28_hard",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-bobcat", "b64", False),
            ("bobcat-bench-zxing", None, False),
            ("bobcat-bench-quirc", None, False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-libcorrect", None, False),
        ],
    ),
    (
        "rs_qr_44_28_soft",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-zxing", None, False),
            ("bobcat-bench-quirc", None, False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-libcorrect", None, False),
        ],
    ),
    (
        "rs_dm_60_36_hard",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-bobcat", "b64", False),
            ("bobcat-bench-libdmtx", None, False),
            ("bobcat-bench-zxing", None, False),
            ("bobcat-bench-ka9q", None, False),
            ("bobcat-bench-libcorrect", None, False),
        ],
    ),
    (
        "rs_cimbar_155_125_hard",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-bobcat", "b64", False),
            ("bobcat-bench-libcorrect", None, False),
            ("bobcat-bench-ka9q", None, False),
        ],
    ),
    (
        "rs_ccsds_255_223_hard",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-bobcat", "b64", False),
            ("bobcat-bench-ka9q", None, False),
        ],
    ),
    (
        "adsb_df17_112_2err",
        [
            ("bobcat-bench-bobcat", "default", True),
            ("bobcat-bench-dump1090", None, False),
        ],
    ),
]


def resolve_git_sha(repo_dir: Path) -> str:
    proc = subprocess.run(
        ["git", "-C", str(repo_dir), "rev-parse", "HEAD"],
        check=True,
        capture_output=True,
        text=True,
    )
    sha = proc.stdout.strip()
    if not HEX40_RE.match(sha):
        raise RuntimeError(f"Invalid 40-hex git SHA in {repo_dir}: {sha!r}")
    return sha


def detect_taskset_prefix(cpu: int) -> list[str]:
    if cpu < 0 or shutil.which("taskset") is None:
        return []
    online = os.cpu_count() or 1
    if cpu >= online:
        return []
    return ["taskset", "-c", str(cpu)]


def resolve_bobcat_source_root(libbobcat: Path, fallback_repo: Path) -> Path:
    build_dir = libbobcat.parent.resolve()
    cache_file = build_dir / "CMakeCache.txt"
    if cache_file.is_file():
        for line in cache_file.read_text(errors="replace").splitlines():
            if line.startswith("CMAKE_HOME_DIRECTORY:INTERNAL="):
                cand = Path(line.split("=", 1)[1].strip())
                if (cand / "include/bobcat/bobcat.h").is_file():
                    return cand
    parent_cand = build_dir.parent
    if (parent_cand / "include/bobcat/bobcat.h").is_file():
        return parent_cand
    return fallback_repo


def run_cmd_json(prefix: list[str], cmd: list[str]) -> dict[str, Any]:
    full = prefix + cmd
    proc = subprocess.run(full, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"Command failed (rc={proc.returncode}): {shlex.join(full)}\n"
            f"STDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
        )
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip().startswith("{")]
    if not lines:
        raise RuntimeError(f"No JSON output from: {shlex.join(full)}\nSTDOUT:\n{proc.stdout}")
    return json.loads(lines[-1])


def verify_build_manifest(
    sandbox: Path,
    libbobcat: Path,
    bobcat_sha: str,
    git_sha_resolver=resolve_git_sha,
) -> tuple[Path, dict[str, Any]]:
    """R2-P1-08 + R4-P1-03: Unconditionally verify schema-v2 manifest, libbobcat.so SHA-256,
    bobcat_git_sha, KA9Q libfec.so, and every competitor binary/archive/checkout."""
    bin_dir = sandbox / "bin"
    manifest_path = sandbox / "build_manifest.json"
    if not manifest_path.is_file():
        raise FileNotFoundError(
            f"Missing {manifest_path}; re-run bench/scripts/fetch_and_build_competitors.sh to emit build_manifest.json"
        )
    build_manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if build_manifest.get("schema_version") != 2:
        raise AssertionError(
            f"build_manifest.json schema_version={build_manifest.get('schema_version')!r} != 2; rebuild sandbox"
        )
    exp_bobcat_git_sha = str(build_manifest.get("bobcat_git_sha", "")).strip()
    if len(exp_bobcat_git_sha) != 40 or bobcat_sha != exp_bobcat_git_sha:
        raise AssertionError(
            f"bobcat git SHA drift vs build_manifest.json ({bobcat_sha} != {exp_bobcat_git_sha!r})"
        )
    exp_bobcat_adapter_sha = str(build_manifest.get("bobcat_adapter_bin_sha256", "")).strip()
    act_bobcat_adapter_sha = hashlib.sha256((bin_dir / "bobcat-bench-bobcat").read_bytes()).hexdigest()
    if len(exp_bobcat_adapter_sha) != 64 or exp_bobcat_adapter_sha != act_bobcat_adapter_sha:
        raise AssertionError(
            f"bobcat-bench-bobcat binary drift vs build_manifest.json ({act_bobcat_adapter_sha} != {exp_bobcat_adapter_sha!r})"
        )
    # R4-P1-03: Unconditionally verify the selected libbobcat.so digest regardless of path spelling!
    exp_libbobcat_path = str(build_manifest.get("libbobcat_so_path", "")).strip()
    exp_libbobcat_sha = str(build_manifest.get("libbobcat_so_sha256", "")).strip()
    if not exp_libbobcat_path or len(exp_libbobcat_sha) != 64:
        raise AssertionError("build_manifest.json missing mandatory libbobcat_so_path / libbobcat_so_sha256")
    act_libbobcat_sha = hashlib.sha256(libbobcat.read_bytes()).hexdigest()
    if act_libbobcat_sha != exp_libbobcat_sha:
        raise AssertionError(
            f"libbobcat.so digest drift vs build_manifest.json ({act_libbobcat_sha} != {exp_libbobcat_sha}; "
            f"selected={libbobcat}, manifest={exp_libbobcat_path})"
        )
    ka9q_so_path = sandbox / "build/ka9q/libfec.so"
    if not ka9q_so_path.is_file():
        raise FileNotFoundError(f"Missing KA9Q shared library {ka9q_so_path}")
    act_ka9q_so_sha = hashlib.sha256(ka9q_so_path.read_bytes()).hexdigest()
    exp_ka9q_so_sha = str(build_manifest.get("ka9q_libfec_so_sha256", "")).strip()
    if len(exp_ka9q_so_sha) != 64 or act_ka9q_so_sha != exp_ka9q_so_sha:
        raise AssertionError(
            f"KA9Q libfec.so drift vs build_manifest.json ({act_ka9q_so_sha} != {exp_ka9q_so_sha!r})"
        )
    manifest_adapters = build_manifest.get("competitor_adapters", {})
    if not isinstance(manifest_adapters, dict) or not manifest_adapters:
        raise AssertionError("build_manifest.json missing competitor_adapters")
    for bname, meta in manifest_adapters.items():
        bpath = bin_dir / bname
        if not bpath.is_file():
            raise FileNotFoundError(f"Missing competitor adapter binary {bpath}")
        act_bsha = hashlib.sha256(bpath.read_bytes()).hexdigest()
        if act_bsha != meta["bin_sha256"]:
            raise AssertionError(f"{bname}: bin_sha256 {act_bsha} != build_manifest.json {meta['bin_sha256']}")
        lib_rel = meta.get("lib_relpath", "")
        exp_lsha = meta.get("lib_sha256", "")
        if not lib_rel or len(exp_lsha) != 64:
            raise AssertionError(f"{bname}: missing lib_relpath/lib_sha256 in build_manifest.json")
        lpath = sandbox / lib_rel
        if not lpath.is_file():
            raise FileNotFoundError(f"{bname}: missing bound library artifact {lpath}")
        act_lsha = hashlib.sha256(lpath.read_bytes()).hexdigest()
        if act_lsha != exp_lsha:
            raise AssertionError(f"{bname}: {lib_rel} sha256 {act_lsha} != build_manifest.json {exp_lsha}")
        live_repo_sha = git_sha_resolver(sandbox / "deps" / meta["repo"])
        if live_repo_sha != meta["git_sha"]:
            raise AssertionError(f"{bname}: deps/{meta['repo']} HEAD {live_repo_sha} != build_manifest.json {meta['git_sha']}")
    return ka9q_so_path, manifest_adapters


def run_manifest_self_test() -> None:
    import tempfile
    with tempfile.TemporaryDirectory(prefix="bobcat_oss_st_") as td:
        sb = Path(td)
        (sb / "bin").mkdir(parents=True)
        (sb / "build/ka9q").mkdir(parents=True)
        (sb / "build_bobcat").mkdir(parents=True)
        (sb / "alt_build").mkdir(parents=True)
        (sb / "deps/ka9q-fec").mkdir(parents=True)

        bobcat_bytes = b"libbobcat-v101-test"
        adapter_bytes = b"adapter-bobcat"
        ka9q_bin_bytes = b"adapter-ka9q"
        ka9q_so_bytes = b"libfec-so"

        (sb / "build_bobcat/libbobcat.so").write_bytes(bobcat_bytes)
        (sb / "alt_build/libbobcat.so").write_bytes(bobcat_bytes)
        (sb / "alt_build/libbobcat_tampered.so").write_bytes(bobcat_bytes + b"X")
        (sb / "bin/bobcat-bench-bobcat").write_bytes(adapter_bytes)
        (sb / "bin/bobcat-bench-ka9q").write_bytes(ka9q_bin_bytes)
        (sb / "build/ka9q/libfec.so").write_bytes(ka9q_so_bytes)

        good_sha = "a" * 40
        dep_sha = "b" * 40
        base_manifest = {
            "schema_version": 2,
            "bobcat_git_sha": good_sha,
            "bobcat_adapter_bin_sha256": hashlib.sha256(adapter_bytes).hexdigest(),
            "libbobcat_so_path": str(sb / "build_bobcat/libbobcat.so"),
            "libbobcat_so_sha256": hashlib.sha256(bobcat_bytes).hexdigest(),
            "ka9q_libfec_so_sha256": hashlib.sha256(ka9q_so_bytes).hexdigest(),
            "competitor_adapters": {
                "bobcat-bench-ka9q": {
                    "repo": "ka9q-fec",
                    "git_sha": dep_sha,
                    "bin_sha256": hashlib.sha256(ka9q_bin_bytes).hexdigest(),
                    "lib_relpath": "build/ka9q/libfec.so",
                    "lib_sha256": hashlib.sha256(ka9q_so_bytes).hexdigest(),
                }
            },
        }
        (sb / "build_manifest.json").write_text(json.dumps(base_manifest), encoding="utf-8")
        fake_git = lambda _p: dep_sha

        # 1. Valid identical binary at alternate path succeeds
        verify_build_manifest(sb, sb / "alt_build/libbobcat.so", good_sha, fake_git)

        def _expect_fail(label: str, mut_manifest=None, lib_p=None, sha=good_sha) -> None:
            m = json.loads(json.dumps(base_manifest))
            if mut_manifest is not None:
                mut_manifest(m)
            (sb / "build_manifest.json").write_text(json.dumps(m), encoding="utf-8")
            try:
                verify_build_manifest(sb, lib_p or (sb / "build_bobcat/libbobcat.so"), sha, fake_git)
            except AssertionError:
                return
            raise RuntimeError(f"R4-P1-03 self-test failed to reject: {label}")

        # 2. Tampered libbobcat.so at a DIFFERENT path MUST FAIL (previously bypassed!)
        _expect_fail("different-path tampered libbobcat.so", lib_p=sb / "alt_build/libbobcat_tampered.so")
        # 3. Empty libbobcat_so_path / libbobcat_so_sha256 MUST FAIL
        _expect_fail("empty libbobcat_so_path", lambda m: m.__setitem__("libbobcat_so_path", ""))
        _expect_fail("empty libbobcat_so_sha256", lambda m: m.__setitem__("libbobcat_so_sha256", ""))
        # 4. Schema v1 MUST FAIL
        _expect_fail("schema_version=1", lambda m: m.__setitem__("schema_version", 1))
        # 5. Mismatched bobcat_git_sha MUST FAIL
        _expect_fail("bobcat_git_sha mismatch", sha="c" * 40)
    print("PASS: run_oss_shootout.py --self-test (R4-P1-03 unconditional manifest/digest/SHA checks verified)")


def main() -> int:
    repo_root = Path(__file__).resolve().parents[2]
    default_sandbox = Path(os.environ.get("BOBCAT_COMPETITORS_DIR", "/tmp/bobcat_competitors"))

    ap = argparse.ArgumentParser(description="Run Bobcat vs. OSS SIMD/Domain Competitor Shootout")
    ap.add_argument(
        "--bobcat-build-dir",
        type=Path,
        default=None,
        help="Directory containing libbobcat.so (default: <competitors-dir>/build_bobcat)",
    )
    ap.add_argument(
        "--libbobcat",
        type=Path,
        default=None,
        help="Explicit path to libbobcat.so (overrides --bobcat-build-dir)",
    )
    ap.add_argument(
        "--competitors-dir",
        type=Path,
        default=default_sandbox,
        help="Out-of-tree competitor build/vector sandbox (default: /tmp/bobcat_competitors)",
    )
    ap.add_argument(
        "--cpu",
        type=int,
        default=58,
        help="CPU core index for taskset pinning (default: 58; -1 to disable)",
    )
    ap.add_argument(
        "--out",
        type=Path,
        default=repo_root / "results/oss_competitors.csv",
        help="Output CSV path (default: results/oss_competitors.csv)",
    )
    ap.add_argument(
        "--skip-gen-vectors",
        action="store_true",
        help="Reuse existing vector banks in <competitors-dir>/vectors without regenerating",
    )
    ap.add_argument(
        "--self-test",
        action="store_true",
        help="Run negative manifest/digest/SHA tamper verification self-tests and exit",
    )
    args = ap.parse_args()
    if args.self_test:
        run_manifest_self_test()
        return 0

    sandbox = args.competitors_dir.resolve()
    bin_dir = sandbox / "bin"
    vec_dir = sandbox / "vectors"

    if args.libbobcat is not None:
        libbobcat = args.libbobcat.resolve()
    elif args.bobcat_build_dir is not None:
        libbobcat = (args.bobcat_build_dir / "libbobcat.so").resolve()
    else:
        libbobcat = (sandbox / "build_bobcat/libbobcat.so").resolve()

    if not (bin_dir / "bobcat-bench-bobcat").is_file():
        fetch_script = repo_root / "bench/scripts/fetch_and_build_competitors.sh"
        cmd = [str(fetch_script), "--competitors-dir", str(sandbox)]
        if args.bobcat_build_dir is not None or args.libbobcat is not None:
            cmd += ["--skip-bobcat", "--libbobcat", str(libbobcat)]
        subprocess.run(cmd, check=True)

    if not libbobcat.is_file():
        raise FileNotFoundError(f"libbobcat.so not found at {libbobcat}")

    bobcat_src_root = resolve_bobcat_source_root(libbobcat, repo_root)
    bobcat_sha = resolve_git_sha(bobcat_src_root)
    ka9q_so_path, manifest_adapters = verify_build_manifest(sandbox, libbobcat, bobcat_sha)
    cell_bounds = bobcat_src_root / "src/generated/cell_bounds.inc"
    if not cell_bounds.is_file():
        cell_bounds = repo_root / "src/generated/cell_bounds.inc"

    taskset_prefix = detect_taskset_prefix(args.cpu)
    pin_desc = shlex.join(taskset_prefix) if taskset_prefix else "unpinned"
    print(f"[shootout] libbobcat:   {libbobcat}")
    print(f"[shootout] bobcat SHA:  {bobcat_sha} (source: {bobcat_src_root})")
    print(f"[shootout] cell_bounds: {cell_bounds}")
    print(f"[shootout] CPU pin:     {pin_desc}")

    vec_dir.mkdir(parents=True, exist_ok=True)
    if not args.skip_gen_vectors:
        gen_cmd = [
            str(bin_dir / "bobcat-bench-bobcat"),
            "--libbobcat",
            str(libbobcat),
            "--cell-bounds",
            str(cell_bounds),
            "--gen-vectors",
            str(vec_dir),
        ]
        subprocess.run(taskset_prefix + gen_cmd, check=True)

    csv_rows: list[dict[str, Any]] = []
    summary_rows: list[tuple[str, str, float, float, str, float, float, float]] = []

    for workload, targets in WORKLOAD_PLAN:
        vec_file = vec_dir / f"{workload}.bin"
        if not vec_file.is_file():
            raise FileNotFoundError(f"Missing vector bank: {vec_file}")

        wl_records: list[tuple[dict[str, Any], bool, bool]] = []
        ref_decoded_sha: str | None = None
        bobcat_b1_median: float | None = None
        bobcat_b1_acc_median: float | None = None
        bobcat_b1_acc_frames: int = 0
        bobcat_b1_decoded_sha: str = ""
        bobcat_b1_acc_mask: str | None = None
        bobcat_b1_acc_samples: int = 0

        for bin_name, variant, is_primary_b1 in targets:
            is_bobcat = bin_name == "bobcat-bench-bobcat"
            cmd = [str(bin_dir / bin_name), "--workload", workload, "--vec", str(vec_file)]
            if variant is not None:
                cmd += ["--variant", variant]
            if is_bobcat:
                cmd += [
                    "--libbobcat",
                    str(libbobcat),
                    "--cell-bounds",
                    str(cell_bounds),
                    "--sha",
                    bobcat_sha,
                ]

            rec = run_cmd_json(taskset_prefix, cmd)
            if is_bobcat:
                rec["bin_sha256"] = hashlib.sha256(libbobcat.read_bytes()).hexdigest()
            elif bin_name == "bobcat-bench-ka9q":
                h_ka9q = hashlib.sha256((bin_dir / bin_name).read_bytes())
                h_ka9q.update(b"\0libfec.so\0")
                h_ka9q.update(ka9q_so_path.read_bytes())
                rec["bin_sha256"] = h_ka9q.hexdigest()
            else:
                rec["bin_sha256"] = hashlib.sha256((bin_dir / bin_name).read_bytes()).hexdigest()

            # Strict gate assertions
            if rec.get("workload") != workload:
                raise AssertionError(f"Workload mismatch: expected {workload}, got {rec.get('workload')}")
            if int(rec["frames_verified"]) != 64:
                raise AssertionError(f"{workload}/{rec['impl']}: frames_verified={rec['frames_verified']} != 64")
            acc_f = int(rec.get("accepted_frames", rec["frames_verified"]))
            rej_f = int(rec.get("rejected_frames", 0))
            wrg_f = int(rec.get("wrong_frames", 0))
            if acc_f + rej_f + wrg_f != 64 or acc_f <= 0:
                raise AssertionError(f"{workload}/{rec['impl']}: invalid frame counts {acc_f}/{rej_f}/{wrg_f}")
            if is_bobcat and wrg_f != 0:
                raise AssertionError(f"{workload}/{rec['impl']}: Bobcat wrong_frames={wrg_f} != 0!")
            is_noisy_wl = workload.endswith("_noisy")
            if not is_noisy_wl and (acc_f != 64 or rej_f != 0 or wrg_f != 0):
                raise AssertionError(f"{workload}/{rec['impl']}: expected 64/0/0 on clean workload, got {acc_f}/{rej_f}/{wrg_f}")
            rec["accepted_frames"] = acc_f
            rec["rejected_frames"] = rej_f
            rec["wrong_frames"] = wrg_f

            if int(rec["samples"]) != 512:
                raise AssertionError(f"{workload}/{rec['impl']}: samples={rec['samples']} != 512")

            p50 = float(rec["median_ns"])
            p99 = float(rec["p99_ns"])
            if not (p50 > 0.0 and p99 >= p50):
                raise AssertionError(f"{workload}/{rec['impl']}: invalid percentiles p50={p50}, p99={p99}")

            sha = str(rec["sha"]).lower()
            if not HEX40_RE.match(sha):
                raise AssertionError(f"{workload}/{rec['impl']}: invalid 40-hex SHA {sha!r}")
            if is_bobcat:
                if sha != bobcat_sha:
                    raise AssertionError(f"{workload}/{rec['impl']}: bobcat SHA {sha} != {bobcat_sha}")
            else:
                exp_comp_sha = manifest_adapters[bin_name]["git_sha"].lower()
                if sha != exp_comp_sha:
                    raise AssertionError(
                        f"{workload}/{rec['impl']}: adapter SHA {sha} != build_manifest.json {exp_comp_sha}"
                    )

            dec_sha = str(rec["decoded_sha256"]).lower()
            if len(dec_sha) != 64:
                raise AssertionError(f"{workload}/{rec['impl']}: invalid decoded_sha256 {dec_sha!r}")
            if acc_f == 64 and wrg_f == 0:
                if ref_decoded_sha is None:
                    ref_decoded_sha = dec_sha
                elif dec_sha != ref_decoded_sha:
                    raise AssertionError(
                        f"DECODED MESSAGE MISMATCH on {workload}: "
                        f"{rec['impl']} produced {dec_sha}, expected {ref_decoded_sha}"
                    )

            raw_acc_samples = int(rec.get("accepted_samples", 0) or 0)
            raw_samples = int(rec["samples"])
            raw_acc_p50 = rec.get("accepted_median_ns")
            raw_acc_p99 = rec.get("accepted_p99_ns")
            raw_acc_mask = rec.get("accepted_mask")
            frames_v = int(rec["frames_verified"])
            batch_v = int(rec["batch"])
            valid_mask: str | None = None
            if isinstance(raw_acc_mask, str):
                exp_hex_len = ((frames_v + 7) // 8) * 2
                m_low = raw_acc_mask.lower()
                if len(m_low) == exp_hex_len and all(c in "0123456789abcdef" for c in m_low):
                    mask_bytes = bytes.fromhex(m_low)
                    popcnt = sum(b.bit_count() for b in mask_bytes)
                    if popcnt == acc_f:
                        valid_mask = m_low
            # R5-P1-05: Enforce exact schedule-derived accepted_samples (uniform s % F on B=1,
            # or all samples on fully accepted B=F batches) before publishing split accepted percentiles.
            if frames_v <= 0 or raw_samples <= 0 or (raw_samples % frames_v) != 0:
                raise AssertionError(
                    f"{workload}/{rec['impl']}: samples={raw_samples} must be a positive multiple of frames_verified={frames_v}"
                )
            if batch_v == 1:
                exp_acc_samples: int | None = acc_f * (raw_samples // frames_v)
            elif batch_v == frames_v:
                exp_acc_samples = raw_samples if (acc_f == frames_v and rej_f == 0 and wrg_f == 0) else 0
            else:
                exp_acc_samples = None
            if (
                raw_acc_p50 is not None
                and raw_acc_p99 is not None
                and exp_acc_samples is not None
                and exp_acc_samples > 0
                and raw_acc_samples == exp_acc_samples
                and valid_mask is not None
            ):
                acc_p50: float | None = float(raw_acc_p50)
                acc_p99: float | None = float(raw_acc_p99)
                if not (acc_p50 > 0.0 and acc_p99 >= acc_p50):
                    raise AssertionError(
                        f"{workload}/{rec['impl']}: invalid accepted percentiles {acc_p50}/{acc_p99}"
                    )
            else:
                acc_p50 = None
                acc_p99 = None
            rec["accepted_median_ns"] = acc_p50
            rec["accepted_p99_ns"] = acc_p99
            rec["accepted_mask_valid"] = valid_mask
            rec["accepted_samples_valid"] = raw_acc_samples if (acc_p50 is not None) else 0

            if is_primary_b1:
                bobcat_b1_median = p50
                bobcat_b1_acc_median = acc_p50
                bobcat_b1_acc_frames = acc_f
                bobcat_b1_decoded_sha = dec_sha
                bobcat_b1_acc_mask = valid_mask
                bobcat_b1_acc_samples = raw_acc_samples

            wl_records.append((rec, is_bobcat, is_primary_b1))

        assert bobcat_b1_median is not None and bobcat_b1_median > 0.0

        best_oss_b1: tuple[str, float, float] | None = None
        bobcat_p99 = 0.0
        bobcat_impl = ""
        for rec, is_bobcat, is_primary_b1 in wl_records:
            p50 = float(rec["median_ns"])
            p99 = float(rec["p99_ns"])
            acc_p50 = rec["accepted_median_ns"]
            acc_p99 = rec["accepted_p99_ns"]
            acc_f = int(rec["accepted_frames"])
            batch = int(rec["batch"])
            # R4-P1-12: Require exact accepted-frame bitmask, measured sample count, frame identity, and split accepted timing
            matched_outcomes = (
                acc_f == bobcat_b1_acc_frames
                and int(rec["wrong_frames"]) == 0
                and str(rec["decoded_sha256"]).lower() == bobcat_b1_decoded_sha
                and rec["accepted_mask_valid"] is not None
                and rec["accepted_mask_valid"] == bobcat_b1_acc_mask
                and int(rec["accepted_samples_valid"]) > 0
                and int(rec["accepted_samples_valid"]) == bobcat_b1_acc_samples
                and acc_p50 is not None
                and bobcat_b1_acc_median is not None
            )
            speedup = round(p50 / bobcat_b1_median, 3)
            matched_speedup = round(acc_p50 / bobcat_b1_acc_median, 3) if matched_outcomes else None

            if is_primary_b1:
                bobcat_p99 = p99
                bobcat_impl = str(rec["impl"])
            if not is_bobcat and batch == 1:
                if best_oss_b1 is None or p50 < best_oss_b1[1]:
                    best_oss_b1 = (str(rec["impl"]), p50, p99)

            csv_rows.append(
                {
                    "workload": workload,
                    "impl": rec["impl"],
                    "is_bobcat": 1 if is_bobcat else 0,
                    "batch": batch,
                    "simd_isa": rec["simd_isa"],
                    "license": rec["license"],
                    "repo": rec["repo"],
                    "sha": str(rec["sha"]).lower(),
                    "bin_sha256": str(rec["bin_sha256"]).lower(),
                    "frames_verified": int(rec["frames_verified"]),
                    "accepted_frames": int(rec["accepted_frames"]),
                    "rejected_frames": int(rec["rejected_frames"]),
                    "wrong_frames": int(rec["wrong_frames"]),
                    "samples": int(rec["samples"]),
                    "median_ns": f"{p50:.1f}",
                    "p99_ns": f"{p99:.1f}",
                    "accepted_median_ns": f"{acc_p50:.1f}" if acc_p50 is not None else "NA",
                    "accepted_p99_ns": f"{acc_p99:.1f}" if acc_p99 is not None else "NA",
                    "cycles_p50": f"{float(rec['cycles_p50']):.1f}",
                    "bobcat_b1_attempted_speedup_x": f"{speedup:.3f}",
                    "matched_accepted_speedup_x": f"{matched_speedup:.3f}" if matched_speedup is not None else "NA",
                    "decoded_sha256": str(rec["decoded_sha256"]).lower(),
                }
            )

        if best_oss_b1 is not None:
            summary_rows.append(
                (
                    workload,
                    bobcat_impl,
                    bobcat_b1_median,
                    bobcat_p99,
                    best_oss_b1[0],
                    best_oss_b1[1],
                    best_oss_b1[2],
                    best_oss_b1[1] / bobcat_b1_median,
                )
            )

    args.out.parent.mkdir(parents=True, exist_ok=True)
    fieldnames = [
        "workload",
        "impl",
        "is_bobcat",
        "batch",
        "simd_isa",
        "license",
        "repo",
        "sha",
        "bin_sha256",
        "frames_verified",
        "accepted_frames",
        "rejected_frames",
        "wrong_frames",
        "samples",
        "median_ns",
        "p99_ns",
        "accepted_median_ns",
        "accepted_p99_ns",
        "cycles_p50",
        "bobcat_b1_attempted_speedup_x",
        "matched_accepted_speedup_x",
        "decoded_sha256",
    ]
    with args.out.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames, lineterminator="\n")
        writer.writeheader()
        writer.writerows(csv_rows)

    print(f"\n[shootout] Wrote {len(csv_rows)} verified rows across {len(WORKLOAD_PLAN)} workloads -> {args.out}\n")
    print("| Workload | Bobcat (B=1) | Bobcat p50 / p99 (ns) | Fastest B=1 OSS Competitor | OSS p50 / p99 (ns) | Bobcat B=1 Attempted Speedup |")
    print("| :--- | :--- | ---: | :--- | :--- | ---: |")
    for wl, b_impl, b_p50, b_p99, o_impl, o_p50, o_p99, sp in summary_rows:
        print(
            f"| `{wl}` | `{b_impl}` | `{b_p50:.1f}` / `{b_p99:.1f}` | "
            f"`{o_impl}` | `{o_p50:.1f}` / `{o_p99:.1f}` | **`{sp:.2f}x`** |"
        )

    return 0


if __name__ == "__main__":
    sys.exit(main())
