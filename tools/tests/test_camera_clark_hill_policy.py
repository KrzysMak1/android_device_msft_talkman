"""Every kernel parameter the Hill setup script touches has its own label."""
from pathlib import Path
import re
import unittest

CLARK = Path(__file__).resolve().parents[2] / 'camera-clark'
SCRIPT = (CLARK / 'sensors/hill_flash/talkman-hill-setup.sh').read_text()
GENFS = dict(re.findall(r'(?m)^genfscon sysfs (\S+)\s+u:object_r:(\w+):s0',
                        (CLARK / 'sepolicy/genfs_contexts').read_text()))


def label(path):
    """genfscon: the longest entry that is a prefix of the path."""
    match = max((p for p in GENFS if path.startswith(p)), key=len, default=None)
    return GENFS.get(match, 'sysfs')


class HillPolicy(unittest.TestCase):
    def test_script_parameters_are_labelled(self):
        roots = {'M': '/module/msm_flash/parameters/', 'H': '/module/hill/parameters/'}
        code = re.sub(r'(?m)^\s*#.*$', '', SCRIPT)
        used = {roots[r] + name for r, name in re.findall(r'\$([MH])/(\w+)', code)}
        self.assertGreater(len(used), 10)
        for path in sorted(used):
            with self.subTest(path=path):
                self.assertTrue(label(path).startswith('sysfs_talkman_hill'), label(path))

    def test_protection_override_keeps_the_generic_label(self):
        self.assertEqual(label('/module/msm_flash/parameters/hill_nvm_force'), 'sysfs')

    def test_script_runs_vendor_tools_only(self):
        self.assertIn('\nPATH=/vendor/bin\n', SCRIPT)
        self.assertNotIn('/system/', SCRIPT)


if __name__ == '__main__':
    unittest.main()
