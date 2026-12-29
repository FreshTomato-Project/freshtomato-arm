#!/usr/bin/env python3
"""Compare literal router defaults with tomato.cgi validation rules."""

import argparse
import ast
import re
import socket
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STRING = r'"(?:\\.|[^"\\])*"'
TOKEN = re.compile(STRING + r"|/\*.*?\*/|//[^\n]*", re.S)
ROW = re.compile(r'^\s*\{\s*"([\w./:-]+)"\s*,\s*(.*?)\s*\}\s*,?\s*$')
CALL = re.compile(r'^\s*(\w+)\((\d+|i)\)\s*$')
NUMBER = r'-?(?:0[xX][\da-fA-F]+|\d+)'
BOUNDS = re.compile(rf'V_(RANGE|LENGTH|TEXT)\(\s*({NUMBER}),\s*({NUMBER})\s*\)')
ALIAS = re.compile(rf'#\s*define\s+(V_\w+)\s+VT_(RANGE|LENGTH|TEXT),\s*\{{\s*\.\w\s*=\s*({NUMBER})\s*\}},\s*\{{\s*\.\w\s*=\s*({NUMBER})\s*\}}')


# Read C source without comments, retaining strings and original line numbers.
def read(path):
    return TOKEN.sub(lambda m: ' ' + '\n' * m[0].count('\n') if m[0].startswith('/') else m[0], path.read_text())


# Resolve two-stage token-pasting helpers for OpenVPN and WireGuard.
# Return a mapping from (helper, index) to the unique quoted literal.
def indexed_literals(source):
    redirects = dict(re.findall(r'#\s*define\s+(\w+)\(i\)\s+(\w+)\(i\)', source))
    prefixes = dict(re.findall(r'#\s*define\s+(\w+)\(i\)\s+(\w+)##i', source))
    constants = defaultdict(set)
    for prefix, index, value in re.findall(r'#\s*define\s+(\w+_)(\d+)[ \t]+("[0-9]+")[ \t]*$', source, re.M):
        constants[prefix, index].add(value)
    return {(name, index): next(iter(values))
            for name, helper in redirects.items()
            for (prefix, index), values in constants.items()
            if prefixes.get(helper) == prefix and len(values) == 1}


# Return table entries grouped by key, expanding literal indexed block calls.
def table(source, name):
    constants = indexed_literals(source)
    lines = source.splitlines()
    macros = defaultdict(list)
    pending = []
    active = False
    block = None
    for number, line in enumerate(lines, 1):
        if block:
            macros[block].append((number, line.rstrip('\\')))
            if not line.endswith('\\'):
                block = None
            continue
        define = re.match(r'\s*#\s*define\s+(\w+)\(i\)\s*\\$', line)
        if define:
            block = define[1]
        elif re.search(rf'\b{name}\s*\[\]\s*=\s*\{{', line):
            active = True
        elif active:
            if re.match(r'^\s*};', line):
                break
            pending.append((number, line, None))
    else:
        raise ValueError(f'cannot locate complete {name} table')

    entries = defaultdict(dict)
    seen = set()
    while pending:
        number, line, index = pending.pop()
        call = CALL.match(line)
        if call:
            key = call[1]
            arg = index if call[2] == 'i' else call[2]
            if (key, arg) not in seen:
                seen.add((key, arg))
                pending.extend((n, text, arg) for n, text in macros[key])
            continue
        if index is not None:
            line = re.sub(r'"\s*#i\s*"', index, line)
            line = re.sub(r'"\s*#i\b', index + '"', line)
            if '(i)' in line:
                line = re.sub(r'\b(\w+)\(i\)', lambda m: constants.get((m[1], index), m[0]), line)
        row = ROW.match(line)
        if row:
            entries[row[1]][row[2]] = number
    if not entries:
        raise ValueError(f'no entries in {name}')
    return entries


