#!/usr/bin/env python3
"""Run from a clean source tree: python3 tools/ci/check-patches.py miniupnpd ebtables"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PACKAGE = r"[a-zA-Z0-9][a-zA-Z0-9_.+-]*"
# Return packages with remaining patches from a NUL-delimited git diff.
def changed(router, filename):
    names = set()
    prefix = (router / "patches").relative_to(ROOT)
    pattern = re.escape(str(prefix)) + r"/(" + PACKAGE + r")/[^/]+\.patch"
    for path in filename.read_bytes().decode(errors="surrogateescape").split("\0"):
        if path in (str(prefix / "series.mk"),".github/workflows/patches.yml", "tools/ci/check-patches.py"):
            names.update(("miniupnpd", "ebtables", "dnsmasq", "libjson-c", "libcurl-8.17"))
        match = re.fullmatch(pattern, path)
        if match:
            names.add(match[1])
    selected = []
    for name in sorted(names):
        files = subprocess.check_output(["git", "ls-tree", "-r", "-z", "--name-only", "HEAD", "--", str(prefix / name)], cwd=ROOT)
        if any(f.endswith(b".patch") and f.count(b"/") == len(prefix.parts) + 1 for f in files.split(b"\0")):
            selected.append(name)
        else:
            print(f"{name}: no patches left in HEAD", file=sys.stderr)
    return selected


# Map relative file names to permissions and content hashes or symlink targets.
def snapshot(root):
    result = {}
    for path in root.rglob("*"):
        key = path.relative_to(root)
        if path.is_symlink():
            result[key] = os.readlink(path)
        elif path.is_file():
            digest = hashlib.sha256()
            with path.open("rb") as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(block)
            result[key] = (path.stat().st_mode, digest.digest())
    return result


# Apply or reverse a single patch in the scratch tree. Fail on any skipped step.
def run_patch(work, patch, reverse):
    dry = ["-Rf", "--silent"] if reverse else ["-N", "-s"]
    real = (["-R", "-N", "-E"] if reverse else ["-N"]) + ["-r", "-", "--no-backup-if-mismatch"]
    for args in (dry + ["--dry-run"], real):
        with patch.open("rb") as stream:
            proc = subprocess.run(["patch", "-p0", *args], cwd=work, stdin=stream, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, env=dict(os.environ, LC_ALL="C"))
        output = proc.stdout.decode(errors="replace")
        if proc.returncode or re.search(r"with fuzz|Skipping patch|Reversed .*patch|malformed patch", output, re.I):
            raise ValueError(f"{patch.name} ({' '.join(args)})\n{output[:2000]}")
        for line in output.splitlines():
            if "offset " in line:
                print(f"Warning: {patch.name}: {line}")


# Test one ordered variant on a private copy and compare both restored states.
def check(source, label, patches):
    if not patches:
        raise ValueError(f"{source.name}: empty series")
    print(f"{source.name}{label}: {len(patches)} patches", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        shutil.copytree(source, work / source.name, symlinks=True)
        original = snapshot(work)
        for phase in ("apply", "reverse", "reapply"):
            print(f"  {phase}", flush=True)
            reverse = phase == "reverse"
            for patch in reversed(patches) if reverse else patches:
                run_patch(work, patch, reverse)
            current = snapshot(work)
            if phase == "apply":
                applied = current
                continue
            expected = original if reverse else applied
            mismatch = sorted(p for p in current.keys() | expected.keys() if current.get(p) != expected.get(p))
            if mismatch:
                raise ValueError(f"{phase}: unexpected contents, mode or file presence: {mismatch[:10]}")
    print("  OK")


# Ask the build for the ordered patch paths for one option state.
def selected(router, name, arm, option=None):
    cmd = ["make", "-s", "--no-print-directory", "-f", "patches/series.mk", "print-series",
           "PACKAGE=" + name, "TCONFIG_BCMARM=" + ("y" if arm else ""),
           "TCONFIG_KEYGEN=" + ("y" if option == "KEYGEN" else ""),
           "TCONFIG_IPV6=" + ("y" if option == "IPV6" else "")]
    output = subprocess.check_output(cmd, cwd=router, text=True)
    return [router / line for line in output.splitlines() if line]


# Check the active series and both states of each conditional recipe.
def series(router, name, test=check):
    if not re.fullmatch(PACKAGE, name):
        raise ValueError("Invalid package name")
    source = router / name
    folder = router / "patches" / name
    files = list(folder.glob("*.patch"))
    if folder.is_symlink() or any(p.is_symlink() or not p.is_file() for p in files):
        raise ValueError("Expected local patch files")
    if not files or any(folder.glob("*.patch.tmp")):
        raise ValueError("Missing or renamed patches, use a clean checkout")
    arm = router.parent.name != "src"
    patches = selected(router, name, arm)
    if not patches:
        print(f"{name}: inactive on this platform (series.mk)")
        return False
    if not source.is_dir() or source.is_symlink():
        raise ValueError(f"Expected a real source directory at {source}")
    if name == "ebtables" or (not arm and name in ("openssl", "openssl-1.1")):
        option = "IPV6" if name == "ebtables" else "KEYGEN"
        enabled = selected(router, name, arm, option)
        if len(patches) != len(enabled) + 1 or not set(enabled) < set(patches):
            raise ValueError(f"Check the {option} rule in series.mk")
        test(source, " " + option + "=n", patches)
        test(source, " " + option + "=y", enabled)
    else:
        test(source, "", patches)
    return True


# Return package names alphabetically, including directories with leftover .patch.tmp files.
def all_packages(router):
    names = []
    for folder in (router / "patches").iterdir():
        if folder.is_dir() and (any(folder.glob("*.patch")) or any(folder.glob("*.patch.tmp"))):
            names.append(folder.name)
    return sorted(names)


# Parse package names or list changed packages for Actions. Return a shell status.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--changed", type=Path, help="list packages from git diff --name-only -z")
    parser.add_argument("--all", action="store_true", help="check all package series on this platform")
    parser.add_argument("packages", nargs="*", help="package names or 'all'")
    args = parser.parse_args()
    routers = [ROOT / "release" / tree / "router" for tree in ("src", "src-rt-6.x.4708")]
    routers = [r for r in routers if (r / "Makefile").is_file()]
    if len(routers) != 1:
        parser.error("Expected one ARM or MIPS router Makefile")
    if "all" in args.packages:
        if args.all or args.packages != ["all"]:
            parser.error("Use all by itself")
        args.all = True
        args.packages = []
    if args.all:
        if args.changed or args.packages:
            parser.error("Use --all by itself")
        try:
            args.packages = all_packages(routers[0])
        except OSError as exc:
            parser.error(str(exc))
        if not args.packages:
            parser.error("No patch series found")
    if args.changed:
        for name in changed(routers[0], args.changed):
            print(name)
        return 0
    if not args.packages:
        parser.error("Specify at least one package")
    passed = inactive = 0
    failed = []
    for name in args.packages:
        try:
            if series(routers[0], name):
                passed += 1
            else:
                inactive += 1
        except (ValueError, OSError, subprocess.CalledProcessError) as exc:
            print(f"{name}: {exc}", file=sys.stderr)
            failed.append(name)
    if args.all:
        print(f"Packages: {passed} OK, {inactive} inactive, {len(failed)} failed")
        if failed:
            print("Failed packages:", " ".join(failed))
    return int(bool(failed))


if __name__ == "__main__":
    sys.exit(main())
