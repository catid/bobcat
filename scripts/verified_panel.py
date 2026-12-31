#!/usr/bin/env python3
"""Run the public Bobcat 1.0 tagged BPSK panel. See BENCHMARKS.md for the build."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

EFFORTS = ('UF', 'FAST', 'BAL', 'DEEP', 'LOW_RAM_32K')
SEEDS = (52000000, 52100000, 52200000)
DEV = (125000000, 125100000, 125200000)
SIZE = 25000


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def sha(blob):
    return hashlib.sha256(blob).hexdigest()


def commit_file(path, data):
    temp = path.with_name(path.name + '.part')
    temp.write_bytes(data)
    temp.replace(path)


def record(path, obj):
    commit_file(path, (json.dumps(obj, indent=2, sort_keys=True) + '\n').encode())


@dataclass(frozen=True)
class Point:
    n: int
    k: int
    effort: str
    panel: str
    first: int
    count: int
    db: str

    @property
    def mode(self):
        return EFFORTS.index(self.effort.removesuffix('_BEFORE'))

    @property
    def key(self):
        return f'{self.n}_{self.k}_{self.effort}_{self.panel}'


def plan(protocol, dev):
    seeds = DEV if dev else SEEDS
    count = dev or SIZE
    with protocol.open() as f:
        for row in csv.DictReader(f):
            n, k, effort = int(row['n']), int(row['k']), row['effort']
            require(float(row['lo_db']) < float(row['hi_db']), row)
            for group, first in zip(('main', 'repeat'), seeds[:2]):
                for end in ('lo', 'hi'):
                    yield Point(n, k, effort, group + '_' + end, first, count, row[end + '_db'])
            for i, db in enumerate([row['floor_db'], *row['extra_floor_db'].split()]):
                yield Point(n, k, effort, f'floor{i}', seeds[2], count, db)


def validate(p, first, count, isa, r, masks, trace):
    require((p.n, p.k, p.mode, first, count, isa, float(p.db)) ==
            tuple(r[k] for k in ('n', 'k', 'mode', 'first', 'count', 'isa', 'db')), p.key)
    require(not any(r[k] for k in ('clean', 'wrong', 'false_open', 'duplicates', 'changed_on_reject'))
            and r['audit'] == 1, r)
    require(len(trace) == 4 * count and len(masks) == count and sum(masks) == r['loss'], p.key)
    require(len(r['wire']) == 16 and int(r['wire'], 16) != 0, r)
    require(0 < r['ram'] <= (32768 if p.mode == 4 else 524288), r)
    calls = trace[1::4]
    require(max(calls) == r['maxcalls'] <= 64 and sum(calls) == r['checks'], p.key)
    stages = [0] * 4
    for i, error in enumerate(masks):
        status, offers, stage, flags = trace[4*i:4*i+4]
        require(status in (0, 1, 2, 18) and error == int(status != 0)
                and bool(flags & 1) == (status == 0) and not (flags & 2)
                and bool(flags & 4) == (p.mode == 4) and bool(flags & 8) == (status == 18), (p.key, i))
        if not status:
            require(offers and stage <= min(3, p.mode), (p.key, i))
            stages[stage] += 1
    require(stages == r['used'], p.key)


def wilson(c, n):
    z = 1.959963984540054
    p = c/n
    a = p + z*z/(2*n)
    b = z*math.sqrt((p*(1-p)+z*z/(4*n))/n)
    d = 1 + z*z/n
    return (max(0, (a-b)/d) if c else 0, min(1, (a+b)/d) if c < n else 1)


def run(args):
    output = args.output
    output.mkdir(parents=True, exist_ok=True)
    binaries = {True: args.reference.resolve(), False: args.candidate.resolve()}
    ids = {str(key): sha(path.read_bytes()) for key, path in binaries.items()}
    points = list(plan(args.protocol, args.dev))
    require(len(points) == len({p.key for p in points}) > 0, 'Duplicate or empty protocol')
    for p in points:
        require(0 <= p.mode <= 4 and math.isfinite(float(p.db)), p)
    freeze = dict(protocol=sha(args.protocol.read_bytes()), probe_sha256=ids, isa=args.isa,
                  runner=sha(Path(__file__).read_bytes()), points=[vars(p) for p in points])
    identity = output / 'freeze.json'
    if identity.exists():
        require(json.loads(identity.read_text()) == freeze, 'Frozen protocol, runner or binary changed')
    else:
        require(not any(output.iterdir()), 'Use an empty directory for a new panel')
        record(identity, freeze)
    print(f'Protocol {sha(identity.read_bytes())}   {len(points)} points', flush=True)
    parts = output / 'parts'
    parts.mkdir(exist_ok=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith('BOBCAT_')}

    def blocks(p):
        limit = 250 if p.n == 65536 and p.mode == 4 else 1250
        for start in range(0, p.count, limit):
            yield p, p.first + start, min(p.count - start, limit)

    def execute(job):
        p, first, count = job
        target = binaries[p.effort.endswith('_BEFORE')]
        name = parts / f'{p.key}_{first}'
        mask, log, meta = (name.with_suffix(ext) for ext in ('.bin', '.trace', '.json'))
        if not meta.exists():
            cmd = [str(target), *map(str, (p.n, p.k, p.mode, args.isa, first, count, p.db, mask))]
            cp = subprocess.run(cmd, env=dict(env, BOBCAT_AUDIT='1', BOBCAT_TRACE=str(log)),
                                text=True, capture_output=True)
            require(cp.returncode == 0, (cmd, cp.returncode, cp.stdout, cp.stderr))
            r = json.loads(cp.stdout)
            bits, trace = mask.read_bytes(), log.read_bytes()
            validate(p, first, count, args.isa, r, bits, trace)
            r.update(mask_sha256=sha(bits), trace_sha256=sha(trace))
            record(meta, r)
        r = json.loads(meta.read_text())
        bits, trace = mask.read_bytes(), log.read_bytes()
        validate(p, first, count, args.isa, r, bits, trace)
        require((sha(bits), sha(trace)) == (r['mask_sha256'], r['trace_sha256']), name)
        return r, bits, trace

    wires = {}

    def combine(p, pool):
        runs = list(pool.map(execute, blocks(p)))
        masks = b''.join(b for _, b, _ in runs)
        trace = b''.join(t for _, _, t in runs)
        require(len(masks) == p.count and len({r['ram'] for r, _, _ in runs}) == 1, p.key)
        wire = runs[0][0]['wire']
        require(all(r['wire'] == wire for r, _, _ in runs), p.key)
        require(wires.setdefault((p.n, p.k), wire) == wire, p.key)
        loss = sum(masks)
        low, high = wilson(loss, p.count)
        ram = runs[0][0]['ram']
        summary = dict(n=p.n, k=p.k, effort=p.effort, panel=p.panel, db=p.db, first=p.first,
                       frames=p.count, losses=loss, bler=f'{loss/p.count:.8f}', wilson_low=f'{low:.8f}',
                       wilson_high=f'{high:.8f}', ram_bytes=ram, calls=sum(trace[1::4]),
                       max_calls=max(trace[1::4]), wrong=0, false_open=0, duplicates=0, changed_on_reject=0,
                       wire=wire, mask_sha256=sha(masks), trace_sha256=sha(trace))
        for i in range(4):
            summary['stage' + str(i)] = sum(r['used'][i] for r, _, _ in runs)
        for suffix, data in (('.bin', masks), ('.trace', trace)):
            commit_file(output / (p.key + suffix), data)
        print(p.key, p.db, loss, p.count, summary['calls'], ram, flush=True)
        return summary

    # Blocks start on fixed frame IDs and are concatenated in input order.
    with ThreadPoolExecutor(max_workers=args.jobs) as workers:
        rows = [combine(p, workers) for p in points]
    require(all(sha(path.read_bytes()) == ids[str(key)] for key, path in binaries.items()), 'Binary changed')
    path = output / 'points.csv'
    with path.with_suffix('.tmp').open('w') as f:
        writer = csv.DictWriter(f, rows[0].keys(), lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    path.with_suffix('.tmp').replace(path)
    print(f'{len(rows)} points, {sum(row["frames"] for row in rows)} frames, SHA256 {sha(path.read_bytes())}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--protocol', type=Path, default=Path('results/verified_protocol.csv'))
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--isa', type=int, default=5, choices=(1, 2, 3, 5, 7))
    parser.add_argument('--dev', type=int, default=0, help='Use independent development IDs, N frames per point')
    options = parser.parse_args()
    require(0 <= options.dev <= SIZE and options.jobs > 0, 'Invalid count')
    run(options)
