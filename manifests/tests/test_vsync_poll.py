"""Offline tests using a local (unmodified or dirty) public display git mirror."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BASE = '547dcd0bbe974a3f7540f134de592e6687674bec'
ROOT = Path(__file__).resolve().parents[2]
APPLY = ROOT / 'manifests/apply-vsync-poll.py'
SOURCE = Path('libhwcomposer/hwc_vsync.cpp')
HEADER = Path('libhwcomposer/vsync_poll_fds.h')
DONOR = os.environ.get('TALKMAN_TEST_DISPLAY_GIT')


@unittest.skipUnless(DONOR, 'set TALKMAN_TEST_DISPLAY_GIT to the local public display repo')
class DisplayTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / 'display'
        subprocess.run(['git', 'clone', '-q', '--shared', '--no-checkout', DONOR, self.root], check=True)
        subprocess.run(['git', '-C', self.root, 'checkout', '-q', '--detach', BASE], check=True)

    def run_patch(self):
        return subprocess.run([sys.executable, APPLY, self.root], capture_output=True, text=True, timeout=10)

    def test_apply_and_rerun_against_real_source(self):
        # Prior upstream patches can grow the history without changing these files.
        subprocess.run(['git', '-C', self.root, '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid',
                        'commit', '-q', '--allow-empty', '-m', 'simulate an unrelated upstream change'], check=True)
        first = self.run_patch()
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertIn('vsync-poll: applied', first.stdout)
        expected = [(self.root / p).read_bytes() for p in (SOURCE, HEADER)]
        second = self.run_patch()
        self.assertEqual(second.returncode, 0, second.stderr)
        self.assertIn('already applied', second.stdout)
        self.assertEqual(expected, [(self.root / p).read_bytes() for p in (SOURCE, HEADER)])
        out = self.root.parent / 'test-poll-fds'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-D_FORTIFY_SOURCE=3',
                        '-Wall', '-Wextra', '-Werror', '-I' + str(self.root / HEADER.parent),
                        ROOT / 'tools/tests/vsync-poll-fds.cpp', '-o', out], check=True)
        subprocess.run([out], check=True, timeout=5)

    def test_refuse_local_edits_and_occupied_header(self):
        src = self.root / SOURCE
        orig = src.read_bytes()
        src.write_bytes(orig + b'// local change\n')
        self.assertNotEqual(self.run_patch().returncode, 0)
        self.assertFalse((self.root / HEADER).exists())
        self.assertEqual(src.read_bytes(), orig + b'// local change\n')
        src.write_bytes(orig)
        (self.root / HEADER).write_text('local header\n')
        self.assertNotEqual(self.run_patch().returncode, 0)
        self.assertEqual(src.read_bytes(), orig)
        self.assertEqual((self.root / HEADER).read_text(), 'local header\n')

    def test_refuse_header_symlink_without_writing_target(self):
        outside = self.root.parent / 'untouched'
        outside.write_text('leave me alone')
        (self.root / HEADER).symlink_to(outside)
        self.assertNotEqual(self.run_patch().returncode, 0)
        self.assertEqual(outside.read_text(), 'leave me alone')
        self.assertTrue((self.root / HEADER).is_symlink())

    def test_refuse_wrong_project_even_with_identical_source(self):
        other = self.root.parent / 'different'
        src = (self.root / SOURCE).read_bytes()
        (other / SOURCE.parent).mkdir(parents=True)
        (other / SOURCE).write_bytes(src)
        subprocess.run(['git', 'init', '-q', other], check=True)
        self.root = other
        self.assertNotEqual(self.run_patch().returncode, 0)
        self.assertFalse((self.root / HEADER).exists())


if __name__ == '__main__':
    unittest.main()
