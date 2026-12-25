#!/usr/bin/env python3
"""Before/after performance and standby measurements for the Lumia 950 (talkman).

Runs on the PC, talks to the phone over adb (root needed). Standard library only.
See README.md. It changes no tunable; screen timeout and stay-on are restored.
"""

import argparse
import json
import os
import re
import signal
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEVICE_DIR = "/data/local/tmp/talkman_perf"
NA = "n/a"

SETTLE = 2.0


class Fail(Exception):
    pass


class AdbError(Fail):
    pass


class Adb:
    def __init__(self, exe="adb", serial=None):
        self.base = [exe] + (["-s", serial] if serial else [])
        self.secrets = [serial] if serial else []

    def scrub(self, text):
        for s in self.secrets:
            text = text.replace(s, "<serial>")
        return text

    def run(self, *args, timeout=120):
        try:
            p = subprocess.run(self.base + list(args), capture_output=True,
                               text=True, errors="replace", timeout=timeout)
        except FileNotFoundError:
            raise Fail("adb not found (use --adb PATH)")
        except subprocess.TimeoutExpired:
            raise AdbError("adb timed out: %s" % self.scrub(" ".join(args))[:80])
        err = p.stderr.strip()
        # A missing file makes the remote command fail too; only adb's own
        # errors mean that the link is gone.
        if p.returncode and re.match(r"(adb: |error: |\* )", err):
            raise AdbError(self.scrub(err.splitlines()[0]))
        return p.stdout.replace("\r\n", "\n")

    def sh(self, cmd, timeout=120):
        return self.run("shell", cmd, timeout=timeout)

    def check_root(self):
        serial = self.run("get-serialno").strip()
        if serial and serial != "unknown" and serial not in self.secrets:
            self.secrets.append(serial)
        uid = self.sh("id -u").strip()
        if uid != "0":
            raise Fail("adb is not root (id -u says %r). Run 'adb root' first "
                       "(userdebug build, Developer options > Rooted debugging)."
                       % uid)

    def read(self, paths):
        """Read many nodes in one call. Globs allowed. Missing ones are absent."""
        out = self.sh('for f in %s; do [ -r "$f" ] || continue; echo "@@$f"; '
                      'cat "$f" 2>/dev/null; echo; done' % " ".join(paths))
        return sections(out)


def sections(text):
    result, key = {}, None
    for line in text.split("\n"):
        if line.startswith("@@"):
            key = line[2:].strip()
            result[key] = []
        elif key is not None:
            result[key].append(line)
    return {k: "\n".join(v).strip() for k, v in result.items()}


def num(text):
    m = re.search(r"-?\d+(\.\d+)?", text or "")
    if not m:
        return None
    return float(m.group(0)) if m.group(1) else int(m.group(0))


def median(values):
    values = [v for v in values if isinstance(v, (int, float))]
    return statistics.median(values) if values else None


def percentile(values, pct):
    values = sorted(values)
    if not values:
        return None
    return values[min(len(values) - 1, int(len(values) * pct / 100.0))]


def fmt(value, digits=1):
    if value is None or value == NA:
        return NA
    if isinstance(value, float):
        return "%.*f" % (digits, value)
    return str(value)


# ---------------------------------------------------------------- results files

def results_path(args, label):
    if not re.match(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$", label):
        raise Fail("label must be letters, digits, '.', '_' or '-'")
    return Path(args.results) / (label + ".json")


def load_label(args, label, must_exist=False):
    path = results_path(args, label)
    if not path.exists():
        if must_exist:
            raise Fail("no results for %r in %s" % (label, path.parent))
        return {"label": label, "bench": [], "idle": []}
    try:
        return json.loads(path.read_text())
    except ValueError:
        raise Fail("%s is not valid JSON" % path)


def save_label(args, adb, data):
    path = results_path(args, data["label"])
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".tmp")
    tmp.write_text(adb.scrub(json.dumps(data, indent=1)) + "\n")
    os.replace(tmp, path)
    return path


# ------------------------------------------------------------------------ state

PROPS = (
    "ro.build.version.release ro.build.type ro.build.id ro.lineage.version "
    "ro.product.device ro.config.low_ram ro.lmk.low ro.lmk.medium "
    "ro.lmk.critical ro.lmk.use_psi ro.lmk.swap_free_low_percentage "
    "dalvik.vm.heapgrowthlimit dalvik.vm.heapsize persist.sys.usap_pool_enabled "
    "debug.hwui.renderer debug.sf.latch_unsignaled"
).split()

CPU = "/sys/devices/system/cpu"
KGSL = "/sys/class/kgsl/kgsl-3d0"

