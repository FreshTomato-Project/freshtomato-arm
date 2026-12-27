#!/usr/bin/env python3
"""Compare literal FreshTomato NVRAM names without running firmware code."""

import argparse
import difflib
import re
from collections import defaultdict
from pathlib import Path

KEY = r'[A-Za-z0-9_][A-Za-z0-9_./:-]*'
CORE = ('rc', 'httpd', 'shared', 'www')
EXTRA = ('others', 'rom', 'mdu', 'cstats', 'rstats', 'mssl', 'nvram', 'nvram_arm',
         'taskset', 'wanuptime', 'openvpn_plugin_auth_nvram')
SHELL = re.compile(r"""(?<![\w/])(?:nvram\s+(get|set|unset)|N([GS]))\s+["']?("""
                   + KEY + r""")(?=["']?(?:[\s;)|&]|$|=))""")
PREFIX = re.compile(r'\bprefix_nvram_(get|get_int|match|set|unset)\s*\(\s*prefix\s*,\s*"(' + KEY + r')"\s*,')
PROPERTY = re.compile(r"""web_puts\(\s*"\\t'(""" + KEY + r""")'\s*:""")
ROW = re.compile(r'^\s*\{\s*"(' + KEY + r')"\s*(?:(#\s*i)\s*(?:"([\w.-]+)")?)?\s*,')
CALL = re.compile(r'\bnvram_(get|safe_get|get_int|default_get|match|invmatch|is_empty|contains_word|'
                  r'get_file|set|set_int|unset|set_file)\s*\(\s*"(' + KEY + r')"\s*[,)]')
ASP = re.compile(r"""<%\s*(?:nvram|nv)\s*\(\s*(['"])([^'"]*)\1\s*\)""")
NV = re.compile(r'<%\s*nv\s*\(\s*(' + KEY + r')\s*\)')
JS = re.compile(r"""(?<!/)\bnvram(?:\.([\w$]+)|\[\s*['"]([\w./:-]+)['"]\s*\])""")
TOKEN = re.compile(r'''"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|//[^\n]*|/\*.*?\*/''', re.S)


def clean(source):
    """Return C text with comments blanked, retaining strings and line numbers."""
    return TOKEN.sub(lambda m: ' ' + '\n' * m[0].count('\n') if m[0].startswith('/') else m[0], source)


def table(source, path, start):
    """Return first locations by name and possible duplicates within each table."""
    names, seen, duplicates = {}, defaultdict(list), []
    branches = {}
    main_seen = False
    active = None
    macro = None
    for number, line in enumerate(source.splitlines(), 1):
        site = f'{path}:{number}'
        directive = re.match(r'^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b', line)
        if directive:
            cmd = directive[1]
            if cmd.startswith('if'):
                branches[number] = 0
            elif cmd == 'endif':
                branches.popitem()
            else:
                branches[max(branches)] += 1
        definition = re.match(r'^\s*#\s*define\s+(\w+_BLOCK\w*)\(i\)', line)
        if definition:
            macro = definition[1]
        opening = re.search(start, line)
        if opening:
            active = opening[1]
        if re.match(r'^\s*};', line):
            active = None
        row = ROW.match(line)
        if row and (macro or active):
            if active in ('router_defaults', 'nvset_list') and not macro:
                main_seen = True
            key = row[1] + ('*' if row[2] else '') + (row[3] or '')
            names.setdefault(key, site)
            history = seen[macro or active, key]
            for previous, scope in history:
                if all(branches.get(k, v) == v for k, v in scope.items()):
                    duplicates.append(f'{key}  {previous} and {site}')
                    break
            history.append((site, branches.copy()))
        if not line.rstrip().endswith('\\'):
            macro = None
    if not main_seen:
        raise ValueError(f'No NVRAM table entries in {path}')
    return names, duplicates


def canonical(key, known):
    """Return a known literal or family for a reference, preserving unknown keys."""
    if key not in known:
        candidates = [re.sub(r'^wl\d+(?:\.\d+)?_', 'wl_', key)]
        candidates.extend(key[:m.start()] + '*' + key[m.end():] for m in re.finditer(r'\d+', key))
        if key.startswith(('wg_', 'vpns_', 'vpnc_', 'wan_', 'lan_')):
            candidates.append(key.replace('_', '*_', 1))
        for name in candidates:
            if name in known:
                return name
    return key


