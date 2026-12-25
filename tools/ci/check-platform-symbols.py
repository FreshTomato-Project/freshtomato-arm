#!/usr/bin/env python3
"""Check router symbol names on ARM and MIPS using only the standard library."""

import re
import sys
from collections import Counter
from pathlib import Path


# Read a router file and return occurrence counts for the captured symbol names.
def count_symbols(router, filename, pattern):
    text = (router / filename).read_text(encoding="utf-8")
    if filename == "PLATFORM-SYMBOLS.md":
        # The platform matrix repeats some names. Count only catalogue rows.
        start = "## Shared router symbol catalogue"
        end = "## Image recipe overrides"
        start = "\n" + start + "\n"
        end = "\n" + end + "\n"
        if text.count(start) != 1 or text.count(end) != 1 or text.index(start) >= text.index(end):
            raise ValueError(f"{filename}: expected '{start.strip()}' followed by '{end.strip()}'")
        text = text.split(start)[1].split(end)[0]
    return Counter(re.findall(pattern, text, re.MULTILINE))


# Compare all three name sets in the current checkout. Return 0 only on success.
def main():
    root = Path(__file__).resolve().parents[2]
    routers = [root / "release" / tree / "router" for tree in ("src-rt-6.x.4708", "src")]
    routers = [p for p in routers if any((p / f).is_file() for f in ("config/config.in", "config_base", "PLATFORM-SYMBOLS.md"))]
    if len(routers) != 1:
        raise ValueError("Expected one ARM or MIPS router source tree")
    router = routers[0]
    print(f"Checking {router.relative_to(root)}")
    counts = {
        "Kconfig": count_symbols(router, "config/config.in", r"^[ \t]*(?:menu)?config[ \t]+(TCONFIG_\w+)\b"),
        "config_base": count_symbols(router, "config_base", r"^(?:# )?(TCONFIG_\w+)(?:=| is not set[ \t]*$)"),
        "catalogue": count_symbols(router, "PLATFORM-SYMBOLS.md", r"^[ \t]*\|[ \t]*`(TCONFIG_\w+)`[ \t]*\|"),
    }
    names = set().union(*counts.values())
    if not names:
        raise ValueError("No router symbols found")
    errors = 0
    for name in sorted(names):
        if any(c[name] != 1 for c in counts.values()):
            details = ", ".join(f"{source}={c[name]}" for source, c in counts.items())
            print(f"{name}: {details} (expected 1 in each)")
            errors += 1
    print(f"{len(names)} symbols, {errors} inconsistent")
    return int(errors != 0)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(f"Symbol check failed: {error}")