STATE_NODES = [
    "/proc/version",
    "/sys/block/zram0/comp_algorithm", "/sys/block/zram0/disksize",
    "/sys/block/zram0/max_comp_streams", "/sys/block/zram0/mem_limit",
    "/proc/sys/vm/swappiness", "/proc/sys/vm/page-cluster",
    "/proc/sys/vm/min_free_kbytes", "/proc/sys/vm/extra_free_kbytes",
    CPU + "/online",
    CPU + "/cpu[0-9]/cpufreq/scaling_governor",
    CPU + "/cpu[0-9]/cpufreq/scaling_min_freq",
    CPU + "/cpu[0-9]/cpufreq/scaling_max_freq",
    CPU + "/cpu[04]/cpufreq/interactive/*",
    "/sys/module/cpu_boost/parameters/*",
    "/sys/module/msm_thermal/core_control/enabled",
    "/sys/module/lpm_levels/parameters/sleep_disabled",
    "/sys/module/lpm_levels/system/a5[37]/cpu[0-9]/retention/idle_enabled",
    "/sys/module/lpm_levels/system/a5[37]/*-l2-retention/idle_enabled",
    "/sys/block/mmcblk0/queue/scheduler", "/sys/block/mmcblk0/queue/read_ahead_kb",
    "/sys/block/dm-[0-9]/queue/read_ahead_kb",
    KGSL + "/devfreq/governor", KGSL + "/gpu_available_frequencies",
    KGSL + "/default_pwrlevel", KGSL + "/min_pwrlevel",
    KGSL + "/max_pwrlevel", KGSL + "/thermal_pwrlevel",
    "/sys/class/thermal/thermal_zone*/type",
]


def read_state(adb):
    nodes = adb.read(STATE_NODES)
    # /proc/version names the build user and host: keep them off disk.
    if "/proc/version" in nodes:
        nodes["/proc/version"] = re.sub(r"\([^()]*@[^()]*\)\s*", "",
                                        nodes["/proc/version"])
    out = adb.sh("; ".join('echo "@@%s"; getprop %s' % (p, p) for p in PROPS))
    return {"nodes": nodes, "props": {k: v for k, v in sections(out).items() if v}}


def print_state(state):
    nodes = state["nodes"]
    print("Kernel: %s" % nodes.get("/proc/version", NA))
    expected = [n for n in STATE_NODES if not re.search(r"[*\[]", n)]
    for key in sorted(set(nodes) | set(expected)):
        if key == "/proc/version" or "thermal_zone" in key:
            continue
        print("  %-70s %s" % (key, nodes.get(key, NA)))
    print("Thermal zones:")
    zones = [v for k, v in sorted(nodes.items()) if "thermal_zone" in k]
    print("  " + (", ".join(zones) or NA))
    print("Properties:")
    for p in PROPS:
        print("  %-45s %s" % (p, state["props"].get(p, NA)))


def cmd_state(args, adb):
    adb.check_root()
    print_state(read_state(adb))
    env = read_env(adb)
    print("Now: msm_therm %s C, hottest tsens %s C, thermally limited: %s"
          % (fmt(env["msm_therm"]), fmt(env["tsens_max"]),
             ", ".join(env["limits"]) or "no"))


# ----------------------------------------------------------- temperature/limits

def celsius(text):
    m = re.search(r"Result:\s*(-?\d+)", text or "")
    value = int(m.group(1)) if m else num(text)
    if value is None:
        return None
    return value / 1000.0 if abs(value) >= 1000 else float(value)


def read_env(adb):
    nodes = adb.read([
        "/sys/class/hwmon/hwmon*/device/msm_therm",
        "/sys/class/thermal/thermal_zone*/type",
        "/sys/class/thermal/thermal_zone*/temp",
        CPU + "/online",
        CPU + "/cpu[0-9]/cpufreq/scaling_max_freq",
        CPU + "/cpu[0-9]/cpufreq/cpuinfo_max_freq",
        KGSL + "/max_pwrlevel", KGSL + "/thermal_pwrlevel",
    ])
    msm, tsens, limits = None, [], []
    for key, value in nodes.items():
        if key.endswith("/msm_therm"):
            msm = celsius(value)
        elif key.endswith("/type") and value.startswith("tsens"):
            t = celsius(nodes.get(key[:-4] + "temp"))
            if t is not None:
                tsens.append(t)
    freqs = {}
    for n in range(8):
        base = "%s/cpu%d/cpufreq/" % (CPU, n)
        cur = num(nodes.get(base + "scaling_max_freq"))
        top = num(nodes.get(base + "cpuinfo_max_freq"))
        if cur is not None:
            freqs["cpu%d" % n] = cur
            if top is not None and cur < top:
                limits.append("cpu%d max %d<%d" % (n, cur, top))
    online = nodes.get(CPU + "/online")
    if online and online != "0-5":
        limits.append("cpus online %s" % online)
    gpu = num(nodes.get(KGSL + "/thermal_pwrlevel"))
    if gpu:
        limits.append("gpu thermal_pwrlevel %d" % gpu)
    return {"msm_therm": msm, "tsens_max": max(tsens) if tsens else None,
            "max_freq": freqs, "online": online, "limits": limits}


def wait_cool(adb, limit, timeout):
    start = time.monotonic()
    waited = 0.0
    while True:
        env = read_env(adb)
        temp = env["msm_therm"]
        if temp is None:
            print("  msm_therm is n/a: cannot wait for cooling")
            return {"waited_s": 0, "status": NA}
        if temp <= limit:
            return {"waited_s": round(waited), "status": "ok"}
        if max(waited, time.monotonic() - start) >= timeout:
            print("  still %.1f C after %d s: running anyway, round marked"
                  % (temp, timeout))
            return {"waited_s": round(waited), "status": "timeout"}
        print("  cooling: msm_therm %.1f C > %.1f C" % (temp, limit))
        time.sleep(10)
        waited += 10


# ------------------------------------------------------------------------- apps

MAIN = "-a android.intent.action.MAIN -c android.intent.category.LAUNCHER"


def resolve(adb, intent):
    """Return "package/activity" or None."""
    out = adb.sh("cmd package resolve-activity --brief %s" % intent)
    for line in reversed(out.strip().split("\n")):
        line = line.strip()
        if re.match(r"^[\w.]+/[\w.$]+$", line):
            # "android/...ResolverActivity" is the chooser, not an app.
            return None if line.startswith("android/") else line
    return None


