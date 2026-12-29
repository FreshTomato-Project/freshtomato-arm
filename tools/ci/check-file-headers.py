#!/usr/bin/env python3
"""Check new FreshTomato source headers against DEVELOPING.md."""

import argparse
from collections import Counter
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


GPL_NOTICE = "expected GPL v2 or later notice (see DEVELOPING.md)"


def asp_header(text):
    """Return the source comment body or None for malformed ASP delimiters."""
    # Keep checking the comment even when the doctype is missing or outdated.
    first, _, rest = text.partition("\n")
    if first != "<!--":
        first, _, rest = rest.partition("\n")
    if first != "<!--":
        return None

    # www/Makefile removes comments with delimiters on separate lines.
    body, end, tail = rest.partition("-->")
    if not end or (body and not body.endswith("\n")) or (tail and not tail.startswith("\n")):
        return None
    if "--!>" in body or "<!--" in body:
        return None
    return body


def problems(path, text):
    """Yield header problems for one source file or complete HTML page."""
    page = path.suffix == ".asp"
    if page:
        if not text.startswith("<!DOCTYPE html>\n"):
            yield "expected <!DOCTYPE html> on line 1"
        header = asp_header(text)
    else:
        match = re.match(r"/\*(.*?)\*/", text, re.S)
        header = match[1] if match else None
    if header is None:
        yield "missing or malformed opening comment"
        return

    lines = [line.strip() if page else line.strip().lstrip("*").strip()
             for line in header.splitlines() if line.strip(" \t*")]
    yield from template_problems(path, lines, page)


def template_problems(path, lines, page):
    """Check the fields of a normalised source header."""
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
            yield GPL_NOTICE


def documented_origin(text):
    """Recognise an author credit and source commit in the opening C comment."""
    header = text.partition("*/")[0]
    if re.search(r"licen[cs]e|\b(?:GPL|SPDX|MIT|BSD)\b|all rights reserved|permission", header, re.I):
        return False
    return bool(re.search(r"(?m)^[ \t]*\*[ \t]+Original author: [^\s*].* \([0-9]{4}\)[ \t]*$", header)
            and re.search(r"(?m)^[ \t]*\*[ \t]+Introduced in commit [0-9a-f]{7,40}\b", header))


def documented_asp_origin(text):
    """Recognise historical source references without asserting ownership."""
    header = asp_header(text)
    if not header:
        return False
    lines = [line.strip() for line in header.splitlines()]
    if "FreshTomato GUI" not in lines or any("copyright" in s.lower() for s in lines):
        return False

    revision = r"[0-9a-f]{12,40}"
    source = rf"freshtomato-(?:arm|mips) {revision}"
    for i in range(lines.index("FreshTomato GUI") + 1, len(lines)):
        line = lines[i]
        following = lines[i + 1] if i + 1 < len(lines) else ""
        if re.fullmatch(rf"Added by \S.* in [0-9]{{4}} \({source}\)\.", line):
            return True
        if re.fullmatch(rf"Included in Tomato [0-9]+(?:\.[0-9]+)+ \({source}\)\.", line):
            return True
        if (re.fullmatch(r"Added by \S.* in [0-9]{4} for \S.*\.", line)
                and re.fullmatch(rf"ARM: {revision}\s+MIPS: {revision}", following)):
            return True
        if (re.fullmatch(r"\S.* patch by \S.*, integrated by \S.* in [0-9]{4}\.", line)
                and re.fullmatch(rf"Source: {source}", following)):
            return True
    return False


def audit_label(path, text):
    """Classify nonstandard preambles without inferring their license."""
    start = text.lstrip()
    if path.suffix == ".asp":
        start = re.sub(r"^<!doctype[^>]*>", "", start, flags=re.I).lstrip()
        present = start.startswith("<!--") and "-->" in start
    else:
        present = start.startswith("//") or (start.startswith("/*") and "*/" in start)
    return "nonstandard comment" if present else "no complete opening comment"


# Audit labels describe text in the source, not a legal determination.
CREDIT = "missing copyright year or holder"
CATEGORIES = ("restricted use notice", "other license notice",
              "vendor disclaimer, license unconfirmed",
              "historical credit, license unconfirmed", "legacy C header",
              "documented C origin, copyright unconfirmed",
              "documented C origin, copyright and license unconfirmed")


def opening_comments(text):
    """Read consecutive C comments, stopping at code or an incomplete block."""
    lines = []
    pos = 0
    while True:
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if text.startswith("/*", pos):
            end = text.find("*/", pos + 2)
            if end < 0:
                return []
            lines.extend(text[pos + 2:end].splitlines())
            pos = end + 2
        elif text.startswith("//", pos):
            end = text.find("\n", pos)
            if end < 0:
                end = len(text)
            lines.append(text[pos + 2:end])
            pos = end
        else:
            return [s.strip().lstrip("*").strip() for s in lines if s.strip(" \t*")]


