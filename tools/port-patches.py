#!/usr/bin/env python3
"""Export a patch-only commit for the other checkout after checking its active series."""

import argparse
import contextlib
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile


# Return the unique router path relative to the checkout.
def router(root):
    path, = [Path('release')/tree/'router' for tree in ('src', 'src-rt-6.x.4708')
             if (root/'release'/tree/'router/Makefile').is_file()]
    return path


# Validate a single package commit and emit a router-relative mailbox on stdout.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', type=Path)
    parser.add_argument('revision', nargs='?', default='HEAD')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    target = args.target.resolve()
    src, dst = router(root), router(target)
    rev = subprocess.check_output(['git', 'rev-parse', '--verify', '--end-of-options',
                                   args.revision+'^{commit}'], cwd=root, text=True).strip()
    if len(subprocess.check_output(['git', 'rev-list', '--parents', '-1', rev], cwd=root).split()) != 2:
        parser.error('expected a single parent')
    files = subprocess.check_output(['git', 'diff', '--name-only', '--no-renames', '-z', rev+'^', rev],
                                    cwd=root).decode().rstrip('\0').split('\0')
    packages = set()
    for filename in files:
        p = Path(filename).relative_to(src/'patches')
        if len(p.parts) != 2 or p.suffix != '.patch':
            parser.error('only package .patch files are supported')
        packages.add(p.parts[0])
    package, = packages
    mail = subprocess.check_output(['git', 'format-patch', '--relative', '--stdout', '-1', rev], cwd=root/src)
    subprocess.run(['git', 'apply', '--check', '--index', '--directory='+str(dst), '-'],
                   cwd=target, input=mail, check=True)
    ci = runpy.run_path(str(root/'tools/ci/check-patches.py'))
    with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(sys.stderr):
        work = Path(tmp)/dst
        (work/'patches').mkdir(parents=True)
        for rel in (Path('patches')/package, Path(package)):
            if (target/dst/rel).is_dir():
                shutil.copytree(target/dst/rel, work/rel, symlinks=True)
        shutil.copy(target/dst/'patches/series.mk', work/'patches')
        subprocess.run(['git', 'apply', '--whitespace=nowarn', '-'], cwd=work, input=mail, check=True)
        ci['series'](work, package)
    print(f'Use git am --directory={dst} in the target checkout', file=sys.stderr)
    sys.stdout.buffer.write(mail)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f'Error: {error}')
