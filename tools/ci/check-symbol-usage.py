#!/usr/bin/env python3
"""Report literal TCONFIG references missing from router/config/config.in."""

import argparse
from collections import defaultdict
import difflib
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
CORE = ("rc", "httpd", "shared", "www", "mdu", "openvpn_plugin_auth_nvram",
        "others", "rom", "rstats", "cstats", "mssl", "nvram", "nvram_arm", "taskset", "wanuptime")
NAME = re.compile(r"\bTCONFIG_[A-Za-z0-9_]+\b")
DIRECTIVE = re.compile(r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b")
MAKE = re.compile(r"\$[({]|-DTCONFIG_|^\s*(?:override\s+|export\s+)?(?:ifn?def\s+|TCONFIG_\w+\s*[:?+]?=)")


# Yield host build files, router components and patch files once per checkout.
def inputs(router):
    for path in (router.parent / "Makefile", router.parent / "common.mak", router / "Makefile",
                 router / "patches/series.mk"):
        if path.is_file() and not path.is_symlink():
            yield path
    for folder in CORE:
        for path in sorted((router / folder).rglob("*")):
            if path.is_symlink() or not path.is_file():
                continue
            if path.name == "Makefile" or path.suffix in (".c", ".h", ".mk", ".mak", ".asp", ".js", ".jsx"):
                yield path
            elif folder in ("others", "rom"):
                with path.open("rb") as stream:
                    if path.suffix == ".sh" or path.name == "profile" or stream.read(2) == b"#!":
                        yield path
    for path in sorted((router / "patches").glob("*/*.patch")):
        if path.is_file() and not path.is_symlink():
            yield path


# Yield physical line numbers and symbol names from conditions and Make references.
def references(path):
    patch = path.suffix == ".patch"
    make = path.name == "Makefile" or path.suffix in (".mak", ".mk")
    script = not make and not patch and path.suffix not in (".c", ".h", ".asp", ".js", ".jsx")
    continuation = False
    comment = False
    for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
        if patch:
            if line.startswith("+++ "):
                target = line[4:].split(maxsplit=1)
                make = bool(target and (Path(target[0]).name == "Makefile" or target[0].endswith((".mk", ".mak"))))
            if not line.startswith("+") or line.startswith("+++ "):
                continuation = comment = False
                continue
            line = line[1:]
        if script:
            if not line.lstrip().startswith("#"):
                for symbol in sorted(set(re.findall(r"\$\{?(TCONFIG_\w+)\b", line))):
                    yield number, symbol
            continue
        if make:
            line = line.partition("#")[0]
            if not MAKE.search(line):
                continue
        else:
            if comment:
                _, close, line = line.partition("*/")
                comment = not close
            line = re.sub(r"/\*.*?\*/", " ", line.partition("//")[0])
            if "/*" in line:
                line = line.partition("/*")[0]
                comment = True
            if not continuation and not DIRECTIVE.match(line):
                continue
            continuation = line.rstrip().endswith("\\")
        for symbol in sorted(set(NAME.findall(line))):
            yield number, symbol


# Compare references with Kconfig and return nonzero for unknown names in strict mode.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--strict", action="store_true", help="fail on unknown symbols")
    args = parser.parse_args()
    routers = [ROOT / "release" / tree / "router" for tree in ("src", "src-rt-6.x.4708")]
    router, = [r for r in routers if (r / "config/config.in").is_file()]
    config = (router / "config/config.in").read_text(encoding="utf-8")
    known = set(re.findall(r"^[ \t]*(?:menu)?config[ \t]+(TCONFIG_\w+)\b", config, re.M))
    if not known:
        raise ValueError("No TCONFIG declarations found")
    unknown = defaultdict(list)
    files = list(inputs(router))
    if not files or not (router / "Makefile").is_file():
        raise ValueError("Missing router sources or Makefile")
    for path in files:
        for number, symbol in references(path):
            if symbol not in known:
                unknown[symbol].append(f"{path.relative_to(ROOT)}:{number}")
    for symbol in sorted(unknown):
        near = difflib.get_close_matches(symbol[8:], sorted(s[8:] for s in known), n=1, cutoff=0.8)
        hint = f" (perhaps TCONFIG_{near[0]}?)" if near else ""
        print(f"Unknown: {symbol}{hint}")
        for location in unknown[symbol]:
            print(f"  {location}")
    print(f"{len(files)} files, {len(known)} declared symbols, {len(unknown)} unknown symbols")
    return int(args.strict and bool(unknown))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(f"Symbol usage check failed: {error}")
