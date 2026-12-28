#!/usr/bin/env python3
"""Check literal GUI _service commands against the router service registry."""

import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
FIELD = re.compile(r"""\b_service(?:\.value\s*\+?=(?!=)|\s*:)\s*""")
STRING = r"""(['"])([^'"\\]*)\1"""
LITERAL = re.compile(STRING + r"\s*(?=[;,}]|$)")
CHOICE = re.compile(r"""[\w.!]+\s*\?\s*(['"])([^'"\\]*)\1\s*:\s*(['"])([^'"\\]*)\3\s*(?=;|$)""")
QUERY = re.compile(r"""['"?&]_service=([\w,*-]+)(?=&|['"])(?!['"]\s*\+\s*(?!['"]&))""")
ENTRY = re.compile(r'\{\s*"(\w+)"\s*,([^,]+),[^,]+,\s*(\d+)\s*,')


# Read the router's rc sources and return service entries and supported actions.
def registry(router):
    header = (router / 'rc/services.h').read_text()
    source = (router / 'rc/services.c').read_text()
    header = re.sub(r'/\*.*?\*/|//[^\n]*', '', header, flags=re.S)
    table = re.search(r'\bsvc_table\s*\[\]\s*=\s*\{(.*?)\};', header, re.S)
    entries = ENTRY.findall(table[1]) if table else []
    actions = set(re.findall(r'strcmp\(act,\s*"(\w+)"\)', source))
    if not entries or not actions:
        raise ValueError('cannot read svc_table or exec_service actions')
    return entries, actions


# Return whether name matches an rc entry, ignoring build-specific upper bounds.
def known(name, entries):
    for base, flags, minimum in entries:
        if 'SVCF_PREFIX' not in flags:
            if name == base:
                return True
        elif name.startswith(base):
            suffix = name[len(base):]
            if 'SVCF_NUM_SUF' not in flags or (re.fullmatch('[0-9]+', suffix) and int(suffix) >= int(minimum)):
                return True
    return False


# Yield literal field values from a GUI line, or None for dynamic assignments.
def values(line):
    if line.lstrip().startswith(('//', '<!--', '/*')):
        return
    for tag in re.findall(r'<input\b[^>]*>', line, re.I):
        if re.search(r"""\sname=['"]_service['"]""", tag):
            value = re.search(r'\svalue=' + STRING, tag)
            if value:
                yield value[2]
    yield from QUERY.findall(line)
    for field in FIELD.finditer(line):
        literal = LITERAL.match(line, field.end())
        choice = CHOICE.match(line, field.end())
        if literal:
            yield literal[2]
        elif choice:
            yield choice[2]
            yield choice[4]
        else:
            yield None


# Check the selected router tree and return the number of invalid commands.
def check(router, verbose):
    entries, actions = registry(router)
    total = skipped = errors = 0
    for path in sorted((router / 'www').iterdir()):
        if path.suffix not in ('.asp', '.js', '.jsx', '.html', '.htm', '.svg') or not path.is_file():
            continue
        for number, line in enumerate(path.read_text(errors='replace').splitlines(), 1):
            if '_service' not in line:
                continue
            location = f'{path.relative_to(ROOT)}:{number}'
            for value in values(line):
                if value is None or '<%' in value:
                    skipped += 1
                    if verbose:
                        print(f'{location}: dynamic _service')
                    continue
                if value in ('', '*', ','):
                    continue
                for command in value.strip(',').split(','):
                    total += 1
                    name, _, tail = command.partition('-')
                    action = tail.partition('-')[0]
                    if not known(name, entries):
                        print(f'{location}: unknown service in {command!r}')
                    elif action not in actions:
                        print(f'{location}: invalid action in {command!r}')
                    else:
                        continue
                    errors += 1
    if not total:
        raise ValueError('no literal GUI service commands found')
    print(f'{router.relative_to(ROOT)}: {total} commands, {skipped} dynamic assignments skipped, {errors} errors')
    return errors


# Parse command-line options and return the CI exit status.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verbose', action='store_true', help='show skipped assignments')
    args = parser.parse_args()
    routers = sorted(ROOT.glob('release/src*/router/rc/services.h'))
    if not routers:
        parser.error('no router service registry found')
    try:
        return int(sum(check(path.parents[1], args.verbose) for path in routers) != 0)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    sys.exit(main())
