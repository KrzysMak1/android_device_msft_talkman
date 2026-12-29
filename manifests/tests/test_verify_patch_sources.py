#!/usr/bin/env python3
"""Read-only mocked fixtures for verify-patch-sources.py; no repo or filesystem mutations."""
import importlib.util
import stat
import subprocess
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path, PurePosixPath
from types import SimpleNamespace
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("verify_patch_sources",
    Path(__file__).resolve().parents[1] / "verify-patch-sources.py")
guard = importlib.util.module_from_spec(spec)
spec.loader.exec_module(guard)

PIN = "a" * 40
PROJECT = "patch-project"
ROOT = "/neutral/" + PROJECT
SCRIPT = "lineageos-24/apply-patches.sh"
PATCH_ROOT = "lineageos-24/patches"
PATCH = PATCH_ROOT + "/project/0001.patch"


class FakePath(PurePosixPath):
    nodes = {}

    def exists(self):
        return str(self) in self.nodes

    def is_dir(self):
        return stat.S_ISDIR(self.nodes.get(str(self), (0, b""))[0])

    def is_file(self):
        return stat.S_ISREG(self.nodes.get(str(self), (0, b""))[0])

    def is_symlink(self):
        return stat.S_ISLNK(self.nodes.get(str(self), (0, b""))[0])

    def resolve(self):
        return self

    def lstat(self):
        if not self.exists():
            raise FileNotFoundError(str(self))
        return SimpleNamespace(st_mode=self.nodes[str(self)][0])

    def read_bytes(self):
        return self.nodes[str(self)][1]


def fixture():
    FakePath.nodes = {
        "/neutral": (stat.S_IFDIR, b""),
        ROOT: (stat.S_IFDIR, b""),
        ROOT + "/.git": (stat.S_IFREG, b"gitdir: elsewhere"),
        ROOT + "/lineageos-24": (stat.S_IFDIR, b""),
        ROOT + "/" + PATCH_ROOT: (stat.S_IFDIR, b""),
        ROOT + "/" + PATCH_ROOT + "/project": (stat.S_IFDIR, b""),
        ROOT + "/" + SCRIPT: (stat.S_IFREG | 0o755, b"#!/bin/sh\n"),
        ROOT + "/" + PATCH: (stat.S_IFREG | 0o644, b"neutral patch\n"),
    }
    script_data = FakePath.nodes[ROOT + "/" + SCRIPT][1]
    patch_data = FakePath.nodes[ROOT + "/" + PATCH][1]
    tree = (f"100755 blob {guard.blob_id(script_data)}\t{SCRIPT}\0"
            f"100644 blob {guard.blob_id(patch_data)}\t{PATCH}\0").encode()
    responses = {
        ("rev-parse", "--show-toplevel"): ROOT.encode() + b"\n",
        ("rev-parse", "--verify", "HEAD^{commit}"): PIN.encode() + b"\n",
        ("status", "--porcelain=v1", "-z", "--untracked-files=all",
         "--ignored=matching", "--ignore-submodules=none"): b"",
        ("ls-files", "-v", "-z"): f"H {SCRIPT}\0H {PATCH}\0".encode(),
        ("ls-files", "-f", "-z"): f"H {SCRIPT}\0H {PATCH}\0".encode(),
        ("ls-tree", "-r", "-z", PIN): tree,
    }
    walked = [
        (ROOT + "/" + PATCH_ROOT, ["project"], []),
        (ROOT + "/" + PATCH_ROOT + "/project", [], ["0001.patch"]),
    ]
    return responses, walked


