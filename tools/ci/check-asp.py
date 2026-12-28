#!/usr/bin/env python3
"""Check FreshTomato GUI calls against the public names in httpd's aspapi table."""

import argparse
import difflib
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
TABLE = re.compile(r'\baspapi_t\s+aspapi\s*\[\s*\]\s*=\s*\{(.*?)\}\s*;', re.S)
ENTRY = re.compile(r'\{\s*"([a-zA-Z0-9_]+)"\s*,\s*&?\w+\s*\}\s*,?')
TAG = re.compile(r'<%|%>')
CALL = re.compile(r' *([a-zA-Z0-9_]+) *\(')
ARG = re.compile(r'''"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^ ,"')]+''', re.S)
UPDATE = re.compile(r"""['"]update\.cgi['"]\s*,\s*['"]exec=([a-zA-Z0-9_]+)(?=&|['"](?!\s*\+))""")
REFRESH = re.compile(r"""\b(\w+)\s*=\s*new\s+TomatoRefresh\(\s*['"]update\.cgi['"]""")
POST = re.compile(r"""\b(\w+)\.postData\s*=\s*['"]exec=([a-zA-Z0-9_]+)(?=&|['"](?!\s*\+))""")


# Return dispatch names across feature variants. Reject an unrecognized registry.
def registry(path):
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(), flags=re.S)
    table = TABLE.search(source)
    if not table:
        raise ValueError(f'{path}: cannot find aspapi[]')
    names = set()
    disabled = [False]
    end = False
    for line in table[1].splitlines():
        line = line.strip()
        if not line:
            continue
        if line.startswith('#'):
            directive = line[1:].strip().split()
            if directive[0] in ('if', 'ifdef', 'ifndef'):
                disabled.append(disabled[-1] or directive == ['if', '0'])
            elif directive[0] in ('else', 'elif'):
                disabled[-1] = disabled[-2] or directive == ['elif', '0']
            elif directive[0] == 'endif':
                disabled.pop()
            continue
        if disabled[-1]:
            continue
        if re.fullmatch(r'\{\s*NULL\s*,\s*NULL\s*\},?', line):
            end = True
            break
        entry = ENTRY.fullmatch(line)
        if not entry:
            raise ValueError(f'{path}: unsupported aspapi entry: {line}')
        names.add(entry[1])
    if not names or not end:
        raise ValueError(f'{path}: empty or incomplete aspapi[]')
    return names


# Return the name from one ASP body or None for malformed calls. See httpd/parser.c.
def parse_call(body):
    head = CALL.match(body)
    if not head:
        return None
    pos = head.end()
    count = 0
    while True:
        while body[pos:pos + 1] == ' ':
            pos += 1
        if body[pos:pos + 1] == ')':
            return head[1] if not body[pos + 1:].strip(' ;') else None
        arg = ARG.match(body, pos)
        if not arg or count >= 32:
            return None
        count += 1
        pos = arg.end()
        while body[pos:pos + 1] == ' ':
            pos += 1
        if body[pos:pos + 1] == ',':
            pos += 1
        elif body[pos:pos + 1] != ')':
            return None


# Yield (offset, name, kind) for tags, including ASP inside JS comments.
def tags(text):
    start = None
    for marker in TAG.finditer(text):
        if marker[0] == '<%':
            if start is not None:
                yield start, None, 'unclosed ASP tag'
            start = marker.start()
        elif start is not None:
            name = parse_call(text[start + 2:marker.start()])
            yield start, name, 'ASP' if name else 'malformed ASP tag'
            start = None
    if start is not None:
        yield start, None, 'unclosed ASP tag'


# Yield literal update.cgi calls and postData for matching TomatoRefresh objects.
def updates(text):
    source = re.sub(r'(?m)^[ \t]*//[^\n]*', lambda m: ' ' * len(m[0]), text)
    objects = set(REFRESH.findall(source))
    for match in UPDATE.finditer(source):
        yield match.start(), match[1], 'update.cgi'
    for match in POST.finditer(source):
        if match[1] in objects:
            yield match.start(), match[2], 'update.cgi'


# Check a router directory and return the number of bad calls. Unused names are advisory.
def check(router, verbose):
    known = registry(router / 'httpd/tomato.c')
    used = set()
    errors = calls = requests = files = 0
    print(f'Checking {router.relative_to(ROOT)}')
    for path in sorted((router / 'www').iterdir()):
        if path.suffix not in ('.asp', '.jsx', '.svg', '.js') or path.is_symlink() or not path.is_file():
            continue
        files += 1
        text = path.read_text(encoding='utf-8', errors='replace')
        direct = list(tags(text)) if path.suffix != '.js' else []
        indirect = list(updates(text))
        calls += len(direct)
        requests += len(indirect)
        for offset, name, kind in sorted(direct + indirect, key=lambda x: x[0]):
            if name in known:
                used.add(name)
                continue
            errors += 1
            line = text.count('\n', 0, offset) + 1
            message = kind
            if name:
                message = f'unknown {kind} handler {name}'
                hint = difflib.get_close_matches(name, sorted(known), n=1, cutoff=0.75)
                if hint:
                    message += f' (perhaps {hint[0]}?)'
            print(f'{path.relative_to(ROOT)}:{line}: {message}')
    if not calls:
        raise ValueError(f'{router}/www: no ASP tags found')
    print(f'{files} files, {len(known)} registered names, {calls} ASP tags, '
          f'{requests} update.cgi references, {errors} errors')
    if verbose and known - used:
        print('No literal reference found: ' + ', '.join(sorted(known - used)))
    return errors


# Check all present platform trees. Return 1 for findings or 2 for input errors.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verbose', action='store_true', help='also list names without literal references')
    args = parser.parse_args()
    routers = [ROOT / 'release' / tree / 'router' for tree in ('src', 'src-rt-6.x.4708')]
    try:
        roots = [r for r in routers if r.is_dir() and not r.is_symlink()]
        if not roots:
            raise ValueError('no FreshTomato router source tree')
        return int(sum(check(r, args.verbose) for r in roots) != 0)
    except (OSError, ValueError) as exc:
        print(f'Error: {exc}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
