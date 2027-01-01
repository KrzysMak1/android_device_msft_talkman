#!/usr/bin/env python3
"""Offline CLI tests using small synthetic ZIPs, not actual ROMs."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile


SCRIPT = Path(__file__).with_name("updater-json.py")
REPO = "example-owner/example-repo"


class UpdaterJsonTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def invoke(self, filename_device, metadata_device, explicit_repo=True):
        filename = f"lineage-24.0-20260101-UNOFFICIAL-{filename_device}.zip"
        package = self.root / filename
        with zipfile.ZipFile(package, "w") as zf:
            zf.writestr(
                "META-INF/com/android/metadata",
                f"pre-device={metadata_device}\n"
                "post-timestamp=1700000000\n"
                "post-sdk-level=37\n"
                "post-security-patch-level=2026-01-01\n",
            )
        output = self.root / "a17.json"
        command = [sys.executable, str(SCRIPT.resolve()), str(package),
                   "--tag", "fixture", "-o", str(output)]
        if explicit_repo:
            command += ["--repo", REPO]
        result = subprocess.run(command, cwd=self.root, capture_output=True,
                                text=True, check=False)
        return result, package, output

    def test_talkman_explicit_repo_api_v2_output(self):
        result, package, output = self.invoke("talkman", "talkman")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(output.read_text()), [{
            "datetime": 1700000000, "type": "UNOFFICIAL", "version": "24.0",
            "files": [{
                "filename": package.name, "os_patch_level": "2026-01-01",
                "os_sdk_level": 37,
                "sha256": hashlib.sha256(package.read_bytes()).hexdigest(),
                "size": package.stat().st_size,
                "url": f"https://github.com/{REPO}/releases/download/fixture/{package.name}",
            }],
        }])

    def test_cityman_zip_rejected_for_talkman(self):
        result, _, output = self.invoke("cityman", "cityman")
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())

    def test_repo_must_be_explicit(self):
        result, _, output = self.invoke("talkman", "talkman", explicit_repo=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())

    def test_talkman_filename_requires_talkman_metadata(self):
        result, _, output = self.invoke("talkman", "cityman")
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
