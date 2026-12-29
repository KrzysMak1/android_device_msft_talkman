"""Offline synthetic Git fixtures for the pinned optional thermal query patch.

Provide exact public R1 source files via TALKMAN_TEST_THERMAL_BEFORE_DIR or a
local pinned repository via TALKMAN_TEST_FRAMEWORKS_BASE_GIT. No network or HAL.
"""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from test_setup_patch_status import SETUP, fixture_env

HELPER = runpy.run_path(str(SETUP.with_name("apply-optional-thermal-query.py")))
FILES = HELPER["FILES"]


class OptionalThermalQueryTest(unittest.TestCase):
    def setUp(self):
        before = os.environ.get("TALKMAN_TEST_THERMAL_BEFORE_DIR")
        donor = os.environ.get("TALKMAN_TEST_FRAMEWORKS_BASE_GIT")
        if not before and not donor:
            self.skipTest("provide exact public R1 sources or a local pinned base repository")
        self.env = fixture_env()
        if before:
            self.before = tuple((Path(before) / name).read_bytes() for name in FILES)
        else:
            self.before = tuple(subprocess.check_output(
                ["git", "--no-replace-objects", "-C", donor, "show", HELPER["BASE"] + ":" + name],
                env=self.env) for name in FILES)
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.top = Path(self.temp.name).resolve()
        self.root = self.top / "frameworks/base"
        for name, data in zip(FILES, self.before):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.git("init", "-q", "--object-format=sha1")
        self.git("add", "--", *FILES)
        self.commit("neutral public exact preimages")
        self.pin = self.git("rev-parse", "HEAD").decode("ascii").strip()
        self.apply = HELPER["apply"]

    def git(self, *args):
        return subprocess.check_output(["git", "-C", str(self.root), *args], env=self.env)

    def commit(self, msg):
        self.git("-c", "user.name=fixture", "-c", "user.email=fixture@example.invalid",
                 "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null",
                 "commit", "-qm", msg)

    def current(self):
        return tuple((self.root / name).read_bytes() for name in FILES)

    def invoke(self, **overrides):
        # The real CLI does not accept a replacement pin. Only this fixture
        # substitutes the synthetic commit with exact public preimage bytes.
        config = {"BASE": self.pin}
        config.update(overrides)
        with patch.dict(self.apply.__globals__, config):
            self.apply(self.root)

    def test_apply_and_dirty_idempotent(self):
        index = self.git("ls-files", "--stage", "-z", "--", *FILES)
        self.invoke()
        self.assertEqual(HELPER["state"](self.root), HELPER["AFTER"])
        self.assertEqual(self.git("ls-files", "--stage", "-z", "--", *FILES), index)
        after = self.current()
        self.invoke()
        self.assertEqual(self.current(), after)

    def test_committed_idempotent_and_reverted_conflict(self):
        self.invoke()
        self.git("add", "--", *FILES)
        self.commit("neutral applied exact patch")
        self.invoke()
        for name, data in zip(FILES, self.before):
            (self.root / name).write_bytes(data)
        with self.assertRaisesRegex(ValueError, "reverted source pair"):
            self.invoke()
        self.assertEqual(self.current(), self.before)

    def test_partial_pair_rejected(self):
        self.invoke()
        (self.root / FILES[1]).write_bytes(self.before[1])
        partial = self.current()
        with self.assertRaisesRegex(ValueError, "partial"):
            self.invoke()
        self.assertEqual(self.current(), partial)

    def test_unrecognized_bytes_rejected(self):
        path = self.root / FILES[0]
        path.write_bytes(self.before[0] + b"\n")
        changed = self.current()
        with self.assertRaisesRegex(ValueError, "source pair"):
            self.invoke()
        self.assertEqual(self.current(), changed)

    def test_staged_changes_rejected(self):
        path = self.root / FILES[0]
        path.write_bytes(self.before[0] + b"\n")
        self.git("add", "--", FILES[0])
        index = self.git("ls-files", "--stage", "-z", "--", *FILES)
        with self.assertRaisesRegex(ValueError, "staged source"):
            self.invoke()
        self.assertEqual(self.git("ls-files", "--stage", "-z", "--", *FILES), index)

    def test_hidden_index_rejected(self):
        for flag, undo in (("--assume-unchanged", "--no-assume-unchanged"),
                           ("--skip-worktree", "--no-skip-worktree")):
            with self.subTest(flag=flag):
                self.git("update-index", flag, FILES[0])
                try:
                    with self.assertRaisesRegex(ValueError, "nonordinary"):
                        self.invoke()
                finally:
                    self.git("update-index", undo, FILES[0])
                self.assertEqual(self.current(), self.before)

    def test_unrecognized_patch_rejected(self):
        bad = self.top / "bad.patch"
        bad.write_bytes(HELPER["PATCH"].read_bytes() + b"\n")
        with self.assertRaisesRegex(ValueError, "unrecognized patch"):
            self.invoke(PATCH=bad)
        self.assertEqual(self.current(), self.before)

    def test_source_symlink_rejected(self):
        outside = self.top / "same-bytes"
        outside.write_bytes(self.before[0])
        path = self.root / FILES[0]
        path.unlink()
        path.symlink_to(outside)
        with self.assertRaisesRegex(ValueError, "symlinked source"):
            self.invoke()
        self.assertEqual(outside.read_bytes(), self.before[0])

    def test_unrelated_pin_rejected(self):
        with self.assertRaisesRegex(ValueError, "not in the project history"):
            self.invoke(BASE="1" * 40)
        self.assertEqual(self.current(), self.before)

    def test_git_environment_rejected(self):
        with patch.dict(os.environ, {"GIT_INDEX_FILE": ""}):
            with self.assertRaisesRegex(ValueError, "GIT_INDEX_FILE"):
                self.invoke()
        self.assertEqual(self.current(), self.before)


if __name__ == "__main__":
    unittest.main()
