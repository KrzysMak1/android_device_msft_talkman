#!/usr/bin/env python3
"""Teach the exact selected legacy vibrator adapter to list its (zero) effects."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

PIN = "17defbdde35213d2fe2cb64815b128b0b690b10f"
FILE = Path("vibrator/aidl-legacy/Vibrator.cpp")
BEFORE = "c7c849af9e36baca99280865bb85a3aaea3dea6b"
AFTER = "7cd0481a28bc16bc9f2c11a677ab5cea9509a050"
PATCH = Path(__file__).resolve().parent / "patches/vibrator-legacy-empty-effect-list.patch"
SHA256 = "e729a2d36e3ef48f7ca36dfc5dfb377de1a10f076ce5cd45df6413f58dda0d6c"


def apply(root, latest):
    if not root.is_dir() or root.is_symlink():
        raise ValueError("lineage interfaces checkout missing or symlinked")
    root = root.resolve()

    def git(*args):
        return subprocess.check_output(["git", "-C", root, *args], text=True).strip()

    if Path(git("rev-parse", "--show-toplevel")).resolve() != root:
        raise ValueError("not a project root")
    if git("rev-parse", "HEAD") != PIN:
        if latest:
            return "skipped unreviewed --latest revision"
        raise ValueError("lineage interfaces revision differs from pinned manifest")
    src = root / FILE
    if not src.is_file() or src.resolve() != src:
        raise ValueError("target missing, not a regular file, or symlinked")
    if hashlib.sha256(PATCH.read_bytes()).hexdigest() != SHA256:
        raise ValueError("local patch differs from reviewed bytes")
    git("diff", "--cached", "--quiet", "--", FILE)
    current = git("hash-object", "--no-filters", FILE)
    if current == AFTER:
        return "already applied"
    if current != BEFORE:
        raise ValueError("target differs from expected contents; left unchanged")
    flags = ["--whitespace=error", "--include=" + str(FILE)]
    git("apply", "--check", *flags, PATCH)
    git("apply", *flags, PATCH)
    if git("hash-object", "--no-filters", FILE) != AFTER:
        raise ValueError("unexpected contents after applying patch")
    return "applied"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("--latest", action="store_true")
    args = parser.parse_args()
    try:
        print("vibrator-effect-list:", apply(args.project, args.latest))
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit("vibrator-effect-list: " + str(err))
