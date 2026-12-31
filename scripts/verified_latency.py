#!/usr/bin/env python3
"""Prepare identical public inputs, then replay with one pinned client on each host."""
import argparse
import base64
import csv
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
from pathlib import Path
import resource
import struct
import subprocess
import tempfile
import time
from verified_panel import EFFORTS, commit_file, record, require, sha

TARGETS = {'Zen': (18, 82, 5), 'Grace': (2, -1, 7), 'V8': (18, 82, 8)}


def experiments(protocol, dev):
    with protocol.open() as f:
        for row in csv.DictReader(f):
            n, k = int(row['n']), int(row['k'])
            effort = row['effort']
            mode = EFFORTS.index(effort.removesuffix('_BEFORE'))
            channels = [('primary', row['snr_db']), ('clean', 'clean')]
            if n >= 8192:
                channels.append(('upper', row['hi_db']))
            for label, db in channels:
                key = f'{n}_{k}_{effort}_{label}'
                first = (126200000 if dev else 126000000) + 100000 * (db == 'clean')
                count = dev if dev else int(row['timing_frames'])
                yield dict(key=key, n=n, k=k, effort=effort, mode=mode, scenario=label,
                           db=db, first=first, count=count, stride=n + k//8)


def native(args, job, first, count, isa, **options):
    program = args.reference if job['effort'].endswith('_BEFORE') else args.candidate
    cmd = [program, *map(str, (job['n'], job['k'], job['mode'], isa, first, count, job['db'], '-'))]
    env = {k: v for k, v in os.environ.items() if not k.startswith('BOBCAT_')}
    out = subprocess.check_output(cmd, env=dict(env, **options))
    if 'BOBCAT_EMIT' in options:
        return out
    summary = json.loads(out)
    require(not any(summary[k] for k in ('wrong', 'false_open', 'changed_on_reject', 'duplicates')), summary)
    require((summary['n'], summary['k'], summary['mode'], summary['first'], summary['count'], summary['isa'])
            == (job['n'], job['k'], job['mode'], first, count, isa), summary)
    return summary


def prepare(args, items):
    root = args.inputs
    root.mkdir(exist_ok=True, parents=True)
    require(not (root / 'manifest.json').exists(), 'Choose a fresh input directory')

    def generate(job):
        first, count, key = job['first'], job['count'], job['key']
        path, log = root / (key + '.dat'), root / (key + '.trace')
        data = native(args, job, first, count, 5, BOBCAT_EMIT='1')
        require(len(data) == job['stride'] * count, key)
        commit_file(path, data)
        require(first+count <= 127000000, key)
        warm = native(args, job, 127000000, 8, 5, BOBCAT_EMIT='1')
        require(len(warm) == job['stride'] * 8, key)
        commit_file(root / (key + '.warm'), warm)
        audit = native(args, job, first, count, 5, BOBCAT_AUDIT='1', BOBCAT_TRACE=str(log))
        trace = log.read_bytes()
        require(len(trace) == count*4 and sum(trace[1::4]) == audit['checks'], key)
        require(sum(x != 0 for x in trace[::4]) == audit['loss'], key)
        print(key, audit['loss'], audit['checks'], audit['ram'], sha(data), flush=True)
        return dict(job, wire=audit['wire'], ram=audit['ram'], checks=audit['checks'], loss=audit['loss'],
                    input_sha256=sha(data), warm_sha256=sha(warm), trace_sha256=sha(trace))

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        jobs = list(pool.map(generate, items))
    seen = {}
    for job in jobs:
        key = tuple(job[x] for x in ('n', 'k', 'db', 'first', 'count'))
        value = job['input_sha256'], job['warm_sha256'], job['wire']
        require(seen.setdefault(key, value) == value, key)
    record(root / 'manifest.json', jobs)


def ticks(cpu):
    with open('/proc/stat') as f:
        for line in f:
            if line.startswith(f'cpu{cpu} '):
                t = list(map(int, line.split()[1:9]))
                return sum(t) - t[3], t[3]
    raise ValueError(cpu)


def block(job, target):
    n, mode = job['n'], job['mode']
    if job['scenario'] == 'clean':
        return 1024
    if n <= 2048:
        return (768 if n == 1024 else 384) if target == 'Zen' else (384 if n == 1024 else 192)
    if mode == 4:
        limit = {8192: 128, 16384: 64, 32768: 16, 65536: 4}[n]
    else:
        limit = {16384: 128, 32768: 64, 65536: 32}[n]
    return limit if target == 'Zen' else max(1, limit//4)


def measure_native(args, job, data, expected, log):
    cpu, sibling, isa = TARGETS[args.target]
    monitor = cpu if sibling < 0 else sibling
    result = bytearray()
    size = block(job, args.target)
    total, stride = job['count'], job['stride']
    with tempfile.TemporaryDirectory(dir=log.parent) as tmp, log.open('w') as notes:
        path, trace, timing = [Path(tmp) / name for name in ('raw', 'trace', 'ns')]
        for start in range(0, total, size):
            count = min(size, total - start)
            end = start + count
            path.write_bytes(data[start*stride:end*stride])
            for rep in range(1, 181):
                b, i = ticks(monitor)
                a = resource.getrusage(resource.RUSAGE_CHILDREN)
                t = time.monotonic_ns()
                report = native(args, job, job['first']+start, count, isa,
                                BOBCAT_WARM=str(args.inputs / (job['key'] + '.warm')),
                                BOBCAT_REPLAY=str(path), BOBCAT_TRACE=str(trace), BOBCAT_NS=str(timing))
                elapsed = time.monotonic_ns() - t
                z = resource.getrusage(resource.RUSAGE_CHILDREN)
                if sibling >= 0 and elapsed < 30000000:
                    # Include at least two scheduler ticks around a very short batch.
                    time.sleep((30000000-elapsed)*1e-9)
                b2, i2 = ticks(monitor)
                busy, idle = b2 - b, i2 - i
                used = (z.ru_utime - a.ru_utime) + (z.ru_stime - a.ru_stime)
                extra = busy - round(used * os.sysconf('SC_CLK_TCK'))
                switches = report['switches']
                require(report['wire'] == job['wire'] and report['ram'] == job['ram'], report)
                require(trace.read_bytes() == expected[4*start:4*end], (job['key'], start))
                raw = timing.read_bytes()
                require(len(raw) == 8*count, len(raw))
                ok = switches == 0 and (busy == 0 and idle >= 2 if sibling >= 0 else extra <= 1)
                entry = dict(start=start, count=count, rep=rep, cpu=cpu, monitor=monitor,
                             busy=busy, idle=idle, switches=switches, extra=extra, used=used,
                             accepted=ok, elapsed=elapsed, ns=base64.b64encode(raw).decode())
                print(json.dumps(entry), file=notes, flush=True)
                if ok:
                    result.extend(raw)
                    break
            else:
                raise ValueError(('No quiet native block', job['key'], start))
    return result


def measure_wasm(args, job, source, expected, log, path):
    wasm = args.reference if job['effort'].endswith('_BEFORE') else args.candidate
    info = dict(job, chunk=block(job, args.target))
    cmd = ['node', '--single-threaded', '--no-liftoff', args.node_script, wasm,
           args.client, json.dumps(info), source, expected, source.with_suffix('.warm'), path, log]
    log.write_bytes(b'')
    report = json.loads(subprocess.check_output(cmd))
    raw = path.read_bytes()
    for key in ('n', 'k', 'count', 'mode', 'ram', 'trace_sha256', 'input_sha256'):
        require(report[key] == job[key], (key, report))
    require(sha(raw) == report['ns_sha256'], report)
    return raw


def verify_blocks(job, target, log, raw):
    cpu, sibling, _ = TARGETS[target]
    count, attempts, kept = job['count'], 0, bytearray()
    rep = 0
    with log.open() as f:
        for line in f:
            row = json.loads(line)
            attempts += 1
            rep += 1
            require(row['cpu'] == cpu and row['monitor'] == (sibling if sibling >= 0 else cpu), row['start'])
            require(row['start'] * 8 == len(kept) and row['rep'] == rep, row['start'])
            quiet = row['busy'] == 0 and row['idle'] >= 2 if sibling >= 0 else row['extra'] <= 1
            require(row['accepted'] == (quiet and not row['switches']), row['start'])
            segment = base64.b64decode(row['ns'], validate=True)
            require(len(segment) == 8 * row['count'], row['start'])
            if row['accepted']:
                kept.extend(segment)
                rep = 0
    require(rep == 0 and len(kept) == 8*count and kept == raw, job['key'])
    ns = sorted(struct.unpack(f'<{count}q', raw))
    require(ns[0] > 0, job['key'])

    def quantile(p):
        return f'{ns[math.ceil(p*count/100)-1]/1000:.3f}'

    return dict(job, target=target, cpu=cpu, p50_us=quantile(50), p99_us=quantile(99),
                attempts=attempts, ns_sha256=sha(raw), windows_sha256=sha(log.read_bytes()))


def run(args, items):
    output = args.output
    cpu = TARGETS[args.target][0]
    require(os.sched_getaffinity(0) == {cpu} and os.nice(0) >= 15, f'Pin to CPU {cpu}, nice 15')
    require(os.getenv('CUDA_VISIBLE_DEVICES') == '', 'Disable CUDA')
    manifest = args.inputs / 'manifest.json'
    jobs = json.loads(manifest.read_text())
    require(len(items) == len(jobs), 'Manifest length')
    output.mkdir(exist_ok=True, parents=True)
    sources = dict(probe=args.candidate, reference=args.reference, script=Path(__file__),
                   protocol=args.protocol, manifest=manifest, panel=Path(__file__).with_name('verified_panel.py'))
    if args.target == 'V8':
        sources.update(client=args.client, host=args.node_script)
    state = {k: sha(p.read_bytes()) for k, p in sources.items()}
    state['target'] = args.target
    if args.target == 'V8':
        state['v8'] = subprocess.check_output(['node', '-p', 'process.versions.v8'], text=True).strip()
    freeze = output / 'freeze.json'
    if freeze.exists():
        require(json.loads(freeze.read_text()) == state, 'Timing client or inputs changed')
    else:
        require(not any(output.iterdir()), 'Use a fresh output directory')
        record(freeze, state)
    rows = []
    for expected, job in zip(items, jobs):
        require(all(job[k] == v for k, v in expected.items()), job['key'])
        key = job['key']
        path, log = output / (key + '.ns'), output / (key + '.jsonl')
        source = args.inputs / (key + '.dat')
        truth = args.inputs / (key + '.trace')
        require(sha(source.with_suffix('.warm').read_bytes()) == job['warm_sha256'], key)
        data, trace = source.read_bytes(), truth.read_bytes()
        require(sha(data) == job['input_sha256'] and sha(trace) == job['trace_sha256'], key)
        if path.exists():
            raw = path.read_bytes()
        elif args.target == 'V8':
            raw = measure_wasm(args, job, source, truth, log, path)
        else:
            raw = measure_native(args, job, data, trace, log)
            commit_file(path, raw)
        result = verify_blocks(job, args.target, log, raw)
        rows.append(result)
        print(args.target, key, result['p50_us'], result['p99_us'], result['attempts'], flush=True)
    require(all(sha(p.read_bytes()) == state[k] for k, p in sources.items()), 'Client changed')
    with (output / 'timings.csv').open('w') as f:
        writer = csv.DictWriter(f, rows[0].keys(), lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=['prepare', *TARGETS])
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--inputs', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--client', type=Path, help='Client wasm module')
    parser.add_argument('--node-script', type=Path, default=Path('tests/fec/verified_probe.js'))
    parser.add_argument('--protocol', type=Path, default=Path('results/verified_protocol.csv'))
    parser.add_argument('--dev', type=int, default=0, help='Use independent development IDs with N frames')
    parser.add_argument('--jobs', type=int, default=1, help='Workers for untimed input generation')
    opts = parser.parse_args()
    require(0 <= opts.dev <= 25000 and opts.jobs > 0, 'Invalid count')
    trials = list(experiments(opts.protocol, opts.dev))
    if opts.target == 'prepare':
        prepare(opts, trials)
    else:
        require(opts.output and (opts.client or opts.target != 'V8'), 'Missing timing arguments')
        run(opts, trials)
