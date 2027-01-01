# SPDX-License-Identifier: BSD-3-Clause
"""Draw the optional decoder comparison from the checked-in timing rows."""
import csv
from pathlib import Path

import matplotlib as mpl
mpl.use("Agg")
import matplotlib.pyplot as plt

ROOT = Path(__file__).resolve().parents[1]
data = {}
with (ROOT / "results/bobcat_companions.csv").open() as src:
    for row in csv.DictReader(src):
        n, k, batch = (int(row[key]) for key in ("n", "k", "batch"))
        method = row["method"]
        assert batch == (64 if method == "Int4" else 8192)
        speed = float(row["info_gbps"])
        assert abs(speed * float(row["elapsed_us"]) * 1000 / (batch * k) - 1) < 0.0001
        if method != "ENCODE":
            assert int(row["wrong_frames"]) == 0 and 0 <= float(row["bler"]) < 0.01
        assert method not in data.setdefault((n, k), {})
        data[n, k][method] = speed

# Show every shape with measurements from all four columns.
shapes = sorted(key for key, values in data.items()
                if {"Int4", "PHI4", "FAST4", "ENCODE"} <= values.keys())
assert len(shapes) == 9
ink, muted = "#112b43", "#456077"
fig = plt.figure(figsize=(13.2, 7.1), facecolor="white")
ax = fig.add_axes([0, 0, 1, 1], xlim=(0, 1320), ylim=(0, 710))
ax.axis("off")


def label(x, y, text, size=12, color=ink, weight="normal", align="left"):
    ax.text(x, y, text, fontsize=size, color=color, weight=weight,
            va="center", ha=align, family="DejaVu Sans")


label(37, 664, "Batch throughput by frame shape", 23, weight="bold")
label(1282, 664, "Information Gbps", 15, muted, "bold", "right")
label(37, 619, "Zen 5  •  1 core, 64 frames", 13, ink, "bold")
label(489, 619, "RTX PRO 6000 Blackwell  •  8,192 frames", 13, ink, "bold")
ax.plot([37, 453], [597, 597], color="#c0ced8")
ax.plot([489, 1282], [597, 597], color="#c0ced8")
label(37, 572, "Frame / message", 11, muted)
panels = [
    ("Int4", "Int4 decode", 220, 0.5, 3, "#5160a4"),
    ("PHI4", "PHI4 decode", 489, 11, 2, "#107674"),
    ("FAST4", "FAST4 decode", 754, 11, 2, "#007baf"),
    ("ENCODE", "Encode", 1020, 120, 1, "#a75114"),
]
for i, (n, k) in enumerate(shapes):
    y = 519 - i * 47
    if not i % 2:
        ax.axhspan(y - 22, y + 22, xmin=0.018, xmax=0.982, color="#f1f5f8")
    label(37, y, f"{n:,} / {k:,}", 11.5, weight="bold")
for code, header, x, limit, digits, color in panels:
    label(x, 572, header, 12, color, "bold")
    label(x + 230, 572, f"0–{limit}", 10.5, muted, align="right")
    for i, shape in enumerate(shapes):
        y = 519 - i * 47
        value = data[shape][code]
        assert 0 < value <= limit
        ax.barh(y, 163 * value / limit, left=x, height=17, color=color)
        label(x + 230, y, f"{value:.{digits}f}", 12, ink, "bold", "right")
label(37, 80, "Each column has its own scale. CPU includes packing. GPU includes transfers and starts with packed input for decoding.", 11, muted)
label(37, 45, "Decoders use separate operating points, each 0.5 dB above its estimated 1% block loss threshold. Rates include check bits.", 11, muted)
fig.savefig(ROOT / "docs/charts/bobcat_companions.png", dpi=160)
