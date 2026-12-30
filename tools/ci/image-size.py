#!/usr/bin/env python3
"""Measure final firmware files and compare equivalent builds in bytes."""

import argparse
import json
from pathlib import Path
import sys

SUFFIXES = {".trx", ".bin", ".chk", ".img"}


def unique(pairs):
    """Reject duplicate keys in user-supplied JSON objects."""
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate entry {key!r}")
        result[key] = value
    return result


def read_sizes(path):
    """Read an unambiguous mapping of image names to positive byte counts."""
    data = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique)
    if not isinstance(data, dict) or not data:
        raise ValueError(f"expected a nonempty JSON object in {path}")
    for key, value in data.items():
        if not key or type(value) is not int or value <= 0:
            raise ValueError(f"invalid byte count or name for {key!r} in {path}")
    return data


def measure(path, tag):
    """Read final file lengths. Replace an explicit build tag in batch names only."""
    if path.is_file():
        if tag or path.is_symlink() or path.suffix.lower() not in SUFFIXES:
            raise ValueError("use a regular .trx, .bin, .chk or .img file without --tag")
        images = [path]
    elif path.is_dir():
        images = sorted(p for p in path.iterdir() if p.name.startswith("freshtomato-")
                        and p.suffix.lower() in SUFFIXES and p.is_file() and not p.is_symlink())
    else:
        raise ValueError(f"cannot read {path}")
    sizes = {}
    for image in images:
        key = image.name
        if tag:
            marker = "-" + tag + "-"
            if key.count(marker) != 1:
                raise ValueError(f"expected exactly one {marker!r} in {key!r}")
            key = key.replace(marker, "-@-")
        if key in sizes:
            raise ValueError(f"ambiguous image {key!r}")
        sizes[key] = image.stat().st_size
        if not sizes[key]:
            raise ValueError(f"empty image {key!r}")
    if not sizes:
        raise ValueError(f"no firmware images in {path}")
    return sizes


def baseline(path, current, tag):
    """Load a snapshot or measure a baseline directory or explicitly paired image."""
    if not path:
        return {}
    if path.suffix.lower() == ".json" and path.is_file():
        return read_sizes(path)
    old = measure(path, tag)
    if path.is_file():
        if len(current) != 1 or Path(next(iter(current))).suffix.lower() != path.suffix.lower():
            raise ValueError("pair one image of the same format or use a directory")
        print(f"Explicit baseline {path.name!r}")
        return {next(iter(current)): next(iter(old.values()))}
    return old


def main():
    """Compare measured images and optionally preserve a new snapshot."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="final image or directory of freshtomato-* files")
    parser.add_argument("--baseline", type=Path, help="previous image, directory or JSON snapshot")
    parser.add_argument("--tag", help="exact current build tag between hyphens in directory mode")
    parser.add_argument("--base-tag", help="corresponding tag for a baseline directory")
    parser.add_argument("--save", type=Path, help="create a new JSON size snapshot")
    args = parser.parse_args()
    if args.base_tag and not (args.baseline and args.baseline.is_dir() and args.tag):
        parser.error("--base-tag requires a baseline directory and --tag")
    if args.save and args.save.suffix.lower() != ".json":
        parser.error("--save expects a .json filename")
    try:
        current = measure(args.image, args.tag)
        old = baseline(args.baseline, current, args.base_tag)
        status = report(current, old)
        if args.save:
            with args.save.open("x", encoding="utf-8") as output:
                json.dump(current, output, indent=2, sort_keys=True)
                output.write("\n")
        return status
    except (OSError, ValueError) as error:
        parser.error(str(error))


def report(current, old):
    """Show comparable rows and identify additions and removals explicitly."""
    print(f"{'Previous':>12} {'Current':>12} {'Delta':>12}  Image (bytes)")
    for name in sorted(current.keys() | old.keys()):
        before, now = old.get(name), current.get(name)
        delta = "-" if not old else "NEW" if not before else "MISSING" if not now else f"{now - before:+d}"
        print(f"{before or '-':>12} {now or '-':>12} {delta:>12}  {name!r}")
    return int(bool(old) and not current.keys() & old.keys())


if __name__ == "__main__":
    sys.exit(main())