def references(router, known):
    """Return first C read, C write and web locations for literal keys."""
    reads, writes, web, generated = {}, {}, {}, set()
    for folder in CORE + EXTRA:
        base = router / folder
        if not base.is_dir() or base.is_symlink():
            if folder in CORE:
                raise ValueError(f'Missing {base}')
            continue
        count = 0
        paths = base.iterdir() if folder in CORE else base.rglob('*')
        for path in sorted(paths):
            if path.is_symlink() or not path.is_file():
                continue
            shell = folder in ('others', 'rom') and (path.suffix == '.sh' or path.name == 'profile')
            if folder in ('others', 'rom') and not path.suffix and path.name != 'Makefile':
                with path.open('rb') as stream:
                    shell |= bool(re.match(rb'^#!.*\b(?:ba|a)?sh\b', stream.readline(256)))
            if not shell and path.suffix not in (('.asp', '.jsx', '.js') if folder == 'www' else ('.c', '.h')):
                continue
            count += 1
            source = path.read_text(errors='replace')
            if not shell and folder != 'www':
                source = clean(source)
            relative = path.relative_to(router).as_posix()
            for number, line in enumerate(source.splitlines(), 1):
                site = f'{relative}:{number}'
                if shell:
                    if not line.lstrip().startswith('#'):
                        for op, alias, key in SHELL.findall(line):
                            target = reads if op == 'get' or alias == 'G' else writes
                            target.setdefault(canonical(key, known), site)
                    continue
                if relative == 'httpd/nvram.c':
                    generated.update(PROPERTY.findall(line))
                # Only infer WAN in handlers where prefix identifies the WAN unit.
                if relative in ('rc/wan.c', 'rc/ppp.c', 'rc/dhcp.c'):
                    for op, suffix in PREFIX.findall(line):
                        target = writes if op in ('set', 'unset') else reads
                        target.setdefault(canonical('wan_' + suffix, known), site)
                if folder != 'www':
                    for op, key in CALL.findall(line):
                        target = writes if op in ('set', 'set_int', 'unset', 'set_file') else reads
                        target.setdefault(canonical(key, known), site)
                    continue
                # Server-side ASP tags also occur inside JavaScript comments.
                for key in NV.findall(line):
                    web.setdefault(canonical(key, known), site)
                for _, keys in ASP.findall(line):
                    for key in keys.split(','):
                        if re.fullmatch(KEY, key.strip()):
                            web.setdefault(canonical(key.strip(), known), site)
                if not line.lstrip().startswith('//'):
                    for dot, bracket in JS.findall(line):
                        web.setdefault(canonical(dot or bracket, known), site)
        if not count and folder in CORE:
            raise ValueError(f'No input files in {base}')
    return reads, writes, web, generated


def audit(router, verbose):
    """Print an advisory report for one router tree. Return nothing."""
    print(f'Checking {router}')
    defaults, dup = table(clean((router / 'shared/defaults.c').read_text()),
                          'shared/defaults.c', r'\bnvram_tuple\s+(\w+_defaults)\s*\[')
    validation, other = table(clean((router / 'httpd/tomato.c').read_text()),
                              'httpd/tomato.c', r'\bnvset_t\s+(nvset_list)\s*\[')
    known = defaults.keys() | validation.keys()
    reads, writes, web, generated = references(router, known)
    c = reads.keys() | writes.keys()
    print(f'{len(defaults)} defaults, {len(validation)} validated, {len(reads)} C/shell reads, '
          f'{len(writes)} C/shell writes/unsets, {len(web)} web names (unique, including families)')
    print(f'Possible duplicates: {len(dup + other)}')
    for item in dup + other:
        print('  ' + item)
    groups = [
        ('Validated without default', validation, validation.keys() - defaults.keys()),
        ('Generated web properties outside tables', web, (web.keys() & generated) - known - c),
        ('Web only', web, web.keys() - known - c - generated),
        ('C/shell reads without table entry or literal write', reads, reads.keys() - known - writes.keys()),
        ('Defaults without validation or literal use', defaults, defaults.keys() - validation.keys() - c - web.keys()),
    ]
    for label, sites, keys in groups:
        print(f'{label}: {len(keys)}')
        pool = defaults if sites is validation else known
        for key in sorted(keys):
            similar = []
            if sites is not defaults and '_' in key:
                prefix = key.split('_')[0] + '_'
                similar = difflib.get_close_matches(key, [x for x in pool if x.startswith(prefix)
                                                        and re.sub(r'\d+', '', key) != re.sub(r'\d+', '', x)], 1, .9)
            if verbose or similar or sites is web:
                hint = f'  similar: {similar[0]}' if similar else ''
                print(f'  {key}  {sites[key]}{hint}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verbose', action='store_true', help='list all unmatched names')
    args = parser.parse_args()
    roots = [Path('release') / name / 'router' for name in ('src', 'src-rt-6.x.4708')]
    trees = [root for root in roots if root.is_dir()]
    if not trees:
        parser.error('run from the FreshTomato repository root')
    for tree in trees:
        audit(tree, args.verbose)
