#!/usr/bin/env python3
"""Find the vibrator settings of the Lumia 950 (talkman) by touch.

Runs on the PC, talks to the phone over adb. Works with the LineageOS 19.1 and
24.0 builds. Standard library only. See README.md.
"""

import argparse
import shlex
import signal
import subprocess
import sys

NODES = "/sys/class/timed_output/vibrator"
PROP = "ro.vendor.talkman.vib."
SERVICES = ("vendor.vibrator-1-3", "vendor.vibrator-talkman")

MAX_MV = 2300  # the designed peak of the motor; vtg_max is never used
STEP_MV = 116  # PMIC register step
PULSES_MS = (10, 15, 20, 25, 30, 35, 40, 50, 60, 80, 100)
LEVELS_MV = tuple(range(8 * STEP_MV, 19 * STEP_MV + 1, STEP_MV))  # 928..2204
KICKS_MS = (10, 20, 30, 40, 50, 75, 100, 150, 200)
HOLD_MS = 1000

EFFECTS = (
    (2, "tick"), (21, "texture tick"), (4, "pop"), (0, "click"),
    (5, "heavy click"), (3, "thud"), (1, "double click"),
)


class Fail(Exception):
    pass


class Quit(Exception):
    pass


class Adb:
    def __init__(self, exe="adb", serial=None, su=False):
        self.base = [exe] + (["-s", serial] if serial else [])
        self.su = su

    def sh(self, command, root=True):
        if root and self.su:
            command = "su -c " + shlex.quote(command)
        try:
            p = subprocess.run(self.base + ["shell", command], capture_output=True,
                               text=True, errors="replace", timeout=60)
        except FileNotFoundError:
            raise Fail("adb not found (use --adb PATH)")
        except subprocess.TimeoutExpired:
            raise Fail("adb timed out")
        if p.returncode:
            lines = (p.stderr or p.stdout).strip().splitlines()
            raise Fail("adb shell failed: %s" % (lines[0][:120] if lines else p.returncode))
        return p.stdout.replace("\r\n", "\n").strip()


class Motor:
    def __init__(self, adb):
        self.adb = adb
        if adb.sh("id -u") != "0":
            raise Fail("root is needed to write %s: run 'adb root' first "
                       "(userdebug build, Rooted debugging), or use --su." % NODES)
        self.adb.sh("test -w %s/enable && test -w %s/vtg_level" % (NODES, NODES))
        text = adb.sh("cat %s/vtg_default" % NODES)
        default = int(text) if text.isdigit() else 0
        self.default = min(default, MAX_MV) if default >= STEP_MV else MAX_MV

    def pulse(self, ms):
        self.adb.sh("echo %d > %s/vtg_level && echo %d > %s/enable && sleep 1"
                    % (self.default, NODES, ms, NODES))

    def kick_and_hold(self, kick_ms, level):
        level = min(level, self.default)
        self.adb.sh("echo %d > %s/vtg_level && echo %d > %s/enable && sleep %.3f && "
                    "echo %d > %s/vtg_level && sleep %.1f"
                    % (self.default, NODES, kick_ms + HOLD_MS, NODES, kick_ms / 1000,
                       level, NODES, HOLD_MS / 1000 + 0.5))

    def restore(self):
        self.adb.sh("echo 0 > %s/enable; echo %d > %s/vtg_level"
                    % (NODES, self.default, NODES))


def ask(question, ask_input):
    """True for yes, False for no, None to play it again."""
    while True:
        try:
            answer = ask_input(question + " [y/n, r = again, q = quit] ").strip().lower()
        except EOFError:
            raise Quit()
        if answer in ("y", "yes"):
            return True
        if answer in ("n", "no"):
            return False
        if answer == "r":
            return None
        if answer == "q":
            raise Quit()


def first_felt(values, play, question, ask_input, out):
    for value in values:
        felt = None
        while felt is None:
            out("  playing %d ..." % value)
            play(value)
            felt = ask(question, ask_input)
        if felt:
            return value
    return None


