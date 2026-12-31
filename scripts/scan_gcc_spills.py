#!/usr/bin/env python3
"""Measure GCC vector and mask spill-slot traffic in matched x86 codec objects.

Recompile with a final RTL dump. Reject any mismatch with the object that
was actually linked. Count reloads folded into arithmetic instructions.
GCC marks its own stack slots with %sfp. Local arrays have separate names.
"""
import argparse
import collections
import csv
import filecmp
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

def instructions(path):
    name = ''
    lines = []
    with path.open() as stream:
        for line in stream:
            if line.startswith(('(', ';; Function ')):
                if lines:
                    yield name, ''.join(lines)
                lines = []
                if line.startswith(';; Function '):
                    name = line[12:].split(' (')[0]
            lines.append(line)
    if lines:
        yield name, ''.join(lines)

def classify(rtl):
    if '%sfp' not in rtl or not rtl.startswith('(insn'):
        return set()
    kinds = set()
    for mem in re.split(r'\(mem(?:/\w+)?:', rtl)[1:]:
        if '%sfp' not in mem:
            continue
        mode = mem.split()[0]
        if re.fullmatch(r'V\d+[A-Z]+', mode):
            kinds.add(mode)
        elif re.search(r'\(reg(?:/\w+)?:\w+ \d+ k[0-7]\b', rtl):
            kinds.add('mask')
    return kinds

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path('build'))
    parser.add_argument('--osd', action='store_true', help='replay the complete x86 OSD module')
    parser.add_argument('--require-zero', action='store_true', help='fail on any vector or mask spill')
    args = parser.parse_args()
    root = args.build_dir.resolve()
    commands = json.loads((root / 'compile_commands.json').read_text())
    if args.osd:
        targets = ('scalar', 'ssse3', 'avx2', 'avx2_gfni', 'avx512', 'avx512_gfni')
        expected = ['engine.cpp', 'dispatch.cpp', 'presets.cpp']
        expected.extend('osd_kernels_' + target + '.cpp' for target in targets)
        selected = [r for r in commands if '/src/soft_decision/osd/' in Path(r['file']).as_posix()]
    else:
        expected = ['bobcat_fec_' + target + '.cpp' for target in ('ssse3', 'avx2', 'avx512')]
        selected = [r for r in commands if Path(r['file']).name in expected]
    found = sorted(Path(r['file']).name for r in selected)
    if found != sorted(expected):
        raise SystemExit(f'Expected exactly {sorted(expected)}, found {found}')
    total = 0
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(('object', 'function', 'rtl_mode', 'slot_instructions'))
    for source in expected:
        rule, = [r for r in selected if Path(r['file']).name == source]
        cmd = shlex.split(rule['command'])
        work = Path(rule['directory'])
        idx = cmd.index('-o') + 1
        obj = work / cmd[idx]
        with tempfile.TemporaryDirectory(dir=root) as tmp:
            dump, match = Path(tmp) / 'final.rtl', Path(tmp) / obj.name
            cmd[idx] = str(match)
            subprocess.run(cmd + ['-fdump-rtl-final=' + str(dump)], cwd=work, check=True)
            if not filecmp.cmp(match, obj, shallow=False):
                raise SystemExit('Compiler replay mismatch in ' + obj.name)
            hits = collections.Counter((fn, mode) for fn, insn in instructions(dump)
                                       for mode in classify(insn))
            for (fn, mode), n in sorted(hits.items()):
                writer.writerow((obj.name, fn, mode, n))
            total += sum(hits.values())
            print(obj.name, sum(hits.values()), file=sys.stderr)
    if args.require_zero and total:
        raise SystemExit(f'{total} vector or mask spill instructions')

if __name__ == '__main__':
    main()
