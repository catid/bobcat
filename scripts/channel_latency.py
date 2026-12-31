#!/usr/bin/env python3
"""Produce and compare noisy DEEP latency records from the public API."""
import csv
import hashlib
from pathlib import Path
import subprocess
import sys

root = Path('build-channel')
targets = {'Zen': (18, 82, 5), 'Grace': (2, -1, 7), 'V8': (18, 82, 8)}
fields = ['target', 'n', 'k', 'low_ram', 'es_n0_cdb', 'sha256', 'frame',
          'status', 'calls', 'ns', 'interrupted_retries']
window = ['target', 'n', 'k', 'low_ram', 'es_n0_cdb', 'attempt', 'cpu', 'monitor',
          'busy_ticks', 'idle_ticks', 'child_ticks', 'involuntary_switches', 'accepted']


def cases():
    with open('results/channel_samples.csv') as file:
        data = list(csv.DictReader(file))
    ids = [(r['n'], r['k'], r['low_ram']) for r in data]
    if len(data) != 45 or any(ids[i] != ids[i // 3 * 3] for i in range(len(data))):
        raise ValueError('Expected triples at each shape')
    for r in data[1::3]:
        n, k, low = int(r['n']), int(r['k']), int(r['low_ram'])
        cdb = round(100 * float(r['es_n0_db']))
        yield (n, k, low, cdb), 128 if n <= 8192 else 64, root / 'data' / f'{n}_{k}_{low}_{cdb}.raw'


def generate():
    (root / 'data').mkdir(exist_ok=True, parents=True)
    for point, count, path in cases():
        with path.open('wb') as out:
            subprocess.run([root / 'generate', *map(str, point), str(count), 'emit'], stdout=out, check=True)


def run(target):
    cpu, sibling, isa = targets[target]
    driver = (['node', '--single-threaded', '--no-liftoff', 'tests/fec/channel_latency.js', root / 'replay.wasm']
              if target == 'V8' else [root / 'replay'])
    with (root / (target + '.csv')).open('w') as log, (root / (target + '.windows')).open('w') as ticks:
        rows = csv.writer(log, lineterminator='\n')
        windows = csv.writer(ticks, lineterminator='\n')
        rows.writerow(fields)
        windows.writerow(window)
        for point, count, path in cases():
            n, k, low, _ = point
            blob = path.read_bytes()
            if len(blob) != count * (n + (k + 7) // 8):
                raise ValueError(path)
            digest = hashlib.sha256(blob).hexdigest()
            args = ['taskset', '-c', str(cpu), sys.executable, '-B', 'scripts/quiet_frames.py',
                    str(cpu), str(sibling), *driver, *map(str, [n, k, low, isa, count]), path]
            result = subprocess.run(args, capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError((point, result.stderr[-1500:]))
            trials = list(csv.reader(result.stderr.splitlines()))
            if trials[-1][-1] != '1' or any(len(t) != 8 for t in trials):
                raise ValueError(trials)
            for attempt in trials:
                windows.writerow([target, *point, *attempt])
            frames = list(csv.reader(result.stdout.splitlines()))
            if len(frames) != count:
                raise ValueError((point, len(frames)))
            for i, row in enumerate(frames):
                if len(row) != 5 or int(row[0]) != i or int(row[3]) <= 0:
                    raise ValueError(row)
                rows.writerow([target, *point, digest, *row])
            print(target, point, trials[-1], flush=True)
            log.flush()
            ticks.flush()


def compare():
    observations, clocks, summary = [], [], []
    for target in targets:
        with (root / (target + '.csv')).open() as src:
            observations.extend(list(csv.DictReader(src)))
        with (root / (target + '.windows')).open() as src:
            clocks.extend(list(csv.DictReader(src)))
    seen = 0
    for point, count, path in cases():
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        reference = None
        for target, (cpu, sibling, _) in targets.items():
            def matches(row):
                return row['target'] == target and tuple(int(row[f]) for f in fields[1:5]) == point
            accepted = [r for r in clocks if matches(r) and r['accepted'] == '1']
            if len(accepted) != 1:
                raise ValueError((target, point))
            w = accepted[0]
            if int(w['cpu']) != cpu or int(w['monitor']) != (cpu if sibling < 0 else sibling):
                raise ValueError(w)
            busy = int(w['busy_ticks'])
            if (busy > int(w['child_ticks']) + 1 if sibling < 0 else busy != 0 or int(w['idle_ticks']) < 2):
                raise ValueError(w)
            samples = [r for r in observations if matches(r)]
            seen += len(samples)
            if len(samples) != count or any(r['sha256'] != digest or int(r['frame']) != i
                                            for i, r in enumerate(samples)):
                raise ValueError((point, target, 'fixture mismatch'))
            decisions = [(int(r['status']), int(r['calls'])) for r in samples]
            if reference is not None and decisions != reference:
                raise ValueError((point, target, 'decoder disagreement'))
            reference = decisions
            times = sorted(int(r['ns']) for r in samples)
            summary.append([target, *point, count, sum(s != 0 for s, _ in decisions),
                            sum(c for _, c in decisions), (times[count//2-1] + times[count//2])/2,
                            times[(95*count+99)//100-1], max(times),
                            sum(int(r['interrupted_retries']) for r in samples)])
    if seen != len(observations):
        raise ValueError('Unexpected rows')
    for filename, columns, values in [('noisy_frames', fields, observations), ('noisy_windows', window, clocks)]:
        with open('results/' + filename + '.csv', 'w') as out:
            writer = csv.DictWriter(out, columns, lineterminator='\n')
            writer.writeheader()
            writer.writerows(values)
    with open('results/noisy_decode.csv', 'w') as out:
        writer = csv.writer(out, lineterminator='\n')
        writer.writerow(fields[:5] + ['count', 'misses', 'calls', 'median_ns', 'p95_ns', 'max_ns', 'retries'])
        writer.writerows(summary)


if __name__ == '__main__':
    action, = sys.argv[1:]
    if action == 'generate':
        generate()
    elif action == 'compare':
        compare()
    else:
        run(action)
