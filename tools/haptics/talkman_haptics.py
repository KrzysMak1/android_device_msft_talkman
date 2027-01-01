#!/usr/bin/env python3
"""Play every vibrator effect of the Lumia 950 (talkman) and note which were felt.

Runs on the PC, talks to the phone over adb. It goes through the framework and
the vibrator HAL, needs no root and writes nothing to sysfs. See README.md.
"""

import argparse
import subprocess
import sys

EFFECTS = (
    (2, "tick"), (21, "texture tick"), (4, "pop"), (0, "click"),
    (5, "heavy click"), (3, "thud"), (1, "double click"),
)


class Fail(Exception):
    pass


class Quit(Exception):
    pass


class Adb:
    def __init__(self, exe="adb", serial=None):
        self.base = [exe] + (["-s", serial] if serial else [])

    def sh(self, command):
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
        return p.stdout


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


def effects(adb, ask_input=input, out=print):
    out("Touch feedback has to be on in Settings.")
    missed = []
    for number, name in EFFECTS:
        felt = None
        while felt is None:
            out("  %s ..." % name)
            adb.sh("cmd vibrator_manager synced -f -d talkman_haptics prebaked %d && sleep 1"
                   % number)
            felt = ask("Felt it?", ask_input)
        if not felt:
            missed.append(name)
    out("Not felt: %s" % (", ".join(missed) if missed else "none"))
    return missed


def main(argv=None, ask_input=input, out=print):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-s", "--serial")
    parser.add_argument("--adb", default="adb")
    args = parser.parse_args(argv)
    try:
        effects(Adb(args.adb, args.serial), ask_input, out)
        return 0
    except (Quit, KeyboardInterrupt):
        out("\nStopped.")
        return 130
    except Fail as error:
        print("talkman_haptics: %s" % error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
