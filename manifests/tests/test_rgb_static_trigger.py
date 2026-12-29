"""Offline exact-source checks for the selected public LineageOS RGB implementation."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BASE = '17defbdde35213d2fe2cb64815b128b0b690b10f'
HERE = Path(__file__).resolve().parent
APPLY = HERE.parent / 'apply-rgb-static-trigger.py'
FILE = 'light/devices/RgbLedDevice.cpp'
DONOR = os.environ.get('TALKMAN_TEST_LINEAGE_INTERFACES_GIT')
BEFORE = '808bf6b6579c29bd619be465474f81dc5a6f940812a9330956ccccecefef3e0e'
AFTER = '98ce5b3885abcebb17db48ecb55e48f4656119b0ee4d54d7668efd0a3a112d8e'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@unittest.skipUnless(DONOR, 'set TALKMAN_TEST_LINEAGE_INTERFACES_GIT to the local public Lineage interfaces checkout')
class RgbStaticTrigger(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name) / 'lineage interfaces'
        subprocess.run(['git', 'clone', '-q', '--shared', '--no-checkout', DONOR, self.repo], check=True)
        self.git('sparse-checkout', 'set', 'light')
        self.git('checkout', '-q', '--detach', BASE)
        self.source = self.repo / FILE

    def git(self, *args):
        return subprocess.check_output(['git', '-C', self.repo, *args], text=True)

    def apply(self, target=None):
        return subprocess.run([sys.executable, APPLY, target or self.repo],
                              capture_output=True, text=True, timeout=10)

    def test_exact_change_and_repeat(self):
        self.assertEqual(digest(self.source), BEFORE)
        result = self.apply()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('rgb-static-trigger: applied', result.stdout)
        self.assertEqual(digest(self.source), AFTER)
        self.assertEqual(self.git('diff', '--name-only').strip(), FILE)
        result = self.apply()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('already applied', result.stdout)
        self.assertEqual(digest(self.source), AFTER)

    def test_refuse_changed_or_staged_source(self):
        original = self.source.read_bytes()
        modified = b'/* owner change */\n' + original
        self.source.write_bytes(modified)
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(self.source.read_bytes(), modified)
        self.git('add', FILE)
        self.source.write_bytes(original)
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(self.source.read_bytes(), original)

    def test_refuse_non_project_and_symlink_source(self):
        original = self.source.read_bytes()
        self.assertNotEqual(self.apply(self.repo / 'light').returncode, 0)
        self.assertEqual(self.source.read_bytes(), original)
        real = self.source.with_name('owner-copy.cpp')
        self.source.rename(real)
        self.source.symlink_to(real.name)
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertTrue(self.source.is_symlink())
        self.assertEqual(real.read_bytes(), original)


if __name__ == '__main__':
    unittest.main()
