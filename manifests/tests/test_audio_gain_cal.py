"""Offline tests using a local public audio HAL git mirror."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BASE = 'e54c7e978741afce8251acfd738696f48b3f9d68'
APPLY = Path(__file__).resolve().parents[1] / 'apply-audio-gain-cal.py'
SOURCE = Path('hal/msm8974/platform.c')
DONOR = os.environ.get('TALKMAN_TEST_AUDIO_GIT')


@unittest.skipUnless(DONOR, 'set TALKMAN_TEST_AUDIO_GIT to the local public audio HAL repo')
class AudioTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / 'audio'
        subprocess.run(['git', 'clone', '-q', '--shared', '--no-checkout', DONOR, self.root], check=True)
        subprocess.run(['git', '-C', self.root, 'checkout', '-q', '--detach', BASE], check=True)

    def run_patch(self):
        return subprocess.run([sys.executable, APPLY, self.root], capture_output=True, text=True, timeout=10)

    def test_apply_and_rerun(self):
        first = self.run_patch()
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertIn('audio-gain-cal: applied', first.stdout)
        expected = (self.root / SOURCE).read_bytes()
        second = self.run_patch()
        self.assertIn('already applied', second.stdout)
        self.assertEqual(expected, (self.root / SOURCE).read_bytes())

    def test_refuse_local_edits(self):
        changed = (self.root / SOURCE).read_bytes() + b'// local change\n'
        (self.root / SOURCE).write_bytes(changed)
        self.assertNotEqual(self.run_patch().returncode, 0)
        self.assertEqual((self.root / SOURCE).read_bytes(), changed)


if __name__ == '__main__':
    unittest.main()
