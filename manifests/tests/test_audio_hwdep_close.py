"""With TALKMAN_TEST_AUDIO_GIT, validate the exact public HAL without loading any device code."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

BASE = 'e54c7e978741afce8251acfd738696f48b3f9d68'
HERE = Path(__file__).resolve().parent
APPLY = HERE.parent / 'apply-audio-hwdep-close.py'
FILE = 'hal/audio_extn/hwdep_cal.c'
DONOR = os.environ.get('TALKMAN_TEST_AUDIO_GIT')


@unittest.skipUnless(DONOR, 'set TALKMAN_TEST_AUDIO_GIT to the local public generic audio HAL checkout')
class HwdepClose(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = Path(temp.name)
        self.repo = self.tmp / 'audio'
        subprocess.run(['git', 'clone', '-q', '--shared', '--no-checkout', DONOR, self.repo], check=True)
        self.git('checkout', '-q', '--detach', BASE)
        self.source = self.repo / FILE

    def git(self, *args):
        return subprocess.check_output(['git', '-C', self.repo, *args], text=True)

    def apply(self):
        return subprocess.run([sys.executable, APPLY, self.repo], capture_output=True, text=True, timeout=10)

    def test_exact_change_and_repeat(self):
        before = self.source.read_text()
        self.assertIn('applied', self.apply().stdout)
        after = self.source.read_text()
        self.assertEqual(after, before.replace('           dlerror());\n        return;',
                                               '           dlerror());\n        close(fd);\n        return;'))
        self.assertEqual(self.git('diff', '--name-only').strip(), FILE)
        self.assertIn('already applied', self.apply().stdout)
        self.assertEqual(self.source.read_text(), after)

    def test_refuse_changed_or_staged_source(self):
        self.source.write_text('/* local change */\n' + self.source.read_text())
        before = self.source.read_bytes()
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(before, self.source.read_bytes())
        self.git('add', FILE)
        self.source.write_bytes(self.git('show', 'HEAD:' + FILE).encode())
        self.assertNotEqual(self.apply().returncode, 0)
        self.assertEqual(self.source.read_text(), self.git('show', 'HEAD:' + FILE))

    @unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
    def test_real_function_closes_neutral_fd_on_every_opened_path(self):
        # Compile the actual function body from the pinned file, no Android dependencies.
        def smoke():
            lines = self.source.read_text().splitlines(True)
            start = next(i for i, line in enumerate(lines) if line.startswith('void audio_extn_hwdep_cal_send('))
            end = lines.index('}\n', start + 1)
            (self.tmp / 'checked_function.inc').write_text(''.join(lines[start:end+1]))
            exe = self.tmp / 'fd-test'
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', self.tmp,
                            HERE / 'hwdep-fd-fixture.c', '-o', exe], check=True, timeout=20)
            return subprocess.run([exe], capture_output=True, text=True, timeout=5)

        red = smoke()
        self.assertEqual(red.returncode, 1, red.stderr)
        self.assertEqual(red.stdout.strip(), 'missing symbol: expected one close')
        result = self.apply()
        self.assertEqual(result.returncode, 0, result.stderr)
        green = smoke()
        self.assertEqual(green.returncode, 0, green.stderr + green.stdout)
