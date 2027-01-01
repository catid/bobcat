#!/usr/bin/env python3
"""Recreate the Bit FEC figures from the public decoder records."""
import argparse
import csv
import math
from pathlib import Path

import matplotlib
matplotlib.use('Agg')
from matplotlib import pyplot as plt
from matplotlib.ticker import NullLocator

INK = '#102D43'
SUB = '#405C70'
TEAL = '#00776D'
RUST = '#A74816'
GRID = '#D5E2E8'
FAINT = '#F2F7F9'


def read(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def label(fig, x, y, text, size=11, color=INK, weight='normal', align='left'):
    fig.text(x, y, text, fontsize=size, color=color, fontweight=weight, ha=align, va='center')


def canvas(title, subtitle):
    fig = plt.figure(figsize=(13, 8.25), facecolor='white')
    label(fig, .045, .948, title, 23, weight='bold')
    label(fig, .955, .948, 'Bobcat 1.0', 13, TEAL, 'bold', 'right')
    label(fig, .045, .895, subtitle, 12, SUB)
    return fig


def panel(fig, left, right, ticks, labels, xlim, length=17, log=False):
    ax = fig.add_axes([left, .148, right-left, .655])
    if log:
        ax.set_xscale('log')
    ax.set_xticks(ticks, labels)
    ax.set_xlim(*xlim)
    ax.set_ylim(length-.5, -.5)
    ax.xaxis.set_minor_locator(NullLocator())
    for edge in ax.spines.values():
        edge.set_visible(False)
    ax.tick_params(axis='x', colors=SUB, labelsize=10, length=0, pad=7)
    ax.set_yticks([])
    ax.grid(axis='x', lw=.8, color=GRID)
    return ax


def band(fig, y, step, rows):
    fig.add_artist(plt.Rectangle((.038, y - (rows-.5) * step), .924, rows * step,
                                 facecolor=FAINT, edgecolor='none', transform=fig.transFigure, zorder=-2))


def save(fig, out):
    fig.canvas.draw()
    box = fig.bbox
    for item in fig.texts:
        if not box.contains(*item.get_window_extent().min) or not box.contains(*item.get_window_extent().max):
            raise ValueError(f'Outside figure: {item.get_text()}')
    fig.savefig(out, dpi=165, metadata={'Software': 'Bobcat 1.0'})
    plt.close(fig)


def sensitivity(records, out):
    """Display measured error rates at the actual probe levels."""
    by_shape = {}
    for r in records:
        shape = int(r['n']), int(r['k'])
        cap = int(r['cap'])
        frames, lost = int(r['frames']), int(r['lost'])
        if frames != {1: 256, 64: 384}[cap] or not 0 <= int(r['wrong']) <= lost <= frames:
            raise ValueError(r)
        levels = by_shape.setdefault(shape, {1: {}, 64: {}})[cap]
        level = float(r['es_n0_db'])
        if level in levels:
            raise ValueError(r)
        levels[level] = 100 * lost / frames
    if len(by_shape) != 50 or any(len(s[1]) != 1 or len(s[64]) != 4 for s in by_shape.values()):
        raise ValueError('Expected 50 shapes with four signal levels and one single-call probe')

    fig = canvas('Block loss at four signal levels',
                 '1,024 wire bits   ·   DEEP   ·   up to 64 verifier calls   ·   384 frames per point')
    for i, k in enumerate([256, 512, 552, 992]):
        levels = by_shape[1024, k][64]
        x = sorted(levels)
        y = [levels[v] for v in x]
        left = .09 + .47 * (i % 2)
        bottom = .54 - .37 * (i // 2)
        ax = fig.add_axes([left, bottom, .37, .225])
        ax.set_title(f'{k} message bits', loc='left', color=INK, weight='bold', pad=12)
        ax.set_xticks(x, [f'{v:+.2f}' for v in x])
        ax.set_yticks([0, 10, 20, 30, 40], [f'{v}%' for v in range(0, 41, 10)])
        ax.set_ylim(-2, max(44, max(y) + 6))
        ax.margins(x=.12)
        ax.tick_params(colors=SUB, length=0, pad=6)
        ax.spines[:].set_visible(False)
        ax.grid(axis='y', color=GRID)
        ax.plot(x, y, marker='o', lw=2, color=TEAL)
        for level, loss in zip(x, y):
            ax.annotate(f'{loss:.1f}%', (level, loss), xytext=(0, 9), textcoords='offset points',
                        ha='center', color=INK, weight='bold',
                        bbox=dict(facecolor='white', edgecolor='none', pad=1))
    label(fig, .045, .065, 'Each panel uses its own horizontal range for Es/N₀ in dB.', 11, SUB)
    label(fig, .045, .03, 'A loss is a rejection or an incorrect delivery. A zero count does not establish a zero error rate.', 10, SUB)
    save(fig, out / 'bobcat_fec_api_bler.png')


def budget(records, out):
    cells = {}
    for r in records:
        key = int(r['n']), int(r['k'])
        cap = int(r['cap'])
        pair = cells.setdefault(key, {})
        if (cap in pair or cap not in (1, 64) or int(r['frames']) != 2048
                or int(r['lost']) or int(r['wrong'])
                or not 0 < float(r['p50_us']) <= float(r['p99_us'])):
            raise ValueError(r)
        pair[cap] = r
    if len(cells) != 19 or len(records) != 38:
        raise ValueError('Expected both verifier budgets for 19 shapes')

    fig = canvas('Tail latency by verifier budget',
                 'DEEP   ·   2,048 frames per setting   ·   one signal level per shape   ·   no observed losses')
    label(fig, .045, .836, 'Wire / data', 11, SUB, 'bold')
    label(fig, .18, .836, 'Es/N₀ (dB)', 11, SUB, 'bold')
    label(fig, .30, .836, '99th percentile (µs)', 11, SUB, 'bold')
    for x, title, color in ((.84, '1 call', RUST), (.95, 'Up to 64', TEAL)):
        label(fig, x, .836, title, 11, color, 'bold', 'right')
    ticks = [0, 40, 80, 120, 160]
    ax = panel(fig, .30, .73, ticks, ticks, (-3, 165), length=len(cells))
    ax.patch.set_visible(False)
    delta = .655 / len(cells)
    for i, ((n, k), pair) in enumerate(sorted(cells.items())):
        if any(pair[1][col] != pair[64][col] for col in ['bank', 'es_n0_db']):
            raise ValueError('Mismatched signal or frame bank')
        a, b = [float(pair[cap]['p99_us']) for cap in (1, 64)]
        if max(a, b) >= ax.get_xlim()[1]:
            raise ValueError('Latency outside chart range')
        y = .803 - (i + .5) * delta
        if i % 2:
            band(fig, y, delta, 1)
        label(fig, .045, y, f'{n:,}/{k:,}', 10, INK, 'bold')
        label(fig, .245, y, f"{float(pair[1]['es_n0_db']):+.3f}", 10, SUB, align='right')
        ax.plot([a, b], [i, i], color=SUB, lw=1.2)
        ax.scatter(a, i, s=58, facecolor='white', edgecolor=RUST, linewidth=1.6, zorder=3)
        ax.scatter(b, i, s=20, color=TEAL, zorder=4)
        label(fig, .84, y, f'{a:.2f}', 10, RUST, align='right')
        label(fig, .95, y, f'{b:.2f}', 10, TEAL, align='right')
    label(fig, .045, .054, 'Open circle · 1 call', 11, RUST, 'bold')
    label(fig, .245, .054, 'Filled circle · up to 64 calls', 11, TEAL, 'bold')
    label(fig, .54, .054, 'Compare within rows. The signal varies across shapes.', 11, SUB)
    save(fig, out / 'bobcat_fec_verifier_budget.png')


def platforms(records, out):
    """Plot the same 18 verified signal settings on three single-thread targets."""
    colors = (TEAL, RUST, '#564596')
    targets = ('zen5', 'grace', 'v8')
    markers = ('o', 's', '^')
    shapes = set()
    for row in records:
        n, k = int(row['n']), int(row['k'])
        if (not 1 <= k < n <= 65536 or (n, k) in shapes or row['cap'] != '64'
                or row['effort'] != 'DEEP' or not math.isfinite(float(row['snr_db']))):
            raise ValueError(row)
        shapes.add((n, k))
        for host in targets:
            if not 0 < float(row[host + '_p50_us']) <= float(row[host + '_p99_us']) < math.inf:
                raise ValueError(row)
    if len(shapes) != 18:
        raise ValueError('Expected 18 distinct shapes with three timings each')

    fig = canvas('Decode time on three platforms',
                 'One thread   ·   BPSK in Gaussian noise   ·   DEEP   ·   up to 64 verifier calls')
    label(fig, .045, .837, 'Wire / data', 11, SUB, 'bold')
    label(fig, .170, .837, 'Es/N₀ (dB)', 11, SUB, 'bold')
    panels = []
    for left, title, key in ((.295, 'Median (µs)', 'p50_us'), (.644, '99th percentile (µs)', 'p99_us')):
        label(fig, left, .837, title, 11, SUB, 'bold')
        ticks = [10, 100, 1000, 10000, 100000]
        ax = panel(fig, left, left + .299, ticks, ['10', '100', '1k', '10k', '100k'],
                   (7, 140000), length=len(records), log=True)
        ax.patch.set_visible(False)
        panels.append((ax, key))
    step = .655 / len(records)
    for i, row in enumerate(records):
        y = .803 - (i + .5) * step
        if i % 2:
            band(fig, y, step, 1)
        label(fig, .045, y, f"{int(row['n']):,}/{int(row['k']):,}", 10, INK, 'bold')
        label(fig, .240, y, f"{float(row['snr_db']):+.3f}", 10, SUB, align='right')
        for ax, key in panels:
            for j, host in enumerate(targets):
                value = float(row[host + '_' + key])
                if not ax.get_xlim()[0] < value < ax.get_xlim()[1]:
                    raise ValueError(row)
                ax.scatter(value, i + .24 * (j - 1), s=22, c=colors[j], marker=markers[j], zorder=3)
    for x, marker, color, name in zip((.045, .305, .565), markers, colors,
                                      ('Zen 5 · AVX-512', 'Grace · NEON', 'Node V8 · WebAssembly SIMD128')):
        panels[0][0].scatter(x, .062, s=33, marker=marker, color=color, transform=fig.transFigure,
                            clip_on=False)
        label(fig, x + .014, .062, name, 11, color, 'bold')
    label(fig, .045, .026, 'Both axes are logarithmic. Each row uses the same signal level on all three platforms.', 10, SUB)
    save(fig, out / 'bobcat_fec_latency_3isa.png')


def matched(records, out):
    cells = {}
    for row in records:
        build = row.get('build', 'bobcat')
        if build not in ('bobcat', 'unified', ''):
            continue
        key = int(row['n']), int(row['k'])
        if key in cells or row['frames'] != '256' or row['cap'] != '64':
            raise ValueError(row)
        cells[key] = row
    if len(cells) != 52:
        raise ValueError(f'Incomplete sweep ({len(cells)} != 52)')
    sample = [(768, 384), (1024, 512), (1024, 552), (1024, 853), (1024, 992),
              (2048, 256), (2048, 512), (2048, 1024), (2048, 1792),
              (4096, 3840), (4096, 3968), (6144, 5952)]
    fig = canvas('Multi-rate decode time and losses',
                 'Zen 5  ·  AVX-512  ·  DEEP  ·  up to 64 verifier calls  ·  256 frames per setting')
    ticks = [1, 10, 100, 1000, 10000, 100000]
    ax = panel(fig, .275, .665, ticks, ['1', '10', '100', '1k', '10k', '100k'],
               (.75, 300000), length=len(sample), log=True)
    for x, name in ((.045, 'Wire / data'), (.167, 'Es/N₀ (dB)'), (.275, 'Median to p99 (µs)')):
        label(fig, x, .836, name, 11, SUB, 'bold')
    for x, name in ((.856, 'p50 / p99 (µs)'), (.95, 'Lost')):
        label(fig, x, .836, name, 11, SUB, 'bold', 'right')
    delta = .655 / len(sample)
    for i, key in enumerate(sample):
        r = cells[key]
        y = .803 - (i+.5) * delta
        if i % 2:
            band(fig, y, delta, 1)
        label(fig, .045, y, f'{key[0]:,}/{key[1]:,}', 11, INK, 'bold')
        label(fig, .238, y, f"{float(r['es_n0_db']):+.3f}", 10, SUB, align='right')
        a, b = float(r['p50_us']), float(r['p99_us'])
        if not ax.get_xlim()[0] < a <= b < ax.get_xlim()[1]:
            raise ValueError(r)
        ax.plot([a, b], [i, i], color=TEAL, lw=2.4)
        ax.scatter([a, b], [i, i], s=36, facecolor=['white', TEAL],
                   edgecolor=TEAL, linewidth=1.6, zorder=3)
        label(fig, .856, y, f'{a:,.1f} / {b:,.1f}', 10, INK, align='right')
        label(fig, .95, y, r['lost'], 10, TEAL, 'bold', 'right')
    label(fig, .045, .063, 'Open circle · median (p50)', 11, SUB, 'bold')
    label(fig, .315, .063, 'Filled circle · 99th percentile (p99)', 11, TEAL, 'bold')
    label(fig, .045, .032, 'Log time axis. Counts include rejected frames across 256 Sip40-authenticated AWGN trials per shape.', 10, SUB)
    save(fig, out / 'unified_sweep.png')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=Path('results'))
    parser.add_argument('--output', type=Path, default=Path('docs/charts'))
    parser.add_argument('--sweep-only', action='store_true',
                        help='Render only the multi-rate sweep')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    matched(read(args.data / 'unified_sweep.csv'), args.output)
    if not args.sweep_only:
        sensitivity(read(args.data / 'unified_sensitivity.csv'), args.output)
        budget(read(args.data / 'unified_floors.csv'), args.output)
        platforms(read(args.data / 'verified_platforms.csv'), args.output)
