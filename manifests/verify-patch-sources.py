#!/usr/bin/env python3
"""Read-only preflight for the two pinned external Talkman patch sources.

This is a reproducibility check for a trusted, stationary local repo checkout,
not a sandbox for running hostile Git configuration or concurrently changed files.
"""

import hashlib
import os
import stat
import subprocess
import sys
from pathlib import Path


PROJECTS = (
    ("talkman-manifests", "87a37bb61c090b6799ef941101e854fb4d9394dc",
     "lineageos-24/patches", "lineageos-24/apply-patches.sh"),
    ("legacy_support_patches", "3b03e5d3573603858eaa7295e29eda0c17409e54",
     "", None),
)


# Refuse inherited overrides which can redirect Git's repository, objects,
# index, replace refs or config away from the ordinary repo worktree.
REDIRECT_GIT_ENV = {
    "GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE",
    "GIT_OBJECT_DIRECTORY", "GIT_ALTERNATE_OBJECT_DIRECTORIES",
    "GIT_NAMESPACE", "GIT_SHALLOW_FILE", "GIT_GRAFT_FILE",
    "GIT_REPLACE_REF_BASE", "GIT_QUARANTINE_PATH",
    "GIT_CONFIG", "GIT_CONFIG_SYSTEM", "GIT_CONFIG_GLOBAL",
    "GIT_CONFIG_NOSYSTEM", "GIT_CONFIG_COUNT", "GIT_CONFIG_PARAMETERS",
    "GIT_CEILING_DIRECTORIES", "GIT_DISCOVERY_ACROSS_FILESYSTEM",
    "GIT_PREFIX", "GIT_INTERNAL_SUPER_PREFIX", "GIT_ATTR_SOURCE",
}


def check_git_environment(environ=None):
    if environ is None:
        environ = os.environ
    unexpected = sorted(name for name in environ if name in REDIRECT_GIT_ENV
                        or name.startswith(("GIT_CONFIG_KEY_", "GIT_CONFIG_VALUE_")))
    require(not unexpected,
            "redirecting Git environment is unsupported; unset: " + ", ".join(unexpected))


def git(checkout, *args):
    check_git_environment()
    return subprocess.check_output(
        ["git", "--no-replace-objects", "--no-optional-locks", "-c", "core.fsmonitor=false",
         "-c", "core.untrackedCache=false", "-c", "core.ignoreStat=false",
         "-c", "core.fileMode=true", "-C", str(checkout), *args])


def require(condition, message):
    if not condition:
        raise ValueError(message)


def parse_tree(data, patch_root, script):
    expected = {}
    prefix = patch_root + "/" if patch_root else ""
    for entry in data.split(b"\0"):
        if not entry:
            continue
        meta, name = entry.split(b"\t", 1)
        mode, kind, oid = meta.decode("ascii").split(" ")
        name = os.fsdecode(name)
        if name != script and not (name.startswith(prefix) and name.endswith(".patch")):
            continue
        require(kind == "blob" and mode in ("100644", "100755"),
                f"unsupported patch-input object {name}: {mode} {kind}")
        require(name not in expected, f"duplicate tree path: {name}")
        expected[name] = (mode, oid)
    require(any(name.endswith(".patch") for name in expected), "pinned patch tree is empty")
    if script:
        require(expected.get(script, ("", ""))[0] == "100755",
                f"missing executable patcher: {script}")
    return expected


