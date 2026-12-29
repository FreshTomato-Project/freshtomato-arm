#!/usr/bin/env python3
"""Check new FreshTomato source headers against DEVELOPING.md."""

import argparse
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
MODULES = set("rc httpd shared www others rom mdu cstats rstats mssl nvram nvram_arm "
              "taskset wanuptime openvpn_plugin_auth_nvram".split())
EXCLUDE = {"generated", "vendor", "third_party", "third-party", "node_modules"}


def candidate(path):
    """Return whether a repository path belongs to the maintained source set."""
    p = path.parts
    if (len(p) < 5 or p[0] != "release" or p[1] not in ("src", "src-rt-6.x.4708")
            or p[2] != "router" or p[3] not in MODULES or EXCLUDE.intersection(p[4:-1])):
        return False
    return path.suffix == ".c" or (p[3] == "www" and path.suffix == ".asp")


def problems(path, text):
    """Yield header problems for one source file or complete HTML page."""
    page = path.suffix == ".asp"
    if page:
        if not text.startswith("<!DOCTYPE html>\n"):
            yield "expected <!DOCTYPE html> on line 1"
        match = re.match(r"(?:[^\n]*\n)?<!--\n(.*?)^-->$", text, re.M | re.S)
    else:
        match = re.match(r"/\*(.*?)\*/", text, re.S)
    if not match:
        yield "missing or malformed opening comment"
        return

    lines = [line.strip() if page else line.strip().lstrip("*").strip()
             for line in match[1].splitlines() if line.strip(" \t*")]
    if not lines or not re.fullmatch(re.escape(path.name) + r":\s+\S.*", lines[0]):
        yield "expected filename followed by ': ' and a short purpose"
    if not any(re.fullmatch(r"Copyright \(C\) \d{4}(?:-\d{4})?\s+\S.*", s) for s in lines):
        yield "missing copyright year or holder"
    if not any(re.fullmatch(r"https://(?:www\.)?freshtomato\.org/?", s) for s in lines):
        yield "missing FreshTomato URL"
    if page:
        if "FreshTomato GUI" not in lines:
            yield "missing FreshTomato GUI"
        elif not any(not s.startswith(("Author:", "Copyright ", "https:", "SPDX-"))
                     for s in lines[1:lines.index("FreshTomato GUI")]):
            yield "describe what users can do before the FreshTomato GUI line"
    else:
        notice = " ".join(lines)
        if not all(s in notice for s in ("GNU General Public License", "either version 2",
                                         "any later version", "WITHOUT ANY WARRANTY",
                                         "You should have received a copy")):
            yield "expected GPL v2 or later notice (see DEVELOPING.md)"


def main():
    """Select tracked files and return failure only for new header violations."""
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--all", action="store_true", help="report tracked files without failing on findings")
    mode.add_argument("--base", help="check additions since this commit, including staged files")
    args = parser.parse_args()
    command = ["ls-files", "-z"] if args.all else [
        "diff", "-z", "--name-only", "--find-renames", "--diff-filter=A", args.base, "--"]
    names = subprocess.check_output(["git", *command], cwd=ROOT)
    checked = failed = fragments = 0
    for raw in names.split(b"\0"):
        path = Path(raw.decode("utf-8", "surrogateescape"))
        if not candidate(path):
            continue
        file = ROOT / path
        if file.is_symlink() or not file.is_file():
            continue
        text = file.read_text(encoding="utf-8", errors="replace")
        if path.suffix == ".asp" and not re.search(
                r"(?im)^\s*<(?:!doctype\s+html|html|head|body)(?=[\s>])", text):
            fragments += 1
            continue
        checked += 1
        errors = list(problems(path, text))
        if errors:
            failed += 1
            print("{} {}: {}".format("Warning:" if args.all else "Error:", ascii(str(path)), ", ".join(errors)))
    print("{} checked, {} with findings, {} ASP fragments skipped".format(checked, failed, fragments))
    return int(bool(failed) and not args.all)


if __name__ == "__main__":
    sys.exit(main())
