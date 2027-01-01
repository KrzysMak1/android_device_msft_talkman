#!/usr/bin/env python3
"""Apply the reviewed QTI headroom result patch to pinned R1 power."""
import argparse
import hashlib
import os
from pathlib import Path
import runpy
import stat
import subprocess
import sys

BASE = "a6984e1ec7774cbd1956346b1f74d8b578138729"
FILES = (
    "Power.cpp",
)
BEFORE_BLOBS = ("be9a1f61083a24470dfda91c9754b447b342acc8",)
AFTER_BLOBS = ("c38b0dbedda10bd76d0fa00bb2925e96f7378408",)
BEFORE = ("25d453826a81adf8dfb09de3d8c2f4d6947efe8d84410a13f733ffa3ffdb57c9",)
AFTER = ("8c50086c3dc07c810355d243c7d5f5511f79e49d355dc0ffeb274c8cead6df49",)
HERE = Path(__file__).resolve().parent
PATCH = HERE / "patches/android-r1-power-headroom-result.patch"
PATCH_HASH = "99cfbe32d2e3fe204b63f118c75e107dc68a1e532a2aaa415ac609a844689ea3"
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
            "missing or symlinked vendor/qcom/opensource/power project")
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
        print("power-headroom-result: already applied")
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
    print("power-headroom-result: applied")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qti_power", type=Path)
    try:
        apply(parser.parse_args().qti_power)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit("power-headroom-result: " + str(err))