def first_app(adb, candidates):
    for pkg in candidates:
        comp = resolve(adb, "%s %s" % (MAIN, pkg))
        if comp:
            return comp
    return None


def find_apps(adb):
    """Ordered {name: component}; the first four are the cold start set."""
    dial = resolve(adb, "-a android.intent.action.DIAL")
    web = resolve(adb, "-a android.intent.action.VIEW "
                       "-c android.intent.category.BROWSABLE -d http://example.com")
    # No clock, calendar or messaging: force-stop would drop their alarms.
    wanted = [
        ("settings", ["com.android.settings"]),
        ("dialer", ([dial.split("/")[0]] if dial else []) + ["com.android.dialer"]),
        ("camera", ["org.lineageos.lumiacamera"]),
        ("browser", ([web.split("/")[0]] if web else []) +
                    ["org.lineageos.jelly", "com.android.chrome"]),
        ("contacts", ["com.android.contacts"]),
        ("calculator", ["com.android.calculator2"]),
        ("gallery", ["com.android.gallery3d"]),
        ("files", ["com.android.documentsui"]),
    ]
    apps, notes = {}, []
    for name, candidates in wanted:
        comp = first_app(adb, candidates)
        if comp:
            apps[name] = comp
        elif name in ("settings", "dialer", "camera", "browser"):
            notes.append("%s: not installed, skipped" % name)
    home = resolve(adb, "-a android.intent.action.MAIN "
                        "-c android.intent.category.HOME")
    return apps, home.split("/")[0] if home else "com.android.launcher3", notes


def am_start(adb, component):
    """Parse "am start -W". TotalTime is None if the launch did not happen."""
    out = adb.sh("am start -W -n '%s'" % component, timeout=60)
    fields = dict(re.findall(r"^(Status|LaunchState|TotalTime|WaitTime): (\S+)",
                             out, re.M))
    ok = fields.get("Status") == "ok" and "Error" not in out
    return {"total": num(fields.get("TotalTime")) if ok else None,
            "state": fields.get("LaunchState", NA)}


def home(adb):
    adb.sh("input keyevent KEYCODE_HOME")
    time.sleep(SETTLE)


def cold_starts(adb, apps, launches):
    result = {}
    for name in ("settings", "dialer", "camera", "browser"):
        if name not in apps:
            continue
        comp = apps[name]
        pkg = comp.split("/")[0]
        times = []
        # One extra launch first, thrown away, to level the page cache.
        for i in range(launches + 1):
            adb.sh("am force-stop %s" % pkg)
            time.sleep(SETTLE)
            r = am_start(adb, comp)
            time.sleep(SETTLE)
            home(adb)
            if i and r["total"] is not None and r["state"] in ("COLD", NA):
                times.append(r["total"])
        adb.sh("am force-stop %s" % pkg)
        result[name] = {"times": times, "median": median(times),
                        "p90": percentile(times, 90)}
        print("  cold %-9s median %s ms, p90 %s ms (%d/%d)" % (
            name, fmt(median(times), 0), fmt(percentile(times, 90), 0),
            len(times), launches))
    return result


# ------------------------------------------------------------------ UI frames

def parse_framestats(text):
    """{(IntendedVsync, end): frame time in ms} from gfxinfo framestats."""
    frames = {}
    header = None
    inside = False
    for line in text.split("\n"):
        line = line.strip()
        if line == "---PROFILEDATA---":
            inside, header = not inside, None
            continue
        if not inside or not line:
            continue
        cols = line.rstrip(",").split(",")
        if header is None:
            header = {name: i for i, name in enumerate(cols)}
            continue
        try:
            if int(cols[header["Flags"]]) != 0:
                continue
            begin = int(cols[header["IntendedVsync"]])
            end = int(cols[header["FrameCompleted"]])
            if "GpuCompleted" in header:
                end = max(end, int(cols[header["GpuCompleted"]]))
        except (KeyError, IndexError, ValueError):
            continue
        if 0 < end - begin < 10 ** 10:
            frames[(begin, end)] = (end - begin) / 1e6
    return frames


def frame_summary(times):
    if len(times) < 20:
        return {"frames": len(times), "p50": None, "p90": None, "p95": None,
                "over16_pct": None}
    return {"frames": len(times),
            "p50": round(percentile(times, 50), 2),
            "p90": round(percentile(times, 90), 2),
            "p95": round(percentile(times, 95), 2),
            "over16_pct": round(100.0 * sum(t > 16.7 for t in times) /
                                len(times), 1)}


