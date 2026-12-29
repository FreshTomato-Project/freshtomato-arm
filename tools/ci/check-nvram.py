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


def table(source, path, start, disabled=None):
    """Return locations and duplicates, optionally tracking names found only under #if 0."""
    names, seen, duplicates = {}, defaultdict(list), []
    branches = {}
    zero = set()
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
                if cmd == 'if' and line[directive.end():].strip() == '0':
                    zero.add(number)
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
            if disabled is not None:
                if any(n in zero and branch == 0 for n, branch in branches.items()):
                    if key not in names:
                        disabled.add(key)
                else:
                    disabled.discard(key)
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


def references(router, known, tokens=None):
    """Return first reference locations and optionally index other literal mentions."""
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
            if tokens is not None and relative != 'shared/defaults.c':
                collect_tokens(tokens, source, relative)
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


# Record the first spelling of each token in source, using relative locations only.
def collect_tokens(tokens, source, relative):
    for number, line in enumerate(source.splitlines(), 1):
        for word in re.findall(r'[A-Za-z_][A-Za-z0-9_]*', line):
            tokens.setdefault(word, f'{relative}:{number}')


# Classify defaults with no direct references. Return the group and any evidence.
def classify(key, tokens):
    if key in tokens:
        return 'Mentioned', tokens[key]
    if '*' in key or re.match(r'^rrule\d+$', key):
        return 'Indexed', ''
    if re.match(r'^(wl\d*|acs|bsd|dpsta)_', key) or 'gmac3' in key or key == 'bhdr_enable':
        return 'Driver or SDK', ''
    if key.startswith(('wan_', 'lan_')):
        return 'Interface', ''
    return 'Review', ''


# Report candidates and optionally show the deferred groups. No values are displayed.
def orphans(router, defaults, candidates, tokens, disabled, verbose):
    for base in [router.parent.parent / 'src-rt' / 'wlconf', *sorted(router.glob('wlconf_arm*'))]:
        for path in sorted(base.glob('*.c')):
            if not base.is_symlink() and not path.is_symlink() and path.is_file():
                collect_tokens(tokens, clean(path.read_text(errors='replace')), path)

    groups = defaultdict(list)
    for key in sorted(candidates):
        group, evidence = ('Disabled', '') if key in disabled else classify(key, tokens)
        detail = f'  {key}  {defaults[key]}'
        if evidence:
            detail += f'  token: {evidence}'
        groups[group].append(detail)
    print(f'{len(candidates)} defaults without validation or direct use')
    for group in ('Review', 'Disabled', 'Mentioned', 'Indexed', 'Interface', 'Driver or SDK'):
        print(f'{group}: {len(groups[group])}')
        if verbose or group in ('Review', 'Disabled'):
            for detail in groups[group]:
                print(detail)


def audit(router, verbose, find_orphans):
    """Print an advisory report for one router tree. Return nothing."""
    print(f'Checking {router}')
    disabled = set()
    defaults, dup = table(clean((router / 'shared/defaults.c').read_text()),
                          'shared/defaults.c', r'\bnvram_tuple\s+(\w+_defaults)\s*\[', disabled)
    validation, other = table(clean((router / 'httpd/tomato.c').read_text()),
                              'httpd/tomato.c', r'\bnvset_t\s+(nvset_list)\s*\[')
    known = defaults.keys() | validation.keys()
    tokens = {} if find_orphans else None
    reads, writes, web, generated = references(router, known, tokens)
    c = reads.keys() | writes.keys()
    if find_orphans:
        candidates = defaults.keys() - validation.keys() - c - web.keys()
        orphans(router, defaults, candidates, tokens, disabled, verbose)
        return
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
    parser.add_argument('--orphans', action='store_true', help='triage defaults without validation or direct use')
    args = parser.parse_args()
    roots = [Path('release') / name / 'router' for name in ('src', 'src-rt-6.x.4708')]
    trees = [root for root in roots if root.is_dir()]
    if not trees:
        parser.error('run from the FreshTomato repository root')
    for tree in trees:
        audit(tree, args.verbose, args.orphans)
