#!/usr/bin/env python3
"""Tests with a fake adb and a fake phone tree. No phone needed.

    python3 -m unittest -v test_talkman_perf      (from tools/perf)
"""

import contextlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import talkman_perf as tp  # noqa: E402

SERIAL = "FAKESERIAL12345"

# The fake adb: canned node contents from phone.json, commands logged.
FAKE_ADB = r'''#!/usr/bin/env python3
import fnmatch, json, os, re, sys
d = os.path.dirname(os.path.abspath(__file__))
phone = json.load(open(d + "/phone.json"))
a = sys.argv[1:]
if a[:1] == ["-s"]:
    a = a[2:]
cmd = a[1] if a[0] == "shell" else " ".join(a)
with open(d + "/log", "a") as f:
    f.write(cmd + "\n")
count = sum(1 for _ in open(d + "/log"))
if phone.get("disconnect_after") and count > phone["disconnect_after"]:
    sys.stderr.write("error: device 'FAKESERIAL12345' not found\n")
    sys.exit(1)
nodes, settings = phone["nodes"], phone["settings"]
def out(s):
    sys.stdout.write(s + "\n")
    sys.exit(0)
if a[0] == "get-serialno": out("FAKESERIAL12345")
if a[0] == "push": out("pushed")
if cmd == "id -u": out(phone.get("uid", "0"))
m = re.match(r"for f in (.*); do \[ -r", cmd)
if m:
    for pat in m.group(1).split():
        for k in sorted(nodes):
            if k.count("/") == pat.count("/") and fnmatch.fnmatch(k, pat):
                print("@@" + k); print(nodes[k])
    sys.exit(0)
if cmd.startswith("echo \"@@ro."):
    for p in re.findall(r"getprop (\S+?)(?:;|$)", cmd):
        print("@@" + p); print(phone["props"].get(p, ""))
    sys.exit(0)
m = re.match(r"settings (get|put|delete) (\S+) (\S+) ?(\S*)", cmd)
if m:
    op, space, key, val = m.groups()
    k = space + "/" + key
    if op == "get": out(settings.get(k, "null"))
    if op == "put": settings[k] = val
    else: settings.pop(k, None)
    json.dump(phone, open(d + "/phone.json", "w"))
    sys.exit(0)
if cmd.startswith("cmd package resolve-activity"):
    for key, comp in phone["resolve"]:
        if cmd.endswith(key):
            out("priority=0 preferredOrder=0 match=0x108000 specificIndex=-1 isDefault=false\n" + comp)
    out("No activity found")
m = re.match(r"am start -W -n '(.*)'", cmd)
if m:
    state = "HOT" if m.group(1) in phone.get("warm", []) else "COLD"
    out("Starting: Intent { cmp=%s }\nStatus: ok\nLaunchState: %s\nActivity: %s\n"
        "TotalTime: %d\nWaitTime: %d\nComplete" % (m.group(1), state, m.group(1),
        phone["total_time"], phone["total_time"] + 7))
if cmd.startswith("pidof"):
    out("1234" if phone.get("warm") else "")
if cmd == "wm size": out("Physical size: 1440x2560")
if cmd.startswith("dumpsys gfxinfo") and cmd.endswith("framestats"):
    out(phone["framestats"])
if cmd.startswith("dumpsys window"): out(phone.get("window", "mDreamingLockscreen=false"))
# files of the idle run: matched by name
m = re.match(r"cat \S*/(label|pid|start\.txt|end\.txt|later1\.txt|later2\.txt) 2>/dev/null$", cmd)
if m: out(phone["files"].get(m.group(1), ""))
if cmd.startswith("setsid"):
    phone["files"]["pid"] = "4321"
    json.dump(phone, open(d + "/phone.json", "w"))
    sys.exit(0)
if " snap " in cmd:
    phone["files"]["end.txt"] = phone["snap"]
    json.dump(phone, open(d + "/phone.json", "w"))
    sys.exit(0)
if cmd.startswith("date +%s; logcat"): out(phone.get("events", "1700030000"))
if cmd == "cat /sys/class/power_supply/usb/present 2>/dev/null":
    out(nodes.get("/sys/class/power_supply/usb/present", ""))
sys.exit(0)
'''