def ui_frames(adb, apps, launcher, iterations):
    out = adb.sh("wm size")
    m = re.findall(r"(\d+)x(\d+)", out)
    w, h = (int(m[-1][0]), int(m[-1][1])) if m else (1440, 2560)
    mid = w // 2

    def swipe(y1, y2, ms=250, wait=1.2):
        adb.sh("input swipe %d %d %d %d %d" % (mid, int(h * y1), mid,
                                               int(h * y2), ms))
        time.sleep(wait)

    packages = {"launcher": launcher, "settings": "com.android.settings",
                "systemui": "com.android.systemui"}
    frames = {name: {} for name in packages}
    home(adb)
    for i in range(iterations):
        for pkg in packages.values():
            adb.sh("dumpsys gfxinfo %s reset >/dev/null" % pkg)
        swipe(0.002, 0.7)                  # notification shade
        swipe(0.002, 0.7)                  # quick settings
        adb.sh("input keyevent KEYCODE_BACK; sleep 0.6; input keyevent KEYCODE_BACK")
        time.sleep(1.2)
        swipe(0.80, 0.30, 300, 1.5)        # all apps
        home(adb)
        if "settings" in apps:
            am_start(adb, apps["settings"])
            time.sleep(1.5)
            swipe(0.78, 0.25, 200, 1.0)
            swipe(0.25, 0.78, 200, 1.0)
            home(adb)
        # framestats keeps only about 120 frames per window: collect each time.
        for name, pkg in packages.items():
            text = adb.sh("dumpsys gfxinfo %s framestats" % pkg)
            frames[name].update(parse_framestats(text))
    result = {}
    for name in packages:
        result[name] = frame_summary(list(frames[name].values()))
        s = result[name]
        print("  ui %-9s %4d frames, p50 %s p90 %s p95 %s ms, >16.7 ms %s %%" % (
            name, s["frames"], fmt(s["p50"]), fmt(s["p90"]), fmt(s["p95"]),
            fmt(s["over16_pct"])))
    workload = {"iterations": iterations, "size": [w, h] if m else None,
                "launcher": launcher, "settings": apps.get("settings")}
    return result, workload


# --------------------------------------------------------------- memory load

MM_STAT = ("orig_bytes", "compr_bytes", "mem_used_bytes", "mem_limit",
           "mem_used_max", "zero_pages", "num_migrated")


def memory_counters(adb):
    nodes = adb.read(["/proc/vmstat", "/sys/block/zram0/mm_stat",
                      "/sys/block/zram0/compr_data_size",
                      "/sys/block/zram0/orig_data_size",
                      "/sys/block/zram0/mem_used_total"])
    vm = {}
    for line in nodes.get("/proc/vmstat", "").split("\n"):
        parts = line.split()
        if len(parts) != 2:
            continue
        key = parts[0]
        if key.startswith("pgscan_direct"):
            if key.endswith("throttle"):
                continue
            key = "pgscan_direct"
        elif key.startswith("allocstall"):
            key = "allocstall"
        elif key not in ("pgmajfault", "pswpin", "pswpout"):
            continue
        vm[key] = vm.get(key, 0) + int(parts[1])
    values = nodes.get("/sys/block/zram0/mm_stat", "").split()
    zram = {k: int(v) for k, v in zip(MM_STAT, values)}
    for node, key in (("compr_data_size", "compr_bytes"),
                      ("orig_data_size", "orig_bytes"),
                      ("mem_used_total", "mem_used_bytes")):
        v = num(nodes.get("/sys/block/zram0/" + node))
        if key not in zram and v is not None:
            zram[key] = v
    return vm, zram


def memory_load(adb, apps):
    names = list(apps)[:8]
    for name in names:
        adb.sh("am force-stop %s" % apps[name].split("/")[0])
    time.sleep(SETTLE)
    vm0, _ = memory_counters(adb)
    alive, checked, first_checked, second = [], 0, 0, {}
    for turn in (1, 2):
        for name in names:
            comp = apps[name]
            had = bool(adb.sh("pidof %s" % comp.split("/")[0]).strip())
            r = am_start(adb, comp)
            time.sleep(SETTLE)
            if r["total"] is None or r["state"] not in ("COLD", "WARM", "HOT", "RELAUNCH"):
                continue
            if turn == 1:
                first_checked += 1
            else:
                checked += 1
                second[name] = {"process": had, "state": r["state"]}
                if had and r["state"] != "COLD":
                    alive.append(name)
    vm1, zram = memory_counters(adb)
    home(adb)
    result = {"apps": len(names), "checked": checked,
              "first_pass_checked": first_checked,
              "alive": len(alive) if checked else None, "alive_apps": alive,
              "second_pass": second,
              "vmstat": {k: vm1[k] - vm0[k] for k in vm1 if k in vm0 and vm1[k] >= vm0[k]},
              "zram": zram}
    print("  memory: %s of %d apps still alive; %s" % (
        fmt(result["alive"]), checked,
        " ".join("%s=%d" % kv for kv in sorted(result["vmstat"].items())) or NA))
    return result


# ------------------------------------------------------------------ bench

class ScreenOn:
    """Keep the screen on for the run, then put both settings back."""

    KEYS = (("global", "stay_on_while_plugged_in", "15"),
            ("system", "screen_off_timeout", "1800000"))

    def __init__(self, args, adb):
        self.adb = adb
        # Kept on disk so that a run that lost adb can be undone by the next.
        self.pending = Path(args.results) / ".pending_restore.json"

    def __enter__(self):
        if self.pending.exists():
            self.restore(json.loads(self.pending.read_text()))
        old = []
        for space, key, _ in self.KEYS:
            old.append([space, key,
                        self.adb.sh("settings get %s %s" % (space, key)).strip()])
        self.pending.parent.mkdir(parents=True, exist_ok=True)
        self.pending.write_text(json.dumps(old))
        self.old = old
        for space, key, value in self.KEYS:
            self.adb.sh("settings put %s %s %s" % (space, key, value))
        return self

    def restore(self, old):
        for space, key, value in old:
            if value in ("", "null"):
                self.adb.sh("settings delete %s %s" % (space, key))
            elif re.match(r"^\d+$", value):
                self.adb.sh("settings put %s %s %s" % (space, key, value))
        self.pending.unlink()

    def __exit__(self, *exc):
        try:
            self.restore(self.old)
        except AdbError:
            print("WARNING: could not restore screen settings. The next bench run "
                  "does it, or by hand:", file=sys.stderr)
            for space, key, value in self.old:
                print("  adb shell settings %s %s %s %s" % (
                    "delete" if value in ("", "null") else "put", space, key,
                    "" if value in ("", "null") else value), file=sys.stderr)
        return False


