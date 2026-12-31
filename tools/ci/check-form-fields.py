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


NUMBER = r'-?(?:0[xX][0-9a-fA-F]+|[0-9]+)'
BOUNDS = re.compile(rf'V_(RANGE|LENGTH|TEXT)\(\s*({NUMBER})\s*,\s*({NUMBER})\s*\)')
ALIAS = re.compile(rf'#define\s+(V_\w+)\s+VT_(RANGE|LENGTH|TEXT),\s*\{{\s*\.\w = ({NUMBER})\s*\}},\s*\{{\s*\.\w = ({NUMBER})\s*\}}')
VALIDATOR = re.compile(rf"""\bv_(range|length|port)\(\s*(?:E\(\s*)?['"]([\w.-]+)['"]\s*\)?\s*,\s*[^,;()]+?(?:,\s*({NUMBER})\s*,\s*({NUMBER}))?\s*\)""")


# Return literal httpd constraints by key from the source and expanded table rows.
def server_limits(source, rows):
    aliases = {key: (kind, low, high) for key, kind, low, high in ALIAS.findall(source)}
    limits = {}
    for row in rows:
        for entry in ENTRY.finditer(row):
            expr = row[entry.end():entry.end() + 128].lstrip()
            direct = BOUNDS.match(expr)
            alias = re.match(r'V_\w+', expr)
            rule = direct.groups() if direct else (aliases.get(alias[0]) if alias else None)
            if rule:
                kind, low, high = rule
                limits.setdefault(entry[1], set()).add(('range' if kind == 'RANGE' else 'length', int(low, 0), int(high, 0)))
    return limits


# Read the literal port interval used by tomato.js so either side can change.
def port_limits(path):
    source = path.read_text()
    match = re.search(
        rf'\bfunction\s+v_port\s*\(\s*([A-Za-z_$][\w$]*)\s*,\s*([A-Za-z_$][\w$]*)\s*\)\s*\{{'
        rf'\s*return[ \t]+_v_range\s*\(\s*\1\s*,\s*\2\s*,\s*({NUMBER})\s*,\s*({NUMBER})\s*,',
        source)
    if not match:
        raise ValueError(f'{path}: cannot parse v_port')
    return tuple(int(value, 0) for value in match.group(3, 4))


# Collect explicit control IDs and literal maxima on the named field's source line.
def control(line, name):
    for match in FIELD.finditer(line):
        if match[1] == name:
            obj = line[line.rfind('{', 0, match.start()) + 1:].split('}', 1)[0]
            ident = re.search(r"""\bid:\s*['"]([\w.-]+)['"]""", obj)
            size = re.search(r'\bmaxlen:\s*(\d+)\s*(?=[,}]|$)', obj)
            text = re.search(r"""\btype:\s*['"](?:text|password)['"]""", obj)
            return ident[1] if ident else '_' + name, int(size[1]) if size and text else None
    for match in CONTROL.finditer(line):
        if match[1] == name:
            tag = line[match.start():].split('>', 1)[0]
            ident = re.search(r"""\sid=['"]([\w.-]+)['"]""", tag)
            size = re.search(r"""\smaxlength\s*=\s*['"]?(\d+)(?=['"\s/]|$)""", tag, re.I)
            return ident[1] if ident else name, int(size[1]) if size else None
    return None, None


# Compare comparable static limits on one page. Return comparison and finding counts.
def compare(page, source, entries, limits, ports, verbose):
    lines = source.splitlines()
    rules = {}
    for number, line in enumerate(lines, 1):
        for kind, ident, low, high in VALIDATOR.findall(line):
            if kind == 'port':
                kind, low, high = 'range', *ports
            elif not low or not high:
                continue
            else:
                low, high = int(low, 0), int(high, 0)
            rules.setdefault(ident, set()).add((kind, low, high, number))
    checked = findings = 0
    for line, name in entries:
        key = re.sub(r'^wl\d+(?:\.\d+)?_', 'wl_', name)
        bounds = limits.get(name) or limits.get(key)
        if not bounds or len(bounds) != 1 or name in HELPERS.get(page.name, {}):
            continue
        kind, minimum, maximum = next(iter(bounds))
        ident, size = control(lines[line - 1], name)
        candidates = sorted(rule for rule in rules.get(ident, ()) if rule[0] == kind)
        if kind == 'length' and size is not None and not candidates:
            candidates.append((kind, None, size, line))
        for _, low, high, number in candidates:
            if kind == 'length' and size is not None:
                high = min(high, size)
            checked += 1
            wider = high > maximum or (low is not None and low < minimum)
            narrower = high < maximum or (low is not None and low > minimum)
            if wider:
                findings += 1
            if wider or (verbose and narrower):
                label = 'review' if wider else 'narrower'
                gui = f'{low}..{high}' if low is not None else f'max {high}'
                print(f'{page.relative_to(ROOT)}:{number}: {name} ({kind}, {label}): GUI {gui}, httpd {minimum}..{maximum}')
    return checked, findings


