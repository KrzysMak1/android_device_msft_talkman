# talkman_haptics: vibrator settings by touch

**Status: not yet run on a phone.** It was tested only against a fake `adb`.

Needs Python 3 on the PC and `adb`. Run from this folder with the phone in your hand.

    ./talkman_haptics.py            # tune: pulse length, hold level, kick time
    ./talkman_haptics.py effects    # play every effect and ask if it was felt
    ./talkman_haptics.py restore    # motor off, default level
    ./talkman_haptics.py -s SERIAL tune

**Rights.** `tune` and `restore` write `/sys/class/timed_output/vibrator`, so
they need root: `adb root` on a userdebug build, or `--su` on a rooted phone.
`effects` needs only adb; it goes through the framework and the vibrator HAL
(`cmd vibrator_manager`), so turn touch feedback on in Settings.

`tune` never writes more than 2300 mV, puts the default level back when it
ends or on Ctrl+C, and prints the `ro.vendor.talkman.vib.*` values to set.
It works on the 19.1 and the 24.0 builds. Do not use the phone while it runs:
a vibration from the system changes the level under test.

Tests: `python3 -B -m unittest -v test_talkman_haptics`
