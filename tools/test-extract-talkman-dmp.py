#!/usr/bin/env python3
"""Host test of extract-talkman-dmp.py with made-up input; no firmware needed."""
import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    "extract_dmp", Path(__file__).with_name("extract-talkman-dmp.py"))
dmp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dmp)


class Extract(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.src = Path(tmp.name) / "in.mbn"
        self.out = Path(tmp.name) / "a/b/out.bin"
        self.block = bytes(i % 251 for i in range(dmp.LENGTH))
        self.addCleanup(setattr, dmp, "SHA256", dmp.SHA256)

    def test_wrong_content_writes_nothing(self):
        self.src.write_bytes(b"\0" * (dmp.OFFSET + dmp.LENGTH))
        with self.assertRaises(ValueError):
            dmp.extract(self.src, self.out)
        self.assertFalse(self.out.exists())

    def test_short_file(self):
        self.src.write_bytes(b"\0" * 100)
        with self.assertRaises(ValueError):
            dmp.extract(self.src, self.out)
        self.assertFalse(self.out.exists())

    def test_cuts_the_block(self):
        dmp.SHA256 = hashlib.sha256(self.block).hexdigest()
        self.src.write_bytes(b"x" * dmp.OFFSET + self.block + b"y" * 10)
        dmp.extract(self.src, self.out)
        self.assertEqual(self.out.read_bytes(), self.block)


if __name__ == "__main__":
    unittest.main()
