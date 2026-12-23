"""Apply a narrow pinned patch and test only the real file-copy function on neutral files."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

BASE = '2366c0f273df2d37a667e96c1c267d3459bf4568'
HERE = Path(__file__).resolve().parent
FILE = 'cmds/installd/utils.cpp'
APPLY = HERE.parent / 'apply-installd-copy-fallback.py'
DONOR = os.environ.get('TALKMAN_TEST_NATIVE_GIT')


@unittest.skipUnless(DONOR, 'set TALKMAN_TEST_NATIVE_GIT to the pinned public frameworks/native checkout')
class CopyFallback(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = Path(temp.name)
        self.repo = self.tmp / 'native'
        # A shallow partial-clone mirror already has the source tree and its
        # Git objects. A local git clone would request unrelated missing blobs.
        # Copy only the public Git directory, then check out its cached paths.
        donor_git = Path(subprocess.check_output(
            ['git', '-C', DONOR, 'rev-parse', '--absolute-git-dir'], text=True).strip())
        shutil.copytree(donor_git, self.repo / '.git')
        (self.repo / '.git/index').unlink(missing_ok=True)
        self.git('sparse-checkout', 'set', 'cmds/installd')
        self.git('read-tree', '-mu', BASE)
        self.git('checkout', '-q', '--detach', BASE)
        self.source = self.repo / FILE

    def git(self, *args):
        return subprocess.check_output(['git', '-C', self.repo, *args], text=True)

    def apply(self):
        return subprocess.run([sys.executable, APPLY, self.repo], capture_output=True, text=True, timeout=10)

    def test_patch_only_expected_file_and_idempotent(self):
        self.assertIn('applied', self.apply().stdout)
        self.assertEqual(self.git('diff', '--name-only').strip(), FILE)
        after = self.source.read_bytes()
        self.assertIn('already applied', self.apply().stdout)
        self.assertEqual(self.source.read_bytes(), after)

    def test_refuse_local_edit(self):
        self.source.write_bytes(self.source.read_bytes() + b'\n// unreviewed local change\n')
        before = self.source.read_bytes()
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(self.source.read_bytes(), before)
        self.git('add', FILE)
        original = self.git('show', 'HEAD:' + FILE).encode()
        self.source.write_bytes(original)
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(self.source.read_bytes(), original)

    @unittest.skipUnless(shutil.which('c++'), 'host C++ compiler required')
    def test_neutral_files_and_error_contract(self):
        def smoke(label):
            lines = self.source.read_text().splitlines(True)
            start = next(i for i, line in enumerate(lines) if line.startswith('bool copy_simple_file('))
            end = lines.index('}\n', start + 1)
            (self.tmp / 'checked_function.inc').write_text(''.join(lines[start:end+1]))
            exe = self.tmp / 'copy-test'
            subprocess.run(['c++', '-std=gnu++20', '-Wall', '-Wextra', '-Werror', '-I', self.tmp,
                            HERE / 'copy-file-fallback-fixture.cpp', '-o', exe], check=True, timeout=25)
            files = self.tmp / label
            files.mkdir()
            return subprocess.run([exe, files], capture_output=True, text=True, timeout=5)

        red = smoke('red')
        self.assertEqual(red.returncode, 1, red.stderr)
        self.assertEqual(red.stdout.strip(), 'ENOSYS: missing buffered copy')
        result = self.apply()
        self.assertEqual(result.returncode, 0, result.stderr)
        green = smoke('green')
        self.assertEqual(green.returncode, 0, green.stderr + green.stdout)
