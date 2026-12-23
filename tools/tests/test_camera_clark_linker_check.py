"""A clark build must stop while bionic lacks the unaligned DT_REL patch."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / 'camera-clark/patches/bionic'


@unittest.skipIf(shutil.which('make') is None, 'GNU make not installed')
class CameraClarkLinkerCheck(unittest.TestCase):
    def run_make(self, linker, files=None, **extra):
        """Evaluate the clark board settings in a tree with this linker source."""
        with tempfile.TemporaryDirectory() as top:
            if linker is not None:
                path = Path(top, 'bionic/linker/linker_relocate.cpp')
                path.parent.mkdir(parents=True)
                path.write_text(linker)
            for name, text in (files or {}).items():
                path = Path(top, name)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            Path(top, 'Makefile').write_text(
                'DEVICE_PATH := .\ninclude %s\nall:\n\t@:\n'
                % (ROOT / 'camera-clark/BoardConfigCamera.mk'))
            env = {k: v for k, v in os.environ.items()
                   if not k.startswith(('TALKMAN_', 'MAKE'))}
            env.update(extra)
            return subprocess.run(['make', '--no-print-directory'], cwd=top, env=env,
                                  capture_output=True, text=True)

    def patched_lines(self):
        """The lines the shipped patch adds, so patch and check cannot drift."""
        text = next(PATCH.glob('*.patch')).read_text()
        return ''.join(line[1:] + '\n' for line in text.splitlines()
                       if line.startswith('+') and not line.startswith('+++'))

    def test_patched_tree_passes(self):
        run = self.run_make(self.patched_lines())
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_unpatched_or_missing_linker_stops(self):
        for linker in ('static bool plain_relocate_impl();\n', None):
            with self.subTest(linker=linker):
                run = self.run_make(linker)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn('needs the bionic patch', run.stderr)

    def test_override(self):
        run = self.run_make(None, TALKMAN_CAMERA_SKIP_LINKER_CHECK='true')
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_unpatched_key_handler_stops(self):
        parts = ROOT / 'camera-clark/patches/packages/apps/CitymanParts'
        added = ''.join(line[1:] + '\n' for line in next(parts.glob('*.patch')).read_text().splitlines()
                        if line.startswith('+') and not line.startswith('+++'))
        key = 'packages/apps/CitymanParts/keyhandler/src/CameraKeyConfig.java'
        run = self.run_make(self.patched_lines(), files={key: 'class CameraKeyConfig {}\n'})
        self.assertNotEqual(run.returncode, 0)
        self.assertIn('needs the CitymanParts patch', run.stderr)
        run = self.run_make(self.patched_lines(), files={key: added})
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_only_clark_reads_the_check(self):
        board = (ROOT / 'BoardConfig.mk').read_text()
        self.assertIn('ifeq ($(TALKMAN_CAMERA_FAMILY),clark)\n'
                      'include $(DEVICE_PATH)/camera-clark/BoardConfigCamera.mk\nelse', board)


if __name__ == '__main__':
    unittest.main()
