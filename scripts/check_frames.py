#!/usr/bin/env python3
"""Compare full binary transcripts from the six frame probes."""
import argparse
import csv
import hashlib
import struct
import sys
from pathlib import Path

MODES = ('ULTRA_FAST', 'FAST', 'BALANCED', 'DEEP', 'LOW_RAM_32K_ULTRA_FAST',
         'LOW_RAM_32K_FAST', 'LOW_RAM_32K_BALANCED', 'LOW_RAM_32K', 'GREEDY_ONLY')
REQUIRED = {(1024, 768), (2048, 512), (1021, 291), (1024, 960), (2047, 681), (1921, 960),
            (64, 51), (96, 81), (96, 11), (1024, 512), (2048, 1024), (8192, 4096),
            (16384, 4096), (16384, 8192), (16384, 12288), (32768, 16384), (65536, 32768)}


# Each pair of noise levels at 8192 shares its message. Pin both the
# complete input stream and the ordered callbacks, including failed offers.
REPLAY_INPUT = '9094c74e44e474c530bd9b84ee6338dcb073cd61ba190c36892d07f6c5d73d28'
REPLAY_OUTPUT = '54e22c4deaf75f198ce5933b32622deee1cf73692a7a43f2f95b07b61d602076'


def fixtures(path):
    """Read the exact message from each test_fec_native --emit record."""
    data = path.read_bytes()
    offset = 0
    out = []
    for expected in [8192] * 12 + [32768] + [65536] * 10:
        if offset + 4 > len(data) or struct.unpack_from('<I', data, offset)[0] != expected:
            raise SystemExit('Invalid replay order or missing frame')
        offset += 4
        split = offset + expected // 16
        out.append((expected, data[offset:split], data[split:split + expected]))
        offset = split + expected
    if offset != len(data):
        raise SystemExit('Incorrect replay length')
    if hashlib.sha256(data).hexdigest() != REPLAY_INPUT:
        raise SystemExit('Unexpected replay input or noise order')
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--short', action='store_true', help='check all short dimensions')
    group.add_argument('--replay', type=Path, help='check recoveries against this input stream')
    parser.add_argument('paths', type=Path, nargs=6, help='transcripts, starting with scalar')
    args = parser.parse_args()
    data = args.paths[0].read_bytes()
    for path in args.paths[1:]:
        if path.read_bytes() != data:
            raise SystemExit(f'Candidate transcript mismatch in {path}')
    table = csv.writer(sys.stdout, lineterminator='\n')
    table.writerow(['n', 'k', 'mode', 'flags', 'calls', 'wire_sha256', 'ordered_bytes_sha256'])
    offset = cases = total = forced = 0
    seen = set()
    previous = current = None
    targets = fixtures(args.replay) if args.replay else None
    expected = [(n, k) for n in range(1, 97) for k in range(1, n + 1)] if args.short else None
    while offset < len(data):
        if offset + 20 > len(data):
            raise SystemExit('Truncated transcript header')
        n, k, mode, flags, calls = struct.unpack_from('<5I', data, offset)
        if not (1 <= k <= n <= 65536 and mode < len(MODES) and calls <= 64):
            raise SystemExit('Invalid transcript header')
        offset += 20
        nb, kb = (n + 7) // 8, (k + 7) // 8
        wire = data[offset:offset + nb]
        offset += nb
        blob = data[offset:offset + calls * kb]
        offset += calls * kb
        if offset > len(data) or len({blob[j:j+kb] for j in range(0, len(blob), kb)}) != calls:
            raise SystemExit('Truncated transcript or repeated callback')
        label = MODES[mode]
        if targets is not None:
            if (cases >= len(targets) or mode != 4 or 2*k != n or not calls or not flags & 1 or
                    targets[cases] != (n, blob[-kb:], data[offset:offset+n])):
                raise SystemExit(f'Invalid recovery or reordered fixture at frame {cases}')
            offset += n
            label = 'LOW_RAM_32K'
        elif expected is not None:
            if cases >= len(expected) or mode != 3 or expected[cases] != (n, k):
                raise SystemExit(f'Missing or reordered short dimension at index {cases}')
        else:
            if mode != cases % len(MODES):
                raise SystemExit('Incorrect effort order')
            if mode == 0:
                if (n, k) in seen:
                    raise SystemExit('Repeated shape')
                seen.add((n, k))
                current = (n, k, wire)
            elif current != (n, k, wire):
                raise SystemExit('Shape or wire changed within an effort group')
            if mode in (1, 2, 3, 5, 6, 7) and not blob.startswith(previous):
                raise SystemExit(f'Lost earlier candidates at {n}/{k}, effort {mode}')
            previous = blob
        table.writerow([n, k, label, flags, calls, hashlib.sha256(wire).hexdigest(),
                        hashlib.sha256(blob).hexdigest()])
        total += calls
        forced += calls == 64
        cases += 1
    if targets is not None:
        complete = cases == len(targets)
    elif expected is not None:
        complete = cases == len(expected)
    else:
        complete = cases == 747 and len(seen) == 83 and REQUIRED.issubset(seen)
    if not complete:
        raise SystemExit(f'Incomplete coverage, found {cases} cases')
    if targets is not None and hashlib.sha256(data).hexdigest() != REPLAY_OUTPUT:
        raise SystemExit('Unexpected replay callback order or data')
    print(f'{len(data)} bytes, {cases} cases, {total} calls, {forced} full budgets, '
          f'SHA256 {hashlib.sha256(data).hexdigest()}', file=sys.stderr)


if __name__ == '__main__':
    main()
