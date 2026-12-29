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
def inventory(root, revision="HEAD", extended=False):
    root = root.resolve()
    if Path(git(root, "rev-parse", "--show-toplevel").decode().strip()).resolve() != root:
        raise ValueError(f"Expected a repository root: {root}")
    commit = git(root, "rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    paths = ["tools", ".github/workflows"]
    for router in ROUTERS.values():
        paths.extend([router + "/patches", router + "/PLATFORM-SYMBOLS.md"])
        if extended:
            modules = ("rc httpd shared www others rom mdu cstats rstats mssl nvram nvram_arm "
                       "taskset wanuptime openvpn_plugin_auth_nvram Makefile config/config.in config_base")
            paths.extend(router + "/" + name for name in modules.split())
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


# Group net PR changes by the state of the peer. None represents an absent path.
def review(base, head, peer):
    groups = {}
    for path in sorted(base.keys() | head.keys()):
        old, new, other = base.get(path), head.get(path), peer.get(path)
        if old == new:
            continue
        if new == other:
            label = "Already aligned"
        elif other is None:
            label = "New here, absent there" if old is None else "No peer file"
        elif old is None:
            label = "Added here, different file there"
        elif old == other:
            label = "Check matching deletion" if new is None else "Check matching change"
        else:
            label = "Already different, review deletion" if new is None else "Already different, review manually"
        groups.setdefault(label, []).append(path)
    return groups


# Report only changed paths. Never infer that a port is required.
def report_review(root, other, revision):
    platform, base_id, base = inventory(root, revision, True)
    current, head_id, head = inventory(root, "HEAD", True)
    target, peer_id, peer = inventory(other, "HEAD", True)
    if current != platform:
        raise ValueError("The base and head must belong to the same platform")
    print(f"{current} {base_id[:12]}..{head_id[:12]} vs {target} {peer_id[:12]}")
    groups = review(base, head, peer)
    if not groups:
        print("No changes in the comparison scope.")
    for label, paths in groups.items():
        print(f"{label} ({len(paths)})")
        if label == "Already aligned":
            continue
        for path in paths[:20]:
            print("  " + ascii(path)[:240])
        if len(paths) > 20:
            print(f"  ... {len(paths) - 20} more")
    return 0


# Print counts and differences. Return 1 only when strict mode finds drift.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("other", type=Path, help="root of the peer checkout")
    parser.add_argument("--strict", action="store_true", help="exit 1 if any shared files differ")
    parser.add_argument("--pr-base", help="compare changes since this commit to the peer HEAD")
    args = parser.parse_args()
    if args.pr_base is not None:
        if args.strict:
            parser.error("--pr-base is advisory and cannot be combined with --strict")
        return report_review(ROOT, args.other, args.pr_base)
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