def patch_paths(checkout, patch_root):
    root = checkout / patch_root
    require(root.is_dir() and not root.is_symlink(),
            f"missing or symlinked patch root: {root}")
    require(not any(parent.is_symlink() for parent in root.parents
                    if parent != checkout and checkout in parent.parents),
            f"symlinked patch root parent: {root}")
    result = set()

    def walk_error(err):
        raise err

    # The pinned patcher uses find (default: do not follow directory symlinks)
    # to discover *.patch. Do not ignore its potential untracked/ignored inputs.
    for directory, dirs, files in os.walk(root, followlinks=False, onerror=walk_error):
        directory = Path(directory)
        for name in dirs + files:
            path = directory / name
            if path == checkout / ".git":
                continue
            require(not path.is_symlink(), f"symlink in patch root: {path}")
            mode = path.lstat().st_mode
            require(stat.S_ISDIR(mode) or stat.S_ISREG(mode),
                    f"nonregular entry in patch root: {path}")
            if name.endswith(".patch"):
                result.add(path.relative_to(checkout).as_posix())
    return result


def blob_id(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode("ascii") + b"\0" + data).hexdigest()


def verify_project(top, project, pin, patch_root, script):
    check_git_environment()
    checkout = top / project
    require(checkout.is_dir() and not checkout.is_symlink(),
            f"{project}: missing or symlinked checkout")
    gitdir = checkout / ".git"
    require(gitdir.exists(), f"{project}: missing repo Git metadata")
    # repo/worktree uses a Git pointer or symlink. The patcher's legacy find
    # would descend a real .git directory and consider its *.patch files.
    require(gitdir.is_file() or gitdir.is_symlink(),
            f"{project}: real .git directory is unsupported; use a repo/worktree checkout")
    actual_top = Path(os.fsdecode(git(checkout, "rev-parse", "--show-toplevel").rstrip(b"\n")))
    require(actual_top.resolve() == checkout.resolve(), f"{project}: wrong Git worktree root")
    actual = git(checkout, "rev-parse", "--verify", "HEAD^{commit}").decode("ascii").strip()
    require(actual == pin, f"{project}: expected {pin}, checked out {actual}")

    # The patcher walks actual files, so ignored/untracked inputs are not safe.
    status = git(checkout, "status", "--porcelain=v1", "-z", "--untracked-files=all",
                 "--ignored=matching", "--ignore-submodules=none")
    require(not status, f"{project}: dirty/untracked/ignored checkout; inspect it first")
    for index_flag in ("-v", "-f"):
        require(not any(entry and entry[:1] != b"H" for entry in
                        git(checkout, "ls-files", index_flag, "-z").split(b"\0")),
                f"{project}: nonordinary index entries (sparse/assume-unchanged/fsmonitor or other flags)")

    expected = parse_tree(git(checkout, "ls-tree", "-r", "-z", pin), patch_root, script)
    actual_patches = patch_paths(checkout, patch_root)
    expected_patches = {name for name in expected if name.endswith(".patch")}
    require(actual_patches == expected_patches,
            f"{project}: patch paths differ; missing={sorted(expected_patches - actual_patches)}, "
            f"unexpected={sorted(actual_patches - expected_patches)}")
    for name, (mode, oid) in expected.items():
        path = checkout / name
        require(not any(parent.is_symlink() for parent in path.parents
                        if parent != checkout and checkout in parent.parents),
                f"{project}: symlinked patch-input parent: {name}")
        info = path.lstat()
        require(stat.S_ISREG(info.st_mode), f"{project}: not a regular patch input: {name}")
        require(bool(info.st_mode & stat.S_IXUSR) == (mode == "100755"),
                f"{project}: patch-input executable mode mismatch: {name}")
        require(blob_id(path.read_bytes()) == oid, f"{project}: patch-input bytes differ: {name}")
    print(f"Verified {project}: {pin} ({len(expected_patches)} exact patch inputs)", flush=True)


def main(argv):
    require(len(argv) == 2, "usage: verify-patch-sources.py ROOT | --check-environment")
    check_git_environment()
    if argv[1] == "--check-environment":
        return
    top = Path(argv[1]).resolve()
    for entry in PROJECTS:
        verify_project(top, *entry)


if __name__ == "__main__":
    try:
        main(sys.argv)
    except (ValueError, OSError, subprocess.CalledProcessError) as err:
        sys.exit(f"setup: patch-source verification failed: {err}")