def audit_c(path, text, errors):
    """Recognise legacy notices while retaining independent template findings."""
    lines = opening_comments(text)
    if not lines:
        return audit_label(path, text), errors
    # Reuse the template checks across adjacent notices, including an SPDX line.
    fields = lines[1:] if lines[0].startswith("SPDX-License-Identifier:") else lines
    errors = list(template_problems(path, fields, False))
    credit = re.compile(r"^(?:Portions,?\s+)?Copyright\s+(?:\(C\)\s*|©\s*)?"
                        r"\d{4}(?:\s*[-,]\s*\d{4})*,?\s+\S.*", re.I)
    credited = any(credit.fullmatch(s) or re.fullmatch(r"by \S.+ \(c\) \d{4}(?:-\d{4})?", s, re.I)
                   for s in lines)
    if credited and CREDIT in errors:
        errors.remove(CREDIT)

    notice = " ".join(lines)
    label = "legacy C header"
    if ("UNPUBLISHED PROPRIETARY SOURCE CODE" in notice
            or re.search(r"No part of this (?:file|program).{1,100}without .{0,50}permission", notice)):
        label = "restricted use notice"
    elif (any(re.fullmatch(r"SPDX-License-Identifier:\s+[A-Za-z0-9][A-Za-z0-9.+-]*", s) for s in lines)
          or "Permission to use, copy, modify, and/or distribute" in notice
          or "Redistribution and use in source and binary forms" in notice
          or ("GNU General Public License" in notice and "version 2" in notice
              and "any later version" not in notice and "WITHOUT ANY WARRANTY" in notice)
          or ("GNU General Public License, v2, as published" in notice and "WITHOUT ANY WARRANTY" in notice)):
        label = "other license notice"
    elif credited and "BROADCOM GRANTS NO WARRANTIES" in notice:
        label = "vendor disclaimer, license unconfirmed"
    elif (credited and GPL_NOTICE in errors and not re.search(r"\bGPL\b|licen[cs]e|SPDX", notice, re.I)
          and ("Tomato Firmware" in lines or
               (path.parts[-2:] == ("nvram", "nvram.c") and "NVRAM Utility" in lines
                and "Copyright (C) 2006-2009 Jonathan Zarate" in lines) or
               any(s.startswith("Fixes/updates (C)") for s in lines))):
        label = "historical credit, license unconfirmed"
    if label != "legacy C header" and GPL_NOTICE in errors:
        errors.remove(GPL_NOTICE)
    # Historical sources may document a change or import without naming a rights holder.
    # Require both a provenance statement and its adjacent repository reference.
    if label == "legacy C header" and CREDIT in errors:
        for previous, current in zip(lines, lines[1:]):
            if not re.fullmatch(r"Source: freshtomato-mips [0-9a-f]{12}|ARM: [0-9a-f]{12}  MIPS: [0-9a-f]{12}", current):
                continue
            if not (previous == "Included in Tomato 1.21." or
                    re.search(r"\b(?:by|split) .+\b(?:19|20)\d{2}\b", previous)):
                continue
            if GPL_NOTICE in errors:
                if re.search(r"licen[cs]e|\b(?:GPL|SPDX|MIT|BSD)\b|all rights reserved|permission", notice, re.I):
                    continue
                errors.remove(GPL_NOTICE)
                label = "documented C origin, copyright and license unconfirmed"
            else:
                label = "documented C origin, copyright unconfirmed"
            errors.remove(CREDIT)
            break
    return label, errors


def show_origin(path):
    """Report Git evidence for one file without assigning ownership."""
    direct = ["git", "--literal-pathspecs", "log", "--no-follow", "--no-renames",
              "--diff-filter=A", "-1", "--format=%H%x00%as%x00%an%x00%B", "HEAD", "--", str(path)]
    entry = subprocess.check_output(direct, cwd=ROOT).decode("utf-8", "replace")
    addition = None
    if entry:
        addition, day, who, body = entry.split("\0", 3)
        print(f"  Path added {day} by {who!r} in {addition} at {str(path)!r}")
        print(f"  Message: {body.strip()!r}")
    else:
        print("  No direct addition found for this path in HEAD history.")

    command = ["git", "--literal-pathspecs", "log", "--follow", "--find-renames",
               "--diff-filter=AR", "--name-status", "-z", "--format=%H%x00%as%x00%an%x00%B",
               "HEAD", "--", str(path)]
    data = subprocess.check_output(command, cwd=ROOT).decode("utf-8", "replace")
    fields = iter(data.split("\0"))
    for commit in fields:
        if not commit:
            break
        date, author, message = next(fields), next(fields), next(fields)
        status, name = next(fields).strip(), next(fields)
        if status.startswith("R"):
            target = next(fields)
            print(f"  Rename {commit[:12]}: {name!r} -> {target!r}")
        elif status == "A":
            if commit == addition and name == str(path):
                return
            print(f"  Followed history: added {date} by {author!r} in {commit} at {name!r}")
            print(f"  Message: {message.strip()!r}")
            return
    print("  No addition found in followed history.")


