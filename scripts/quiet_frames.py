#!/usr/bin/env python3
"""Run the frame probe on one CPU and retain only independently quiet windows."""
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
        result = subprocess.run(cmd, capture_output=True)
        v = resource.getrusage(resource.RUSAGE_CHILDREN)
        b, j = ticks(monitor)
        used = round(((v.ru_utime - u.ru_utime) + (v.ru_stime - u.ru_stime)) * os.sysconf('SC_CLK_TCK'))
        extra, switches = b - a - used, v.ru_nivcsw - u.ru_nivcsw
        # The native probe rejects context switches within any timed batch.
        # Startup and teardown switches are recorded separately.
        if result.returncode not in (0, 75):
            print(f'{trial},{cpu},{monitor},{b-a},{j-i},{used},{switches},0', file=sys.stderr, flush=True)
            sys.stdout.buffer.write(result.stdout)
            sys.stderr.buffer.write(result.stderr)
            return result.returncode
        ok = result.returncode == 0 and (extra <= 1 if sibling < 0 else (b == a and j - i >= 2))
        print(f'{trial},{cpu},{monitor},{b-a},{j-i},{used},{switches},{int(ok)}', file=sys.stderr, flush=True)
        if ok:
            sys.stdout.buffer.write(result.stdout)
            sys.stderr.buffer.write(result.stderr)
            return result.returncode
    raise SystemExit('No quiet window')

if __name__ == '__main__':
    sys.exit(run(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3:]))
