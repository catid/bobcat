#!/usr/bin/env python3
"""Calculate paired sensitivity estimates and assemble the public timing table."""
import argparse
import csv
import json
import math
from pathlib import Path

import numpy as np

from verified_panel import SIZE, plan, require, sha, validate, wilson
from verified_latency import block, experiments, verify_blocks

DRAWS = 50000


def read(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def write(path, rows):
    path.parent.mkdir(exist_ok=True, parents=True)
    with path.open('w') as f:
        w = csv.DictWriter(f, rows[0].keys(), lineterminator='\n')
        w.writeheader()
        w.writerows(rows)


def crossing(a, b, low, high, n):
    goal = n / 100.
    low, high = np.broadcast_arrays(np.array(low, dtype=float), np.array(high, dtype=float))
    out = np.full(low.shape, np.nan)
    good = (low > goal) & (high < goal) & (high > 0)
    out[good] = a + (b-a) * np.log(low[good]/goal)/np.log(low[good]/high[good])
    out[(low == goal) & (high < goal)] = a
    out[(high == goal) & (low > goal)] = b
    return out


def interval(samples):
    valid = np.isfinite(samples)
    invalid = int(len(samples) - valid.sum())
    if invalid >= 0.025 * len(samples):
        return '', '', invalid
    low, high = np.percentile(samples[valid], [2.5, 97.5])
    return f'{low:.6f}', f'{high:.6f}', invalid


def resample(bits, index):
    # A joint state has 2 bits for one codec or 4 bits for paired controls.
    # Multinomial sampling is equivalent to resampling entire frame IDs.
    d, count = bits.shape
    require(d in (2, 4) and int(bits.max()) <= 1, bits.shape)
    states = (np.arange(1 << d)[:, None] >> np.arange(d)) & 1
    groups = np.bincount((1 << np.arange(d)) @ bits, minlength=1 << d)
    require(np.array_equal(groups @ states, bits.sum(axis=1)), 'Joint pattern error')
    gen = np.random.Generator(np.random.PCG64(130000000 + index))
    return gen.multinomial(count, groups/count, size=DRAWS) @ states


def inputs(folder, protocol):
    points = list(plan(protocol, 0))
    frozen = json.loads((folder / 'freeze.json').read_text())
    require(frozen['runner'] == sha(Path('scripts/verified_panel.py').read_bytes()) and frozen['isa'] == 5,
            'Unexpected runner or ISA')
    require(frozen['protocol'] == sha(protocol.read_bytes()), 'Protocol drift')
    require([vars(p) for p in points] == frozen['points'], 'Panel drift')
    rows = read(folder / 'points.csv')
    require(len(rows) == len(points), 'Panel length')
    data = {}
    wires = {}
    for p, row in zip(points, rows):
        require(all(str(getattr(p, k)) == row[k] for k in ('n', 'k', 'effort', 'panel', 'db', 'first')), p.key)
        require(not any(int(row[k]) for k in ('wrong', 'false_open', 'duplicates', 'changed_on_reject')), row)
        masks = (folder / (p.key + '.bin')).read_bytes()
        trace = (folder / (p.key + '.trace')).read_bytes()
        require(sha(masks) == row['mask_sha256'] and sha(trace) == row['trace_sha256'], p.key)
        require(SIZE == len(masks) == int(row['frames']) and len(trace) == 4*SIZE, p.key)
        require(sum(masks) == int(row['losses']) and max(masks) <= 1, p.key)
        require(bytes(int(rc != 0) for rc in trace[::4]) == masks, p.key)
        require(sum(trace[1::4]) == int(row['calls']) and max(trace[1::4]) == int(row['max_calls']) <= 64, p.key)
        # Rebuild the counts from audited chunks. Verify each original segment
        # against its manifest and against the assembled frame sequence.
        stages = [0] * 4
        start = 0
        while start < SIZE:
            first = p.first + start
            prefix = folder / 'parts' / f'{p.key}_{first}'
            meta = json.loads(prefix.with_suffix('.json').read_text())
            count = meta['count']
            require(0 < count <= SIZE-start, p.key)
            mask = prefix.with_suffix('.bin').read_bytes()
            log = prefix.with_suffix('.trace').read_bytes()
            validate(p, first, count, frozen['isa'], meta, mask, log)
            require((sha(mask), sha(log)) == (meta['mask_sha256'], meta['trace_sha256']), p.key)
            require(mask == masks[start:start+count] and log == trace[4*start:4*(start+count)], p.key)
            require(meta['ram'] == int(row['ram_bytes']) and meta['wire'] == row['wire'], p.key)
            stages = [a+b for a, b in zip(stages, meta['used'])]
            start += count
        require(stages == [int(row[f'stage{i}']) for i in range(4)], p.key)
        l, h = wilson(sum(masks), SIZE)
        require((row['bler'], row['wilson_low'], row['wilson_high']) ==
                (f'{sum(masks)/SIZE:.8f}', f'{l:.8f}', f'{h:.8f}'), p.key)
        require(wires.setdefault((p.n, p.k), row['wire']) == row['wire'], p.key)
        data[p.key] = row, np.frombuffer(masks, dtype=np.uint8)
    return rows, data


def sensitivity(protocol, data):
    groups = {}
    for row in read(protocol):
        key = (row['n'], row['k'], row['effort'].removesuffix('_BEFORE'))
        groups.setdefault(key, []).append(row)
    estimates, comparisons = [], []
    for group_index, ((n, k, effort), pair) in enumerate(groups.items()):
        a, b = (float(pair[0][p + '_db']) for p in ('lo', 'hi'))
        require([r['effort'] for r in pair] in [[effort], [effort+'_BEFORE', effort]], pair)
        require(all(float(r['lo_db']) == a and float(r['hi_db']) == b for r in pair), pair)
        for stream_index, stream in enumerate(('main', 'repeat', 'pooled')):
            parts = ('main', 'repeat') if stream == 'pooled' else (stream,)
            masks = []
            for r in pair:
                prefix = f"{n}_{k}_{r['effort']}_"
                for endpoint in ('lo', 'hi'):
                    masks.append(np.concatenate([data[prefix + s + '_' + endpoint][1] for s in parts]))
            bits = np.vstack(masks)
            count = bits.shape[1]
            counts = resample(bits, group_index*3 + stream_index)
            samples = []
            values = []
            for i, r in enumerate(pair):
                x, y = bits[i*2:i*2+2]
                low, high = int(x.sum()), int(y.sum())
                db = float(crossing(a, b, low, high, count))
                require(math.isfinite(db), ('Unbracketed', n, k, r['effort'], stream, a, low, b, high))
                draws = crossing(a, b, counts[:, i*2], counts[:, i*2+1], count)
                left, right, invalid = interval(draws)
                estimates.append(dict(n=n, k=k, effort=r['effort'], stream=stream, frames_per_point=count,
                                      lo_db=a, lo_losses=low, hi_db=b, hi_losses=high,
                                      reversals=int(((1-x)*y).sum()), crossing_db=f'{db:.6f}',
                                      ci95_lo=left, ci95_hi=right, invalid_draws=invalid, draws=DRAWS))
                values.append(db)
                samples.append(draws)
            if len(pair) > 1:
                left, right, invalid = interval(samples[1]-samples[0])
                gains, drops = [int((x*(1-y)).sum()) for x, y in ((bits[:2], bits[2:]), (bits[2:], bits[:2]))]
                comparisons.append(dict(n=n, k=k, effort=effort, stream=stream, frames_per_point=count,
                                        paired_observations=2*count, gains=gains, drops=drops,
                                        lo_gains=int((bits[0]*(1-bits[2])).sum()),
                                        lo_drops=int((bits[2]*(1-bits[0])).sum()),
                                        hi_gains=int((bits[1]*(1-bits[3])).sum()),
                                        hi_drops=int((bits[3]*(1-bits[1])).sum()),
                                        delta_db=f'{values[1]-values[0]:.6f}',
                                        ci95_lo=left, ci95_hi=right, invalid_draws=invalid, draws=DRAWS))
    return estimates, comparisons


def latencies(protocol, folder, data):
    jobs = json.loads((folder / 'timing/manifest.json').read_text())
    expected = list(experiments(protocol, 0))
    require(len(jobs) == len(expected), 'Timing coverage')
    out = []
    for target in ('Zen', 'Grace', 'V8'):
        root = folder / target
        published = read(root / 'timings.csv')
        freeze = json.loads((root / 'freeze.json').read_text())
        require(freeze['target'] == target, target)
        for label, source in (('protocol', protocol), ('manifest', folder / 'timing/manifest.json'),
                              ('panel', Path('scripts/verified_panel.py')),
                              ('script', Path('scripts/verified_latency.py'))):
            require(freeze[label] == sha(source.read_bytes()), (label, target))
        if target == 'Zen':
            pin = json.loads((folder / 'sealed/freeze.json').read_text())['probe_sha256']
            require((freeze['probe'], freeze['reference']) == (pin['False'], pin['True']), target)
        if target == 'V8':
            require(freeze['host'] == sha(Path('tests/fec/verified_probe.js').read_bytes()), target)
        require(len(jobs) == len(published), target)
        for job, spec, saved in zip(jobs, expected, published):
            key = job['key']
            require(all(job[k] == v for k, v in spec.items()), key)
            if target == 'Zen':
                for ext, field in (('.dat', 'input_sha256'), ('.warm', 'warm_sha256'), ('.trace', 'trace_sha256')):
                    path = folder / 'timing' / (key + ext)
                    blob = path.read_bytes()
                    require(job[field] == sha(blob), path)
                    if ext == '.trace':
                        require(len(blob) == 4*job['count'] and sum(blob[1::4]) == job['checks'], path)
                        require(sum(status != 0 for status in blob[::4]) == job['loss'], path)
                        require(max(blob[1::4]) <= 64, path)
                    else:
                        frames = job['count'] if ext == '.dat' else 8
                        require(len(blob) == frames*job['stride'], path)
            label = f"{job['n']}_{job['k']}_{job['effort']}_main_lo"
            row = data[label][0]
            require(job['wire'] == row['wire'] and int(row['ram_bytes']) == job['ram'], key)
            log = root / (key + '.jsonl')
            raw = (root / (key + '.ns')).read_bytes()
            chunk = block(job, target)
            with log.open() as f:
                for line in f:
                    entry = json.loads(line)
                    remaining = job['count'] - entry['start']
                    require(remaining > 0 and entry['count'] == min(chunk, remaining), log)
                    require(1 <= entry['rep'] <= 180 and entry['switches'] >= 0, log)
                    require(entry['busy'] >= 0 and entry['idle'] >= 0 and entry['elapsed'] > 0, log)
            result = verify_blocks(job, target, log, raw)
            require({k: str(v) for k, v in result.items()} == saved, key)
            out.append(result)
    return out


def public(protocol, data, estimates, times):
    db = {(r['n'], r['k'], r['effort'], r['stream']): r['crossing_db'] for r in estimates}
    timing = {(r['key'], r['target']): r for r in times}
    out = []
    for row in read(protocol):
        n, k, effort = [row[x] for x in ('n', 'k', 'effort')]
        key = f'{n}_{k}_{effort}_'
        main = timing[key+'primary', 'Zen']
        for suffix in (('floor0', 'floor1') if n == '8192' else ('floor0',)):
            floor = data[key+suffix][0]
            out.append(dict(n=n, k=k, effort=effort, main_db=db[n, k, effort, 'main'],
                            repeat_db=db[n, k, effort, 'repeat'], snr_db=row['snr_db'],
                            floor_db=f"{float(floor['db']):.2f}", floor_losses=floor['losses'],
                            ram_bytes=main['ram'], zen_p50_us=main['p50_us'], zen_p99_us=main['p99_us'],
                            zen_clean_us=timing[key+'clean', 'Zen']['p50_us'],
                            grace_p99_us=timing[key+'primary', 'Grace']['p99_us'],
                            v8_p99_us=timing[key+'primary', 'V8']['p99_us']))
    return out


def weighted_quantile(timing, weights, chunk, percent):
    # Each row of weights specifies the multiplicity of each complete block.
    # At a trial rank count observations per block, then apply the weights.
    count = len(timing)
    require(count == chunk * weights.shape[1], count)
    order = np.argsort(timing, kind='stable')
    prefix = np.zeros((count+1, weights.shape[1]), dtype=np.int32)
    prefix[np.arange(1, count+1), order//chunk] = 1
    np.cumsum(prefix, axis=0, out=prefix)
    rank = (count * percent + 99)//100
    left = np.zeros(len(weights), dtype=np.int32)
    right = np.full(len(weights), count, dtype=np.int32)
    for _ in range(count.bit_length()):
        mid = (left + right)//2
        below = np.einsum('ij,ij->i', prefix[mid], weights) < rank
        left = np.where(below, mid, left)
        right = np.where(below, right, mid)
    require(np.all(right-left == 1), rank)
    return timing[order[right-1]]


def paired_timing(measured, folder):
    indexed = {(r['target'], r['key']): r for r in measured}
    rows = []
    for ctrl in measured:
        if not ctrl['key'].endswith('_BEFORE_primary'):
            continue
        target = ctrl['target']
        new = indexed[target, ctrl['key'].replace('_BEFORE_', '_')]
        require(all(new[k] == ctrl[k] for k in ('n', 'k', 'count', 'db', 'first',
                    'input_sha256', 'warm_sha256', 'ram', 'wire')), new['key'])
        chunk = block(new, target)
        count = new['count']
        require(count % chunk == 0, count)
        windows = count // chunk
        ns = []
        for job in (ctrl, new):
            path = folder / target / (job['key'] + '.ns')
            ns.append(np.fromfile(path, dtype='<i8'))
        seed = 130010000 + len(rows)//2
        gen = np.random.Generator(np.random.PCG64(seed))
        weights = gen.multinomial(windows, np.full(windows, 1/windows), size=DRAWS).astype(np.int32)
        for percent in (50, 99):
            field = f'p{percent}_us'
            a, b = [weighted_quantile(t, weights, chunk, percent) for t in ns]
            low, high = np.percentile((b-a)/1000, [2.5, 97.5])
            rows.append(dict(target=target, n=new['n'], k=new['k'], effort=new['effort'],
                             percentile=percent, frames=count, block_frames=chunk, seed=seed,
                             draws=DRAWS, before_us=ctrl[field], after_us=new[field],
                             delta_us=f"{float(new[field])-float(ctrl[field]):.3f}",
                             ci95_lo=f'{low:.3f}', ci95_hi=f'{high:.3f}'))
    return rows


def limits(times):
    budgets = {16384: (115, 190, 290, 760), 32768: (None, None, 600, 1650),
               65536: (None, None, 1250, 3600)}
    rows = []
    for n, targets in budgets.items():
        for mode, bound in enumerate(targets):
            selected = [r for r in times if r['n'] == n and 2*r['k'] == n and r['mode'] == mode
                        and r['target'] == 'Zen' and r['scenario'] != 'clean']
            require(len(selected) == 2, (n, mode))
            a, b = sorted(selected, key=lambda x: float(x['db']))
            cost = max(float(a['p99_us']), float(b['p99_us']))
            rows.append(dict(n=n, k=n//2, effort=a['effort'], lo_db=a['db'], hi_db=b['db'],
                             lo_p99_us=a['p99_us'], hi_p99_us=b['p99_us'], max_p99_us=f'{cost:.3f}',
                             budget_us=bound or '', result='measured' if not bound else
                             ('pass' if cost <= bound else 'fail')))
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--folder', type=Path, required=True)
    parser.add_argument('--protocol', type=Path, default=Path('results/verified_protocol.csv'))
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--channel-only', action='store_true')
    args = parser.parse_args()
    points, masks = inputs(args.folder / 'sealed', args.protocol)
    write(args.output / 'verified_points.csv', points)
    stats, paired = sensitivity(args.protocol, masks)
    write(args.output / 'verified_sensitivity.csv', stats)
    write(args.output / 'verified_comparison.csv', paired)
    print(len(points), 'panels,', len(stats), 'estimates,', len(paired), 'matched comparisons')
    failures = [p for p in points if p['panel'].startswith('floor')
                and int(p['losses'])]
    if not args.channel_only:
        measured = latencies(args.protocol, args.folder, masks)
        write(args.output / 'verified_latency.csv', measured)
        write(args.output / 'verified_paired_latency.csv', paired_timing(measured, args.folder))
        rows = public(args.protocol, masks, stats, measured)
        write(args.output / 'verified_benchmark.csv', rows)
        gates = limits(measured)
        write(args.output / 'verified_limits.csv', gates)
        failures.extend(r for r in gates if r['result'] == 'fail')
        print(len(measured), 'timing series,', len(rows), 'output rows')
    require(not failures, failures)
