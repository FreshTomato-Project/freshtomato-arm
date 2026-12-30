#!/usr/bin/env python3
"""Compare committed NVRAM defaults without printing their values."""

import argparse
from difflib import SequenceMatcher
from pathlib import Path
import re
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
PARSER = runpy.run_path(str(Path(__file__).with_name("check-defaults.py")))
TABLE = re.compile(r"\bstruct\s+nvram_tuple\s+(\w+)\[\]\s*=\s*\{")
MOVE = re.compile(r'migrate_nv\s*\(\s*"([\w./:-]+)"\s*,\s*"([\w./:-]+)"\s*\)')


def git(*args):
    """Return Git output for the local repository without evaluating shell input."""
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True, errors="replace")


def clean(source):
    """Remove C comments while keeping source line numbers and quoted strings."""
    return PARSER["TOKEN"].sub(lambda m: " " + "\n" * m[0].count("\n") if m[0].startswith("/") else m[0], source)


def defaults(source):
    """Map table/key pairs to expression sets and a representative source line."""
    source = clean(source)
    result = {}
    tables = TABLE.findall(source)
    if len(set(tables)) != len(tables):
        raise ValueError("Duplicate NVRAM table declaration, review conditional definitions")
    for table in tables:
        for name, rows in PARSER["table"](source, table).items():
            result[table, name] = (frozenset(rows), min(rows.values()))
    if not result:
        raise ValueError("No NVRAM defaults parsed")
    return result


def candidates(old, new, migrations):
    """Return literal migration calls and conservative one-to-one rename hints."""
    removed = old.keys() - new.keys()
    added = new.keys() - old.keys()
    for table, name in sorted(removed):
        for before, after in sorted(migrations):
            if name == before and (table, after) in added:
                yield f"Literal migrate_nv call in {table}: {name} -> {after}"
    # Avoid a quadratic search for large imports and never guess from a value alone.
    if len(removed) * len(added) > 4096:
        yield "Large change. Review potential renames manually."
        return
    pairs = []
    for left in sorted(removed):
        for right in sorted(added):
            if left[0] != right[0] or old[left][0] != new[right][0]:
                continue
            a, b = left[1], right[1]
            if (a, b) in migrations or max(len(a), len(b)) > 128:
                continue
            if re.findall(r"\d+", a) != re.findall(r"\d+", b):
                continue
            if SequenceMatcher(None, a, b).ratio() >= 0.8:
                pairs.append((left, right))
    for left, right in pairs:
        if sum(a == left or b == right for a, b in pairs) == 1:
            yield f"Possible rename in {left[0]}: {left[1]} -> {right[1]}"


def report(before, after, prev_format, curr_format):
    """Describe net differences without exposing default expressions."""
    old, new = defaults(before), defaults(after)
    removed = old.keys() - new.keys()
    added = new.keys() - old.keys()
    changed = {k for k in old.keys() & new.keys() if old[k][0] != new[k][0]}
    print(f"Added {len(added)}, removed {len(removed)}, changed defaults {len(changed)}")
    for title, keys, data in [("Removed (base)", removed, old), ("Added (head)", added, new),
                              ("Changed (head)", changed, new)]:
        for key in sorted(keys):
            print(f"{title} defaults.c:{data[key][1]} {key[0]} / {key[1]}")
    if removed:
        for hint in candidates(old, new, set(MOVE.findall(clean(curr_format)))):
            print(hint)
    print("rc/format.c " + ("changed" if prev_format != curr_format else "unchanged"))
    if removed or changed:
        print("Check saved settings on upgrade and after reboot. Review migration in rc/format.c.")
    if added:
        print("Check missing keys on upgrade and factory defaults after reset.")
    if before != after:
        print("Review conditional builds separately. Guards and runtime-generated names are not evaluated.")


def main():
    """Compare two committed snapshots, including the first parent of a PR merge."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True, help="base revision, e.g. HEAD^1")
    args = parser.parse_args()
    base = git("rev-parse", "--verify", "--end-of-options", args.base + "^{commit}").strip()
    head = git("rev-parse", "HEAD").strip()
    roots = ["release/src/router/", "release/src-rt-6.x.4708/router/"]
    files = [r + "shared/defaults.c" for r in roots]
    found = git("ls-tree", "--name-only", head, "--", *files).splitlines()
    if len(found) != 1:
        parser.error("Expected one tracked shared/defaults.c")
    path = found[0]
    compat = path[:-len("shared/defaults.c")] + "rc/format.c"
    print(f"NVRAM defaults {base[:12]}..{head[:12]}")
    if not git("diff", "--name-only", base, head, "--", path, compat):
        print("No changes to shared/defaults.c or rc/format.c.")
        return
    snapshots = []
    for rev in (base, head):
        names = git("ls-tree", "--name-only", rev, "--", path, compat).splitlines()
        snapshots.append((git("show", rev + ":" + path),
                          git("show", rev + ":" + compat) if compat in names else ""))
    report(snapshots[0][0], snapshots[1][0], snapshots[0][1], snapshots[1][1])


if __name__ == "__main__":
    main()