HEADER = ("Flags,FrameTimelineVsyncId,IntendedVsync,Vsync,InputEventId,HandleInputStart,"
          "AnimationStart,PerformTraversalsStart,DrawStart,FrameDeadline,"
          "FrameStartTime,FrameInterval,SyncQueued,SyncStart,"
          "IssueDrawCommandsStart,SwapBuffers,FrameCompleted,DequeueBufferDuration,"
          "QueueBufferDuration,GpuCompleted,SwapBuffersCompleted,DisplayPresentTime,")


def framestats(durations_ms, flags=0):
    names = HEADER.rstrip(",").split(",")
    rows = []
    for i, ms in enumerate(durations_ms):
        row = dict.fromkeys(names, "0")
        begin = 10 ** 12 + i * 16666666
        row.update(Flags=str(flags), IntendedVsync=str(begin),
                   FrameCompleted=str(begin + int(ms * 1e6)),
                   GpuCompleted=str(begin + int(ms * 1e6) - 1000))
        rows.append(",".join(row[n] for n in names) + ",")
    return ("** Graphics info for pid 1234 [com.android.settings] **\n"
            "---PROFILEDATA---\n%s\n%s\n---PROFILEDATA---\n" % (HEADER, "\n".join(rows)))


def wakeups(rows):
    # Format string of print_wakeup_source_stats() in the talkman kernel.
    head = ("name\t\tactive_count\tevent_count\twakeup_count\texpire_count\t"
            "active_since\ttotal_time\tmax_time\tlast_change\tprevent_suspend_time\n")
    return head + "".join(
        "%-12s\t%d\t\t%d\t\t%d\t\t%d\t\t%d\t\t%d\t\t%d\t\t%d\t\t%d\n"
        % (name, n, n, w, 0, 0, ms, 5, 1000, 0) for name, n, w, ms in rows)


def snapshot(uptime, mono, charge, epoch=1700000000, sources=(), boot="abc",
             count=100, status="Discharging", capacity=80):
    return "\n".join([
        "@@uptime", "%.2f 100.00" % uptime, "@@monotonic",
        "now at %d nsecs" % (mono * 10 ** 9), "@@epoch", str(epoch),
        "@@boot_id", boot, "@@battery/charge_counter", str(charge),
        "@@battery/capacity", str(capacity), "@@battery/status", status,
        "@@wakeup_count", str(count), "@@suspend_stats", "success: %d" % count,
        "fail: 0", "@@rpm_stats", "RPM Mode:vmin", "\t count:%d" % count,
        "@@wakeup_sources", wakeups(sources), "@@airplane", "0", "@@wifi", "1",
        "@@done"]) + "\n"


def phone():
    nodes = {
        "/proc/version": "Linux version 3.10.108 (someuser@somehost) (gcc 4.9) #1 SMP",
        "/proc/vmstat": "allocstall 10\npgmajfault 100\npswpin 5\npswpout 7\n"
                        "pgscan_direct_normal 40\npgscan_direct_dma 2\n"
                        "pgscan_direct_throttle 9",
        "/sys/block/zram0/mm_stat": " 1000000   400000   500000        0   500000       12        0",
        "/sys/block/zram0/comp_algorithm": "[lzo] lz4",
        "/sys/class/hwmon/hwmon2/device/msm_therm": "Result:36000 Raw:5a1",
        "/sys/class/thermal/thermal_zone0/type": "tsens_tz_sensor7",
        "/sys/class/thermal/thermal_zone0/temp": "41",
        "/sys/devices/system/cpu/online": "0-5",
        "/sys/class/power_supply/usb/present": "1",
    }
    for n in range(6):
        base = "/sys/devices/system/cpu/cpu%d/cpufreq/" % n
        nodes[base + "scaling_max_freq"] = nodes[base + "cpuinfo_max_freq"] = "1440000"
    comps = {"com.android.settings": "com.android.settings/.Settings",
             "com.android.dialer": "com.android.dialer/.main.impl.MainActivity",
             "org.lineageos.lumiacamera": "org.lineageos.lumiacamera/.CameraActivity"}
    resolve = [(k, v) for k, v in comps.items()]
    resolve.append(("android.intent.category.HOME", "com.android.launcher3/.Launcher"))
    resolve.append(("http://example.com", "android/com.android.internal.app.ResolverActivity"))
    return {"nodes": nodes, "props": {"ro.build.type": "userdebug"},
            "settings": {"system/screen_off_timeout": "60000"},
            "resolve": resolve, "total_time": 500, "files": {},
            "framestats": framestats([8] * 30 + [20] * 10)}


