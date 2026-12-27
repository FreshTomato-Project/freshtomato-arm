#!/usr/bin/env python3
"""Compare committed FreshTomato ARM and MIPS files without reading build output."""

import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ROUTERS = {"ARM": "release/src-rt-6.x.4708/router", "MIPS": "release/src/router"}


# Return the raw output of a read-only Git command in a checkout.
def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args])


# Return the platform, commit and normalized path-to-(mode, object ID) mapping.
def inventory(root):
    root = root.resolve()
    if Path(git(root, "rev-parse", "--show-toplevel").decode().strip()).resolve() != root:
        raise ValueError(f"Expected a repository root: {root}")
    commit = git(root, "rev-parse", "--verify", "HEAD").decode().strip()
    paths = ["tools", ".github/workflows"]
    for router in ROUTERS.values():
        paths.extend([router + "/patches", router + "/PLATFORM-SYMBOLS.md"])
    files = {}
    platforms = set()
    for entry in git(root, "ls-tree", "-r", "-z", commit, "--", *paths).split(b"\0"):
        if not entry:
            continue
        meta, raw = entry.split(b"\t", 1)
        mode, _, oid = meta.split()
        name = raw.decode(errors="surrogateescape")
        if name.startswith("tools/brcm/") or name == "tools/README.TXT":
            continue
        for platform, router in ROUTERS.items():
            if name.startswith(router + "/"):
                platforms.add(platform)
                name = "router" + name[len(router):]
                break
        files[name] = (mode, oid)
    if len(platforms) != 1 or not any(name.endswith(".patch") for name in files):
        raise ValueError(f"Expected one FreshTomato router patch tree in {root}")
    return platforms.pop(), commit, files


# Print counts and differences. Return 1 only when strict mode finds drift.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("other", type=Path, help="root of the opposite platform checkout")
    parser.add_argument("--strict", action="store_true", help="exit 1 if any shared files differ")
    args = parser.parse_args()
    trees = {}
    for root in (ROOT, args.other):
        platform, commit, files = inventory(root)
        if platform in trees:
            parser.error("Expected one ARM and one MIPS checkout")
        trees[platform] = files
        print(f"{platform}: {commit}")
    arm, mips = trees["ARM"], trees["MIPS"]
    common = arm.keys() & mips.keys()
    changed = {path for path in common if arm[path] != mips[path]}
    groups = [("Different", changed), ("ARM only", arm.keys() - mips.keys()),
              ("MIPS only", mips.keys() - arm.keys())]
    print(f"Identical: {len(common) - len(changed)}")
    for title, names in groups:
        print(f"{title}: {len(names)}")
        for path in sorted(names):
            print("  " + path)
    return int(args.strict and any(names for _, names in groups))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Comparison failed: {error}")
