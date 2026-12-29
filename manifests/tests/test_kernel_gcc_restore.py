"""Offline exact vendor GCC restore proof; no checkout mutation, network or real setup."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

VERIFY = Path(__file__).resolve().parents[1] / "verify-kernel-gcc-restore.sh"
FILES = {
    "build/tasks/kernel.mk": (
        "f35e47dd3f3fe3e9ef8cdb93766b3a9a0b3659da",
        "0f2c4d0d8f4a6a53c1af2133e4454c338939d32acfa0eb10a4b71daa69bfe8fe",
    ),
    "config/BoardConfigKernel.mk": (
        "e47be972eb1480d368680a6d0c51aeb4e3f82467",
        "c65a539363f5cd7a624ea0f934000752a50c6c814e0600b0b628abc2c6e302d7",
    ),
}
PATCH_BLOB = "2d8b8042cb6f887a810000c47dfd74be4b6bf63a"


def git_blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


class GccRestoreTest(unittest.TestCase):
    def verify(self, top):
        return subprocess.run(["bash", VERIFY, top], capture_output=True, text=True, timeout=15)

    def test_missing_vendor_is_not_qualified(self):
        with tempfile.TemporaryDirectory() as d:
            result = self.verify(Path(d))
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("pinned R1 vendor/lineage GCC restore postimage mismatch", result.stderr)

    def test_exact_pinned_source_and_donor(self):
        # Supply retained, exact public preimages and the donor patch as read-only inputs.
        source = os.environ.get("TALKMAN_TEST_GCC_VENDOR_SOURCE")
        donor = os.environ.get("TALKMAN_TEST_GCC_DONOR_PATCH")
        if not source or not donor:
            self.skipTest("exact public GCC donor/preimages not supplied")
        patch = Path(donor).read_bytes()
        self.assertEqual(git_blob(patch), PATCH_BLOB)
        with tempfile.TemporaryDirectory() as d:
            top = Path(d)
            vendor = top / "vendor/lineage"
            for name, (pre, _) in FILES.items():
                data = (Path(source) / name).read_bytes()
                self.assertEqual(git_blob(data), pre)
                path = vendor / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            self.assertNotEqual(self.verify(top).returncode, 0)
            subprocess.run(["patch", "-p1", "--dry-run", "-f"], input=patch,
                           cwd=vendor, check=True, capture_output=True)
            subprocess.run(["patch", "-p1", "-f"], input=patch, cwd=vendor,
                           check=True, capture_output=True)
            for name, (_, post) in FILES.items():
                self.assertEqual(hashlib.sha256((vendor / name).read_bytes()).hexdigest(), post)
            result = self.verify(top)
            self.assertEqual(result.returncode, 0, result.stderr)
            for name in FILES:
                self.assertIn(f"vendor/lineage/{name}: OK", result.stdout)


if __name__ == "__main__":
    unittest.main()
