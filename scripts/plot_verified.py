#!/usr/bin/env python3
"""Recreate the Bit FEC figures from the public decoder records."""
import argparse
import csv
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
EFFORTS = ('UF', 'FAST', 'BAL', 'DEEP', 'LOW_RAM_32K')
NAMES = ('Ultra fast', 'Fast', 'Balanced', 'Deep', 'Deep · 32 KiB')
LENGTHS = (16384, 32768, 65536)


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


def rows(fig):
    delta = .655 / 17
    label(fig, .045, .836, 'Wire bits', 11, SUB, 'bold')
    label(fig, .148, .836, 'Receiver', 11, SUB, 'bold')
    for i, n in enumerate(LENGTHS):
        top = .803 - (.5 + 6*i) * delta
        if i == 1:
            band(fig, top, delta, 5)
        label(fig, .045, top, f'{n:,}', 13, weight='bold')
        for j, e in enumerate(EFFORTS):
            y = top - j*delta
            label(fig, .148, y, NAMES[j], color=RUST if j == 4 else INK)
            yield n, e, 6*i+j, y, RUST if j == 4 else TEAL


def sensitivity(records, out):
    cells = {(int(r['n']), r['effort'], r['stream']): r for r in records if int(r['n']) == 2*int(r['k'])}
    fig = canvas('Signal needed for 1% block loss',
                 'Half-rate LDPC    /    Lower is better    /    Points show pooled estimates with 95% intervals')
    ticks = [-2.5, -2.4, -2.3, -2.2, -2.1]
    ax = panel(fig, .28, .563, ticks, [f'−{-v:.1f}' for v in ticks], (-2.56, -2.044))
    ax.patch.set_visible(False)
    label(fig, .28, .836, 'Es/N0  ·  dB', 11, SUB, 'bold')
    for x, title in zip((.635, .718, .80), ('Main', 'Repeat', 'Pooled')):
        label(fig, x, .836, title, 11, SUB, 'bold', 'right')
    label(fig, .95, .836, 'Pooled 95% interval', 11, SUB, 'bold', 'right')
    for n, effort, row, y, c in rows(fig):
        r = cells[n, effort, 'pooled']
        x = float(r['crossing_db'])
        a, b = float(r['ci95_lo']), float(r['ci95_hi'])
        if not (int(r['frames_per_point']) == 50000 and ax.get_xlim()[0] < a <= x <= b < ax.get_xlim()[1]):
            raise ValueError(r)
        label(fig, .95, y, f'−{-a:.3f} to −{-b:.3f}', 10, SUB, align='right')
        ax.scatter(x, row, color=c, s=48, zorder=4, marker='D' if effort == EFFORTS[-1] else 'o')
        for col, stream in zip((.635, .718, .80), ('main', 'repeat', 'pooled')):
            db = float(cells[n, effort, stream]['crossing_db'])
            label(fig, col, y, f'−{-db:.3f}', 11, c if stream == 'pooled' else INK,
                  'bold' if stream == 'pooled' else 'normal', 'right')
    label(fig, .045, .059, 'Each stream uses 25,000 frames per endpoint. Interpolation is linear in log block loss.', 11, SUB)
    label(fig, .045, .029, 'The two endpoints reuse frame IDs. Intervals use 50,000 paired resamples.', 10, SUB)
    save(fig, out / 'bobcat_fec_api_bler.png')


