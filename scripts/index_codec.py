#!/usr/bin/env python3
"""Index the source distribution and the two linked ELF libraries.

Use Python 3, tree-sitter and tree-sitter-cpp. The source index includes
conditional implementations. The ELF table records emitted definitions.
"""
import csv
import hashlib
from pathlib import Path
import re
import subprocess
from tree_sitter import Language, Parser
import tree_sitter_cpp

parser = Parser(Language(tree_sitter_cpp.language()))

def text(node):
    return ' '.join(node.text.decode('utf-8', 'replace').split()) if node else ''

def label(decl):
    while decl and decl.type in ('function_declarator', 'pointer_declarator', 'reference_declarator',
                                 'array_declarator', 'init_declarator', 'parenthesized_declarator'):
        child = decl.child_by_field_name('declarator')
        if not child and decl.named_children:
            child = decl.named_children[0]
        decl = child
    return text(decl)

def walk(node, scopes, path):
    kind = node.type
    names = []
    if kind in ('class_specifier', 'struct_specifier', 'namespace_definition', 'enum_specifier',
                'union_specifier', 'alias_declaration', 'preproc_def', 'preproc_function_def'):
        names = [text(node.child_by_field_name('name'))]
    elif kind in ('function_definition', 'declaration', 'type_definition'):
        names = [label(x) for x in node.children_by_field_name('declarator')]
    for name in names:
        if not name or len(name) >= 200:
            continue
        start, end = node.start_point.row + 1, node.end_point.row + int(node.end_point.column != 0)
        symbols.writerow((path, '::'.join(scopes + [name]), kind, start, end, f'{path}#L{start}-L{end}'))
        if kind in ('namespace_definition', 'struct_specifier', 'class_specifier', 'union_specifier'):
            scopes = scopes + [name]
    if kind not in ('function_definition', 'compound_statement', 'initializer_list', 'comment'):
        for child in node.named_children:
            walk(child, scopes, path)

def writer(f, fields):
    handle = csv.writer(f, lineterminator='\n')
    handle.writerow(fields)
    return handle

with open('results/source_files.csv', 'w') as inventory, open('results/source_symbols.csv', 'w') as definitions:
    files = writer(inventory, ('path', 'lines', 'bytes', 'sha256'))
    symbols = writer(definitions, ('path', 'name', 'kind', 'first_line', 'last_line', 'location'))
    # Include binding sources, tests, tools and build recipes. Exclude
    # generated results and local products even in a populated build tree.
    tracked = subprocess.check_output(['git', 'ls-files', '-z'], text=True)
    paths = [Path(f) for f in tracked.split('\0') if f and (
        f in ('CMakeLists.txt', 'Package.swift') or
        f.split('/')[0] in {'abi', 'include', 'src', 'cmake', 'scripts', 'tests', 'tools',
                            'proofs', 'bindings', 'fuzz', 'bench', '.github', 'data'})]
    for path in sorted(paths):
        blob = path.read_bytes()
        files.writerow((path, len(blob.splitlines()), len(blob), hashlib.sha256(blob).hexdigest()))
        if path.suffix in ('.c', '.cpp', '.h', '.hpp', '.inl', '.inc'):
            walk(parser.parse(blob).root_node, [], path)

with open('results/linked_symbols.csv', 'w') as output:
    linked = writer(output, ('library', 'address_hex', 'size_bytes', 'type', 'symbol'))
    for lib in ('libbobcat.so', 'libbobcat_soft_decision.so'):
        rows = subprocess.check_output(['nm', '-CS', '--defined-only', 'build/' + lib], text=True)
        for row in rows.splitlines():
            m = re.match(r'^([a-f0-9]+) (?:([a-f0-9]+) )?(\w) (.+)$', row)
            if m:
                linked.writerow((lib, m[1], int(m[2] or '0', 16), m[3], m[4]))