# These move by themselves (boost, thermal), so they are not "a setting".
VOLATILE = re.compile(r"scaling_(min|max)_freq|thermal_pwrlevel|cpu/online")


def settings_of(state):
    return {g: {k: v for k, v in state[g].items() if not VOLATILE.search(k)}
            for g in ("nodes", "props")}


def cmd_bench(args, adb):
    data = load_label(args, args.label)
    adb.check_root()
    if args.rounds < 1:
        raise Fail("--rounds must be at least 1")
    if args.rounds < 3:
        print("NOTE: fewer than 3 rounds cannot show a difference in 'compare'.")
    with ScreenOn(args, adb):
        adb.sh("input keyevent KEYCODE_WAKEUP; wm dismiss-keyguard")
        time.sleep(SETTLE)
        if "mDreamingLockscreen=true" in adb.sh("dumpsys window policy; dumpsys window"):
            raise Fail("the lock screen is still up: unlock the phone (or set "
                       "screen lock to None) and run again")
        apps, launcher, notes = find_apps(adb)
        for note in notes:
            print("NOTE: " + note)
        if not apps:
            raise Fail("no app could be resolved")
        state = read_state(adb)
        if data["bench"] and (settings_of(data["bench"][-1]["state"]) !=
                              settings_of(state)):
            print("WARNING: settings differ from the earlier rounds of this "
                  "label. Use a new label for a new configuration.")
        for i in range(args.rounds):
            print("Round %d/%d" % (i + 1, args.rounds))
            home(adb)
            cool = wait_cool(adb, args.cool_to, args.cool_timeout)
            entry = {"time": time.strftime("%Y-%m-%d %H:%M:%S"),
                     "state": state, "cooling": cool, "notes": notes,
                     "apps": apps, "before": read_env(adb)}
            entry["launch"] = cold_starts(adb, apps, args.launches)
            entry["ui"], entry["ui_workload"] = ui_frames(
                adb, apps, launcher, args.ui_iterations)
            entry["memory"] = memory_load(adb, apps)
            entry["after"] = read_env(adb)
            limits = entry["before"]["limits"] + entry["after"]["limits"]
            print("  msm_therm %s -> %s C%s" % (
                fmt(entry["before"]["msm_therm"]),
                fmt(entry["after"]["msm_therm"]),
                "; THERMALLY LIMITED: " + "; ".join(sorted(set(limits)))
                if limits else ""))
            data["bench"].append(entry)
            path = save_label(args, adb, data)
    print("Saved %s (%d rounds)" % (path, len(data["bench"])))


# ------------------------------------------------------------------- idle

def cmd_idle_start(args, adb):
    results_path(args, args.label)
    adb.check_root()
    if adb.sh('p=$(cat %s/pid 2>/dev/null); [ -n "$p" ] && grep -q idle_snapshot '
              '/proc/$p/cmdline 2>/dev/null && echo running' % DEVICE_DIR).strip():
        raise Fail("an idle measurement is already running: 'idle stop' first")
    if not adb.sh("cat /sys/class/power_supply/usb/present 2>/dev/null").strip():
        raise Fail("cannot read /sys/class/power_supply/usb/present, so unplug "
                   "cannot be detected")
    adb.sh("mkdir -p {d} && rm -f {d}/start.txt {d}/end.txt {d}/later1.txt "
           "{d}/later2.txt {d}/pid".format(d=DEVICE_DIR))
    adb.run("push", str(HERE / "idle_snapshot.sh"), DEVICE_DIR + "/")
    adb.sh("echo '%s %s' > %s/label" % (args.label, args.hours, DEVICE_DIR))
    adb.sh("setsid nohup sh {d}/idle_snapshot.sh run </dev/null >{d}/log 2>&1 &"
           .format(d=DEVICE_DIR))
    time.sleep(SETTLE)
    if not adb.sh("cat %s/pid 2>/dev/null" % DEVICE_DIR).strip():
        raise Fail("the on-device script did not start")
    print("Waiting on the phone for the cable to be pulled.\n"
          " 1. Unplug now, then press the power button to turn the screen off.\n"
          " 2. Do not touch the phone for %g h.\n"
          " 3. Plug in and at once run: talkman_perf.py idle stop\n"
          "The baseline is taken about 35 s after unplugging." % args.hours)


def parse_wakeup_sources(text):
    """Kernel 3.10 drivers/base/power/wakeup.c: name and nine numbers."""
    sources = {}
    for line in text.split("\n"):
        parts = line.split()
        if len(parts) < 10:
            continue
        try:
            v = [int(x) for x in parts[-9:]]
        except ValueError:
            continue
        name = " ".join(parts[:-9])
        s = sources.setdefault(name, dict.fromkeys(
            ("active", "events", "wakeups", "total_ms", "prevent_ms"), 0))
        s["active"] += v[0]
        s["events"] += v[1]
        s["wakeups"] += v[2]
        s["total_ms"] += v[5]
        s["prevent_ms"] += v[8]
    return sources


