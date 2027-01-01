#!/usr/bin/env python3
"""Generate or verify src/soft_decision/generated/ebch_d22_powers.inc using pure big-integer 256th-root arithmetic."""

from __future__ import annotations
import argparse
from pathlib import Path
import sys


def exact_q64_floor(j: int) -> int:
    if j == 0:
        return 0
    # Target: greatest integer x >= 0 such that x^256 <= 2^(256*64 - j) = 2^(16384 - j)
    target = 1 << (16384 - j)
    lo = 1 << 63
    hi = (1 << 64) - 1
    while lo < hi:
        mid = (lo + hi + 1) >> 1
        if pow(mid, 256) <= target:
            lo = mid
        else:
            hi = mid - 1
    assert pow(lo, 256) <= target < pow(lo + 1, 256)
    return lo


def render_table() -> str:
    lines = [
        "/*",
        " * Bobcat (BOBCAT_2.0) — Exact Q64 floor table floor(2^(64 - j/256)) for j = 0..255",
        " * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.",
        " * SPDX-License-Identifier: BSD-3-Clause",
        " */",
    ]
    for j in range(256):
        lines.append(f"{exact_q64_floor(j)}ULL" + ("," if j < 255 else ""))
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="Verify checked-in table matches exact big-integer generator")
    ap.add_argument(
        "--out",
        type=Path,
        default=Path(__file__).resolve().parent.parent / "src/soft_decision/generated/ebch_d22_powers.inc",
    )
    args = ap.parse_args()
    expected = render_table()
    if args.check:
        actual = args.out.read_text(encoding="utf-8")
        if actual != expected:
            print(f"ERROR: {args.out} differs from exact big-integer table!", file=sys.stderr)
            return 1
        print(f"PASS: {args.out} verified bit-exact against 16,384-bit integer 256th-root oracle.")
        return 0
    args.out.write_text(expected, encoding="utf-8")
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