def native(timing, out):
    fig = canvas('Time and memory at half rate',
                 'Zen 5    /    Public soft decode with verifier    /    Each line joins the median to the 99th percentile')
    ticks = [50, 100, 300, 1000, 3000, 10000, 30000]
    labels = ['50', '100', '300', '1k', '3k', '10k', '30k']
    ax = panel(fig, .285, .635, ticks, labels, (38, 80000), log=True)
    ax.patch.set_visible(False)
    label(fig, .285, .836, 'Latency · µs  (log scale)', 11, SUB, 'bold')
    for x, title in zip((.704, .78, .865, .95), ('dB', 'p50 µs', 'p99 µs', 'KiB')):
        label(fig, x, .836, title, 11, SUB, 'bold', 'right')
    for n, effort, row, y, c in rows(fig):
        r = timing[n, effort, 'Zen']
        a, b = float(r['p50_us']), float(r['p99_us'])
        if not ax.get_xlim()[0] < a <= b < ax.get_xlim()[1]:
            raise ValueError(r)
        ax.plot([a, b], [row, row], color=c, lw=2.4, zorder=3)
        ax.scatter(a, row, s=42, facecolor='white', edgecolor=c, linewidth=1.8, zorder=4)
        ax.scatter(b, row, s=42, color=c, zorder=4)
        label(fig, .704, y, f'−{-float(r["db"]):.3f}', 10, SUB, align='right')
        label(fig, .78, y, f'{a:,.1f}', align='right')
        label(fig, .865, y, f'{b:,.1f}', color=c, weight='bold', align='right')
        label(fig, .95, y, f'{int(r["ram"])/1024:g}', align='right')
    label(fig, .045, .059, 'Each row uses its lower signal endpoint. Search effort and signal level both affect latency.', 11, SUB)
    label(fig, .045, .029, '4,096 timed frames per row at 16,384 and 32,768 bits, 2,048 at 65,536. Scratch excludes the plan and call stack.', 10, SUB)
    save(fig, out / 'bobcat_fec_effort_scaling.png')


def staged(timing, out):
    fig = canvas('Archived half-rate decoder timings',
                 'Matched inputs    /    Open circle = median    /    Filled circle = p99    /    Times in microseconds')
    label(fig, .045, .836, 'Bits  /  effort', 11, SUB, 'bold')
    for j, (target, title) in enumerate((('Zen', 'Zen 5'), ('Grace', 'Grace'), ('V8', 'V8 SIMD128'))):
        left = .168 + .268*j
        ax = panel(fig, left, left+.151, [10,100,1000], ['10','100','1k'], (6, 5500), log=True)
        ax.patch.set_visible(False)
        label(fig, left, .836, title, 12, INK, 'bold')
        label(fig, left+.246, .836, 'p50  /  p99', 10, SUB, 'bold', 'right')
        delta = .655 / 17
        for i,n in enumerate((1024, 2048)):
            for k,effort in enumerate(EFFORTS[:4]):
                ix = 9*i + 2*k
                if j == 0:
                    y = .803-delta*(ix+.5)
                    if k%2:
                        band(fig, y, delta, 2)
                    label(fig, .045, y, f'{n:,}/{n//2:,}', 11, INK, 'bold')
                    label(fig, .045, y-delta, NAMES[k], 10, INK)
                for offset, suffix, c in ((0,'_BEFORE',SUB), (1,'',TEAL)):
                    r = timing[n, effort+suffix, target]
                    a, b = float(r['p50_us']), float(r['p99_us'])
                    if not ax.get_xlim()[0] < a <= b < ax.get_xlim()[1]:
                        raise ValueError(r)
                    row = ix+offset
                    ax.plot([a,b],[row,row],color=c,lw=2,zorder=3)
                    ax.scatter(a,row,s=32,facecolor='white',edgecolor=c,linewidth=1.5,zorder=4)
                    ax.scatter(b,row,s=32,color=c,zorder=4)
                    label(fig, left+.246, .803-delta*(row+.5), f'{a:.1f} / {b:,.0f}', 10, c,
                          'bold' if offset else 'normal', 'right')
    label(fig, .045, .059, 'Upper line · single-pass reference', 11, SUB, 'bold')
    label(fig, .305, .059, 'Lower line · staged search', 11, TEAL, 'bold')
    label(fig, .045, .029, 'Log axes. Each input set has 9,216 frames. The two DEEP tests use −1.88 and −1.97 dB respectively.', 10, SUB)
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
                        help='Use the current paired measurements without the archived timing inputs')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    if args.sweep_only:
        matched(read(args.data / 'unified_sweep.csv'), args.output)
        raise SystemExit(0)
    records = read(args.data / 'verified_sensitivity.csv')
    time_rows = read(args.data / 'verified_latency.csv')
    timing = {(int(r['n']), r['effort'], r['target']): r for r in time_rows
              if r['scenario'] == 'primary' and int(r['n']) == 2 * int(r['k'])}
    if len(records) != 132 or len(time_rows) != 342 or len(timing) != 102:
        raise ValueError('Incomplete sensitivity or timing coverage')
    sensitivity(records, args.output)
    native(timing, args.output)
    staged(timing, args.output)
