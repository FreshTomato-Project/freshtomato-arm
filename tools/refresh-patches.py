#!/usr/bin/env python3
"""Refresh unified -p0 patches in build order. Preview unless --write is given."""

import argparse
import contextlib
import difflib
import io
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CI = runpy.run_path(str(ROOT / 'tools/ci/check-patches.py'))
HEADER = re.compile(rb'^@@ -(\d+)(,\d+)? \+(\d+)(,\d+)? @@')


# Run Git in the checkout and return its raw output.
def git(*args, data=None):
    return subprocess.check_output(['git', *args], cwd=ROOT, input=data)


# Return the unique matching line, allowing outer context drift only with a base.
def locate(lines, old, edge, expected, base):
    for trim in range(3 if base else 1):
        left, right = (min(trim, n) for n in edge)
        key = old[left:len(old)-right]
        if not key:
            break
        hits = [i for i in range(len(lines)-len(old)+1)
                if lines[i+left] == key[0] and lines[i+left:i+left+len(key)] == key]
        if len(hits) == 1:
            return hits[0]
        if hits:
            if not trim and expected in hits:
                return expected
            raise ValueError(f'ambiguous context at lines {[i+1 for i in hits[:6]]}')
    raise ValueError('no unique match, check upstream edits or supply --base')


# Rewrite coordinates and verified context in one patch, returning its bytes and touched paths.
def refresh(path, work, name, base):
    buf = path.read_bytes().splitlines(True)
    files = []
    i = 0
    while i < len(buf):
        if buf[i].startswith(b'--- ') and i+1 < len(buf) and buf[i+1].startswith(b'+++ '):
            pair = [s.split()[1].decode() for s in buf[i:i+2]]
            rel = Path(pair[1])
            src = work / rel
            if (pair[0] not in (pair[1], '/dev/null') or rel.parts[0] != name or '..' in rel.parts
                    or src.resolve() != src or rel in files):
                raise ValueError(f'unsupported file pair {pair}')
            files.append(rel)
            if not src.exists() and buf[i+2].startswith(b'@@ -0,0 +1'):
                lines = []
            else:
                lines = src.read_bytes().splitlines(True)
            delta = end = number = shift = 0
            i += 2
            continue
        m = HEADER.match(buf[i])
        if not m:
            i += 1
            continue
        if not files:
            raise ValueError('missing file header')
        number += 1
        start = i
        i += 1
        a, b = [int((m[g] or b',1')[1:]) for g in (2, 4)]
        old, ctx, added = [], [], 0
        while len(old) < a or added < b:
            tag = buf[i][:1]
            if tag not in (b' ', b'-', b'+'):
                raise ValueError(f'{rel}: unsupported hunk at patch line {i+1}')
            if tag == b' ':
                ctx.append((i, len(old)))
            if tag != b'+':
                old.append(buf[i][1:])
            if tag != b'-':
                added += 1
            i += 1
        if i < len(buf) and buf[i].startswith(b'\\'):
            raise ValueError(f'{rel}: missing final newline unsupported')
        body = b''.join(s[:1] for s in buf[start+1:i])
        edge = (len(body)-len(body.lstrip()), len(body)-len(body.rstrip()))
        if not a and not lines and m[1] == b'0':
            continue
        try:
            expected = int(m[1])-1
            pos = locate(lines, old, edge, expected+shift if base else expected, base)
            shift = pos-expected
        except ValueError as exc:
            raise ValueError(f'{rel} hunk #{number}, patch line {start+1}: {exc}') from exc
        if pos < end:
            raise ValueError(f'{rel}: overlapping or reordered hunks')
        end = pos+a
        new = pos+delta+int(b != 0)
        delta += b-a
        changed = False
        for idx, offset in ctx:
            value = b' '+lines[pos+offset]
            changed |= buf[idx] != value
            buf[idx] = value
        header = b'@@ -%d%s +%d%s @@' % (pos+1, m[2] or b'', new, m[4] or b'')
        if changed or header != m[0]:
            print(f'  {rel} #{number}: {header.decode()}' + (' [context]' if changed else ''))
            buf[start] = header + buf[start][m.end():]
    if not files:
        raise ValueError('expected unified diffs')
    return b''.join(buf), files


