#!/usr/bin/env python3
"""Compare literal tomato.cgi form fields with the httpd save handlers."""

import argparse
import difflib
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORM = re.compile(r'<form\b([^>]*)>(.*?)</form\s*>', re.I | re.S)
ACTION = re.compile(r"""\baction\s*=\s*['"]/?tomato\.cgi['"]""", re.I)
SUBMIT = re.compile(r"""\bform\.submit\(\s*(?:fom|['"]t_fom['"])\s*,\s*[^,;]+,\s*['"]/?tomato\.cgi['"]""")
CONTROL = re.compile(r"""<(?:input|select|textarea)\b[^>]*?\sname\s*=\s*['"]([\w.-]+)['"](?!\s*\+)""", re.I)
FIELD = re.compile(r"""\bname\s*:\s*['"]([\w.-]+)['"]\s*(?=[,}])""")
ENTRY = re.compile(r'\{\s*"([\w.]+)"\s*,')
CALL = re.compile(r'\b([A-Z][A-Z_0-9]*)\((\d+)\)')


# Page-specific fields that are not direct NVRAM writes.
HELPERS = {
    'advanced-dhcpdns.asp': {'ctrld_preset': 'selects protocol and endpoint'},
    'forward-upnp.asp': dict.fromkeys(('remove_proto', 'remove_eport'), 'upnp.cgi'),
    'restrict-edit.asp': {'rruleNN': 'renamed to rruleN with a numeric suffix on submit'},
    'status-overview.asp': {'exec': 'dhcpc.cgi', 'prefix': 'dhcpc.cgi', 'enable': 'wlradio.cgi'},
    'vpn-tinc.asp': {
        **dict.fromkeys(('host_ed25519_key', 'host_rsa_key', 'host_custom'), 'Tinc host editor'),
        **dict.fromkeys(('ed25519_private_key', 'ed25519_public_key', 'rsa_private_key', 'rsa_public_key'), 'Tinc key generator'),
    },
}


# Read nvset_list and expand indexed entry macros for all feature combinations.
# Return the accepted field names, including special cases in save_variables().
def accepted(path):
    source = path.read_text().replace('\\\n', ' ')
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    table = re.search(r'\bnvset_list\s*\[\]\s*=\s*\{(.*?)\n\};', source, re.S)
    save = re.search(r'\bint save_variables\(int write\)\s*\{(.*?)\n\}', source, re.S)
    if not table or not save or not ENTRY.search(table[1]):
        raise ValueError(f'{path}: cannot parse nvset_list or save_variables')
    names = set(ENTRY.findall(table[1]))
    macros = {}
    for key, body in re.findall(r'#\s*define\s+(\w+)\(i\)([^\n]*)', source):
        macros.setdefault(key, []).append(body)
    pending = CALL.findall(table[1])
    seen = set()
    while pending:
        key, index = pending.pop()
        if (key, index) in seen:
            continue
        seen.add((key, index))
        for body in macros.get(key, []):
            body = re.sub(r'"\s*#i\s*"', index, body)
            body = re.sub(r'"\s*#i\b', index + '"', body)
            names.update(ENTRY.findall(body))
            pending.extend(CALL.findall(body.replace('(i)', '(' + index + ')')))
    names.update(re.findall(r'webcgi_get\("([\w.]+)"\)', save[1]))
    rules = re.search(r'for\s*\(n = 0; n < (\d+); \+\+n\)\s*\{\s*snprintf\([^;]*"rrule%d"', save[1])
    if rules:
        names.update(f'rrule{i}' for i in range(int(rules[1])))
    return names


# Yield line numbers and literal control names in forms submitted to tomato.cgi.
def fields(source):
    source = re.sub(r'<!--.*?-->|/\*.*?\*/|^[ \t]*//[^\n]*', lambda m: '\n' * m[0].count('\n'), source, flags=re.S | re.M)
    for form in FORM.finditer(source):
        if not ACTION.search(form[1]) and not ('t_fom' in form[1] and SUBMIT.search(source)):
            continue
        for pattern in (CONTROL, FIELD):
            for match in pattern.finditer(form[2]):
                name = match[1]
                if not name.startswith(('_', 'f_')):
                    yield source.count('\n', 0, form.start(2) + match.start(1)) + 1, name


# Check one router tree, optionally listing helpers, and return the unknown field count.
def check(router, verbose):
    names = accepted(router / 'httpd/tomato.c')
    count = unknown = pages = helpers = 0
    for page in sorted((router / 'www').glob('*.asp')):
        entries = sorted(fields(page.read_text(errors='replace')))
        if entries:
            pages += 1
        for line, name in entries:
            reason = HELPERS.get(page.name, {}).get(name)
            if reason:
                helpers += 1
                if verbose:
                    print(f'{page.name}:{line}: {name} ({reason})')
                continue
            count += 1
            key = re.sub(r'^wl\d+(?:\.\d+)?_', 'wl_', name)
            if name in names or key in names:
                continue
            unknown += 1
            near = difflib.get_close_matches(key, sorted(names), n=1, cutoff=0.8)
            hint = f' (similar: {near[0]})' if near else ''
            print(f'{page.relative_to(ROOT)}:{line}: unknown field {name}{hint}')
    if not count:
        raise ValueError(f'{router}: no tomato.cgi form fields found')
    print(f'{router.relative_to(ROOT)}: {pages} pages, {count} fields, {helpers} helpers, {unknown} unknown')
    return unknown


# Read CLI options and return the requested CI status.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--strict', action='store_true', help='fail on unknown fields')
    parser.add_argument('--verbose', action='store_true', help='list page-specific helper fields')
    args = parser.parse_args()
    roots = sorted(ROOT.glob('release/src*/router/httpd/tomato.c'))
    if not roots:
        parser.error('no httpd/tomato.c found')
    try:
        unknown = sum(check(path.parents[1], args.verbose) for path in roots)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return int(args.strict and unknown > 0)


if __name__ == '__main__':
    raise SystemExit(main())
