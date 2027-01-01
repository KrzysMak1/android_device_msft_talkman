#!/usr/bin/env python3
"""Tests with a fake adb. No phone needed.

    python3 -m unittest -v test_talkman_haptics      (from tools/haptics)
"""

import contextlib
import io
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import talkman_haptics as th  # noqa: E402

FAKE_ADB = r'''#!/usr/bin/env python3
import os, sys
d = os.path.dirname(os.path.abspath(__file__))
a = sys.argv[1:]
if a[:1] == ["-s"]:
    a = a[2:]
with open(d + "/log", "a") as f:
    f.write(a[1] + "\n")
if os.path.exists(d + "/gone"):
    sys.stderr.write("error: no devices/emulators found\n")
    sys.exit(1)
'''


class Effects(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)
        self.adb = self.dir / "adb"
        self.adb.write_text(FAKE_ADB)
        self.adb.chmod(0o755)

    def run_tool(self, answers):
        answers = list(answers)
        out = []

        def ask(question):
            value = answers.pop(0)
            if isinstance(value, BaseException):
                raise value
            return value

        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = th.main(["--adb", str(self.adb)], ask, out.append)
        path = self.dir / "log"
        log = path.read_text().splitlines() if path.exists() else []
        return code, "\n".join(out), err.getvalue(), log

    def test_all_effects_through_the_framework(self):
        code, out, _, log = self.run_tool(["y", "n", "r", "y", "y", "y", "y", "y"])
        self.assertEqual(code, 0)
        played = [int(line.split("prebaked ")[1].split()[0]) for line in log]
        self.assertEqual(sorted(set(played)), [0, 1, 2, 3, 4, 5, 21])
        self.assertIn("Not felt: texture tick", out)
        for line in log:
            self.assertNotIn("/sys", line)

    def test_quit(self):
        for answer in (KeyboardInterrupt(), EOFError(), "q"):
            code, _, _, _ = self.run_tool([answer])
            self.assertEqual(code, 130)

    def test_phone_missing(self):
        (self.dir / "gone").touch()
        code, _, err, _ = self.run_tool([])
        self.assertEqual(code, 1)
        self.assertIn("no devices", err)


if __name__ == "__main__":
    unittest.main()