def tune(motor, ask_input=input, out=print):
    out("Hold the phone in your hand, the same way every time.")
    result = {}

    out("\n1. Shortest pulse (ms) at full level")
    pulse = first_felt(PULSES_MS, motor.pulse, "Felt it?", ask_input, out)
    if pulse is None:
        raise Fail("no pulse was felt: check the motor before tuning")
    result["min_pulse_ms"] = pulse

    out("\n2. Lowest level (mV) that keeps the motor running")
    out("Each try starts with a short kick. Answer y only if the buzz then goes on "
        "for about a second.")
    level = first_felt([v for v in LEVELS_MV if v <= motor.default],
                       lambda mv: motor.kick_and_hold(100, mv),
                       "Did it keep buzzing?", ask_input, out)
    if level is None:
        raise Fail("the motor did not keep running at any level")
    # One step above the edge: a cold or worn motor needs more.
    hold = min(level + STEP_MV, motor.default // STEP_MV * STEP_MV)
    result["hold_mv"] = hold

    out("\n3. Shortest kick (ms) before the level %d mV" % hold)
    kick = first_felt(KICKS_MS, lambda ms: motor.kick_and_hold(ms, hold),
                      "Did it keep buzzing?", ask_input, out)
    if kick is None:
        out("No kick time worked; keeping the default.")
    else:
        result["kick_ms"] = min(kick + 10, 200)
    return result


def report(result, adb, out=print):
    out("\nValues for this phone:")
    for name, value in result.items():
        out("  %s%s=%d" % (PROP, name, value))
    service = SERVICES[0]
    for candidate in SERVICES:
        try:
            if adb.sh("getprop init.svc.%s" % candidate, root=False):
                service = candidate
        except Fail:
            break
    out("\nTry them until the next reboot (works once per boot, root needed):")
    for name, value in result.items():
        out("  adb shell setprop %s%s %d" % (PROP, name, value))
    out("  adb shell 'stop %s; start %s'" % (service, service))
    out("To keep them, add to device.mk and rebuild:")
    for name, value in result.items():
        out("  PRODUCT_VENDOR_PROPERTIES += %s%s=%d" % (PROP, name, value))


def effects(adb, ask_input=input, out=print):
    """Plays every effect through the framework and the HAL. No root needed."""
    out("Touch feedback has to be on in Settings.")
    missed = []
    for number, name in EFFECTS:
        felt = None
        while felt is None:
            out("  %s ..." % name)
            adb.sh("cmd vibrator_manager synced -f -d talkman_haptics prebaked %d && sleep 1"
                   % number, root=False)
            felt = ask("Felt it?", ask_input)
        if not felt:
            missed.append(name)
    out("Not felt: %s" % (", ".join(missed) if missed else "none"))
    return missed


def _interrupt(signum, frame):
    raise KeyboardInterrupt


def main(argv=None, ask_input=input, out=print):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", nargs="?", default="tune",
                        choices=("tune", "effects", "restore"))
    parser.add_argument("-s", "--serial")
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--su", action="store_true", help="get root with 'su -c'")
    args = parser.parse_args(argv)
    adb = Adb(args.adb, args.serial, args.su)
    motor = None
    signal.signal(signal.SIGTERM, _interrupt)
    try:
        if args.command == "effects":
            effects(adb, ask_input, out)
            return 0
        motor = Motor(adb)
        if args.command == "tune":
            report(tune(motor, ask_input, out), adb, out)
        return 0
    except (Quit, KeyboardInterrupt):
        out("\nStopped.")
        return 130
    except Fail as error:
        print("talkman_haptics: %s" % error, file=sys.stderr)
        return 1
    finally:
        if motor is not None:
            # A second Ctrl+C must not leave a test level behind.
            previous = signal.signal(signal.SIGINT, signal.SIG_IGN)
            try:
                motor.restore()
            except Fail as error:
                print("talkman_haptics: the level was not restored (%s). Reconnect and run "
                      "'talkman_haptics.py restore', or reboot." % error, file=sys.stderr)
            finally:
                signal.signal(signal.SIGINT, previous)


if __name__ == "__main__":
    sys.exit(main())
