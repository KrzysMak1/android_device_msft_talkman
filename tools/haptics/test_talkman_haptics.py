#!/usr/bin/env python3
"""Tests with a fake adb. No phone needed.

    python3 -m unittest -v test_talkman_haptics      (from tools/haptics)
"""

import contextlib
import io
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import talkman_haptics as th  # noqa: E402

# Logs every shell command; answers from phone.json.
FAKE_ADB = r'''#!/usr/bin/env python3
import json, os, sys
d = os.path.dirname(os.path.abspath(__file__))
phone = json.load(open(d + "/phone.json"))
a = sys.argv[1:]
if a[:1] == ["-s"]:
    a = a[2:]
cmd = a[1]
with open(d + "/log", "a") as f:
    f.write(cmd + "\n")
if phone.get("gone_after") and sum(1 for _ in open(d + "/log")) > phone["gone_after"]:
    sys.stderr.write("error: no devices/emulators found\n")
    sys.exit(1)
if cmd == "id -u": print(phone.get("uid", "0"))
elif cmd.startswith("su -c") and "id -u" in cmd: print("0")
elif cmd.startswith("test -w"): sys.exit(phone.get("test_w", 0))
elif "cat " in cmd and "vtg_default" in cmd: print(phone.get("vtg_default", "2300"))
elif cmd.startswith("getprop init.svc.vendor.vibrator-talkman") and phone.get("rom") == 24:
    print("running")
elif cmd.startswith("getprop init.svc.vendor.vibrator-1-3") and phone.get("rom") != 24:
    print("running")
'''


class Base(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)
        self.adb = self.dir / "adb"
        self.adb.write_text(FAKE_ADB)
        self.adb.chmod(0o755)
        self.phone()
        self.handlers = {s: signal.getsignal(s) for s in (signal.SIGINT, signal.SIGTERM)}

    def tearDown(self):
        for number, handler in self.handlers.items():
            signal.signal(number, handler)

    def phone(self, **values):
        (self.dir / "phone.json").write_text(json.dumps(values))

    def log(self):
        path = self.dir / "log"
        return path.read_text().splitlines() if path.exists() else []

    def run_tool(self, answers, *args):
        answers = list(answers)
        out = []

        def ask(question):
            value = answers.pop(0)
            if isinstance(value, BaseException):
                raise value
            return value

        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = th.main(["--adb", str(self.adb), *args], ask, lambda s: out.append(s))
        self.assertEqual(answers, [] if code != 1 else answers)
        return code, "\n".join(out), err.getvalue()

    def levels(self):
        return [int(v) for line in self.log()
                for v in re.findall(r"echo (\d+) > \S+/vtg_level", line)]

    def assert_restored(self, level=2300):
        self.assertEqual(self.log()[-1],
                         "echo 0 > %s/enable; echo %d > %s/vtg_level" % (th.NODES, level, th.NODES))


class Tune(Base):
    # 25 ms felt at the fourth try; 1276 mV keeps running; a 30 ms kick works.
    ANSWERS = ["n"] * 3 + ["y"] + ["n"] * 3 + ["r", "y"] + ["n", "n", "y"]

    def test_full_run(self):
        code, out, _ = self.run_tool(self.ANSWERS)
        self.assertEqual(code, 0)
        self.assertIn("ro.vendor.talkman.vib.min_pulse_ms=25", out)
        self.assertIn("ro.vendor.talkman.vib.hold_mv=1392", out)  # one step above 1276
        self.assertIn("ro.vendor.talkman.vib.kick_ms=40", out)
        self.assertIn("stop vendor.vibrator-1-3; start vendor.vibrator-1-3", out)
        self.assertLessEqual(max(self.levels()), 2300)
        self.assert_restored()

    def test_android_17_service_name(self):
        self.phone(rom=24)
        _, out, _ = self.run_tool(self.ANSWERS)
        self.assertIn("start vendor.vibrator-talkman", out)

    def test_never_above_the_designed_peak(self):
        self.phone(vtg_default="3596")
        code, out, _ = self.run_tool(["y"] + ["n"] * 11 + ["y", "y"])
        self.assertEqual(code, 0)
        self.assertLessEqual(max(self.levels()), 2300)
        self.assertIn("hold_mv=2204", out)
        self.assert_restored()

    def test_lower_default_level_is_kept(self):
        self.phone(vtg_default="1856")
        self.run_tool(["y", "y", "y"])
        self.assertLessEqual(max(self.levels()), 1856)
        self.assert_restored(1856)

    def test_values_are_in_the_range_the_hal_accepts(self):
        for answers in (["y", "y", "y"], ["n"] * 10 + ["y"] + ["n"] * 11 + ["y"] + ["n"] * 8 + ["y"]):
            _, out, _ = self.run_tool(answers)
            values = dict(re.findall(r"vib\.(\w+)=(\d+)", out))
            self.assertTrue(0 <= int(values["min_pulse_ms"]) <= 100)
            self.assertTrue(116 <= int(values["hold_mv"]) <= 2204)
            self.assertTrue(0 <= int(values["kick_ms"]) <= 200)

    def test_nothing_felt(self):
        code, _, err = self.run_tool(["n"] * len(th.PULSES_MS))
        self.assertEqual(code, 1)
        self.assertIn("no pulse was felt", err)
        self.assert_restored()

    def test_ctrl_c_and_quit_restore(self):
        for answer in (KeyboardInterrupt(), EOFError(), "q"):
            code, _, _ = self.run_tool(["y", "n", answer])
            self.assertEqual(code, 130)
            self.assert_restored()

    def test_phone_disappears(self):
        self.phone(gone_after=5)
        code, _, err = self.run_tool(["n", "n"])
        self.assertEqual(code, 1)
        self.assertIn("was not restored", err)

    def test_not_root(self):
        self.phone(uid="2000")
        code, _, err = self.run_tool([])
        self.assertEqual(code, 1)
        self.assertIn("adb root", err)
        self.assertEqual(self.levels(), [])

    def test_nodes_not_writable(self):
        self.phone(test_w=1)
        code, _, _ = self.run_tool([])
        self.assertEqual(code, 1)
        self.assertEqual(self.levels(), [])

    def test_su(self):
        self.phone(uid="2000")
        code, _, _ = self.run_tool([], "--su", "restore")
        self.assertEqual(code, 0)
        self.assertTrue(all(line.startswith("su -c ") for line in self.log()))


class Effects(Base):
    def test_all_effects_without_root(self):
        self.phone(uid="2000")
        code, out, _ = self.run_tool(["y", "n", "r", "y", "y", "y", "y", "y"], "effects")
        self.assertEqual(code, 0)
        played = [int(line.split("prebaked ")[1].split()[0]) for line in self.log()]
        self.assertEqual(sorted(set(played)), [0, 1, 2, 3, 4, 5, 21])
        self.assertIn("Not felt: texture tick", out)
        self.assertEqual(self.levels(), [])


class Signals(Base):
    def test_real_sigint_and_sigterm_restore(self):
        for number in (signal.SIGINT, signal.SIGTERM):
            process = subprocess.Popen(
                [sys.executable, str(HERE / "talkman_haptics.py"), "--adb", str(self.adb)],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
            self.addCleanup(process.kill)
            for _ in range(200):
                if any("echo 10 >" in line for line in self.log()):
                    break
                time.sleep(0.05)
            time.sleep(0.3)  # now waiting for the answer
            process.send_signal(number)
            process.communicate(timeout=30)
            self.assertEqual(process.returncode, 130)
            self.assert_restored()
            (self.dir / "log").unlink()


if __name__ == "__main__":
    unittest.main()
