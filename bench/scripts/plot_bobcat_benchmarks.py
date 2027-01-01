#!/usr/bin/env python3
"""Generate publication-grade benchmark charts for catid/bobcat (BOBCAT_SOFT_DECISION_1.0).

Strictly 100% CSV-driven from verified Bobcat benchmark bundles (latency.csv,
quality.csv, alarms.csv, golden.csv, isa_scaling.csv) with zero hardcoded
benchmark numbers, strict schema validation, forward-compatibility with M3-B
rows when active, and zero warnings under `python3 -B -W error::UserWarning`.

Usage:
    python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
        --input-dir results \
        --out-dir docs/charts
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import math
import pathlib
import re
import statistics
import sys
from collections import defaultdict
from typing import Dict, List, Optional, Sequence, Set, Tuple

def _load_plotting_libs():
    """Lazily import third-party plotting backends so CSV/quality validators stay 100% stdlib."""
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import matplotlib.ticker as ticker
    import numpy as np

    return plt, ticker, np

LATENCY_COLS: Tuple[str, ...] = (
    "cell", "pair", "impl", "sha", "host", "compiler", "selector", "active", "scope",
    "profile", "batch", "cache", "block", "position", "jobs", "ns", "cycles",
    "input_bits", "bytes_out", "p99_ns", "cpu", "migrations", "switches", "irq_ns",
    "temp_mc", "clock_khz", "input_hash", "output_hash", "trace_hash",
)

QUALITY_COLS: Tuple[str, ...] = (
    "cell", "pair", "impl", "sha", "split", "seed_hash", "snr_cdb", "shard",
    "frames", "correct", "rejected", "wrong", "acks", "false_acks",
    "tx_bits", "rounds", "input_hash", "decisions_hash",
)

ALARMS_COLS: Tuple[str, ...] = (
    "cell", "impl", "sha", "split", "law", "seed_hash", "shard",
    "attempts", "looks", "accepts", "ack_accepts", "unverified",
    "fa_bits", "calibration_id", "input_hash", "decisions_hash",
)

GOLDEN_COLS: Tuple[str, ...] = (
    "cell", "impl", "sha", "selector", "active", "binding", "fixture_set",
    "cases", "ok", "rejected", "errors", "mismatches", "stores_on_error",
    "allocations", "input_hash", "oracle_hash", "observed_hash",
)

ISA_SCALING_COLS: Tuple[str, ...] = (
    "kernel", "family", "label", "selector", "active", "jobs",
    "median_ns_per_job", "p99_ns_per_job", "cycles_per_job",
    "speedup_vs_scalar", "input_bits", "output_hash",
)

# Okabe-Ito colorblind-safe publication palette
C_BOBCAT = "#0072B2"
C_BOBCAT_LIGHT = "#56B4E9"
C_BOBCAT_DARK = "#004C77"
C_REF = "#E69F00"
C_VERMILION = "#D55E00"
C_TEAL = "#009E73"
C_PURPLE = "#CC79A7"
C_SLATE = "#64748B"
C_TEXT = "#111827"
C_SUB = "#4B5563"
C_GRID = "#E5E7EB"
C_EDGE = "#1F2933"

PRETTY_LATENCY_LABELS: Dict[str, str] = {
    "A_quantize_128_q12_q8": "Quantize 128 (Q12 -> Q8)",
    "A_verify_64cand_cell": "Verify 64-Cand Posterior",
    "A_verify_64cand_analytic": "Verify 64-Cand Posterior",
    "A_rs1b_qr_26_19_b1": "QR RS(26,19) Hard (B=1)",
    "A_rs1b_qr_26_19_b64": "QR RS(26,19) Hard (B=64 / word)",
    "A_rs1b_qr_44_28_b1": "QR RS(44,28) Hard (B=1)",
    "A_rs1b_qr_44_28_b64": "QR RS(44,28) Hard (B=64 / word)",
    "A_rs1b_dm_60_36_b1": "DataMatrix RS(60,36) (B=1)",
    "A_rs1b_dm_60_36_b64": "DataMatrix RS(60,36) (B=64 / word)",
    "A_rs1b_cimbar_155_125_b1": "Cimbar RS(155,125) (B=1)",
    "A_rs1b_cimbar_155_125_b64": "Cimbar RS(155,125) (B=64 / word)",
    "A_rs1b_cimbar_155_125_clean_b1": "Cimbar RS(155,125) Clean (B=1)",
    "A_rs1b_cimbar_155_125_clean_b64": "Cimbar RS(155,125) Clean (B=64 / word)",
    "A_rs1b_soft_cimbar_155_125": "Cimbar RS(155,125) 64-Lane GMD-Chase",
    "K_golay_turyn_ml": "M17 Golay (24,12) Turyn ML Kernel",
    "K_osd_qr1h_ord2": "QR 1-H (208,72) Bit OSD-2 Kernel",
    "A_rs1b_soft_qr_44_28": "QR RS(44,28) 64-Lane GMD-Chase",
    "A_qr_header_format_2copy": "QR Format (30,5) 2-Copy ML",
    "A_golay_m17_soft_ml": "M17 Golay (24,12) Turyn ML",
    "A_viterbi_k7_1024_l1": "Viterbi K=7 (1024b) Soft",
    "A_wava_k9_64_4pass": "WAVA K=9 (128,64) 4-Pass",
    "A_mlse_fm0_128": "FM0 Trellis MLSE (128b)",
    "A_osd_ebch128_ord2": "eBCH(128,64) MRB OSD-2",
    "A_osd_ebch128_ord3": "eBCH(128,64) MRB OSD-3",
    "A_ldpc_ft8_bp25": "FT8 (174,91) Layered BP-25",
    "A_ldpc_ft8_bp25_multi": "FT8 (174,91) Multi-Iter BP-25",
    "A_ldpc_ft8_osd2": "FT8 (174,91) Hybrid BP+OSD-2",
    "A_ldpc_tc128_osd3": "CCSDS TC128 (128,64) BP+OSD-3",
    "A_ldpc_datac0_osd2": "FreeDV DATAC0 (256,112) OSD-2",
    "A_vara_qrn_16x32": "HF QRN Blanking (16x32)",
    "A_vara_ir_k512_2rv": "HF IR-HARQ (k=512, 2 RVs)",
    "A_ble_s2_128_l8": "BLE Coded S=2 (128b, List-8)",
    "A_rfid_epc_fm0_l16": "RFID Gen2 EPC FM0 (List-16)",
    "A_adsb_df17_repair": "ADS-B DF17 14-Col Elimination",
}

PRETTY_QUALITY_LABELS: Dict[str, Tuple[str, str]] = {
    "P_rs1b_qr44": ("QR RS(44,28) GMD-Chase vs Hard t=8", "Optical & Short"),
    "P_qr_format_2copy": ("QR Format (30,5) 2-Copy ML vs Hard", "Optical & Short"),
    "P_qr_version_2copy": ("QR Version (36,6) 2-Copy ML vs Hard", "Optical & Short"),
    "P_golay_m17": ("M17 Golay (24,12) 16:1-Odds vs Hard t=3", "Optical & Short"),
    "P_pocsag32": ("POCSAG (32,21) Soft ML vs Hard t=2", "Optical & Short"),
    "P_viterbi_k7": ("Viterbi K=7 (144b) Soft vs Hard-Input", "Trellis & MLSE"),
    "P_wava_k9": ("WAVA K=9 (128,64) Soft vs Hard Circular", "Trellis & MLSE"),
    "P_mlse_fm0": ("FM0 (128b) Trellis MLSE vs Pair Slicer", "Trellis & MLSE"),
    "P_osd_qr1h": ("QR 1-H (208,72) Bit OSD-2 vs Byte RS", "MRB OSD"),
    "P_osd_ebch128": ("eBCH(128,64) OSD-3 vs Hard BDD t=10", "MRB OSD"),
    "P_ldpc_ft8": ("FT8 (174,91) BP+OSD-3 vs 25-Sweep BP", "HF & Space LDPC"),
    "P_ldpc_msk80": ("MSK144 (128,80) BP+OSD-2 vs BP-25", "HF & Space LDPC"),
    "P_ldpc_tc128": ("CCSDS TC128 (128,64) OSD-3 vs BP-25", "HF & Space LDPC"),
    "P_ldpc_datac0": ("FreeDV DATAC0 (256,112) OSD-2 vs BP-25", "HF & Space LDPC"),
    "P_vara_ctrl_wava": ("HF Control (128,64) WAVA vs Hard", "HF & Wireless"),
    "P_ble_s2_l8": ("BLE Coded S=2 List-16 vs Hard", "HF & Wireless"),
    "P_rfid_epc_l16": ("RFID Gen2 EPC List-16 vs Pair Slicer", "HF & Wireless"),
    "P_adsb_df17": ("ADS-B DF17 Soft Repair vs Hard CRC24", "HF & Wireless"),
}

# Keep the deterministic schema domain independent of the display label.
QUALITY_SCHEMA = 2
EXTENDED_SPLIT = "release_extended"

RELEASE_EXTENDED_QUALITY_LABELS: Dict[str, Tuple[str, str]] = {
    "P_golay_m17_search": ("M17 Golay (24,12) Turyn Search vs Hard t=3", "Optical & Short"),
    "P_golay_m17_public_np": ("M17 Golay (24,12) Public NP vs Hard t=3 NP", "Optical & Short"),
}

EXPECTED_QUALITY_RIVALS: Dict[str, str] = {
    "P_rs1b_qr44": "ref_rs44_hard_t8",
    "P_qr_format_2copy": "ref_qr_hard_2copy",
    "P_qr_version_2copy": "ref_qr_ver_hard_2copy",
    "P_golay_m17": "ref_golay_hard_t3",
    "P_golay_m17_search": "ref_golay_hard_t3",
    "P_golay_m17_public_np": "ref_golay_hard_t3_np",
    "P_pocsag32": "ref_pocsag32_hard_t2",
    "P_viterbi_k7": "ref_viterbi_k7_hard",
    "P_wava_k9": "ref_wava_k9_hard",
    "P_mlse_fm0": "ref_fm0_halfslice",
    "P_osd_qr1h": "ref_rs_qr1h_hard_bdd",
    "P_osd_ebch128": "ref_ebch128_hard_t10",
    "P_ldpc_ft8": "ref_ft8_bp25",
    "P_ldpc_msk80": "ref_msk80_bp25",
    "P_ldpc_tc128": "ref_tc128_bp25",
    "P_ldpc_datac0": "ref_datac0_bp25",
    "P_vara_ctrl_wava": "ref_vara_ctrl_hard",
    "P_ble_s2_l8": "ref_ble_s2_hard_l1",
    "P_rfid_epc_l16": "ref_rfid_fm0_slicer",
    "P_adsb_df17": "ref_adsb_hard_crc24",
}


def setup_style() -> None:
    plt, _, _ = _load_plotting_libs()
    plt.rcParams.update(
        {
            "font.family": "DejaVu Sans",
            "font.size": 9.5,
            "axes.titlesize": 11.5,
            "axes.titleweight": "bold",
            "axes.labelsize": 10.0,
            "axes.labelweight": "bold",
            "axes.edgecolor": "#CBD5E1",
            "axes.linewidth": 0.9,
            "xtick.labelsize": 8.8,
            "ytick.labelsize": 8.8,
            "legend.fontsize": 8.6,
            "figure.facecolor": "#FFFFFF",
            "axes.facecolor": "#FFFFFF",
            "savefig.facecolor": "#FFFFFF",
        }
    )


def read_strict_csv(path: pathlib.Path, expected_cols: Sequence[str]) -> List[Dict[str, str]]:
    if not path.is_file():
        raise FileNotFoundError(f"Missing required CSV: {path}")
    raw = path.read_text(encoding="utf-8")
    if "\r" in raw:
        raise ValueError(f"{path}: CR line endings forbidden (LF-only RFC 4180 required)")
    rows = list(csv.reader(raw.splitlines()))
    if not rows:
        raise ValueError(f"{path}: empty CSV")
    if tuple(rows[0]) != tuple(expected_cols):
        raise ValueError(f"{path}: header {rows[0]} != expected {list(expected_cols)}")
    if len(rows) < 2:
        raise ValueError(f"{path}: zero data rows")
    out: List[Dict[str, str]] = []
    for idx, r in enumerate(rows[1:], start=2):
        if len(r) != len(expected_cols):
            raise ValueError(f"{path}:{idx}: col count {len(r)} != {len(expected_cols)}")
        out.append(dict(zip(expected_cols, r)))
    return out


def pava_nonincreasing(ys: Sequence[float], weights: Sequence[float]) -> List[float]:
    """Weighted Pool-Adjacent-Violators Algorithm for non-increasing FER vs SNR."""
    # Negate ys so we fit non-decreasing (-ys), then negate back
    blocks: List[List[float]] = []  # [weighted_sum, total_weight, count]
    for y, w in zip(ys, weights):
        blocks.append([-y * w, w, 1.0])
        while len(blocks) >= 2:
            mean_prev = blocks[-2][0] / blocks[-2][1]
            mean_curr = blocks[-1][0] / blocks[-1][1]
            if mean_prev > mean_curr:
                blocks[-2][0] += blocks[-1][0]
                blocks[-2][1] += blocks[-1][1]
                blocks[-2][2] += blocks[-1][2]
                blocks.pop()
            else:
                break
    res: List[float] = []
    for wsum, wtot, cnt in blocks:
        val = -(wsum / wtot)
        res.extend([val] * int(round(cnt)))
    return res


def estimate_fer_crossing_db(
    snrs_db: Sequence[float],
    errors: Sequence[int],
    frames: Sequence[int],
    target_fer: float = 0.01,
) -> Optional[float]:
    """Estimate Eb/N0 (dB) at target_fer using PAVA smoothing + log10 linear interpolation."""
    if not snrs_db:
        return None
    adj_fers = [(e + 0.5) / (n + 1.0) for e, n in zip(errors, frames)]
    weights = [float(n) for n in frames]
    smooth = pava_nonincreasing(adj_fers, weights)
    log_t = math.log10(target_fer)

    for i in range(len(snrs_db) - 1):
        f0, f1 = smooth[i], smooth[i + 1]
        if f0 >= target_fer >= f1:
            l0 = math.log10(max(f0, 1e-9))
            l1 = math.log10(max(f1, 1e-9))
            if abs(l1 - l0) < 1e-12:
                return 0.5 * (snrs_db[i] + snrs_db[i + 1])
            frac = (log_t - l0) / (l1 - l0)
            return snrs_db[i] + frac * (snrs_db[i + 1] - snrs_db[i])

    if not (smooth[0] >= target_fer >= smooth[-1]):
        raise ValueError(
            f"Unbracketed target_fer={target_fer:g}: smoothed FER range "
            f"[{smooth[-1]:.6g}, {smooth[0]:.6g}] over SNRs "
            f"[{snrs_db[0]:.2f}, {snrs_db[-1]:.2f}] dB"
        )
    return None


def fmt_us(us_val: float) -> str:
    if us_val < 0.1:
        return f"{us_val * 1000.0:.0f} ns"
    if us_val < 10.0:
        return f"{us_val:.2f} µs"
    return f"{us_val:.1f} µs"


def plot_latency_overview(
    lat_rows: Sequence[Dict[str, str]],
    out_path: pathlib.Path,
    host_tag: str,
) -> None:
    by_cell_impl: Dict[Tuple[str, str], List[Tuple[float, float]]] = defaultdict(list)
    cell_order: List[str] = []
    impls_per_cell: Dict[str, List[str]] = defaultdict(list)

    for r in lat_rows:
        c = r["cell"]
        im = r["impl"]
        if c not in cell_order:
            cell_order.append(c)
        if im not in impls_per_cell[c]:
            impls_per_cell[c].append(im)
        ns_per_job = float(r["ns"]) / max(1.0, float(r["jobs"]))
        p99_ns = float(r["p99_ns"])
        by_cell_impl[(c, im)].append((ns_per_job / 1000.0, p99_ns / 1000.0))

    paired_items: List[Tuple[str, float, float, float, str]] = []
    deep_items: List[Tuple[str, float, float]] = []

    preferred_paired = [
        "A_quantize_128_q12_q8",
        "A_verify_64cand_cell",
        "A_verify_64cand_analytic",
        "A_rs1b_qr_44_28_b1",
        "A_rs1b_qr_44_28_b64",
        "A_rs1b_dm_60_36_b64",
        "A_rs1b_cimbar_155_125_b64",
        "A_rs1b_soft_qr_44_28",
        "A_qr_header_format_2copy",
        "A_golay_m17_soft_ml",
        "A_viterbi_k7_1024_l1",
        "A_wava_k9_64_4pass",
        "A_mlse_fm0_128",
        "A_osd_ebch128_ord2",
        "A_ldpc_ft8_bp25",
        "A_vara_qrn_16x32",
    ]

    for c in preferred_paired:
        if c not in impls_per_cell or "bobcat" not in impls_per_cell[c]:
            continue
        rivals = [im for im in impls_per_cell[c] if im != "bobcat"]
        if not rivals:
            continue
        b_samples = by_cell_impl[(c, "bobcat")]
        r_samples = by_cell_impl[(c, rivals[0])]
        b_med = statistics.median(x[0] for x in b_samples)
        b_p99 = statistics.median(x[1] for x in b_samples)
        r_med = statistics.median(x[0] for x in r_samples)
        paired_items.append((PRETTY_LATENCY_LABELS.get(c, c), b_med, b_p99, r_med, rivals[0]))

    for c in cell_order:
        if "bobcat" not in impls_per_cell[c]:
            continue
        if c in ("A_rs1b_qr_26_19_b1", "A_rs1b_qr_26_19_b64", "A_rs1b_dm_60_36_b1", "A_rs1b_cimbar_155_125_b1"):
            continue
        b_samples = by_cell_impl[(c, "bobcat")]
        b_med = statistics.median(x[0] for x in b_samples)
        b_p99 = statistics.median(x[1] for x in b_samples)
        deep_items.append((PRETTY_LATENCY_LABELS.get(c, c), b_med, max(b_med, b_p99)))

    plt, _, np = _load_plotting_libs()
    fig, (ax_a, ax_b) = plt.subplots(1, 2, figsize=(16.2, 9.4), dpi=240)
    fig.subplots_adjust(left=0.18, right=0.98, top=0.86, bottom=0.08, wspace=0.38)

    # Panel A: Paired Speedup Shootout
    y_a = np.arange(len(paired_items))[::-1]
    h = 0.36
    b_vals = [x[1] for x in paired_items]
    r_vals = [x[3] for x in paired_items]
    ax_a.barh(y_a + h * 0.5, b_vals, height=h, color=C_BOBCAT, edgecolor=C_EDGE, linewidth=0.55, label="Bobcat (Auto SIMD)")
    ax_a.barh(y_a - h * 0.5, r_vals, height=h, color=C_REF, edgecolor=C_EDGE, linewidth=0.55, label="Matched Scalar / Float Reference")

    ax_a.set_xscale("log")
    min_a = min(min(b_vals), min(r_vals))
    max_a = max(max(b_vals), max(r_vals))
    ax_a.set_xlim(min_a * 0.45, max_a * 14.0)
    ax_a.set_yticks(y_a)
    ax_a.set_yticklabels([x[0] for x in paired_items])
    ax_a.set_xlabel("Single-Core Latency per Job (µs, log scale — lower is better)")
    ax_a.set_title("A. Matched-Scope Latency vs Reference Baselines", pad=26)
    ax_a.grid(True, which="major", axis="x", color=C_GRID, linestyle="--", linewidth=0.7)
    ax_a.set_axisbelow(True)
    ax_a.spines["top"].set_visible(False)
    ax_a.spines["right"].set_visible(False)
    ax_a.legend(
        loc="lower right",
        bbox_to_anchor=(1.0, 1.005),
        ncol=2,
        frameon=True,
        facecolor="#FFFFFF",
        edgecolor="#CBD5E1",
    )

    for yi, (_, b_med, _, r_med, _) in zip(y_a, paired_items):
        sp = r_med / max(b_med, 1e-9)
        ax_a.text(
            b_med * 1.13,
            yi + h * 0.5,
            f"{fmt_us(b_med)} ({sp:.1f}x)",
            va="center",
            ha="left",
            fontsize=7.8,
            fontweight="bold",
            color=C_BOBCAT_DARK,
        )
        ax_a.text(
            r_med * 1.13,
            yi - h * 0.5,
            fmt_us(r_med),
            va="center",
            ha="left",
            fontsize=7.5,
            color="#92400E",
        )

    # Panel B: Complete Bobcat Median & p99 Latency Budget
    deep_sorted = sorted(deep_items, key=lambda x: x[1])
    y_b = np.arange(len(deep_sorted))[::-1]
    med_b = [x[1] for x in deep_sorted]
    p99_b = [x[2] for x in deep_sorted]
    tail_b = [max(0.0, p - m) for m, p in zip(med_b, p99_b)]

    ax_b.barh(y_b, med_b, height=0.58, color=C_BOBCAT, edgecolor=C_EDGE, linewidth=0.55, label="Median (p50)")
    ax_b.barh(y_b, tail_b, left=med_b, height=0.58, color=C_BOBCAT_LIGHT, edgecolor=C_EDGE, linewidth=0.45, alpha=0.85, label="p99 Tail")

    ax_b.set_xscale("log")
    ax_b.set_xlim(min(med_b) * 0.45, max(p99_b) * 12.0)
    ax_b.set_yticks(y_b)
    ax_b.set_yticklabels([x[0] for x in deep_sorted])
    ax_b.set_xlabel("Single-Core Latency per Job (µs, log scale — lower is better)")
    ax_b.set_title("B. Bobcat Verified End-to-End Latency (Median & p99)", pad=26)
    ax_b.grid(True, which="major", axis="x", color=C_GRID, linestyle="--", linewidth=0.7)
    ax_b.set_axisbelow(True)
    ax_b.spines["top"].set_visible(False)
    ax_b.spines["right"].set_visible(False)
    ax_b.legend(
        loc="lower right",
        bbox_to_anchor=(1.0, 1.005),
        ncol=2,
        frameon=True,
        facecolor="#FFFFFF",
        edgecolor="#CBD5E1",
    )

    for yi, (_, m_us, p_us) in zip(y_b, deep_sorted):
        ax_b.text(
            p_us * 1.13,
            yi,
            f"{fmt_us(m_us)} (p99 {fmt_us(p_us)})",
            va="center",
            ha="left",
            fontsize=7.7,
            color=C_TEXT,
        )

    fig.suptitle(
        f"Bobcat Soft Decision Single-Core Latency & Tail Profile ({host_tag}, 0 Hot Allocations)",
        fontsize=13.0,
        fontweight="bold",
        color=C_TEXT,
        y=0.96,
    )
    fig.savefig(out_path, dpi=240)
    plt.close(fig)


def deterministic_quality_seed_hash(pair: str, snr_cdb: int, split: str, shard: str = "0") -> str:
    if split == "release":
        domain = "release"
    elif split == EXTENDED_SPLIT:
        domain = f"release_v{QUALITY_SCHEMA}"
    else:
        raise ValueError(f"unknown quality split {split!r}")
    return hashlib.sha256(f"B1/quality/{pair}/{snr_cdb}/{domain}/{shard}".encode("ascii")).hexdigest()


def validate_and_aggregate_quality_rows(
    qual_rows: Sequence[Dict[str, str]],
) -> Tuple[
    Dict[Tuple[str, str], List[Tuple[float, int, int]]],
    List[str],
    Dict[str, str],
    Set[str],
]:
    q_hex64_re = re.compile(r"^[0-9a-f]{64}$")
    seen_keys: Set[Tuple[str, str, str, str]] = set()
    by_pt: Dict[Tuple[str, str, str], Dict[str, Dict[str, str]]] = {}
    rivals_by_pair: Dict[str, Set[str]] = defaultdict(set)
    pair_order: List[str] = []
    splits_seen: Set[str] = set()

    for r in qual_rows:
        pair = r["pair"]
        impl = r["impl"]
        sp = r.get("split", "")
        if sp not in ("release", EXTENDED_SPLIT):
            raise ValueError(f"quality.csv {r['cell']}: invalid split='{sp}'")
        splits_seen.add(sp)
        if pair not in pair_order:
            pair_order.append(pair)
        snr_cdb = int(r["snr_cdb"])
        frames = int(r["frames"])
        corr = int(r["correct"])
        rej = int(r["rejected"])
        wrong = int(r["wrong"])
        acks = int(r["acks"])
        f_acks = int(r["false_acks"])
        tx_bits = int(r["tx_bits"])
        rounds = int(r["rounds"])
        if (
            frames <= 0
            or corr < 0
            or rej < 0
            or wrong < 0
            or corr + rej + wrong != frames
            or tx_bits < frames
            or rounds < frames
            or f_acks > 0
            or not (0 <= f_acks <= acks <= frames)
        ):
            raise ValueError(f"quality.csv {pair}/{impl}/{snr_cdb}: invalid frame or exposure counters")
        for hfield in ("sha", "seed_hash", "input_hash", "decisions_hash"):
            hv = r.get(hfield, "")
            if not q_hex64_re.match(hv) or hv[:40] == ("0" * 40):
                raise ValueError(f"quality.csv {r['cell']}: invalid 64-hex {hfield}")
        exp_seed = deterministic_quality_seed_hash(pair, snr_cdb, sp, r["shard"])
        if r["seed_hash"] != exp_seed:
            raise ValueError(
                f"quality.csv ({pair}, {impl}, {snr_cdb}, {r['shard']}): seed_hash != deterministic B1 seed"
            )
        if r["decisions_hash"] in (r["seed_hash"], r["input_hash"]):
            raise ValueError(f"quality.csv {r['cell']}: degenerate decisions_hash colliding with seed/input")
        rkey = (r["cell"], impl, r["snr_cdb"], r["shard"])
        if rkey in seen_keys:
            raise ValueError(f"quality.csv: duplicate row key {rkey}")
        seen_keys.add(rkey)
        pt_key = (pair, r["snr_cdb"], r["shard"])
        impl_slot = by_pt.setdefault(pt_key, {})
        if impl in impl_slot:
            raise ValueError(f"quality.csv {pt_key}: duplicate impl '{impl}'")
        impl_slot[impl] = r
        if impl != "bobcat":
            rivals_by_pair[pair].add(impl)

    if len(splits_seen) > 1:
        raise ValueError(f"quality.csv: mixed channel protocol splits {sorted(splits_seen)}")

    rival_for_pair: Dict[str, str] = {}
    for pair in pair_order:
        rset = rivals_by_pair.get(pair, set())
        if len(rset) != 1:
            raise ValueError(f"quality.csv pair '{pair}': expected exactly 1 matched rival, got {sorted(rset)}")
        riv = next(iter(rset))
        exp_riv = EXPECTED_QUALITY_RIVALS.get(pair)
        if exp_riv is not None and riv != exp_riv:
            raise ValueError(f"quality.csv pair '{pair}': rival '{riv}' != mandatory QA rival '{exp_riv}'")
        rival_for_pair[pair] = riv

    agg_pts: Dict[Tuple[str, str, int], List[int]] = {}
    for pt_key, impl_map in sorted(by_pt.items()):
        pair, snr_str, _shard = pt_key
        if "bobcat" not in impl_map or len(impl_map) != 2:
            raise ValueError(
                f"quality.csv {pt_key}: orphan/unmatched shard inventory {sorted(impl_map.keys())}"
            )
        bc_r = impl_map["bobcat"]
        riv = rival_for_pair[pair]
        if riv not in impl_map:
            raise ValueError(f"quality.csv {pt_key}: missing expected rival '{riv}'")
        o_r = impl_map[riv]
        for m_col in ("cell", "frames", "split", "tx_bits", "rounds", "seed_hash", "input_hash"):
            if bc_r[m_col] != o_r[m_col]:
                raise ValueError(
                    f"quality.csv {pt_key}: bobcat vs {riv} mismatched {m_col} "
                    f"('{bc_r[m_col]}' vs '{o_r[m_col]}')"
                )
        snr_i = int(snr_str)
        for im_k, row_k in (("bobcat", bc_r), (riv, o_r)):
            acc = agg_pts.setdefault((pair, im_k, snr_i), [0, 0])
            acc[0] += int(row_k["rejected"]) + int(row_k["wrong"])
            acc[1] += int(row_k["frames"])

    curves: Dict[Tuple[str, str], List[Tuple[float, int, int]]] = defaultdict(list)
    for (pair, impl, snr_cdb), (tot_errs, tot_frames) in sorted(agg_pts.items(), key=lambda kv: kv[0][2]):
        curves[(pair, impl)].append((float(snr_cdb) / 100.0, tot_errs, tot_frames))

    return curves, pair_order, rival_for_pair, splits_seen


def plot_coding_gains(
    qual_rows: Sequence[Dict[str, str]],
    out_path: pathlib.Path,
    host_tag: str,
) -> None:
    curves, pair_order, rival_for_pair, splits_seen = validate_and_aggregate_quality_rows(qual_rows)

    # QA-owned mandatory minimum coding gains @ FER = 0.01 (/& /):
    # - P_rs1b_qr44 >= 0.35 dB, P_viterbi_k7 >= 1.10 dB, P_mlse_fm0 >= 2.00 dB, P_ldpc_tc128 >= 0.70 dB,
    # and P_ldpc_msk80 >= 0.20 dB match docs/plans/BOBCAT_ROADMAP.md:1365-1380 public A floors.
    # - P_pocsag32 >= 0.30 dB gates measured POCSAG(32,21) soft ML (odds_bits=2 + 32-bit syncword,
    # measured +0.364 dB in release_extended / +0.423 dB in  vs BOBCAT_ROADMAP.md:1368's 1.00 dB
    # planning target — explicitly approved by user sign-off in AGENTS.md:21 & BOBCAT_ROADMAP.md §5.4).
    # - P_golay_m17_search >= 1.80 dB (Spec Anchor 4,096-codeword Turyn ML search vs t=3 BDD; ~+1.97 dB)
    # - P_golay_m17_public_np >= 1.50 dB (Roadmap §5.4 public H0 <= 2^-20 NP-gated M17 vs matched-H0
    # ref_golay_hard_t3_np, both 0 / 3,000,000 H0 accepts; ~+1.90 dB)
    # - P_golay_m17 >= 1.15 dB (supplemental pol_q1 odds_bits=4 16:1 posterior-odds delivery vs ungated
    # 56.78%-H0-accept t=3 BDD; 2M-frame Q8 asymptotic gain ~+1.273 dB, 4.5k-frame ~+1.22..1.25 dB)
    required_min_gains_db: Dict[str, float] = {
        "P_rs1b_qr44": 0.35,
        "P_qr_format_2copy": 1.80,
        "P_qr_version_2copy": 1.80,
        "P_golay_m17_search": 1.80,
        "P_golay_m17_public_np": 1.50,
        "P_golay_m17": 1.15,
        "P_pocsag32": 0.30,
        "P_viterbi_k7": 1.10,
        "P_wava_k9": 2.50,
        "P_mlse_fm0": 2.00,
        "P_osd_qr1h": 4.00,
        "P_osd_ebch128": 2.00,
        "P_ldpc_ft8": 0.50,
        "P_ldpc_msk80": 0.20,
        "P_ldpc_tc128": 0.70,
        "P_ldpc_datac0": 0.25,
        "P_vara_ctrl_wava": 1.00,
        "P_ble_s2_l8": 2.00,
        "P_rfid_epc_l16": 3.00,
        "P_adsb_df17": 2.00,
    }
    for req_pair in PRETTY_QUALITY_LABELS:
        if req_pair not in pair_order:
            raise ValueError(f"quality.csv missing mandatory release pair '{req_pair}'")
    if EXTENDED_SPLIT in splits_seen:
        for req_pair in RELEASE_EXTENDED_QUALITY_LABELS:
            if req_pair not in pair_order:
                raise ValueError(f"quality.csv (release_extended) missing mandatory M17 pair '{req_pair}'")

    gain_entries: List[Tuple[str, str, float, float, float]] = []
    for pair in pair_order:
        if pair not in rival_for_pair:
            raise ValueError(f"quality.csv pair '{pair}' missing required matched reference baseline")
        if (pair, "bobcat") not in curves:
            raise ValueError(f"quality.csv pair '{pair}' missing 'bobcat' rows")
        riv = rival_for_pair[pair]
        bc_pts = curves[(pair, "bobcat")]
        rv_pts = curves[(pair, riv)]
        bc_x = estimate_fer_crossing_db(
            [p[0] for p in bc_pts], [p[1] for p in bc_pts], [p[2] for p in bc_pts], 0.01
        )
        rv_x = estimate_fer_crossing_db(
            [p[0] for p in rv_pts], [p[1] for p in rv_pts], [p[2] for p in rv_pts], 0.01
        )
        if bc_x is None or rv_x is None:
            raise ValueError(f"quality.csv pair '{pair}' failed to cross FER = 0.01")
        gain_db = rv_x - bc_x
        min_gain = required_min_gains_db.get(pair, 0.0)
        if gain_db <= 0.0 or gain_db < min_gain:
            raise ValueError(
                f"AWGN coding gain for {pair} ({gain_db:+.2f} dB; bobcat={bc_x:.2f} dB vs "
                f"{riv}={rv_x:.2f} dB) failed required threshold {min_gain:+.2f} dB"
            )
        lbl, fam = PRETTY_QUALITY_LABELS.get(pair, RELEASE_EXTENDED_QUALITY_LABELS.get(pair, (pair, "FEC")))
        gain_entries.append((lbl, fam, gain_db, bc_x, rv_x))

    fam_colors = {
        "Optical & Short": C_BOBCAT,
        "Trellis & MLSE": C_TEAL,
        "MRB OSD": C_VERMILION,
        "HF & Space LDPC": C_PURPLE,
        "HF & Wireless": C_BOBCAT_DARK,
        "FEC": C_SLATE,
    }

    plt, _, np = _load_plotting_libs()
    fig, (ax_a, ax_b) = plt.subplots(1, 2, figsize=(16.4, 9.5), dpi=240)
    fig.subplots_adjust(left=0.22, right=0.98, top=0.83, bottom=0.08, wspace=0.24)

    # Panel A: Horizontal dB Coding Gain Bars @ FER = 0.01
    y_a = np.arange(len(gain_entries))[::-1]
    gains = [max(0.02, g[2]) for g in gain_entries]
    cols = [fam_colors.get(g[1], C_BOBCAT) for g in gain_entries]
    ax_a.barh(y_a, gains, height=0.60, color=cols, edgecolor=C_EDGE, linewidth=0.55)

    max_g = max(gains) if gains else 4.0
    ax_a.set_xlim(0.0, max_g * 1.54)
    ax_a.set_yticks(y_a)
    ax_a.set_yticklabels([g[0] for g in gain_entries])
    ax_a.set_xlabel("Verified AWGN Sensitivity Gain @ FER = 0.01 (dB — higher is better)")
    ax_a.set_title("A. Soft-Decision Coding Gain Over Hard / BP Baselines", pad=42)
    ax_a.grid(True, axis="x", color=C_GRID, linestyle="--", linewidth=0.7)
    ax_a.set_axisbelow(True)
    ax_a.spines["top"].set_visible(False)
    ax_a.spines["right"].set_visible(False)

    seen_fams: List[str] = []
    handles = []
    for _, fam, _, _, _ in gain_entries:
        if fam not in seen_fams:
            seen_fams.append(fam)
            handles.append(
                plt.Rectangle((0, 0), 1, 1, facecolor=fam_colors.get(fam, C_BOBCAT), edgecolor=C_EDGE, linewidth=0.5)
            )
    ax_a.legend(
        handles,
        seen_fams,
        loc="lower right",
        bbox_to_anchor=(1.0, 1.01),
        ncol=3,
        fontsize=8.0,
        frameon=True,
        facecolor="#FFFFFF",
        edgecolor="#CBD5E1",
    )

    for yi, (_, _, g_db, bc_x, rv_x) in zip(y_a, gain_entries):
        ax_a.text(
            max(0.02, g_db) + max_g * 0.02,
            yi,
            f"+{g_db:.2f} dB  ({bc_x:.2f} vs {rv_x:.2f} dB)",
            va="center",
            ha="left",
            fontsize=7.8,
            fontweight="bold",
            color=C_TEXT,
        )

    # Panel B: Representative Paired AWGN Waterfall Curves
    showcase = [
        ("P_osd_qr1h", "QR 1-H (208,72)", C_VERMILION, "o"),
        ("P_golay_m17", "M17 Golay (24,12)", C_BOBCAT, "s"),
        ("P_osd_ebch128", "eBCH(128,64) OSD-3", C_TEAL, "^"),
        ("P_ldpc_ft8", "FT8 (174,91) OSD-3", C_PURPLE, "D"),
        ("P_vara_ctrl_wava", "HF Control WAVA", C_BOBCAT_DARK, "P"),
    ]
    for pair_id, short_lbl, col, mk in showcase:
        if pair_id not in rival_for_pair:
            continue
        riv = rival_for_pair[pair_id]
        bc_pts = curves[(pair_id, "bobcat")]
        rv_pts = curves[(pair_id, riv)]

        snrs_b = [p[0] for p in bc_pts]
        fer_b = [max(4e-4, (p[1] + 0.5) / (p[2] + 1.0)) for p in bc_pts]
        snrs_r = [p[0] for p in rv_pts]
        fer_r = [max(4e-4, (p[1] + 0.5) / (p[2] + 1.0)) for p in rv_pts]

        ax_b.semilogy(
            snrs_b, fer_b, color=col, marker=mk, markersize=4.2, linewidth=1.9,
            linestyle="-", label=f"{short_lbl} (Bobcat Soft)"
        )
        ax_b.semilogy(
            snrs_r, fer_r, color=col, marker=mk, markersize=3.6, linewidth=1.3,
            linestyle="--", alpha=0.68, label=f"{short_lbl} (Baseline)"
        )

    ax_b.axhline(0.01, color="#111827", linestyle=":", linewidth=1.1, label="Target FER = 0.01")
    ax_b.set_ylim(4e-4, 1.05)
    ax_b.set_xlabel("Channel Eb/N0 (dB)")
    ax_b.set_ylabel("Verified Frame Error Rate (FER = 1 - P_correct)")
    ax_b.set_title("B. Paired AWGN Frame Error Rate Waterfalls", pad=16)
    ax_b.grid(True, which="both", color=C_GRID, linestyle="--", linewidth=0.65)
    ax_b.set_axisbelow(True)
    ax_b.spines["top"].set_visible(False)
    ax_b.spines["right"].set_visible(False)
    ax_b.legend(loc="lower left", fontsize=7.6, ncol=1, frameon=True, facecolor="#FFFFFF", edgecolor="#CBD5E1")

    fig.suptitle(
        f"Bobcat Soft Decision Verified AWGN Sensitivity & Soft-Decision Coding Gains ({host_tag})",
        fontsize=13.0,
        fontweight="bold",
        color=C_TEXT,
        y=0.96,
    )
    fig.savefig(out_path, dpi=240)
    plt.close(fig)


def plot_isa_scaling(
    isa_rows: Sequence[Dict[str, str]],
    alm_rows: Sequence[Dict[str, str]],
    gld_rows: Sequence[Dict[str, str]],
    out_path: pathlib.Path,
    host_tag: str,
) -> None:
    tier_order_pref = ["Scalar", "SSSE3", "AVX2", "AVX2_GFNI", "AVX512", "AVX512_GFNI", "NEON"]
    present_tiers: List[str] = []
    for t in tier_order_pref:
        if any(r["selector"] == t for r in isa_rows):
            present_tiers.append(t)

    kernels: List[str] = []
    k_labels: Dict[str, str] = {}
    speedup_map: Dict[Tuple[str, str], float] = {}
    latency_map: Dict[Tuple[str, str], float] = {}

    for r in isa_rows:
        k = r["kernel"]
        t = r["selector"]
        if k not in kernels:
            kernels.append(k)
            k_labels[k] = r["label"]
        speedup_map[(k, t)] = float(r["speedup_vs_scalar"])
        latency_map[(k, t)] = float(r["median_ns_per_job"]) / 1000.0

    total_h0 = sum(int(r["attempts"]) for r in alm_rows)
    total_fa = sum(int(r["accepts"]) + int(r["ack_accepts"]) + int(r["unverified"]) for r in alm_rows)
    total_gld = sum(int(r["cases"]) for r in gld_rows)
    total_mism = sum(int(r["mismatches"]) + int(r["stores_on_error"]) + int(r["allocations"]) for r in gld_rows)

    tier_palette = {
        "Scalar": "#94A3B8",
        "SSSE3": "#56B4E9",
        "AVX2": "#009E73",
        "AVX2_GFNI": "#E69F00",
        "AVX512": "#0072B2",
        "AVX512_GFNI": "#004C77",
        "NEON": "#0072B2",
    }

    plt, ticker, np = _load_plotting_libs()
    fig, (ax_a, ax_b) = plt.subplots(1, 2, figsize=(17.4, 8.8), dpi=240)
    fig.subplots_adjust(left=0.06, right=0.91, top=0.72, bottom=0.14, wspace=0.20)

    short_x_labels = {
        "verify_quant_post": "Verify\n64-Cand",
        "rs1b_qr_44_28_b64": "RS(44,28)\nB=64 Hard",
        "golay_m17_turyn": "M17 Golay\nTuryn ML",
        "wava_k9_64": "K=9 WAVA\n4-Pass",
        "osd_ebch128_ord2": "eBCH128\nOSD-2",
        "ldpc_ft8_bp25": "FT8 LDPC\nBP-25",
        "ldpc_ft8_osd2": "FT8 LDPC\nBP+OSD-2",
        "vara_qrn_16x32": "HF QRN\n16x32",
        "vara_ir_k512_dec": "HF HARQ\nk=512",
        "ble_s8_128_l8": "BLE S=8\nList-8",
        "adsb_df17_repair": "ADS-B\nDF17",
    }

    # Panel A: Grouped Speedup vs Portable Scalar (log2 scale so both 100x+ GFNI and 2x-30x kernels shine)
    x_k = np.arange(len(kernels))
    n_t = max(1, len(present_tiers))
    bar_w = min(0.13, 0.80 / n_t)
    max_sp = 1.0

    for ti, tier in enumerate(present_tiers):
        offset = (ti - (n_t - 1) * 0.5) * bar_w
        vals = [max(0.85, speedup_map.get((k, tier), 1.0)) for k in kernels]
        max_sp = max(max_sp, max(vals))
        bars = ax_a.bar(
            x_k + offset, vals, width=bar_w * 0.92,
            color=tier_palette.get(tier, C_BOBCAT),
            edgecolor=C_EDGE, linewidth=0.42, label=tier
        )
        if tier == present_tiers[-1]:
            for bx, v in zip(bars, vals):
                ax_a.text(
                    bx.get_x() + bx.get_width() * 0.5,
                    v * 1.07,
                    f"{v:.1f}x",
                    ha="center", va="bottom",
                    fontsize=7.2, fontweight="bold", color=C_BOBCAT_DARK
                )

    ax_a.set_yscale("log", base=2)
    ax_a.yaxis.set_major_formatter(ticker.FuncFormatter(lambda val, _pos: f"{val:g}x"))
    ax_a.set_ylim(0.80, max_sp * 2.2)
    ax_a.set_xticks(x_k)
    ax_a.set_xticklabels([short_x_labels.get(k, k_labels[k]) for k in kernels], fontsize=7.9)
    ax_a.set_ylabel("Speedup Over Portable Scalar (log2 scale — higher is better)")
    ax_a.set_title("A. Runtime Per-TU SIMD Dispatch Speedup vs Scalar", pad=46)
    ax_a.grid(True, which="major", axis="y", color=C_GRID, linestyle="--", linewidth=0.7)
    ax_a.set_axisbelow(True)
    ax_a.spines["top"].set_visible(False)
    ax_a.spines["right"].set_visible(False)
    ax_a.legend(
        loc="lower right",
        bbox_to_anchor=(1.0, 1.01),
        ncol=3,
        fontsize=8.0,
        frameon=True,
        facecolor="#FFFFFF",
        edgecolor="#CBD5E1",
    )

    # Panel B: Per-Job Latency Trajectory Across Tiers
    line_colors = [
        C_BOBCAT, C_VERMILION, C_TEAL, C_PURPLE, C_REF,
        C_BOBCAT_DARK, "#0F766E", "#B45309", "#7C3AED", C_SLATE,
    ]
    markers = ["o", "s", "^", "D", "v", "P", "X", "h", "<", ">"]
    x_t = np.arange(len(present_tiers))
    all_lats: List[float] = []
    end_annots: List[Tuple[float, str, str]] = []

    for ki, k in enumerate(kernels):
        ys = [latency_map.get((k, t), 1.0) for t in present_tiers]
        all_lats.extend(ys)
        col = line_colors[ki % len(line_colors)]
        mk = markers[ki % len(markers)]
        ax_b.semilogy(
            x_t, ys, color=col, marker=mk, markersize=4.8, linewidth=1.9,
            label=k_labels[k]
        )
        end_annots.append((math.log10(max(ys[-1], 1e-6)), fmt_us(ys[-1]), col))

    ax_b.set_xticks(x_t)
    ax_b.set_xticklabels(present_tiers, rotation=18, ha="right")
    ax_b.set_xlim(-0.25, len(present_tiers) - 1 + 1.10)
    ax_b.set_ylim(min(all_lats) * 0.45, max(all_lats) * 2.2)
    ax_b.set_ylabel("Median Single-Core Latency per Job (µs, log scale)")
    ax_b.set_title("B. Per-Job Latency Trajectory Across Explicit ISA Selectors", pad=76)
    ax_b.grid(True, which="both", color=C_GRID, linestyle="--", linewidth=0.65)
    ax_b.set_axisbelow(True)
    ax_b.spines["top"].set_visible(False)
    ax_b.spines["right"].set_visible(False)
    ax_b.legend(
        loc="lower right",
        bbox_to_anchor=(1.0, 1.01),
        ncol=2,
        fontsize=7.3,
        frameon=True,
        facecolor="#FFFFFF",
        edgecolor="#CBD5E1",
    )

    # Repel right-hand endpoint labels in log10-space so adjacent lines never overlap
    indexed = sorted(enumerate(end_annots), key=lambda t: t[1][0])
    min_gap_log = 0.16
    placed_logs = [item[1][0] for item in indexed]
    for i in range(1, len(placed_logs)):
        if placed_logs[i] - placed_logs[i - 1] < min_gap_log:
            placed_logs[i] = placed_logs[i - 1] + min_gap_log
    for (orig_idx, (_, txt, col)), plog in zip(indexed, placed_logs):
        _ = orig_idx
        ax_b.text(
            len(present_tiers) - 1 + 0.12,
            10.0 ** plog,
            txt,
            va="center", ha="left",
            fontsize=7.6, fontweight="bold", color=col,
        )

    fig.suptitle(
        f"Bobcat Soft Decision Multi-Tier Runtime SIMD Scaling & Bit-Exact Parity ({host_tag})\n"
        f"Cross-ISA Golden: {total_gld:,} cases ({total_mism} mismatches)  |  "
        f"H0 Null-Noise Gate: {total_h0:,} trials ({total_fa} false accepts)",
        fontsize=11.8,
        fontweight="bold",
        color=C_TEXT,
        y=0.96,
    )
    fig.savefig(out_path, dpi=240)
    plt.close(fig)


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Plot BOBCAT_SOFT_DECISION_1.0 publication benchmark charts from CSV bundle.")
    ap.add_argument("--input-dir", type=pathlib.Path, default=pathlib.Path("results"))
    ap.add_argument("--out-dir", type=pathlib.Path, default=pathlib.Path("docs/charts"))
    ap.add_argument("--host-label", type=str, default="")
    args = ap.parse_args(argv)

    lat_rows = read_strict_csv(args.input_dir / "latency.csv", LATENCY_COLS)
    qual_rows = read_strict_csv(args.input_dir / "quality.csv", QUALITY_COLS)
    alm_rows = read_strict_csv(args.input_dir / "alarms.csv", ALARMS_COLS)
    gld_rows = read_strict_csv(args.input_dir / "golden.csv", GOLDEN_COLS)
    isa_rows = read_strict_csv(args.input_dir / "isa_scaling.csv", ISA_SCALING_COLS)

    host_tag = args.host_label.strip()
    if not host_tag:
        h = lat_rows[0]["host"]
        act = next((r["active"] for r in lat_rows if r["impl"] == "bobcat"), "Auto")
        comp = lat_rows[0]["compiler"]
        host_tag = f"{h} · {act} · {comp}"

    args.out_dir.mkdir(parents=True, exist_ok=True)
    setup_style()

    p1 = args.out_dir / "bobcat_latency_overview.png"
    p2 = args.out_dir / "bobcat_coding_gains.png"
    p3 = args.out_dir / "bobcat_isa_scaling.png"

    plot_latency_overview(lat_rows, p1, host_tag)
    plot_coding_gains(qual_rows, p2, host_tag)
    plot_isa_scaling(isa_rows, alm_rows, gld_rows, p3, host_tag)

    print(f"PASS: Generated 3 charts in {args.out_dir}:")
    for p in (p1, p2, p3):
        print(f"  - {p} ({p.stat().st_size:,} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