class VerificationTests(unittest.TestCase):
    def run_fixture(self, response_changes=None, node_changes=None, walk_change=None,
                    expected_error=None):
        responses, walked = fixture()
        if response_changes:
            responses.update(response_changes)
        if node_changes:
            for name, value in node_changes.items():
                if value is None:
                    FakePath.nodes.pop(ROOT + "/" + name)
                else:
                    FakePath.nodes[ROOT + "/" + name] = value
        if walk_change:
            walk_change(walked)

        def fake_git(checkout, *args):
            self.assertEqual(str(checkout), ROOT)
            result = responses[args]
            if isinstance(result, Exception):
                raise result
            return result

        with patch.dict(guard.os.environ, {}, clear=True), \
                patch.object(guard, "Path", FakePath), patch.object(guard, "git", fake_git), \
                patch.object(guard.os, "walk", return_value=iter(walked)), redirect_stdout(StringIO()):
            if expected_error:
                with self.assertRaisesRegex((ValueError, FileNotFoundError), expected_error):
                    guard.verify_project(FakePath("/neutral"), PROJECT, PIN, PATCH_ROOT, SCRIPT)
            else:
                guard.verify_project(FakePath("/neutral"), PROJECT, PIN, PATCH_ROOT, SCRIPT)

    def test_exact_repo_pointer(self):
        self.run_fixture()

    def test_repo_git_symlink(self):
        self.run_fixture(node_changes={".git": (stat.S_IFLNK, b"")})

    def test_real_git_directory(self):
        self.run_fixture(node_changes={".git": (stat.S_IFDIR, b"")},
                         expected_error="real .git directory")

    def test_wrong_head(self):
        self.run_fixture(response_changes={("rev-parse", "--verify", "HEAD^{commit}"): b"b"*40},
                         expected_error="expected")

    def test_wrong_root(self):
        self.run_fixture(response_changes={("rev-parse", "--show-toplevel"): b"/other\n"},
                         expected_error="wrong Git worktree root")

    def test_dirty_untracked_ignored(self):
        key = ("status", "--porcelain=v1", "-z", "--untracked-files=all",
               "--ignored=matching", "--ignore-submodules=none")
        for value in (b" M file\0", b"?? 0002.patch\0", b"!! 0002.patch\0"):
            with self.subTest(value=value):
                self.run_fixture(response_changes={key: value}, expected_error="dirty/untracked/ignored")

    def test_sparse_assume_unchanged(self):
        for flag in (b"S", b"h"):
            with self.subTest(flag=flag):
                self.run_fixture(response_changes={("ls-files", "-v", "-z"): flag + b" file\0"},
                                 expected_error="nonordinary index")

    def test_fsmonitor_cached_entry(self):
        self.run_fixture(response_changes={("ls-files", "-f", "-z"): b"h file\0"},
                         expected_error="nonordinary index")

    def test_missing_patch_path(self):
        self.run_fixture(walk_change=lambda w: w[1][2].clear(),
                         expected_error="patch paths differ")

    def test_extra_patch_path_even_if_status_clean(self):
        name = PATCH_ROOT + "/project/extra.patch"
        self.run_fixture(node_changes={name: (stat.S_IFREG | 0o644, b"extra")},
                         walk_change=lambda w: w[1][2].append("extra.patch"),
                         expected_error="patch paths differ")

    def test_symlink_patch(self):
        self.run_fixture(node_changes={PATCH: (stat.S_IFLNK, b"")},
                         expected_error="symlink in patch root")

    def test_symlink_parent(self):
        self.run_fixture(node_changes={PATCH_ROOT + "/project": (stat.S_IFLNK, b"")},
                         expected_error="symlink in patch root")

    def test_nonregular_patch(self):
        self.run_fixture(node_changes={PATCH: (stat.S_IFIFO, b"")},
                         expected_error="nonregular entry")

    def test_data_mode_mismatch(self):
        self.run_fixture(node_changes={PATCH: (stat.S_IFREG | 0o755, b"neutral patch\n")},
                         expected_error="executable mode mismatch")

    def test_script_bytes_changed(self):
        self.run_fixture(node_changes={SCRIPT: (stat.S_IFREG | 0o755, b"changed")},
                         expected_error="bytes differ")

    def test_patch_bytes_changed(self):
        self.run_fixture(node_changes={PATCH: (stat.S_IFREG | 0o644, b"changed")},
                         expected_error="bytes differ")

    def test_missing_script(self):
        self.run_fixture(node_changes={SCRIPT: None}, expected_error="apply-patches")

    def test_script_missing_execute_bit(self):
        self.run_fixture(node_changes={SCRIPT: (stat.S_IFREG | 0o644, b"#!/bin/sh\n")},
                         expected_error="executable mode mismatch")

    def test_git_failure_propagates(self):
        responses, walked = fixture()
        err = subprocess.CalledProcessError(1, ["git"])
        with self.assertRaises(subprocess.CalledProcessError):
            self.run_fixture(response_changes={("rev-parse", "--verify", "HEAD^{commit}"): err})

    def test_legacy_root_tree(self):
        expected = guard.parse_tree(
            b"100644 blob 0123456789012345678901234567890123456789\tproject/0001.patch\0",
            "", None)
        self.assertEqual(set(expected), {"project/0001.patch"})

    def test_actual_project_pins_and_legacy_walk(self):
        self.assertEqual(guard.PROJECTS, (
            ("talkman-manifests", "87a37bb61c090b6799ef941101e854fb4d9394dc",
             "lineageos-24/patches", "lineageos-24/apply-patches.sh"),
            ("legacy_support_patches", "3b03e5d3573603858eaa7295e29eda0c17409e54",
             "", None),
        ))
        fixture()
        with patch.object(guard, "Path", FakePath), \
                patch.object(guard.os, "walk", return_value=iter([
                    (ROOT, ["lineageos-24"], [".git"]),
                    (ROOT + "/lineageos-24", ["patches"], ["apply-patches.sh"]),
                    (ROOT + "/" + PATCH_ROOT, ["project"], []),
                    (ROOT + "/" + PATCH_ROOT + "/project", [], ["0001.patch"]),
                ])):
            self.assertEqual(guard.patch_paths(FakePath(ROOT), ""), {PATCH})
        with patch.dict(guard.os.environ, {}, clear=True), \
                patch.object(guard, "Path", FakePath), patch.object(guard, "verify_project") as verify:
            guard.main(["verify-patch-sources.py", "/neutral"])
            self.assertEqual([call.args for call in verify.call_args_list],
                             [(FakePath("/neutral"), *entry) for entry in guard.PROJECTS])

    def test_git_wrapper_disables_replace_objects(self):
        with patch.dict(guard.os.environ, {}, clear=True), \
                patch.object(guard.subprocess, "check_output", return_value=b"actual") as run:
            self.assertEqual(guard.git(FakePath(ROOT), "ls-tree", PIN), b"actual")
            self.assertEqual(run.call_args.args[0],
                ["git", "--no-replace-objects", "--no-optional-locks", "-c",
                 "core.fsmonitor=false", "-c", "core.untrackedCache=false", "-c",
                 "core.ignoreStat=false", "-c", "core.fileMode=true", "-C",
                 ROOT, "ls-tree", PIN])

    def test_redirecting_environment_rejected_even_empty(self):
        for name in sorted(guard.REDIRECT_GIT_ENV | {"GIT_CONFIG_KEY_0", "GIT_CONFIG_VALUE_0"}):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, name):
                    guard.check_git_environment({name: ""})

    def test_environment_only_mode_and_direct_verification_fail_early(self):
        with patch.dict(guard.os.environ, {}, clear=True), \
                patch.object(guard, "verify_project") as verify:
            guard.main(["verify-patch-sources.py", "--check-environment"])
            verify.assert_not_called()
        with patch.dict(guard.os.environ, {"GIT_DIR": "redirect"}, clear=True), \
                patch.object(guard, "git") as run:
            with self.assertRaisesRegex(ValueError, "GIT_DIR"):
                guard.main(["verify-patch-sources.py", "--check-environment"])
            with self.assertRaisesRegex(ValueError, "GIT_DIR"):
                guard.verify_project(FakePath("/neutral"), PROJECT, PIN, PATCH_ROOT, SCRIPT)
            run.assert_not_called()

    def test_reject_tree_symlink(self):
        with self.assertRaisesRegex(ValueError, "unsupported patch-input object"):
            guard.parse_tree(b"120000 blob abc\tproject/0001.patch\0", "", None)


if __name__ == "__main__":
    unittest.main()