# Compare the proposed result with an independent three-way merge for each source file.
def verify(base, router, path, files, old, work, candidate):
    inputs = []
    for rel in files:
        prev = old / rel
        if not (work/rel).exists():
            if prev.exists() or git('ls-tree', base, '--', str(router/rel)):
                raise ValueError(f'{rel}: expected a new file')
            inputs.append((b'', b''))
            continue
        if not prev.exists():
            prev.parent.mkdir(parents=True, exist_ok=True)
            prev.write_bytes(git('show', f'{base}:{router.relative_to(ROOT)/rel}'))
        inputs.append((prev.read_bytes(), (work/rel).read_bytes()))
    CI['run_patch'](old, path, False)
    CI['run_patch'](work, candidate, False)
    for rel, (before, current) in zip(files, inputs):
        left, ancestor = old.parent/'current', old.parent/'ancestor'
        left.write_bytes(current)
        ancestor.write_bytes(before)
        result = subprocess.run(['git', 'merge-file', '-p', left, ancestor, old/rel], stdout=subprocess.PIPE)
        if result.returncode or result.stdout != (work/rel).read_bytes():
            raise ValueError(f'{rel}: three-way conflict or different result, review by hand')


# Refresh one build variant in isolation and return its candidate patch mapping.
def variant(router, name, label, paths, base):
    with tempfile.TemporaryDirectory() as tmp:
        work, old = Path(tmp)/'work', Path(tmp)/'old'
        shutil.copytree(router/name, work/name, symlinks=True)
        old.mkdir()
        result = {}
        for path in paths:
            print(path.name)
            candidate = Path(tmp)/path.name
            try:
                data, files = refresh(path, work, name, base)
            except ValueError as exc:
                raise ValueError(f'{path.name}: {exc}') from exc
            candidate.write_bytes(data)
            if base:
                verify(base, router, path, files, old, work, candidate)
            else:
                CI['run_patch'](work, candidate, False)
            result[path] = data
        log = io.StringIO()
        with contextlib.redirect_stdout(log):
            CI['check'](router/name, label, [Path(tmp)/p.name for p in paths])
        print(log.getvalue(), end='')
        if 'Warning:' in log.getvalue():
            raise ValueError('remaining offsets')
        return result


# Collect all build variants, then apply one checked Git diff if requested.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package')
    parser.add_argument('--base', help='Git revision with previous unpatched sources')
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args()
    routers = [ROOT/'release'/tree/'router' for tree in ('src', 'src-rt-6.x.4708')]
    router, = [r for r in routers if (r/'Makefile').is_file()]
    name = args.package
    if not re.fullmatch(CI['PACKAGE'], name):
        parser.error('invalid package')
    if args.write and git('status', '--porcelain', '--', str(router/'patches'/name)):
        parser.error('commit or stash patch edits first')
    base = git('rev-parse', '--verify', '--end-of-options', args.base+'^{commit}').decode().strip() if args.base else None
    results = {}

    # Reuse CI selection and reject incompatible coordinates across variants.
    def collect(source, label, paths):
        for path, data in variant(router, name, label, paths, base).items():
            if results.setdefault(path, data) != data:
                raise ValueError(f'{path.name}: variants need different patches')

    CI['series'](router, name, collect)
    changes = []
    for path, data in results.items():
        rel = bytes(path.relative_to(ROOT))
        if path.read_bytes() != data:
            changes.extend(difflib.diff_bytes(difflib.unified_diff, path.read_bytes().splitlines(True),
                                              data.splitlines(True), b'a/'+rel, b'b/'+rel))
    if changes:
        diff = b''.join(changes)
        git('apply', '--check', '--whitespace=nowarn', data=diff)
        if args.write:
            git('apply', '--whitespace=nowarn', data=diff)
        print('Updated patch files' if args.write else 'Preview only. Repeat with --write to update patches.')
    else:
        print('No changes')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError, IndexError) as error:
        sys.exit(f'Error: {error}')
