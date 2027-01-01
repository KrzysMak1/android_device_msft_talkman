#!/usr/bin/env python3
"""Apply the reviewed HIDL 2.1 direct health stats patch to pinned R1 base."""
import argparse
import hashlib
import os
from pathlib import Path
import runpy
import stat
import subprocess
import sys

BASE = "a13cf5bff16adc794aabde96c1855f2851fcbd4f"
FILES = (
    "services/core/java/com/android/server/health/HealthServiceWrapperHidl.java",
)
BEFORE_BLOBS = ("0301174a45c6f48f7b953454a02f2be17095cf9d",)
AFTER_BLOBS = ("05e19c85dabfaf4c43b202b4e4d5a248f32a8dcd",)
BEFORE = ("e45fc258a9ce48661b36a6130aa968401196859edbd5f74942ac76fefcd40dd2",)
AFTER = ("e7c6f6d5a88043c88cc2e970cc01473709f0a4424e3aa5cf2f25014bf34c9a40",)
HERE = Path(__file__).resolve().parent
PATCH = HERE / "patches/android-r1-health-hidl21-stats.patch"
PATCH_HASH = "a4219ba3671f297860bc09c5729fdec701a03a2d79cb679bc8f480df064fe0ba"
check_git_environment = runpy.run_path(str(HERE / "verify-patch-sources.py"))["check_git_environment"]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def state(root):
    hashes = []
    for name in FILES:
        path = root / name
        require(path.is_file() and not path.is_symlink() and path.resolve() == path,
                "missing or symlinked source: " + name)
        mode = path.lstat().st_mode
        require(stat.S_ISREG(mode) and not (mode & stat.S_IXUSR),
                "nonordinary source mode: " + name)
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    return tuple(hashes)


def apply(root):
    # Stationary trusted checkout only; owner changes to the target file
    # are not overwritten. Other external patcher changes may remain.
    check_git_environment()
    require(root.is_dir() and root.resolve() == root.absolute(),
            "missing or symlinked frameworks/base project")
    root = root.resolve()

    def git(*args, data=None):
        check_git_environment()
        return subprocess.check_output(
            ["git", "--no-replace-objects", "--no-optional-locks", "-c", "core.fsmonitor=false",
             "-c", "core.untrackedCache=false", "-c", "core.ignoreStat=false",
             "-c", "core.fileMode=true", "-C", str(root), *args], input=data)

    require(Path(os.fsdecode(git("rev-parse", "--show-toplevel").rstrip(b"\n"))).resolve() == root,
            "not the selected project root")
    try:
        git("merge-base", "--is-ancestor", BASE, "HEAD")
    except subprocess.CalledProcessError:
        raise ValueError("pinned R1 base is not in the project history") from None
    expected_tree = b"".join(
        f"100644 blob {blob}\t{name}\0".encode("ascii")
        for name, blob in zip(FILES, BEFORE_BLOBS))
    require(git("ls-tree", "-z", BASE, "--", *FILES) == expected_tree,
            "pinned source tree differs")
    require(PATCH.is_file() and not PATCH.is_symlink() and PATCH.resolve() == PATCH,
            "local patch missing or symlinked")
    patch = PATCH.read_bytes()
    require(hashlib.sha256(patch).hexdigest() == PATCH_HASH,
            "unrecognized patch; no files changed")
    try:
        git("diff", "--cached", "--quiet", "--", *FILES)
    except subprocess.CalledProcessError:
        raise ValueError("staged source changes; no files changed") from None
    expected_flags = {b"H " + name.encode("ascii") for name in FILES}
    for flag in ("-v", "-f"):
        require(set(git("ls-files", flag, "-z", "--", *FILES).split(b"\0")) - {b""}
                == expected_flags, "nonordinary source index entries")
    index = git("ls-files", "--stage", "-z", "--", *FILES)
    before_index = b"".join(f"100644 {blob} 0\t{name}\0".encode("ascii")
                            for name, blob in zip(FILES, BEFORE_BLOBS))
    after_index = b"".join(f"100644 {blob} 0\t{name}\0".encode("ascii")
                           for name, blob in zip(FILES, AFTER_BLOBS))
    require(index in (before_index, after_index), "unrecognized index source")
    actual = state(root)
    if actual == AFTER:
        print("health-hidl21-stats: already applied")
        return
    require(actual == BEFORE and index == before_index,
            "unrecognized or reverted source; no files changed")
    flags = ["--whitespace=error-all"] + ["--include=" + name for name in FILES]
    # Pass the same verified immutable byte buffer to both Git invocations.
    git("apply", "--check", *flags, "-", data=patch)
    git("apply", *flags, "-", data=patch)
    require(state(root) == AFTER, "unexpected result after patch")
    require(git("ls-files", "--stage", "-z", "--", *FILES) == before_index,
            "unexpected index result after patch")
    print("health-hidl21-stats: applied")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frameworks_base", type=Path)
    try:
        apply(parser.parse_args().frameworks_base)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit("health-hidl21-stats: " + str(err))
