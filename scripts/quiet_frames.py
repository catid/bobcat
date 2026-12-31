#!/usr/bin/env python3
"""Run the frame probe on one CPU and retain only independently quiet windows."""
import base64
import json
import os
import resource
import subprocess
import sys
import time

def ticks(cpu):
    with open('/proc/stat', encoding='ascii') as stats:
        for line in stats:
            if line.startswith(f'cpu{cpu} '):
                t = list(map(int, line.split()[1:9]))
                return sum(t) - t[3], t[3]
    raise ValueError(cpu)

def run(cpu, sibling, cmd):
    os.sched_setaffinity(0, {cpu})
    monitor = cpu if sibling < 0 else sibling
    for trial in range(1, 181):
        start, idle = ticks(monitor)
        time.sleep(.05)
        a, i = ticks(monitor)
        if a != start or i - idle < 2:
            continue
        u = resource.getrusage(resource.RUSAGE_CHILDREN)
        begin = time.monotonic_ns()
        result = subprocess.run(cmd, capture_output=True)
        elapsed = time.monotonic_ns() - begin
        v = resource.getrusage(resource.RUSAGE_CHILDREN)
        # Cover two or more scheduler ticks even for a short child process.
        # The decoder's own measurements are complete before this delay.
        if sibling >= 0 and elapsed < 30000000:
            time.sleep((30000000 - elapsed) * 1e-9)
        b, j = ticks(monitor)
        used = round(((v.ru_utime - u.ru_utime) + (v.ru_stime - u.ru_stime)) * os.sysconf('SC_CLK_TCK'))
        extra, switches = b - a - used, v.ru_nivcsw - u.ru_nivcsw
        # The native probe rejects context switches within any timed batch.
        # Startup and teardown switches are recorded separately.
        ok = result.returncode == 0 and (extra <= 1 if sibling < 0 else (b == a and j - i >= 2))
        path = os.environ.get('BOBCAT_WINDOW_LOG')
        if path:
            entry = dict(trial=trial, cpu=cpu, monitor=monitor, busy=b-a, idle=j-i, child=used,
                         switches=switches, accepted=ok, command=cmd, code=result.returncode,
                         stdout=base64.b64encode(result.stdout).decode(),
                         stderr=base64.b64encode(result.stderr).decode())
            with open(path, 'a', encoding='utf-8') as log:
                print(json.dumps(entry), file=log)
        print(f'{trial},{cpu},{monitor},{b-a},{j-i},{used},{switches},{int(ok)}', file=sys.stderr, flush=True)
        if ok or result.returncode not in (0, 75):
            sys.stdout.buffer.write(result.stdout)
            sys.stderr.buffer.write(result.stderr)
            return result.returncode
    raise SystemExit('No quiet window')

if __name__ == '__main__':
    sys.exit(run(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3:]))
