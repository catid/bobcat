#!/usr/bin/env python3
"""Compare full binary transcripts from the six frame probes."""
import csv
import hashlib
import struct
import sys
from pathlib import Path

def main(paths):
    if len(paths) != 6:
        raise SystemExit('Provide six binary transcripts, starting with scalar')
    data = Path(paths[0]).read_bytes()
    for path in paths[1:]:
        if Path(path).read_bytes() != data:
            raise SystemExit(f'Candidate transcript mismatch in {path}')
    table = csv.writer(sys.stdout, lineterminator='\n')
    table.writerow(['n', 'k', 'mode', 'flags', 'calls', 'wire_sha256', 'ordered_bytes_sha256'])
    modes = ('ULTRA_FAST', 'FAST', 'BALANCED', 'DEEP', 'LOW_RAM_32K', 'GREEDY_ONLY')
    offset = cases = total = forced = 0
    seen = set()
    while offset < len(data):
        n, k, mode, flags, calls = struct.unpack_from('<5I', data, offset)
        if not (1 <= k <= n <= 65536 and mode == cases % len(modes) and calls <= 64):
            raise SystemExit('Invalid transcript header')
        offset += 20
        nb, kb = (n + 7) // 8, (k + 7) // 8
        wire = data[offset:offset + nb]
        offset += nb
        blob = data[offset:offset + calls * kb]
        offset += calls * kb
        if offset > len(data) or len({blob[j:j+kb] for j in range(0, len(blob), kb)}) != calls:
            raise SystemExit('Truncated transcript or repeated callback')
        if mode == 0:
            if (n, k) in seen:
                raise SystemExit('Repeated shape')
            seen.add((n, k))
            current = (n, k, wire)
        elif current != (n, k, wire):
            raise SystemExit('Shape or wire changed within an effort group')
        if mode in (1, 2, 3) and not blob.startswith(previous):
            raise SystemExit(f'Lost earlier candidates at {n}/{k}, effort {mode}')
        previous = blob
        table.writerow([n, k, modes[mode], flags, calls, hashlib.sha256(wire).hexdigest(),
                        hashlib.sha256(blob).hexdigest()])
        total += calls
        forced += calls == 64
        cases += 1
    if cases != 240 or len(seen) != 40:
        raise SystemExit(f'Incomplete coverage, found {cases} cases')
    print(f'{len(data)} bytes, {cases} cases, {total} calls, {forced} full budgets, '
          f'SHA256 {hashlib.sha256(data).hexdigest()}', file=sys.stderr)

if __name__ == '__main__':
    main(sys.argv[1:])
