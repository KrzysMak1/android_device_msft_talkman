#!/usr/bin/env python3
"""Apply the reviewed optional thermal information query patch to pinned R1 base."""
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
    "services/core/jni/Android.bp",
    "services/core/jni/com_android_server_HardwarePropertiesManagerService.cpp",
)
BEFORE_BLOBS = (
    "91604bfc094ea1c0358aa9019fa77d44ea36b04f",
    "e4d7fc189a93751dcaad3996b7c26123426d27d3",
)
AFTER_BLOBS = (
    "846af2050f5a416d30c46c769868c0d0d71d3087",
    "625ef5d12e83be37a54e382cd76c96df5d4a644a",
)
BEFORE = (
    "6450efdeafbb6364e950775eaa372f2252cac3b417dd7d0f305419c205e08809",
    "3bba8ebc3fb9ffa57adb29e85ed79f64890cee5815d85a715000919a9f357c8f",
)
AFTER = (
    "aa9c659cb4c6d4cd0879758d4b2b45dd8231507912716b3b7329357e1601f32e",
    "e1035ff43e3e71001680794c589c2a64c62be37fca13a0e6114d4faec5ab3ea4",
)
HERE = Path(__file__).resolve().parent
PATCH = HERE / "patches/android-r1-optional-thermal-query.patch"
PATCH_HASH = "ee8635285509ce0858eedc6f498ced8bdfa701499831fe82f76457ab4353a9c5"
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
    # Stationary trusted checkout only; owner changes to either target file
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
    require(index in (before_index, after_index), "unrecognized index source pair")
    actual = state(root)
    if actual == AFTER:
        print("optional-thermal-query: already applied")
        return
    require(actual == BEFORE and index == before_index,
            "unrecognized, partial or reverted source pair; no files changed")
    flags = ["--whitespace=error-all"] + ["--include=" + name for name in FILES]
    # Pass the same verified immutable byte buffer to both Git invocations.
    git("apply", "--check", *flags, "-", data=patch)
    git("apply", *flags, "-", data=patch)
    require(state(root) == AFTER, "unexpected result after patch")
    require(git("ls-files", "--stage", "-z", "--", *FILES) == before_index,
            "unexpected index result after patch")
    print("optional-thermal-query: applied")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frameworks_base", type=Path)
    try:
        apply(parser.parse_args().frameworks_base)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit("optional-thermal-query: " + str(err))
