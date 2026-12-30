#!/usr/bin/env python3
"""Conservatively count direct stack references by register class in primary objects."""
import csv
import re
import subprocess
import sys
from pathlib import Path

def scan(name, disassembly, arm=False):
    classes = ('q', 'd', 's', 'v') if arm else ('xmm', 'ymm', 'zmm', 'k')
    hits = dict.fromkeys(classes, 0)
    seen = set()
    current = ''
    stack = re.compile(r'\[(?:sp|x29)(?:,|\])' if arm else r'\(%(?:rsp|rbp)(?:,|\))')
    for line in disassembly.splitlines():
        if re.match('^[0-9a-f]+ <', line):
            current = line.split('<', 1)[1].removesuffix('>:')
        line = line.split("\t", 2)[-1]
        if not stack.search(line):
            continue
        for key in classes:
            pattern = (r'\b' if arm else '%') + key + r'\d+\b'
            if re.search(pattern, line):
                hits[key] += 1
                seen.add(current)
    for key, value in hits.items():
        table.writerow((name, key, value, len(seen)))

if __name__ == '__main__':
    table = csv.writer(sys.stdout, lineterminator='\n')
    table.writerow(('object', 'register_class', 'direct_references', 'functions_with_any_reference'))
    for path in sorted(Path('build/CMakeFiles').glob('bobcat_fec*/src/fec/*.o')):
        scan(path.name, subprocess.check_output(['objdump', '-dC', path], text=True))
    if len(sys.argv) > 1:
        scan('neon.o', Path(sys.argv[1]).read_text(), True)
