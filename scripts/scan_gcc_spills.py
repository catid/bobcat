#!/usr/bin/env python3
"""Measure GCC vector and mask spill-slot traffic in matched x86 codec objects.

Recompile with a final RTL dump. Reject any mismatch with the object that
was actually linked. Count reloads folded into arithmetic instructions.
GCC marks its own stack slots with %sfp. Local arrays have separate names.
"""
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
    root = Path('build').resolve()
    commands = json.loads((root / 'compile_commands.json').read_text())
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(('object', 'function', 'rtl_mode', 'slot_instructions'))
    for target in ('ssse3', 'avx2', 'avx512'):
        source = 'bobcat_fec_' + target + '.cpp'
        rule, = [r for r in commands if Path(r['file']).name == source]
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
            print(obj.name, sum(hits.values()), file=sys.stderr)

if __name__ == '__main__':
    main()
