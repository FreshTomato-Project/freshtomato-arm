#!/usr/bin/env python3
"""Parse FreshTomato shell scripts before and after the firmware install filters."""

import itertools
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


# Parse one script without executing it. Return True on success.
def parse(path, label, host=False):
    command = ["bash", "--noprofile", "--norc"] if host else ["busybox", "ash"]
    data = path.read_bytes()
    if not data or b"\r\n" in data:
        print(f"{label}: empty script or CRLF line endings", file=sys.stderr)
        return False
    result = subprocess.run(command + ["-n"], input=data, stderr=subprocess.PIPE,
                            env={"PATH": os.environ["PATH"], "LC_ALL": "C"})
    if result.returncode:
        print(f"{label}: {result.stderr.decode(errors='replace').strip()}", file=sys.stderr)
    return result.returncode == 0


# Install one profile in a private directory and return the number of scripts checked.
def installed(work, flags, failures):
    dest = work / "image"
    label = " ".join(flags)
    subprocess.run(["make", "-s", "install", "GIT_HASH=0000000", "INSTALLDIR=" + str(dest),
                    *("TCONFIG_" + key + "=y" for key in flags)], cwd=work / "others",
                   env={"PATH": os.environ["PATH"], "LC_ALL": "C"}, check=True)
    scripts = sorted(p for p in (dest / "usr/sbin").iterdir() if p.is_file())
    if not scripts:
        raise ValueError(f"{label}: empty installation")
    for path in scripts:
        if not parse(path, f"{label}: {path.name}"):
            failures.append(path.name)
    shutil.rmtree(dest)
    return len(scripts)


# Check the host helper, router scripts and filtered variants for this source tree.
def main():
    routers = [ROOT / "release" / tree / "router" for tree in ("src", "src-rt-6.x.4708")]
    router, = [r for r in routers if (r / "others/Makefile").is_file()]
    others = router / "others"
    failures = []
    host = others / "rootprep.sh"
    if not parse(host, "others/rootprep.sh", host=True):
        failures.append(host.name)
    scripts = [router / "rom/rom/etc/profile"]
    for path in sorted(others.iterdir()):
        if path.is_file() and path != host and (path.suffix == ".sh" or path.read_bytes().startswith(b"#!")):
            scripts.append(path)
    for path in scripts:
        if not parse(path, str(path.relative_to(router))):
            failures.append(path.name)

    # Exercise the real sed rules without loading firmware toolchain settings.
    targets = ["BCMARM"] if router.parent.name != "src" else ["", "MIPSR2"]
    profiles = checks = 0
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        shutil.copytree(others, work / "others", symlinks=True)
        (work / "common.mak").touch()
        for target in targets:
            for options in itertools.product((False, True), repeat=4):
                flags = ["DNSCRYPT", "ADBLOCK", "HTTPS", "OPENVPN", "BONDING"]
                if target:
                    flags.append(target)
                flags.extend(key for key, on in zip(("USB", "STUBBY", "BBT", "IPV6"), options) if on)
                checks += installed(work, flags, failures)
                profiles += 1
    print(f"1 host script, {len(scripts)} router sources, {profiles} profiles, "
          f"{checks} installed scripts, {len(failures)} failures")
    return int(bool(failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Shell check failed: {error}")
