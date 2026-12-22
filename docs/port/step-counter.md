# Step counter: port from 19.1 to 24

Status: ported and checked with host tests only. No Android build has been made
and nothing has run on a phone, on 19.1 or on 24. It is off by default.

The motion sensor's own processor (DMP) counts steps; the AP sensors HAL lists
a standard `TYPE_STEP_COUNTER` sensor. See `sensors/README.md`.

## What was ported

From 19.1 commits 49d25017 and 086ce30d:

- `sensors/talkman_steps.{c,h}`, `talkman_steps_probe.c`, the HAL integration
  and the host tests;
- `sensors/Android.mk`: the extra source file and the `talkman-steps-probe`
  module (not part of the ROM image);
- sepolicy: `persist.vendor.sensors.talkman.steps`, readable by `system_server`
  and `hal_sensors_default`.

The third 19.1 commit (3b1110de, stop declaring step features) needed nothing:
this tree does not declare them.

## What differs from 19.1

- The HAL keeps this tree's raw AK09912 confidence (LOW or UNRELIABLE).
- There is no `extract/` directory here; `tools/extract-talkman-dmp.py` does
  the one cutting step, and `device.mk` installs the result if it exists.
- Two fixes made during review, also wanted on 19.1:
  - accelerometer and gyroscope samples are not reported for 50 ms after the
    counter feature resets or reconfigures the chip;
  - a reload of the DMP writes the current step total into it instead of 0, so
    a HAL restart does not report fewer steps than before.

## Getting the DMP image

It is Microsoft-distributed firmware content and is not in this repository.
Take `Windows\System32\qcadsp8992.mbn` from your own phone's files and run,
from the Android source root:

```
python3 device/msft/talkman/tools/extract-talkman-dmp.py /path/to/qcadsp8992.mbn
```

It writes
`vendor/msft/talkman/proprietary/vendor/etc/sensors/talkman-icm-dmp3.bin`, or
nothing if the SHA-256 of the block does not match. The next build installs it
as `/vendor/etc/sensors/talkman-icm-dmp3.bin`. The external vendor tree must not
copy the same file a second time.

## Testing on a phone

1. Without enabling anything, check that the sensor list and accelerometer,
   gyroscope and rotation work as in a build without this change.
2. `adb shell stop`, push `talkman-steps-probe` (`m talkman-steps-probe`), then
   `info`, `start`, walk a counted number of steps, `read`. `watch` across a
   suspend; `stop`; `start` again. `adb shell start`.
3. `adb shell su -c 'setprop persist.vendor.sensors.talkman.steps true'`,
   reboot. `adb shell dumpsys sensorservice` should list the step counter.
4. With an app that has the activity recognition permission: walk with the
   screen on and off; turn the screen (accelerometer on/off) while walking;
   restart the framework (`stop`; `start`) and check the value does not drop;
   reboot and check whether it starts from zero.
5. Check `dmesg` and `logcat -s TalkmanSensors` for I2C errors and SELinux
   denials, and compare standby drain with the property off.

Only after that should the step counter feature be declared.

## Host tests

```
sh sensors/tests/run.sh
sh sensors/tests/run_hal.sh          # needs this git history for its baseline
sh sensors/tests/run-ak09912.sh <android platform checkout>
python3 tools/test-extract-talkman-dmp.py
```

## Unverified or open

- Nothing about the DMP on real hardware: counting, accuracy, counting during
  suspend, power use, and counting on from a written total.
- If the chip keeps power and the DMP keeps running over a reboot, the HAL
  adopts the old count, so the counter would not restart at zero as Android
  requires.
- A HAL restart while the counter is switched off loses the total.
- Switching the accelerometer or gyroscope on or off while counting reads the
  whole program back over I2C, and the first load takes a few hundred ms. Both
  happen while the HAL lock is held, so other sensor samples pause.
- The event timestamp is the time of the read (up to 1 s late, or the wake-up
  after suspend), not the time of the step.
- The low-power setting `LP_CONFIG = 0x50` should be compared with the register
  map: the accelerometer duty-cycle bit is 0x20.
- If the chip is reset while running and the DMP is reloaded from the once a
  second read, the 50 ms delay above is not applied.
- There is no step detector.
- SELinux rules have not been built or exercised, and `Android.mk` has not been
  built against this platform.