def parse_snapshot(text):
    s = sections(text)
    if "done" not in s:
        return None
    mono = re.search(r"now at (\d+) nsecs", s.get("monotonic", ""))
    rpm = dict((m.group(1), int(m.group(2))) for m in re.finditer(
        r"RPM Mode:(\S+)\s+count:\s*(\d+)", s.get("rpm_stats", "")))
    suspend = {}
    for key in ("success", "fail"):
        m = re.search(r"^%s: (\d+)" % key, s.get("suspend_stats", ""), re.M)
        if m:
            suspend[key] = int(m.group(1))
    return {
        "uptime": num((s.get("uptime", "").split() or [""])[0]),
        "monotonic": int(mono.group(1)) / 1e9 if mono else None,
        "epoch": num(s.get("epoch")),
        "boot_id": s.get("boot_id"),
        "charge": charge_of(s),
        "capacity": num(s.get("battery/capacity") or s.get("bms/capacity")),
        "status": s.get("battery/status") or NA,
        "wakeup_count": num(s.get("wakeup_count")),
        "suspend": suspend,
        "rpm": rpm,
        "sources": parse_wakeup_sources(s.get("wakeup_sources", "")),
        "airplane": s.get("airplane") or NA,
        "wifi": s.get("wifi") or NA,
    }


def charge_of(s):
    # battery/charge_counter is the coulomb counter (CHARGE_NOW_RAW of the
    # fuel gauge); bms/charge_now is a learning value and is not used.
    out = {}
    for supply in ("battery", "bms"):
        v = num(s.get(supply + "/charge_counter"))
        if v is not None and v > 0:
            out[supply] = v
    return out


def analyse_idle(start, end, later, warnings):
    if start["boot_id"] != end["boot_id"]:
        raise Fail("the phone rebooted during the run: no result")
    if start["uptime"] is None or end["uptime"] is None:
        raise Fail("/proc/uptime unreadable in a snapshot")
    seconds = end["uptime"] - start["uptime"]
    if seconds <= 0:
        raise Fail("the run has no length")
    r = {"hours": round(seconds / 3600.0, 3), "mA": None, "awake_pct": None,
         "airplane": start["airplane"], "wifi": start["wifi"],
         "capacity_start": start["capacity"], "capacity_end": end["capacity"]}
    for supply in ("battery", "bms"):
        if supply in start["charge"] and supply in end["charge"]:
            last = min([end["charge"][supply]] +
                       [c[supply] for c in later if supply in c])
            used = (start["charge"][supply] - last) / 1000.0
            r.update(used_mAh=round(used, 2), source=supply + "/charge_counter",
                     mA=round(used / (seconds / 3600.0), 1))
            break
    else:
        warnings.append("no charge_counter: current is n/a")
    if start["monotonic"] is not None and end["monotonic"] is not None:
        awake = (end["monotonic"] - start["monotonic"]) / seconds
        r["awake_pct"] = round(100.0 * min(1.0, max(0.0, awake)), 1)
    a, b = start["wakeup_count"], end["wakeup_count"]
    r["wakeup_count"] = b - a if a is not None and b is not None else None
    for group in ("suspend", "rpm"):
        r[group] = {k: end[group][k] - start[group][k]
                    for k in end[group] if k in start[group]}
    deltas = []
    for name, e in end["sources"].items():
        s = start["sources"].get(name, {})
        d = {k: e[k] - s.get(k, 0) for k in e}
        if d["active"] or d["events"] or d["total_ms"]:
            deltas.append(dict(name=name, **d))
    r["top_by_count"] = sorted(deltas, key=lambda d: (-d["events"], -d["active"]))[:12]
    r["top_by_time"] = sorted(deltas, key=lambda d: -d["total_ms"])[:12]
    if seconds < 3600:
        warnings.append("run shorter than 1 hour: the figure is rough")
    if r["mA"] is not None and r["mA"] < 0:
        warnings.append("charge went UP: it was charging, mA is not valid")
    if "Charging" == start["status"]:
        warnings.append("battery was charging at the baseline")
    if (start["capacity"] or 0) >= 98:
        warnings.append("started near full: the gauge resets its counter in "
                        "constant-voltage charging, start at 90 % or less")
    return r


def charging_time(adb, after_epoch):
    """Seconds since power came back, from the event log; None if unknown."""
    out = adb.sh("date +%s; logcat -b events -d -v epoch -s battery_status")
    lines = out.strip().split("\n")
    now = num(lines[0]) if lines else None
    plugged_at = None
    for line in lines[1:]:
        m = re.match(r"\s*(\d+)\.\d+\s.*battery_status\s*:\s*\[\d+,\d+,\d+,(\d+),", line)
        if not m or int(m.group(1)) <= after_epoch:
            continue
        if int(m.group(2)):
            plugged_at = plugged_at or int(m.group(1))
        else:
            plugged_at = None
    return now - plugged_at if now and plugged_at else None


