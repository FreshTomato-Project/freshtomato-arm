#!/usr/bin/env python3
"""Check router/patches/series.mk against the patch catalogue without package sources."""

import itertools
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]

# Let GNU Make expand its own patterns and evaluate the actual build selectors.
PROBE = """
include patches/series.mk
files := $(wildcard patches/*/*.patch)
packages := $(sort $(notdir $(patsubst %/,%,$(dir $(files)))))
$(foreach r,$(patch_arm_only),$(info arm $(r) $(filter patches/$(r),$(files))))
$(foreach r,$(patch_mips_only),$(info mips $(r) $(filter patches/$(r),$(files))))
$(foreach r,$(patch_disabled),$(info disabled $(r) $(filter $(r),$(files))))
$(info selected - $(foreach p,$(packages),$(call selected_patches,$(p))))
.PHONY: probe
probe: ; @:
"""


# Return expanded rules and the selected files for one architecture and feature pair.
def evaluate(router, arm, ipv6, keygen):
    cmd = ["make", "-s", "--no-print-directory", "-f", "-", "probe",
           "TCONFIG_BCMARM=" + arm, "TCONFIG_IPV6=" + ipv6, "TCONFIG_KEYGEN=" + keygen]
    output = subprocess.check_output(cmd, cwd=router, input=PROBE, text=True)
    rules = {"arm": {}, "mips": {}, "disabled": {}}
    selected = None
    for line in output.splitlines():
        kind, pattern, *matches = line.split()
        if kind == "selected":
            selected = matches
        elif kind in rules:
            rules[kind].setdefault(pattern, []).append(set(matches))
        else:
            raise ValueError(f"Unexpected Make output: {line}")
    if selected is None:
        raise ValueError("Missing selected patch list")
    return rules, selected


# Compare the catalogue with all eight selections and return a process status.
def main():
    routers = [ROOT / "release" / tree / "router" for tree in ("src", "src-rt-6.x.4708")]
    router, = [r for r in routers if (r / "patches/series.mk").is_file()]
    files = {str(p.relative_to(router)) for p in (router / "patches").glob("*/*.patch") if p.is_file()}
    if not files:
        raise ValueError("No package patches found")
    errors = set()
    for arm, ipv6, keygen in itertools.product(("", "y"), repeat=3):
        arch = "arm" if arm else "mips"
        label = f"{arch} IPV6={ipv6 or 'n'} KEYGEN={keygen or 'n'}"
        rules, selected = evaluate(router, arm, ipv6, keygen)
        groups = {}
        for kind, entries in rules.items():
            groups[kind] = set()
            for pattern, matches in entries.items():
                if len(matches) > 1:
                    errors.add(f"{kind}: duplicate rule {pattern}")
                if not matches[0]:
                    errors.add(f"{kind}: no patch matches {pattern}")
                groups[kind].update(matches[0])
        for path in groups["arm"] & groups["mips"]:
            errors.add(f"Both ARM-only and MIPS-only: {path}")
        active = files - groups["mips" if arm else "arm"]
        for pattern, matches in rules["disabled"].items():
            if matches[0] and not active.intersection(matches[0]):
                errors.add(f"{arch}: disabled rule matches only inactive patches: {pattern}")
        expected = active - groups["disabled"]
        actual = set(selected)
        if len(actual) != len(selected):
            errors.add(f"{label}: duplicate selected patches")
        for path in expected - actual:
            errors.add(f"{label}: missing {path}")
        for path in actual - expected:
            errors.add(f"{label}: unexpected {path}")
    for error in sorted(errors):
        print(error, file=sys.stderr)
    print(f"{len(files)} patches, 8 configurations, {len(errors)} policy errors")
    return int(bool(errors))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Patch policy check failed: {error}")
