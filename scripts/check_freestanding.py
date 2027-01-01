#!/usr/bin/env python3
"""Build and check the six Bobcat 2.0 freestanding wasm32 modules."""
# SPDX-License-Identifier: BSD-3-Clause
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from audit_isa import check_wasm_reactor_metadata, parse_wasm_binary_metadata

PROFILES = {'Full': '1111', 'Caracal': '1110', 'AirGap': '1100'}
BROTLI_LIMIT = {'AirGap': 28000, 'Caracal': 110 * 1024, 'Full': 190 * 1024}
# wasm32 pointers, sizes and scalar arguments are all i32.
ARITY = {
    'abi_version': 0, 'version_string': 0, 'detected_isa': 0, 'isa_name': 1, 'status_string': 1,
    'workspace_alignment': 0, 'params_valid': 2, 'wire_fingerprint': 2, 'plan_bytes': 2,
    'fec_plan_init': 4, 'encode_with_plan': 3, 'decode_soft_with_plan': 7, 'scratch_bytes': 4,
    'plan_info': 2, 'decode_soft_q8': 8, 'decode_soft_q8_with_plan': 7,
    'encode': 4, 'decode_soft': 8, 'decode_hard': 8, 'boxplus_q4_i8': 2, 'boxplus_q4_array': 4,
    'combine_xor_q4': 5, 'glare_filter_q4': 4, 'glare_filter_quads224_q4': 4,
    'sip40_seal': 7, 'sip40_open': 7,
}


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def check_types(wat, scalar):
    """Read canonical wasm2wat output without debug names, after validation."""
    # Exclude data bytes and quoted names. Check types as well as instructions,
    # including conversions whose result is an integer.
    code = '\n'.join(s for s in wat.splitlines() if not s.lstrip().startswith('(data '))
    code = re.sub(r'"(?:[^"\\]|\\.)*"|;;[^\n]*|\(;.*?;\)', '', code)
    require(not re.search(r'(?<![a-zA-Z0-9])f(?:16|32|64)|relaxed', code), 'float or relaxed SIMD')
    if scalar:
        require(not re.search(r'\bv128\b|\bi\d+x\d+\.', code), 'SIMD in scalar module')
    functions = dict(re.findall(r'^  \(func \(;(\d+);\) \(type \d+\) (.*)$', wat, re.M))
    exports = dict(re.findall(r'^  \(export "bobcat_(\w+)" \(func (\d+)\)\)', wat, re.M))
    require(exports.keys() == ARITY.keys(), 'wasm32 function names')
    for name, count in ARITY.items():
        args = '(param ' + ' '.join(['i32'] * count) + ') ' if count else ''
        result = 'i64' if name == 'wire_fingerprint' else 'i32'
        require(functions.get(exports[name]) == args + '(result ' + result + ')', name)


def instructions(disassembly, scalar):
    # Exclude local declaration runs such as local[3..9] and byte continuations.
    ops = [op for op in re.findall(r'\|[ \t]+(\S+)', disassembly) if not op.startswith('local[')]
    require(ops and all(re.fullmatch(r'[a-z0-9_.]+', op) for op in ops), 'unrecognized instruction')
    floats = sum(bool(re.search(r'f16|f32|f64', op)) for op in ops)
    relaxed = sum('relaxed' in op for op in ops)
    simd = sum(bool(re.match(r'(?:v128|[if]\d+x\d+)\.', op)) for op in ops)
    require(floats == relaxed == 0 and (simd == 0) == scalar, 'unexpected instruction set')
    return dict(opcodes=len(ops), simd=simd, floats=floats, relaxed=relaxed)


def run(*cmd):
    return subprocess.check_output(cmd, text=True)


def check(root, profile, isa, build):
    regime = PROFILES[profile]
    scalar = isa == 'scalar'
    folder = root / f'{profile}-{isa}'
    path = folder / 'bobcat.wasm'
    if build:
        flags = {'BOBCAT_WASM_SIZE': '0'}
        flags['BOBCAT_MAX_BLOCK'] = {'AirGap': '256', 'Caracal': '2048', 'Full': '65536'}[profile]
        subprocess.run(['bash', 'scripts/build_freestanding.sh', folder, isa], check=True,
                       env={**os.environ, **flags}, stdout=sys.stderr)
    run('wasm-validate', *(['--disable-simd'] if scalar else []), path)
    raw = path.read_bytes()
    errors = check_wasm_reactor_metadata(str(path), parse_wasm_binary_metadata(raw), caller_memory=True)
    require(not errors, errors)
    check_types(run('wasm2wat', '--no-debug-names', path), scalar)
    counts = instructions(run('wasm-objdump', '-d', path), scalar)
    metrics = json.loads(run('node', 'tests/fec/freestanding_probe.js', path, isa, regime))
    wire = metrics.pop('wire')
    require(len(wire) == sum(int(x) * n for x, n in zip(regime, [3, 2, 10, 9])), profile)
    require(metrics['roundtrips'] == 24 * len(wire), profile)
    require(metrics['airgap_shapes'] == 32896, profile)
    require(metrics['airgap_roundtrips'] == 4 * 32896, profile)
    return (dict(profile=profile, isa=isa, module=len(raw), **metrics, **counts,
                 sha256=hashlib.sha256(raw).hexdigest()), wire)


def self_test():
    lines = []
    for index, (name, count) in enumerate(ARITY.items()):
        args = '(param' + ' i32' * count + ') ' if count else ''
        result = 'i64' if name == 'wire_fingerprint' else 'i32'
        lines.append(f'  (func (;{index};) (type {index}) {args}(result {result})')
        lines.append(f'  (export "bobcat_{name}" (func {index}))')
    fixture = '\n'.join(lines) + '\n  (data (i32.const 0) "f32")\n  i32.const 0xf32'
    check_types(fixture, True)
    require(instructions('| local[3..9] type=i32\n| local.get 3\n| end', True)['opcodes'] == 2,
            'local declaration counted')
    for bad in [fixture + '\n (local f32)', fixture + '\n i32.trunc_sat_f32_s',
                fixture + '\n (local v128)', fixture + '\n i8x16.relaxed_swizzle',
                fixture.replace('(result i64)', '(result i32)'),
                fixture.replace('(param i32)', '(param i64)')]:
        try:
            check_types(bad, True)
        except ValueError:
            continue
        raise ValueError('missed malformed module')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path('build-freestanding'))
    parser.add_argument('--check-only', action='store_true', help='reuse the six compiled modules')
    parser.add_argument('--self-test', action='store_true', help='only test the text parsers')
    args = parser.parse_args()
    self_test()
    if args.self_test:
        return
    rows, wires = [], {}
    for profile in PROFILES:
        for isa in ('simd128', 'scalar'):
            row, wire = check(args.build_dir, profile, isa, not args.check_only)
            for shape, value in wire.items():
                require(wires.setdefault(shape, value) == value, (shape, profile, isa))
            rows.append(row)
    writer = csv.DictWriter(sys.stdout, rows[0], lineterminator='\n')
    writer.writeheader()
    writer.writerows(rows)
    require(len({row['airgap_digest'] for row in rows}) == 1, 'AirGap profile wire mismatch')
    for row in rows:
        if row['isa'] == 'simd128':
            cap = BROTLI_LIMIT[row['profile']]
            require(row['brotli11'] <= cap, (row['profile'], row['brotli11'], cap))


if __name__ == '__main__':
    main()