def cmd_idle_stop(args, adb):
    adb.check_root()
    d = DEVICE_DIR
    info = adb.sh("cat %s/label 2>/dev/null" % d).split()
    if not info:
        raise Fail("no idle measurement found on the phone")
    label = info[0]
    # Stop the script unless it is still taking its later samples.
    adb.sh('p=$(cat %s/pid 2>/dev/null); if [ -f %s/end.txt ]; then '
                      'n=0; while [ $n -lt 40 ] && grep -q idle_snapshot '
                      '/proc/$p/cmdline 2>/dev/null; do sleep 1; n=$((n+1)); done; '
                      'fi; grep -q idle_snapshot /proc/$p/cmdline 2>/dev/null && '
                      'kill $p; l=$(cat %s/logcat_pid 2>/dev/null); grep -q logcat '
                      '/proc/$l/cmdline 2>/dev/null && kill $l; echo stopped'
                      % (d, d, d), timeout=90)
    start = parse_snapshot(adb.sh("cat %s/start.txt 2>/dev/null" % d))
    if not start:
        adb.sh("rm -rf %s" % d)
        raise Fail("no baseline was taken (cable not pulled, or stopped within "
                   "35 s): nothing to report")
    warnings = []
    end = parse_snapshot(adb.sh("cat %s/end.txt 2>/dev/null" % d))
    later = []
    if end:
        for name in ("later1", "later2"):
            text = adb.sh("cat %s/%s.txt 2>/dev/null" % (d, name))
            later.append(charge_of(sections(text)))
    else:
        adb.sh("sh %s/idle_snapshot.sh snap %s/end.txt" % (d, d))
        end = parse_snapshot(adb.sh("cat %s/end.txt 2>/dev/null" % d))
        if not end:
            raise Fail("could not take the end snapshot; run 'idle stop' again")
        secs = charging_time(adb, start["epoch"] or 0)
        warnings.append(
            "no snapshot at plug-in: end taken now, %s" % (
                "after %d s of charging (mA is too LOW by that much)" % secs
                if secs is not None else
                "time on charge unknown (if it was plugged in, mA is too low)"))
    run = analyse_idle(start, end, later, warnings)
    run["time"] = time.strftime("%Y-%m-%d %H:%M:%S")
    run["warnings"] = warnings
    data = load_label(args, label)
    data["idle"].append(run)
    path = save_label(args, adb, data)
    adb.sh("rm -rf %s" % d)
    print_idle(label, run)
    print("Saved %s" % path)


def print_idle(label, r):
    print("Standby %r: %.2f h, average %s mA, awake %s %% (airplane %s, wifi %s)"
          % (label, r["hours"], fmt(r["mA"]), fmt(r["awake_pct"]),
             r["airplane"], r["wifi"]))
    print("  battery %s %% -> %s %%, wakeup_count %s, suspends %s, RPM sleeps %s"
          % (fmt(r["capacity_start"]), fmt(r["capacity_end"]),
             fmt(r["wakeup_count"]), r["suspend"] or NA, r["rpm"] or NA))
    for title, key in (("by events", "top_by_count"), ("by time held", "top_by_time")):
        print("  Top wakeup sources %s:" % title)
        for s in r[key]:
            print("    %-32s events %8d  activations %8d  wakeups %6d  %9.1f s"
                  % (s["name"], s["events"], s["active"], s["wakeups"],
                     s["total_ms"] / 1000.0))
        if not r[key]:
            print("    n/a")
    for w in r["warnings"]:
        print("  WARNING: " + w)


# ----------------------------------------------------------------- compare

def memory_comparable(entries_a, entries_b):
    """Require the same complete, ordered component workload in every round."""
    if not entries_a or not entries_b:
        return False
    reference = None
    for entry in list(entries_a) + list(entries_b):
        workload = tuple(list(entry.get("apps", {}).items())[:8])
        mem = entry.get("memory", {})
        if not workload or any(mem.get(key) != len(workload) for key in
                               ("apps", "first_pass_checked", "checked")):
            return False
        if reference is None:
            reference = workload
        elif workload != reference:
            return False
    return True


def bench_metrics(entry, include_memory=True):
    """{metric: (value, direction)}; -1 lower is better, 1 higher, 0 neither."""
    m = {}
    for app, v in entry.get("launch", {}).items():
        m["cold start %s median ms" % app] = (v.get("median"), -1)
        m["cold start %s p90 ms" % app] = (v.get("p90"), -1)
    for name, v in entry.get("ui", {}).items():
        for key in ("p50", "p90", "p95", "over16_pct"):
            m["ui %s %s" % (name, key)] = (v.get(key), -1)
    if include_memory:
        mem = entry.get("memory", {})
        m["apps alive on return"] = (mem.get("alive"), 1)
        for key, v in mem.get("vmstat", {}).items():
            m["vmstat " + key] = (v, -1)
        for key in ("orig_bytes", "compr_bytes", "mem_used_bytes"):
            m["zram " + key] = (mem.get("zram", {}).get(key), 0)
    for when in ("before", "after"):
        m["msm_therm %s C" % when] = (entry.get(when, {}).get("msm_therm"), 0)
    return m


def idle_metrics(run):
    # Keep raw samples and warnings in the result file, but do not let an
    # invalid coulomb-counter measurement count as an apparent improvement.
    # The warning prefixes are also present in previously saved results.
    current = run.get("mA")
    invalid = ("charge went UP:", "battery was charging at the baseline",
               "started near full:", "no snapshot at plug-in:")
    if (not isinstance(current, (int, float)) or not 0 <= current < float("inf") or
            any(w.startswith(invalid) for w in run.get("warnings", []))):
        current = None
    return {"standby mA": (current, -1),
            "standby awake %": (run.get("awake_pct"), -1),
            "standby wakeups/h": (
                round(run["wakeup_count"] / run["hours"], 1)
                if run.get("wakeup_count") is not None and run.get("hours")
                else None, -1)}


