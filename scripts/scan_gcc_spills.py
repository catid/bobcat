#!/usr/bin/env python3
"""Measure GCC and Clang vector and mask spill-slot traffic in matched x86 codec objects.

Replay the compilation and reject mismatches. Count reloads folded into arithmetic instructions.
GCC marks its own stack slots with %sfp. Local arrays have separate names.
For Clang, use verbose assembly spill/reload annotations from a second
invocation with the same options. This reports instructions with explicit
vector or mask operands. The ISA audit independently checks the binary.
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

def clang_hits(cmd, work, assembly):
    flags = cmd.copy()
    flags[flags.index('-c')] = '-S'
    flags[flags.index('-o') + 1] = str(assembly)
    subprocess.run(flags + ['-fverbose-asm'], cwd=work, check=True)
    with assembly.open() as stream:
        return clang_slots(stream)

def clang_slots(lines):
    hits = collections.Counter()
    name = ''
    for line in lines:
        if line.startswith('_') and ':' in line:
            name = line.split(':', 1)[0]
        op, _, comment = line.partition('#')
        if re.search(r'\b(?:Spill|Reload)\b', comment):
            reg = re.search(r'%(zmm|ymm|xmm|k)\d+\b', op)
            if reg:
                hits[name, reg[1]] += 1
    return hits

def self_test():
    sample = """_Z3rowv:
    vmovdqu64 %zmm3, 128(%rsp) # 64-byte Spill
    vpaddw 128(%rsp), %zmm0, %zmm2 # 64-byte Folded Reload
    vmovdqu64 (%rsp,%rax), %zmm2
    movl %eax, 8(%rsp) # 4-byte Spill
_Z4maskv:
    kmovw 16(%rsp), %k2 # 2-byte Reload
    vmovaps %xmm0, (%rsp) # 16-byte Spill
    vmovaps %ymm0, (%rsp) # 32-byte Spill
"""
    expected = {('_Z3rowv', 'zmm'): 2, ('_Z4maskv', 'k'): 1,
                ('_Z4maskv', 'xmm'): 1, ('_Z4maskv', 'ymm'): 1}
    if clang_slots(sample.splitlines()) != expected:
        raise SystemExit('Clang spill annotation self-test failed')
    print('PASS: Clang vector and mask spill annotations')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path('build'))
    parser.add_argument('--osd', action='store_true', help='replay the complete x86 OSD module')
    parser.add_argument('--require-zero', action='store_true', help='fail on any vector or mask spill')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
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
        clang = 'clang' in subprocess.check_output([cmd[0], '--version'], text=True).lower()
        if args.require_zero and clang:
            raise SystemExit('--require-zero needs GCC RTL. Clang assembly annotations are diagnostic only.')
        work = Path(rule['directory'])
        idx = cmd.index('-o') + 1
        obj = work / cmd[idx]
        with tempfile.TemporaryDirectory(dir=root) as tmp:
            dump, match = Path(tmp) / 'final.rtl', Path(tmp) / obj.name
            cmd[idx] = str(match)
            extra = [] if clang else ['-fdump-rtl-final=' + str(dump)]
            subprocess.run(cmd + extra, cwd=work, check=True)
            if not filecmp.cmp(match, obj, shallow=False):
                raise SystemExit('Compiler replay mismatch in ' + obj.name)
            if clang:
                hits = clang_hits(cmd, work, Path(tmp) / 'kernel.s')
            else:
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