# Read nvset_list and expand indexed entry macros for all feature combinations.
# Return accepted names and, if requested, literal validator bounds.
def accepted(path, with_limits):
    source = path.read_text().replace('\\\n', ' ')
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    table = re.search(r'\bnvset_list\s*\[\]\s*=\s*\{(.*?)\n\};', source, re.S)
    if not table or not ENTRY.search(table[1]):
        raise ValueError(f'{path}: cannot parse nvset_list')
    # Only the body supplies form fields. Skip prototypes and allow extra parameters.
    save = re.search(r'\bint\s+save_variables\s*\([^(){};]*\)\s*\{(.*?)\n\}', source, re.S)
    if not save:
        raise ValueError(f'{path}: cannot parse save_variables definition')
    rows = [table[1]]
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
            rows.append(body)
            names.update(ENTRY.findall(body))
            pending.extend(CALL.findall(body.replace('(i)', '(' + index + ')')))
    names.update(re.findall(r'webcgi_get\("([\w.]+)"\)', save[1]))
    rules = re.search(r'for\s*\(n = 0; n < (\d+); \+\+n\)\s*\{\s*snprintf\([^;]*"rrule%d"', save[1])
    if rules:
        names.update(f'rrule{i}' for i in range(int(rules[1])))
    return names, server_limits(source, rows) if with_limits else {}


# Blank common comments in GUI source and return text with line numbers preserved.
def clean(source):
    return re.sub(r'<!--.*?-->|/\*.*?\*/|^[ \t]*//[^\n]*', lambda m: '\n' * m[0].count('\n'), source, flags=re.S | re.M)


# Yield line numbers and literal control names in forms submitted to tomato.cgi.
def fields(source):
    for form in FORM.finditer(source):
        if not ACTION.search(form[1]) and not ('t_fom' in form[1] and SUBMIT.search(source)):
            continue
        for pattern in (CONTROL, FIELD):
            for match in pattern.finditer(form[2]):
                name = match[1]
                if not name.startswith(('_', 'f_')):
                    yield source.count('\n', 0, form.start(2) + match.start(1)) + 1, name


# Check names or limits for one router tree using CLI options. Return the finding count.
def check(router, args):
    verbose = args.verbose
    names, limits = accepted(router / 'httpd/tomato.c', args.limits)
    if args.limits:
        ports = port_limits(router / 'www/tomato.js')
        checked = findings = 0
    count = unknown = pages = helpers = 0
    for page in sorted((router / 'www').glob('*.asp')):
        source = clean(page.read_text(errors='replace'))
        entries = sorted(fields(source))
        if args.limits:
            comparisons, issues = compare(page, source, entries, limits, ports, verbose)
            checked += comparisons
            findings += issues
            continue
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
    if args.limits:
        if not checked:
            raise ValueError(f'{router}: no comparable form limits')
        print(f'{router.relative_to(ROOT)}: {checked} comparisons, {findings} wider GUI limits')
        return findings
    if not count:
        raise ValueError(f'{router}: no tomato.cgi form fields found')
    print(f'{router.relative_to(ROOT)}: {pages} pages, {count} fields, {helpers} helpers, {unknown} unknown')
    return unknown


# Read CLI options and return the requested CI status.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--strict', action='store_true', help='fail on findings in the selected mode')
    parser.add_argument('--verbose', action='store_true', help='also list helper fields or narrower limits')
    parser.add_argument('--limits', action='store_true', help='compare limits instead of field names')
    args = parser.parse_args()
    roots = sorted(ROOT.glob('release/src*/router/httpd/tomato.c'))
    if not roots:
        parser.error('no httpd/tomato.c found')
    try:
        findings = sum(check(path.parents[1], args) for path in roots)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return int(args.strict and findings > 0)


if __name__ == '__main__':
    raise SystemExit(main())