def verdict(a, b, direction):
    if min(len(a), len(b)) < 3:
        return "too few rounds"
    if max(a) >= min(b) and max(b) >= min(a):
        return "no clear difference"
    up = min(b) > max(a)
    if not direction:
        return "B higher" if up else "B lower"
    return "B better" if up == (direction > 0) else "B worse"


def compare_rows(entries_a, entries_b, extract):
    def collect(entries):
        out = {}
        for e in entries:
            for key, (value, direction) in extract(e).items():
                item = out.setdefault(key, ([], direction))
                if value is not None:
                    item[0].append(value)
        return out
    a, b = collect(entries_a), collect(entries_b)
    rows = []
    for key in list(a) + [k for k in b if k not in a]:
        va, direction = a.get(key, ([], 0))
        vb, direction = b.get(key, ([], direction))
        ma, mb = median(va), median(vb)
        diff = mb - ma if va and vb else None
        rows.append((key, ma, len(va), mb, len(vb), diff,
                     verdict(va, vb, direction) if va and vb else NA))
    return rows


def ui_workload_warning(entries):
    """Only compare UI metrics collected with matching recorded workloads."""
    seen = []
    for entry in entries:
        if not any(v.get(k) is not None for v in entry.get("ui", {}).values()
                   for k in ("p50", "p90", "p95", "over16_pct")):
            continue
        w = entry.get("ui_workload")
        if (not isinstance(w, dict) or not w.get("size") or
                not w.get("iterations") or not w.get("launcher") or "settings" not in w):
            return "UI workload unverified"
        seen.append(w)
    if seen and any(w != seen[0] for w in seen[1:]):
        return "different UI workloads"
    return None


def cmd_compare(args, adb):
    a = load_label(args, args.a, True)
    b = load_label(args, args.b, True)
    print("A = %s, B = %s (median of rounds)" % (args.a, args.b))
    compare_memory = memory_comparable(a["bench"], b["bench"])
    if not compare_memory and (a["bench"] or b["bench"]):
        print("WARNING: memory metrics omitted: workloads differ or launches are incomplete/unverified")
    rows = (compare_rows(a["bench"], b["bench"],
                         lambda entry: bench_metrics(entry, compare_memory)) +
            compare_rows(a["idle"], b["idle"], idle_metrics))
    if not rows:
        raise Fail("nothing to compare")
    print("%-34s %14s %3s %14s %3s %14s  %s" % (
        "metric", "A", "n", "B", "n", "B - A", "verdict"))
    ui_warning = ui_workload_warning(a["bench"] + b["bench"])
    for key, ma, na, mb, nb, diff, v in rows:
        if key.startswith("ui ") and na and nb and ui_warning:
            v = ui_warning
        print("%-34s %14s %3d %14s %3d %14s  %s" % (
            key, fmt(ma), na, fmt(mb), nb, fmt(diff), v))
    for name, data in ((args.a, a), (args.b, b)):
        hot = sum(bool(e["before"]["limits"] or e["after"]["limits"] or
                       e["cooling"]["status"] == "timeout") for e in data["bench"])
        if hot:
            print("WARNING: %s: %d of %d rounds thermally limited or not cooled"
                  % (name, hot, len(data["bench"])))
        for run in data["idle"]:
            for w in run["warnings"]:
                print("WARNING: %s standby: %s" % (name, w))
    if a["bench"] and b["bench"]:
        sa, sb = (settings_of(d["bench"][-1]["state"]) for d in (a, b))
        print("Settings that differ:")
        found = False
        for group in ("nodes", "props"):
            for key in sorted(set(sa[group]) | set(sb[group])):
                x, y = sa[group].get(key, NA), sb[group].get(key, NA)
                if x != y:
                    found = True
                    print("  %s: %s -> %s" % (key, x, y))
        if not found:
            print("  none seen")


# -------------------------------------------------------------------- main

def parser():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("-s", "--serial", help="adb serial (never stored or printed)")
    p.add_argument("--adb", default="adb", help="adb executable")
    p.add_argument("--results", default=str(HERE / "results"))
    sub = p.add_subparsers(dest="command", required=True)
    b = sub.add_parser("bench")
    b.add_argument("label")
    b.add_argument("--rounds", type=int, default=3)
    b.add_argument("--launches", type=int, default=5, help="cold starts per app per round")
    b.add_argument("--ui-iterations", type=int, default=3)
    b.add_argument("--cool-to", type=float, default=40.0, help="msm_therm, C")
    b.add_argument("--cool-timeout", type=int, default=900, help="seconds")
    b.set_defaults(func=cmd_bench)
    i = sub.add_parser("idle").add_subparsers(dest="action", required=True)
    s = i.add_parser("start")
    s.add_argument("label")
    s.add_argument("--hours", type=float, default=8.0, help="planned length")
    s.set_defaults(func=cmd_idle_start)
    i.add_parser("stop").set_defaults(func=cmd_idle_stop)
    c = sub.add_parser("compare")
    c.add_argument("a")
    c.add_argument("b")
    c.set_defaults(func=cmd_compare)
    sub.add_parser("state").set_defaults(func=cmd_state)
    return p


def main(argv=None):
    args = parser().parse_args(argv)
    adb = Adb(args.adb, args.serial)
    try:
        args.func(args, adb)
    except Fail as e:
        print("error: %s" % adb.scrub(str(e)), file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("interrupted", file=sys.stderr)
        return 130
    return 0


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    sys.exit(main())
