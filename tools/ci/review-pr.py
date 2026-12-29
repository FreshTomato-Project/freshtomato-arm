#!/usr/bin/env python3
"""Summarise the tracked difference from a PR base without running project code."""

import argparse
from collections import Counter
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
MODULES = set("rc httpd shared www others rom mdu cstats rstats mssl nvram nvram_arm "
              "taskset wanuptime openvpn_plugin_auth_nvram".split())
ADVICE = {
    "Web interface": "Try Save and reload. Check the matching httpd handler.",
    "Saved settings": "Check existing NVRAM values and factory defaults after reboot.",
    "Router services": "Try start, restart and stop. Check that cleanup leaves no stale state.",
    "Build configuration": "Compare affected targets and image sizes. Check the symbol catalogue.",
    "Package patches": "Run the patch series check for each affected package.",
    "Router code": "Consider the corresponding ARM, RT and RT-AC trees.",
    "Developer tools": "Try a passing example and a failing one.",
    "CI": "Review workflow permissions and behaviour on fork PRs.",
}


def git(*args):
    """Return raw Git output from the repository root."""
    return subprocess.check_output(["git", *args], cwd=ROOT)


def areas(path):
    """Return review topics suggested by one repository-relative path."""
    parts = path.split("/")
    if path.startswith(".github/workflows/"):
        yield "CI"
    if path.startswith("tools/"):
        yield "Developer tools"
    if len(parts) < 3 or parts[0] != "release":
        return
    if parts[2] in ("Makefile", "common.mak"):
        yield "Build configuration"
    if len(parts) < 4 or parts[2] != "router":
        return
    module = parts[3]
    if module in MODULES:
        yield "Router code"
    if module in ("www", "httpd"):
        yield "Web interface"
    if module in ("nvram", "nvram_arm") or parts[3:] == ["shared", "defaults.c"]:
        yield "Saved settings"
    if module == "rc":
        yield "Router services"
    if module in ("Makefile", "config", "config_base", "PLATFORM-SYMBOLS.md"):
        yield "Build configuration"
    if module == "patches":
        yield "Package patches"


def changes(base):
    """Yield status and path pairs, including both sides of moves."""
    fields = git("diff", "--no-ext-diff", "--no-renames", "--name-status", "-z", base, "--").split(b"\0")
    for status, name in zip(fields[::2], fields[1::2]):
        yield status.decode("ascii"), os.fsdecode(name)


def main():
    """Print a path-based checklist for the tracked diff against the chosen commit."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True, help="base commit, e.g. HEAD^1 for a PR merge")
    args = parser.parse_args()
    base = git("rev-parse", "--verify", "--end-of-options", args.base + "^{commit}").decode().strip()
    files = list(changes(base))
    counts = Counter(status for status, _ in files)
    topics = {topic for _, path in files for topic in areas(path)}
    print("### FreshTomato review\n")
    print(f"Base `{base[:12]}` · {counts['A']} added · {counts['D']} deleted · "
          f"{len(files) - counts['A'] - counts['D']} changed (moves count as delete + add).")
    if topics:
        print("\nSuggested checks based on paths touched\n")
        for topic, advice in ADVICE.items():
            if topic in topics:
                print(f"- **{topic}** — {advice}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