class Base(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="tp-test-"))
        self.addCleanup(shutil.rmtree, self.dir)
        (self.dir / "adb").write_text(FAKE_ADB)
        (self.dir / "adb").chmod(0o755)
        self.write(phone())
        patch = mock.patch.object(tp.time, "sleep", lambda s: None)
        patch.start()
        self.addCleanup(patch.stop)

    def write(self, data):
        (self.dir / "phone.json").write_text(json.dumps(data))

    def read(self):
        return json.loads((self.dir / "phone.json").read_text())

    def run_tool(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = tp.main(["--adb", str(self.dir / "adb"), "-s", SERIAL,
                            "--results", str(self.dir / "results")] + list(argv))
        text = out.getvalue() + err.getvalue()
        self.assertNotIn(SERIAL, text)
        return code, text

    def result(self, label):
        text = (self.dir / "results" / (label + ".json")).read_text()
        self.assertNotIn(SERIAL, text)
        self.assertNotIn("someuser", text)
        return json.loads(text)


BENCH = ("--rounds", "3", "--launches", "2", "--ui-iterations", "1")


class BenchTest(Base):
    def test_bench(self):
        code, text = self.run_tool("bench", "lzo", *BENCH)
        self.assertEqual(code, 0, text)
        self.assertIn("browser: not installed", text)
        data = self.result("lzo")
        self.assertEqual(len(data["bench"]), 3)
        r = data["bench"][0]
        self.assertEqual(r["launch"]["camera"], {"times": [500, 500], "median": 500, "p90": 500})
        self.assertEqual(r["ui"]["settings"]["over16_pct"], 25.0)
        self.assertEqual(r["ui"]["settings"]["p90"], 20.0)
        self.assertEqual(r["ui"]["settings"]["p95"], 20.0)
        self.assertEqual(r["ui_workload"], {
            "iterations": 1, "size": [1440, 2560],
            "launcher": "com.android.launcher3", "settings": "com.android.settings/.Settings"})
        self.assertEqual(r["memory"]["vmstat"], {"allocstall": 0, "pgmajfault": 0,
                         "pswpin": 0, "pswpout": 0, "pgscan_direct": 0})
        self.assertEqual(r["memory"]["zram"]["compr_bytes"], 400000)
        self.assertEqual(r["memory"]["alive"], 0)
        self.assertEqual(r["before"]["msm_therm"], 36.0)
        self.assertEqual(r["before"]["limits"], [])
        # settings put back: one restored, the absent one deleted
        self.assertEqual(self.read()["settings"], {"system/screen_off_timeout": "60000"})
        log = (self.dir / "log").read_text()
        for bad in ("reboot", "pm clear", " > /sys", "svc "):
            self.assertNotIn(bad, log)

    def test_warm_apps_counted(self):
        p = phone()
        p["warm"] = ["com.android.settings/.Settings"]
        self.write(p)
        code, text = self.run_tool("bench", "w", "--rounds", "1", "--launches", "1",
                                   "--ui-iterations", "1")
        self.assertEqual(code, 0, text)
        self.assertEqual(self.result("w")["bench"][0]["memory"]["alive"], 1)

    def test_missing_nodes_and_empty_framestats(self):
        p = phone()
        p["nodes"] = {}
        p["framestats"] = "No process found for: com.android.settings"
        self.write(p)
        code, text = self.run_tool("bench", "bare", "--rounds", "1",
                                   "--launches", "1", "--ui-iterations", "1")
        self.assertEqual(code, 0, text)
        r = self.result("bare")["bench"][0]
        self.assertIsNone(r["before"]["msm_therm"])
        self.assertIsNone(r["ui"]["launcher"]["p50"])
        self.assertEqual(r["memory"]["vmstat"], {})
        code, text = self.run_tool("state")
        self.assertEqual(code, 0, text)
        self.assertIn("n/a", text)

    def test_hot_phone_is_marked(self):
        p = phone()
        p["nodes"]["/sys/class/hwmon/hwmon2/device/msm_therm"] = "Result:55000 Raw:1"
        p["nodes"]["/sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq"] = "960000"
        self.write(p)
        code, text = self.run_tool("bench", "hot", "--rounds", "1", "--launches", "1",
                                   "--ui-iterations", "1", "--cool-timeout", "20")
        self.assertEqual(code, 0, text)
        self.assertIn("THERMALLY LIMITED", text)
        self.assertEqual(self.result("hot")["bench"][0]["cooling"]["status"], "timeout")

    def test_disconnect(self):
        p = phone()
        p["disconnect_after"] = 60
        self.write(p)
        code, text = self.run_tool("bench", "cut", *BENCH)
        self.assertEqual(code, 1)
        self.assertIn("<serial>", text)
        self.assertIn("could not restore", text)
        self.assertTrue((self.dir / "results/.pending_restore.json").exists())
        # the next run restores the true original values
        p = self.read()
        del p["disconnect_after"]
        self.write(p)
        code, text = self.run_tool("bench", "again", "--rounds", "1", "--launches", "1",
                                   "--ui-iterations", "1")
        self.assertEqual(code, 0, text)
        self.assertEqual(self.read()["settings"], {"system/screen_off_timeout": "60000"})

    def test_not_root_and_locked(self):
        p = phone()
        p["uid"] = "2000"
        self.write(p)
        code, text = self.run_tool("bench", "x")
        self.assertEqual(code, 1)
        self.assertIn("adb root", text)
        p = phone()
        p["window"] = "mDreamingLockscreen=true"
        self.write(p)
        code, text = self.run_tool("bench", "x")
        self.assertIn("lock screen", text)
        self.assertEqual(self.read()["settings"], {"system/screen_off_timeout": "60000"})


class ShellSyntaxTest(Base):
    """Every command the PC side sends to the phone must parse."""

    def test_sent_commands(self):
        self.run_tool("bench", "s", "--rounds", "1", "--launches", "1",
                      "--ui-iterations", "1")
        self.run_tool("idle", "start", "s")
        self.run_tool("idle", "stop")
        p = self.read()
        p["files"] = {"label": "s 1", "start.txt": snapshot(1, 1, 3000000)}
        p["snap"] = snapshot(7200, 100, 2900000)
        self.write(p)
        self.run_tool("idle", "stop")
        commands = [c for c in set((self.dir / "log").read_text().split("\n"))
                    if c and not c.startswith(("push ", "get-serialno"))]
        self.assertGreater(len(commands), 30)
        for shell in [s for s in ("sh", "dash", "mksh") if shutil.which(s)]:
            for command in commands:
                subprocess.run([shell, "-n", "-c", command], check=True)


class IdleTest(Base):
    def files(self, end=True, **endkw):
        p = phone()
        src = [("[timerfd]", 10, 0, 100), ("qmuxd_port_wl_0", 0, 0, 0)]
        p["files"] = {"label": "night 2.0",
                      "start.txt": snapshot(1000, 500, 3000000, sources=src)}
        kw = dict(sources=[("[timerfd]", 40, 0, 400), ("qmuxd_port_wl_0", 900, 5, 90000),
                           ("event 0", 2, 2, 1)], count=700)
        kw.update(endkw)
        text = snapshot(1000 + 7200, 500 + 720, 2800000,
                        epoch=1700007200, **kw)
        if end:
            p["files"]["end.txt"] = text
            p["files"]["later1.txt"] = "@@battery/charge_counter\n2802000\n"
        p["snap"] = text
        self.write(p)

    def test_start(self):
        code, text = self.run_tool("idle", "start", "night", "--hours", "2")
        self.assertEqual(code, 0, text)
        self.assertIn("Unplug now", text)

    def test_stop(self):
        self.files()
        code, text = self.run_tool("idle", "stop")
        self.assertEqual(code, 0, text)
        r = self.result("night")["idle"][0]
        self.assertEqual((r["hours"], r["mA"], r["awake_pct"]), (2.0, 100.0, 10.0))
        self.assertEqual(r["wakeup_count"], 600)
        self.assertEqual(r["top_by_count"][0]["name"], "qmuxd_port_wl_0")
        self.assertIn("event 0", [s["name"] for s in r["top_by_time"]])
        self.assertEqual(r["warnings"], [])

    def test_charging_and_short(self):
        self.files(end=False, status="Charging")
        p = self.read()
        p["snap"] = snapshot(2000, 600, 3010000, status="Charging")
        p["events"] = ("1700000900\n  1700000600.123 1 2 I battery_status: "
                       "[2,2,1,2,Li-ion]")
        self.write(p)
        code, text = self.run_tool("idle", "stop")
        self.assertEqual(code, 0, text)
        for expected in ("shorter than 1 hour", "charge went UP", "after 300 s of charging"):
            self.assertIn(expected, text)

    def test_reboot_and_no_baseline(self):
        self.files(boot="other")
        code, text = self.run_tool("idle", "stop")
        self.assertIn("rebooted", text)
        p = self.read()
        p["files"] = {"label": "night 2.0"}
        self.write(p)
        code, text = self.run_tool("idle", "stop")
        self.assertIn("no baseline", text)


class MemoryValidityTest(unittest.TestCase):
    def entry(self, apps=None, first=2, checked=2):
        return {"apps": apps or {"settings": "a/.A", "gallery": "b/.B"},
                "memory": {"apps": 2, "first_pass_checked": first,
                           "checked": checked, "alive": checked}}

    def test_requires_matching_complete_workload(self):
        a = self.entry()
        self.assertTrue(tp.memory_comparable([a], [self.entry()]))
        self.assertFalse(tp.memory_comparable([a], [self.entry(first=1)]))
        self.assertFalse(tp.memory_comparable([a], [self.entry(checked=1)]))
        self.assertFalse(tp.memory_comparable([a], [self.entry(
            {"settings": "a/.A", "gallery": "c/.C"})]))
        self.assertFalse(tp.memory_comparable([a], [self.entry(
            {"gallery": "b/.B", "settings": "a/.A"})]))
        legacy = self.entry()
        del legacy["memory"]["first_pass_checked"]
        self.assertFalse(tp.memory_comparable([a], [legacy]))
        self.assertFalse(tp.memory_comparable([], [a]))

    def test_incomplete_launch_and_reset_not_counted(self):
        adb = mock.Mock()
        adb.sh.return_value = "123"
        launches = [{"total": 10, "state": "COLD"},
                    {"total": 10, "state": tp.NA}]
        with mock.patch.object(tp, "am_start", side_effect=launches), \
             mock.patch.object(tp, "memory_counters", side_effect=[
                 ({"pgmajfault": 20, "pswpin": 2}, {}),
                 ({"pgmajfault": 5, "pswpin": 3}, {})]), \
             mock.patch.object(tp.time, "sleep"):
            m = tp.memory_load(adb, {"settings": "a/.A"})
        self.assertEqual(m["first_pass_checked"], 1)
        self.assertEqual(m["checked"], 0)
        self.assertIsNone(m["alive"])
        self.assertEqual(m["vmstat"], {"pswpin": 1})

    def test_relaunch_is_a_complete_hot_launch(self):
        # Android 12 WaitResult: COLD, WARM, HOT or RELAUNCH (activity recreated).
        adb = mock.Mock()
        adb.sh.return_value = "123"
        with mock.patch.object(tp, "am_start", side_effect=[
                {"total": 10, "state": "COLD"}, {"total": 10, "state": "RELAUNCH"}]), \
             mock.patch.object(tp, "memory_counters", return_value=({}, {})), \
             mock.patch.object(tp.time, "sleep"):
            m = tp.memory_load(adb, {"settings": "a/.A"})
        self.assertEqual((m["first_pass_checked"], m["checked"], m["alive"]), (1, 1, 1))


class CompareTest(Base):
    def make(self, label, values):
        d = self.dir / "results"
        d.mkdir(exist_ok=True)
        rounds = [{"launch": {"settings": {"median": v, "p90": v}}, "ui": {},
                   "memory": {"alive": v % 10}, "cooling": {"status": "ok"},
                   "state": {"nodes": {"z": label}, "props": {}},
                   "before": {"limits": [], "msm_therm": 35.0},
                   "after": {"limits": [], "msm_therm": 38.0}} for v in values]
        (d / (label + ".json")).write_text(json.dumps(
            {"label": label, "bench": rounds, "idle": []}))

    def row(self, a, b):
        self.make("a", a)
        self.make("b", b)
        code, text = self.run_tool("compare", "a", "b")
        self.assertEqual(code, 0, text)
        return [l for l in text.split("\n") if "settings median" in l][0]

    def test_compare_memory_only_for_matching_workloads(self):
        for label in ("a", "b"):
            self.make(label, [500, 510, 520])
            path = self.dir / "results" / (label + ".json")
            data = json.loads(path.read_text())
            for row in data["bench"]:
                row["apps"] = {"settings": "a/.A"}
                row["memory"] = {"apps": 1, "checked": 1,
                                 "first_pass_checked": 1, "alive": 1}
            path.write_text(json.dumps(data))
        code, text = self.run_tool("compare", "a", "b")
        self.assertEqual(code, 0, text)
        self.assertIn("apps alive on return", text)
        path = self.dir / "results" / "b.json"
        data = json.loads(path.read_text())
        data["bench"][0]["apps"] = {"settings": "b/.B"}
        path.write_text(json.dumps(data))
        code, text = self.run_tool("compare", "a", "b")
        self.assertEqual(code, 0, text)
        self.assertNotIn("apps alive on return", text)
        self.assertIn("memory metrics omitted", text)
        self.assertIn("cold start settings", text)

    def test_verdicts(self):
        self.assertIn("B better", self.row([500, 510, 520], [400, 410, 420]))
        self.assertIn("B worse", self.row([400, 410, 420], [500, 510, 520]))
        self.assertIn("no clear difference", self.row([500, 510, 520], [490, 505, 530]))
        self.assertIn("too few rounds", self.row([500], [100]))


    def test_idle_comparison_ignores_invalid_current(self):
        def make(label, runs):
            d = self.dir / "results"
            d.mkdir(exist_ok=True)
            (d / (label + ".json")).write_text(json.dumps(
                {"label": label, "bench": [], "idle": runs}))

        normal = {"hours": 2.0, "mA": 100.0, "warnings": [],
                  "awake_pct": 10.0, "wakeup_count": 100}
        make("a", [dict(normal) for _ in range(3)])
        invalid = [
            dict(normal, mA=-10.0, warnings=["charge went UP: it was charging, mA is not valid"]),
            dict(normal, mA=20.0, warnings=["battery was charging at the baseline"]),
            dict(normal, mA=30.0, warnings=["started near full: the gauge resets its counter in constant-voltage charging, start at 90 % or less"]),
            dict(normal, mA=40.0, warnings=["no snapshot at plug-in: end taken now, time on charge unknown (if it was plugged in, mA is too low)"]),
        ]
        make("b", invalid + [dict(normal, mA=80.0)])
        code, text = self.run_tool("compare", "a", "b")
        self.assertEqual(code, 0, text)
        current = next(l for l in text.splitlines() if l.startswith("standby mA"))
        self.assertIn("too few rounds", current)
        self.assertNotIn("B better", current)
        self.assertIn("80.0", current)
        self.assertIn("charge went UP", text)
        awake = next(l for l in text.splitlines() if l.startswith("standby awake %"))
        self.assertIn("no clear difference", awake)

    def test_idle_current_legacy_and_valid_runs(self):
        self.assertEqual(tp.idle_metrics({"mA": 20.0})["standby mA"], (20.0, -1))
        self.assertEqual(tp.idle_metrics({"mA": -2.0})["standby mA"], (None, -1))
        self.assertEqual(tp.idle_metrics({"mA": 0.0})["standby mA"], (0.0, -1))
        self.assertEqual(tp.idle_metrics({"mA": None})["standby mA"], (None, -1))

    def test_ui_comparison_requires_matching_workloads(self):
        def make(label, workload, value):
            d = self.dir / "results"
            d.mkdir(exist_ok=True)
            rounds = [{"launch": {"settings": {"median": value}},
                       "ui": {"settings": {"p95": value}}, "memory": {},
                       "cooling": {"status": "ok"},
                       "state": {"nodes": {}, "props": {}},
                       "before": {"limits": []}, "after": {"limits": []}}
                      for _ in range(3)]
            if workload is not None:
                for r in rounds:
                    r["ui_workload"] = workload
            (d / (label + ".json")).write_text(json.dumps(
                {"label": label, "bench": rounds, "idle": []}))
        w = {"iterations": 3, "size": [1440, 2560],
             "launcher": "com.android.launcher3", "settings": "com.android.settings/.Settings"}
        make("a", w, 20.0)
        for workload, expected in (
                (dict(w, iterations=1), "different UI workloads"),
                (dict(w, size=[1080, 1920]), "different UI workloads"),
                (dict(w, launcher="com.other.launcher"), "different UI workloads"),
                (dict(w, size=None), "UI workload unverified"),
                (None, "UI workload unverified"), (w, "B better")):
            make("b", workload, 10.0)
            code, text = self.run_tool("compare", "a", "b")
            self.assertEqual(code, 0, text)
            ui = next(l for l in text.splitlines() if l.startswith("ui settings p95"))
            self.assertIn(expected, ui)
            cold = next(l for l in text.splitlines() if l.startswith("cold start settings median"))
            self.assertIn("B better", cold)


class DeviceScriptTest(Base):
    """idle_snapshot.sh itself, against a fake /sys and /proc."""

    def shells(self):
        found = [[s] for s in ("sh", "dash", "mksh") if shutil.which(s)]
        if shutil.which("busybox"):
            found.append(["busybox", "sh"])
        return found

    def test_syntax(self):
        for shell in self.shells():
            subprocess.run(shell + ["-n", str(HERE / "idle_snapshot.sh")], check=True)

    def test_run(self):
        # busybox ash runs its built-in sleep, so the stubs cannot drive it.
        for shell in [s for s in self.shells() if s[0] != "busybox"]:
            with self.subTest(shell=" ".join(shell)):
                self.check_run(shell)

    def check_run(self, shell):
        root = Path(tempfile.mkdtemp(dir=self.dir))
        work, bin_ = root / "work", root / "bin"
        work.mkdir()
        bin_.mkdir()
        for path, text in {
                "sys/class/power_supply/usb/present": "1",
                "sys/class/power_supply/battery/charge_counter": "3000000",
                "proc/uptime": "1000.50 1.0",
                "proc/timer_list": "Timer List Version: v0.7\nnow at 500000000000 nsecs",
                "sys/kernel/debug/wakeup_sources": wakeups([("a", 1, 0, 1)]),
                "sys/power/wake_lock": "", "sys/power/wake_unlock": ""}.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text + "\n")
        usb = root / "sys/class/power_supply/usb/present"
        stubs = {
            # first sleep = waiting for unplug: pull the cable
            "sleep": '[ "$1" = 2 ] && echo 0 > %s\nexit 0' % usb,
            "logcat": "echo '-- beginning of events'\necho 1 > %s\necho battery_status" % usb,
            "settings": "echo 0",
        }
        for name, body in stubs.items():
            (bin_ / name).write_text("#!/bin/sh\n" + body + "\n")
            (bin_ / name).chmod(0o755)
        env = dict(os.environ, TP_ROOT=str(root), TP_DIR=str(work),
                   PATH="%s:%s" % (bin_, os.environ["PATH"]))
        subprocess.run(shell + [str(HERE / "idle_snapshot.sh"), "run"], env=env,
                       check=True, timeout=30)
        for name in ("start.txt", "end.txt"):
            snap = tp.parse_snapshot((work / name).read_text())
            self.assertEqual(snap["charge"], {"battery": 3000000})
            self.assertEqual(snap["uptime"], 1000.5)
            self.assertEqual(snap["monotonic"], 500.0)
            self.assertIn("a", snap["sources"])
            self.assertIsNone(snap["wakeup_count"])
        self.assertTrue((work / "later2.txt").exists())


if __name__ == "__main__":
    unittest.main()