def main():
    """Select tracked files and optionally enforce the full audit."""
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--all", action="store_true", help="audit tracked files (informational by default)")
    mode.add_argument("--base", help="check additions since this commit, including staged files")
    parser.add_argument("--enforce", action="store_true", help="fail on findings or an empty audit (use with --all)")
    parser.add_argument("--summary", action="store_true", help="only show audit totals")
    parser.add_argument("--origins", action="store_true",
                        help="show Git history for missing copyright notices or malformed headers (use --all)")
    parser.add_argument("modules", nargs="*", help="router directories to audit, e.g. rc shared")
    args = parser.parse_args()
    if args.enforce and (not args.all or args.origins):
        parser.error("--enforce requires --all without --origins")
    if args.origins:
        if not args.all or args.summary:
            parser.error("--origins requires --all without --summary")
        if subprocess.check_output(["git", "rev-parse", "--is-shallow-repository"], cwd=ROOT).strip() == b"true":
            parser.error("--origins requires a full clone (git fetch --unshallow)")
        print("Git history is evidence only. Check imports, copied files and patch credits before attributing work.")
    if not args.all and (args.summary or args.modules):
        parser.error("--summary and directory filters require --all")
    selected = set(args.modules)
    if selected - MODULES:
        parser.error("unknown router directory (choose from {})".format(", ".join(sorted(MODULES))))
    labels = Counter()
    reasons = Counter()
    command = ["ls-files", "-z"] if args.all else [
        "diff", "-z", "--name-only", "--find-renames", "--diff-filter=A", args.base, "--"]
    names = subprocess.check_output(["git", *command], cwd=ROOT)
    checked = failed = fragments = 0
    for raw in names.split(b"\0"):
        path = Path(raw.decode("utf-8", "surrogateescape"))
        if not candidate(path) or (selected and path.parts[3] not in selected):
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
        missing_credit = "missing copyright year or holder" in errors
        if args.all:
            label = audit_label(path, text) if errors else "standard"
            if (errors == [GPL_NOTICE] and
                    "Licensed under GNU GPL v2 or later versions." in text.partition("*/")[0]):
                label = "legacy GPL notice"
                errors = []
            elif GPL_NOTICE in errors and documented_origin(text):
                label = "documented origin, license unconfirmed"
                errors = [e for e in errors if e not in (GPL_NOTICE, "missing copyright year or holder")]
            elif path.suffix == ".asp" and missing_credit and documented_asp_origin(text):
                label = "documented ASP origin, copyright unconfirmed"
                errors.remove("missing copyright year or holder")
            elif path.suffix == ".c" and errors:
                label, errors = audit_c(path, text, errors)
                missing_credit = CREDIT in errors
            labels[label] += 1
            reasons.update(errors)
            if args.origins:
                if missing_credit or "missing or malformed opening comment" in errors:
                    print(f"File: {str(path)!r}")
                    show_origin(path)
            elif not args.summary and (errors or not args.enforce):
                detail = " (" + ", ".join(errors) + ")" if errors else ""
                print("{}: {}{}".format(label, ascii(str(path)), detail))
        elif errors:
            print("Error: {}: {}".format(ascii(str(path)), ", ".join(errors)))
        failed += bool(errors)

    if args.all:
        for label in ("standard", "legacy GPL notice", "documented origin, license unconfirmed",
                      "documented ASP origin, copyright unconfirmed",
                      *CATEGORIES, "nonstandard comment", "no complete opening comment"):
            print("{:5}  {}".format(labels[label], label))
        if reasons:
            print("Template differences (may overlap):")
            for reason, count in reasons.most_common():
                print("{:5}  {}".format(count, reason))
    print("{} checked, {} with findings, {} ASP fragments skipped".format(checked, failed, fragments))
    if args.enforce and not checked:
        print("Error: no eligible files found")
        return 1
    return int(bool(failed) and (not args.all or args.enforce))


if __name__ == "__main__":
    sys.exit(main())
