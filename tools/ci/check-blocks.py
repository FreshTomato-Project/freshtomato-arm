#!/usr/bin/env python3
"""Check feature marker pairs and literal sed deletion ranges in FreshTomato."""

from collections import defaultdict
from fnmatch import fnmatchcase
from pathlib import Path
import argparse
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
TAG = r"[A-Z0-9][A-Z0-9_-]*"
MARKER = re.compile(rf"\b({TAG})-(BEGIN|END)\b")
DELETE = re.compile(rf"/({TAG})-BEGIN/,/({TAG})-END/d")
DEST = re.compile(r"\$\(INSTALLDIR\)/(?:www|usr/sbin)/([\w.+-]+)")


# Index marker names and opening lines, reporting unbalanced or overlapping ranges.
def markers(path, errors):
    result = {}
    stack = []
    opened = {}
    for line, text in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
        for name, kind in MARKER.findall(text):
            where = f"{path.parent.name}/{path.name}:{line}"
            if kind == "BEGIN":
                if name in stack:
                    errors.add(f"{where}: nested {name}-BEGIN")
                opened[name] = line
                stack.append(name)
                result.setdefault(name, line)
            elif name not in stack:
                errors.add(f"{where}: unexpected {name}-END")
            else:
                if stack[-1] != name:
                    errors.add(f"{where}: expected {stack[-1]}-END before {name}-END")
                if opened[name] == line:
                    errors.add(f"{where}: sed needs {name} markers on separate lines")
                stack.remove(name)
    for name in stack:
        errors.add(f"{path.parent.name}/{path.name}:{opened[name]}: missing {name}-END")
    return result


# Yield logical recipe lines with their original starting line numbers.
def recipes(text):
    command = ""
    for number, line in enumerate(text.splitlines(), 1):
        if not command:
            first = number
            if line.lstrip().startswith("#"):
                continue
        command += line.rstrip().removesuffix("\\") + " "
        if not line.rstrip().endswith("\\"):
            yield first, command
            command = ""


# Cross-check source markers with per-file and wildcard rules in one component.
def audit(folder, errors, warnings):
    source = {}
    for path in sorted(folder.iterdir()):
        if not path.is_file() or path.name in ("Makefile", "AGENTS.md"):
            continue
        if folder.name == "www" and path.suffix not in (".asp", ".js", ".jsx", ".html", ".svg", ".css"):
            continue
        source[path.name] = markers(path, errors)
    if not source:
        raise ValueError(f"No sources in {folder}")
    aliases = defaultdict(set)
    # REMOVE notes in JS are ordinary multiline comments stripped by remcoms2.
    for filename, tags in source.items():
        if filename.endswith((".js", ".jsx")) and "REMOVE" in tags:
            text = (folder / filename).read_text(encoding="utf-8", errors="replace")
            rest = re.sub(r"/\*\s*REMOVE-BEGIN(?:(?!\*/).)*?REMOVE-END\s*\*/", "", text, flags=re.S)
            if "REMOVE-BEGIN" not in rest:
                del tags["REMOVE"]
    covered = defaultdict(set)
    for number, command in recipes((folder / "Makefile").read_text()):
        install = re.search(r"install -m \d+ (\S+) \$\(INSTALLDIR\)/usr/sbin/(\S+)", command)
        if install:
            aliases[install[2]].add(install[1])
        move = re.search(r"\bmv ", command)
        names = DEST.findall(command)
        if move and len(names) == 2:
            aliases[names[1]].add(names[0])
        if "sed" not in command:
            continue
        where = f"{folder.name}/Makefile:{number}"
        wildcard = re.search(r"for F in \$\(wildcard ([^)]+)\)([^;]*);", command)
        for start, end in DELETE.findall(command):
            if start != end:
                errors.add(f"{where}: range {start}-BEGIN ends with {end}-END")
                continue
            if wildcard:
                patterns = (wildcard[1] + " " + wildcard[2]).split()
                targets = [{f for f in source if any(fnmatchcase(f, pat) for pat in patterns)}]
            else:
                targets = [{f} | aliases[f] for f in names]
            if not targets:
                warnings.add(f"{where}: unresolved target for {start}")
            for group in targets:
                if not any(start in source.get(f, {}) for f in group):
                    target = "wildcard" if wildcard else ", ".join(sorted(group))
                    warnings.add(f"{where}: no {start} block in {target}")
                for f in group:
                    covered[f].add(start)
    for filename, tags in source.items():
        for tag in tags.keys() - covered[filename]:
            warnings.add(f"{folder.name}/{filename}:{tags[tag]}: no range rule for {tag}")
    print(f"{folder.name}: {len(source)} files, {sum(map(len, source.values()))} file/marker combinations")


# Audit both component Makefiles and return the status for CI.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--strict", action="store_true", help="fail on unmatched rules and blocks too")
    args = parser.parse_args()
    routers = [ROOT / "release" / tree / "router" for tree in ("src", "src-rt-6.x.4708")]
    router, = [r for r in routers if (r / "www/Makefile").is_file()]
    errors, warnings = set(), set()
    for name in ("www", "others"):
        audit(router / name, errors, warnings)
    for message in sorted(warnings):
        print("Warning: " + message)
    for message in sorted(errors):
        print("Error: " + message)
    print(f"{len(errors)} errors, {len(warnings)} warnings")
    return int(bool(errors or (args.strict and warnings)))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(f"Block check failed: {error}")