# Decode a sequence of ordinary C string literals to bytes, skipping expressions.
def literal(expr):
    if not re.fullmatch(rf'(?:{STRING}\s*)+', expr):
        return None
    if re.search(r'\\[0-9xXuU]', expr):
        return None
    return ''.join(ast.literal_eval(s) for s in re.findall(STRING, expr)).encode().split(b'\0')[0]


# Return whether httpd accepts these bytes, or None for an unsupported rule.
def valid(value, rule, aliases):
    if rule in ('V_IP', 'V_IPOPT'):
        if not value:
            return rule == 'V_IPOPT'
        parts = value.split(b'.')
        return len(parts) == 4 and all(re.fullmatch(rb'\s*\d{1,3}', p) and int(p) <= 255 for p in parts)
    if rule in ('V_IPV6(0)', 'V_IPV6(1)'):
        if not value:
            return rule == 'V_IPV6(0)'
        try:
            socket.inet_pton(socket.AF_INET6, value.decode('ascii'))
            return True
        except (OSError, UnicodeError):
            return False
    bounds = BOUNDS.fullmatch(rule)
    spec = bounds.groups() if bounds else aliases.get(rule)
    if not spec:
        return None
    kind, low, high = spec
    if kind == 'RANGE':
        if not re.fullmatch(rb'\s*[+-]?\d+', value):
            return False
        size = int(value)
    else:
        size = len(value.replace(b'\r', b'') if kind == 'TEXT' else value)
    return int(low, 0) <= size <= int(high, 0)


# Compare unambiguous rows in a router tree and return nonempty mismatch count.
def audit(router, verbose):
    defaults = table(read(router / 'shared/defaults.c'), 'router_defaults')
    source = read(router / 'httpd/tomato.c')
    rules = table(source, 'nvset_list')
    aliases = {key: (kind, lo, hi) for key, kind, lo, hi in ALIAS.findall(source)}
    checked = empty = failed = exceptions = skipped = variants = unvalidated = 0
    print(f'Checking {router.relative_to(ROOT)}')
    for key in sorted(defaults.keys() & rules.keys()):
        if len(defaults[key]) != 1 or len(rules[key]) != 1:
            variants += 1
            if verbose:
                print(f'Variant: {key}')
            continue
        expr, line = next(iter(defaults[key].items()))
        rule, target = next(iter(rules[key].items()))
        if rule in ('V_NONE', 'V_TEMP'):
            unvalidated += 1
            continue
        value = literal(expr)
        result = valid(value, rule, aliases) if value is not None else None
        if result is None:
            skipped += 1
            if verbose:
                print(f'Unchecked: {key}')
            continue
        checked += 1
        if result:
            continue
        # Preserve the legacy RX antenna default without widening the web input range.
        if key == 'wl_antdiv' and value == b'-1' and re.fullmatch(r'V_RANGE\(\s*0,\s*3\s*\)', rule):
            exceptions += 1
            label = 'Known exception'
        elif not value:
            label = 'Empty'
            empty += 1
            if not verbose:
                continue
        else:
            label = 'Mismatch'
            failed += 1
        print(f'{label}: {key} (shared/defaults.c:{line}, httpd/tomato.c:{target}, {rule})')
    if not checked:
        raise ValueError('no comparable defaults')
    print(f'{checked} checked, {failed} unexpected nonempty mismatches, known exceptions: {exceptions}, {empty} rejected empty defaults')
    print(f'Skipped: {variants} variants, {unvalidated} without constraints, {skipped} unsupported')
    return failed


# Read command-line options and return the CI exit status.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verbose', action='store_true', help='include empty, variant and unsupported entries')
    parser.add_argument('--strict', action='store_true', help='fail on unexpected nonempty mismatches')
    args = parser.parse_args()
    roots = sorted(ROOT.glob('release/src*/router/shared/defaults.c'))
    if not roots:
        parser.error('no router defaults found')
    try:
        failed = sum(audit(path.parents[1], args.verbose) for path in roots)
    except (OSError, ValueError, SyntaxError) as error:
        parser.error(str(error))
    return int(args.strict and failed > 0)


if __name__ == '__main__':
    raise SystemExit(main())
