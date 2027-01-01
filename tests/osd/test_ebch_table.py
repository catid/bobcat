# SPDX-License-Identifier: BSD-3-Clause
"""Check the default generator path and certify every Q64 floor."""
from pathlib import Path
import re
import subprocess
import sys


def test_ebch_table():
    root = Path(__file__).resolve().parents[2]
    generator = root / "tools/gen_ebch_d22_powers.py"
    subprocess.run([sys.executable, "-B", str(generator), "--check"], check=True)
    table = root / "src/soft_decision/generated/ebch_d22_powers.inc"
    values = [int(v) for v in re.findall(r"(\d+)ULL", table.read_text(encoding="utf-8"))]
    # 2**64 at index zero is represented by a sentinel.
    if len(values) != 256 or values[0] != 0:
        raise ValueError("Invalid Q64 floor table size or sentinel")
    for j, x in enumerate(values[1:], 1):
        if not x**256 <= 1 << (16384 - j) < (x + 1)**256:
            raise ValueError(f"Invalid Q64 floor at index {j}")


if __name__ == "__main__":
    test_ebch_table()
