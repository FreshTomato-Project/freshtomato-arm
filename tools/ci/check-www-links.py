#!/usr/bin/env python3
"""Check literal FreshTomato GUI links without building the firmware."""

import argparse
from collections import Counter
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
FILE = r'(?:/|\./)?([\w.-]+\.(?:asp|html?|jsx?|css|svg|png|gif|ico|jpe?g|webp|php))'
LINK = re.compile(r"""(?:\b(?:src|href|action|data|location(?:\.href)?)\s*=|\b(?:window\.open|form\.submitHidden|location\.replace)\s*\()\s*['"]""" + FILE + r"""(?=['"?#])""")
CSS = re.compile(r"""\burl\(\s*['"]?""" + FILE + r"""(?=['"?#)])""")
NEXT = re.compile(r"""\bname=['"]_nextpage['"][^>]*?\bvalue=['"]""" + FILE + r"""(?=['"?#])""")
GROUP = re.compile(r"""\[.*?,\s*['"]([\w-]+)['"],\s*\d+,\s*\[""")
ITEM = re.compile(r"""\[.*?,\s*['"]([\w.-]+\.asp)['"]\s*\]""")
MOVE = re.compile(r'mv\s+\$\(INSTALLDIR\)/www/([\w.-]+)\s+\$\(INSTALLDIR\)/www/([\w.-]+)')


# Yield line numbers and resolved page names for the navigation menu in tomato.js.
def menu(lines):
    active = False
    prefix = ''
    for number, line in enumerate(lines, 1):
        if not active:
            active = bool(re.search(r'\bvar\s+menu\s*=\s*\[', line))
            continue
        line = line.strip()
        if line.startswith('];'):
            return
        if line.startswith(']]'):
            prefix = ''
        elif line.startswith('['):
            group = GROUP.match(line)
            item = ITEM.match(line)
            if group:
                prefix = '' if group[1] == 'misc' else group[1] + '-'
            elif item:
                yield number, prefix + item[1]


# Yield source lines and literal local targets from one GUI file.
def links(path):
    lines = path.read_text(errors='replace').splitlines()
    if path.name == 'tomato.js':
        yield from menu(lines)
    for number, line in enumerate(lines, 1):
        if line.lstrip().startswith(('//', '/*', '<!--')):
            continue
        for pattern in (LINK, CSS, NEXT):
            for target in pattern.findall(line):
                yield number, target


# Check a www directory against source files and install aliases. Return missing link count.
def check(www):
    files = {path.name for path in www.iterdir() if path.is_file()}
    if 'tomato.js' not in files or 'status-overview.asp' not in files:
        raise ValueError(f'{www}: incomplete GUI checkout')
    targets = files | {'index.asp'}  # httpd maps index.asp to status-overview.asp.
    for source, dest in MOVE.findall((www / 'Makefile').read_text()):
        if source in files:
            targets.add(dest)

    total = 0
    missing = Counter()
    for path in sorted(www.iterdir()):
        if path.suffix not in ('.asp', '.html', '.htm', '.js', '.jsx', '.css', '.svg') or not path.is_file():
            continue
        for number, target in links(path):
            total += 1
            if target not in targets:
                missing[target] += 1
                print(f'{path.relative_to(ROOT)}:{number}: missing {target}')
    if not total:
        raise ValueError(f'{www}: no GUI links found')
    print(f'{www.relative_to(ROOT)}: {total} links, {sum(missing.values())} unresolved, {len(missing)} missing targets')
    return sum(missing.values())


# Parse CLI options and return a nonzero status for strict findings or input errors.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--strict', action='store_true', help='fail on unresolved links')
    args = parser.parse_args()
    roots = sorted(ROOT.glob('release/src*/router/www'))
    if not roots:
        parser.error('no GUI tree found')
    try:
        missing = sum(check(www) for www in roots)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return int(args.strict and missing > 0)


if __name__ == '__main__':
    sys.exit(main())
