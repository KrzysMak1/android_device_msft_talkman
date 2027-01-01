"""Offline positive qualification of the pinned optional HIDL audio source port."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest

BASE = "a0221f11248a924532444fc7de85d41998b9fe1e"
FILE = "audio/common/all-versions/default/service/service.cpp"
BEFORE = "c7f4b76ba6f3f15b671587f58021f64479a3db59514c6b8fbde25efae850a3c8"
AFTER = "d1d1d60dd45525edf723be1971cbcbf8100a06773e3bdc24b63b03d3c543a3df"
HELPER = Path(__file__).resolve().parents[1] / "apply-audio-optional-hidl.py"


class OptionalAudioHidlTest(unittest.TestCase):
    def test_selected_source_port_and_idempotent_rerun(self):
        donor = os.environ.get("TALKMAN_TEST_INTERFACES_GIT")
        if not donor:
            self.skipTest("local pinned interfaces project not supplied")
        with tempfile.TemporaryDirectory() as d:
            root = Path(d) / "interfaces"
            subprocess.run(["git", "clone", "-q", "--shared", "--no-checkout", donor, root],
                           check=True)
            def git(*args):
                return subprocess.check_output(["git", "-C", root, *args])
            git("sparse-checkout", "set", "audio/common/all-versions/default/service")
            git("checkout", "-q", "--detach", BASE)
            source = root / FILE
            self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(), BEFORE)
            first = subprocess.run([sys.executable, HELPER, root], check=True,
                                   capture_output=True, text=True)
            self.assertIn("audio-optional-hidl: applied", first.stdout)
            self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(), AFTER)
            self.assertEqual(git("diff", "--name-only").decode().splitlines(), [FILE])
            self.assertEqual(git("rev-parse", "HEAD").decode().strip(), BASE)
            second = subprocess.run([sys.executable, HELPER, root], check=True,
                                    capture_output=True, text=True)
            self.assertIn("audio-optional-hidl: already applied", second.stdout)
            self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(), AFTER)


if __name__ == "__main__":
    unittest.main()
