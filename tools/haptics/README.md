# talkman_haptics: check every vibrator effect by touch

**Status: not yet run on a phone.** It was tested only against a fake `adb`.

Needs Python 3 on the PC and `adb`. Run from this folder with the phone in your
hand and touch feedback on in Settings:

    ./talkman_haptics.py
    ./talkman_haptics.py -s SERIAL

It plays every effect through the framework and the vibrator HAL
(`cmd vibrator_manager`) and asks whether it was felt. No root, no sysfs writes.

The drive levels come from the Windows driver (vibrator/VibratorCore.h). The
HAL reads these optional build properties: `ro.vendor.talkman.vib.kick_ms`
(0..30, default 20, 0 turns the overdrive off), `min_pulse_ms` (0..100, default
20), `effect_scale_pct` (50..200, default 100) and `legacy` (the old 19.1
behaviour). `persist.vendor.vibrator.talkman.safebrake` (`1` or `true`, off by
default) keeps the brake of the motor off the overdrive level. The HAL reads
all of them when it starts. The levels were not felt on a phone, and the HAL is
NOT 1:1 with Windows.

Tests: `python3 -B -m unittest -v test_talkman_haptics`
