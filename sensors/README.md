# Talkman sensors HAL

Userspace I²C HAL for the buses enabled in
`android_kernel_mmo_msm8994` (`lineage-18.1-talkman`).

| Sensor | Chip | Path |
|---|---|---|
| Accel / gyro | ICM-20648-class @ `0x68` | `/dev/i2c-4` |
| Magnetometer | AK09912 @ `0x0c` | `/dev/i2c-4` |
| Pressure / die temp | ZPA2326 @ `0x5c` | `/dev/i2c-4` |
| Proximity / light | QPDS-T900 (APDS-9930) @ `0x39` | `/dev/i2c-7` |
| Hall (front / back) | GPIO 42 / 75, active-low | kernel EV_SW input |

`ro.hardware=talkman`, so this builds as `sensors.talkman.so`.
VINTF already lists `android.hardware.sensors@1.0` as passthrough;
`android.hardware.sensors@1.0-impl` wraps this module in-process.

Do not enable `sensors.qcom` / `sensors.ssc`. `sensorhal/sensorlist.cpp`
is inventory only (same chips as this HAL). No nanohub, no FPC.

Gravity, linear acceleration, rotation vector, and the other
fusion types are produced by Android from accel + gyro + mag.
They are not extra chips.

The gyroscope runs at +-2000 dps (FS_SEL=3, 16.4 LSB per dps), the range the
HAL advertises. It was set to +-250 dps before, which clipped fast rotation.

## Magnetometer calibration

What Windows 10 Mobile did on this phone, in the same order:

1. factory sensitivity of the chip (fuse ROM `ASAX..Z`),
2. the static soft-iron matrix of the Lumia 950,
3. the hard-iron estimator (`talkman_mag_cal.c`): a sphere fit over the last
   192 samples, repeated every 64 steps. It needs the phone to be turned in
   several directions once, for example in a figure of eight.

The chip axes are the Android axes. The reported status follows the Windows
level: unreliable, medium, high. The result is stored in
`/data/misc/sensors/talkman-mag-cal-v1.txt` when the sensor stops and loaded
when the HAL opens; delete the file and restart to calibrate from nothing.

Differences from Windows: samples are not held back until an axis changes by
1 uT (Android wants a continuous sensor), and the chip runs at 10, 20, 50 or
100 Hz according to the requested period. Turning the phone only flat on a
table gives a good in-plane result but a wrong offset of the third axis, and
still reports "high"; Windows does the same.

The calibration matches the original on 97 synthetic streams bit for bit.
On the phone (25 December 2026): the raw field of a phone at rest was 200 uT.
After 5.5 s of figure of eight movement the calibrated field was 52 uT with
status high. Lying flat away from metal it read 47 uT, inclination 65 degrees
and heading 45 degrees magnetic where the owner's reference was about 50.
Turning clockwise raises the heading.

## Compatibility boot integration and device calibration (2026-11-01)

The selected compatibility DTB previously omitted both AP sensor controllers,
despite this HAL being installed. The verified compatibility snapshot now
includes BLSP1 QUP5 (alias i2c4, GPIO23/24), BLSP2 QUP1 (alias i2c7,
GPIO43/44), the corresponding pinctrl, and the existing LVS2 rail's always-on
vote. No camera, SDHC, modem, memory reservation or unrelated property changes
are part of this import. Reproduction and semantic manifest are preserved in
`<workspace>/archiwum/sprzet/accelerometer-fix-20261101` relative to the main workspace. Do not replace
the working compatibility snapshot with the full source-built DTB.

IMU detection requires this phone's actual WHO=0xAB, configuration readback and
a real sample transfer. A power-on register value or a gravity-sized vector
alone cannot identify the part. The exact commercial subvariant is not proven
by that ID; the ICM-20648 datasheet's production WHO value is different. No
MPU6500 register map is used for this measured banked part.

The +/-2g configuration is reported with a matching maximum range. Optional
per-device static-bias calibration is read from
`/data/misc/sensors/talkman-accel-offset-v1.txt`:

```
1 offset_x_m_s2 offset_y_m_s2 offset_z_m_s2
```

Offsets must come from real stationary samples in multiple orientations. The
file belongs to the particular handset, remains outside the ROM, and must be
backed up separately before any intentional userdata reset. Missing/invalid
calibration leaves real raw measurements available with UNRELIABLE accuracy;
it never substitutes a constant gravity vector. The driver subtracts a fixed
measured bias, without per-sample normalization, gain fitting or writes to
factory trim/NVM. Valid calibration has MEDIUM accuracy, not a claim of a
complete factory or temperature calibration.

## Hall switches and internal temperature (2026-11-01)

Physical magnet tests on this handset verified both GPIO42 and GPIO75: raw 1
without a magnet, 0 when triggered, 1 after removal. The compatibility DTB adds
only a gpio-keys node named `Talkman Hall switches`, with debounced EV_SW events:
GPIO42 = SW_LID (wakeup enabled), GPIO75 = SW_MACHINE_COVER (no automatic sleep).
The old GPIO sysfs exports must not compete with that kernel driver. Android's
standard lid policy sleeps on closure and wakes on opening; the one-shot init
helper defaults `lid_behavior` to SLEEP only if the setting does not yet exist.
An existing policy is preserved. No simulated input events are used.

HAL OEM ABI v1 exposes `com.microsoft.sensor.hall_front_magnet` (65537) and
`com.microsoft.sensor.hall_rear_magnet` (65538) as binary ON_CHANGE sensors:
data[0] is 0 for magnet absent, 1 for magnet detected. These are not azimuth or
TYPE_ORIENTATION. State comes from EVIOCGSW on the real input device (verified
name, capabilities and readable state); a real active-low sysfs fallback is
kept for older boot images but cannot provide kernel lid wakeup.

`com.murata.sensor.zpa2326_die_temperature` (65539) is a CONTINUOUS OEM sensor,
not ambient air temperature. data[0] is degrees C; data[1] is the unsigned
16-bit raw code, with C = raw * 0.00649 - 176.83, matching mainline ZPA2326 IIO.
No ambient_temperature feature is declared. WHOAMI must match, one-shot
completion is polled without blocking the IMU, and payload is read only after
the device clears the busy bit. Values outside the documented -40..85 C range
are rejected, never substituted. Absolute accuracy and thermal response still
require reference measurements. Pressure remains standard TYPE_PRESSURE.

## Step counter (off by default, not yet tested on a phone)

The motion sensor has its own small processor (DMP) that can count steps. With
it the HAL lists a standard `TYPE_STEP_COUNTER` sensor, which needs the
activity recognition permission. Counting is expected to continue while the
phone is suspended; this has not been measured. The count is read once a second
while the phone is awake and nothing wakes the phone for it. There is no step
detector.

NOT 1:1 with Windows. Windows 10 Mobile counts in the audio DSP with its own
algorithm on 25 Hz accelerometer samples: peak/valley detection, 325-900 ms
between walking steps (225 ms running), 6 steps before a series counts, and a
walk/run split. Its pedometer driver also keeps the totals over a reboot. Here
the DSP does not own the sensor, so the InvenSense pedometer of the sensor runs
with the thresholds that come in its program. The count starts from zero after
a reboot, as Android defines it.

To enable it, set the property and reboot:

```
adb shell su -c 'setprop persist.vendor.sensors.talkman.steps true'
adb reboot
```

The DMP program is not in this repository. `extract/` cuts it from your own
Windows files, and the build installs it as
`/vendor/etc/sensors/talkman-icm-dmp3.bin`. Without the property or without a
valid file the sensor is not listed and the HAL behaves as before.

The feature `android.hardware.sensor.stepcounter` is not declared by the ROM,
so apps find the sensor through `SensorManager` only. Declare it only on a phone
where the counter is enabled and has passed the test (add
`android.hardware.sensor.stepcounter.xml` to `/vendor/etc/permissions/`).

The count starts from zero after a phone reboot: a counter found running at the
first HAL start of a boot is reset, not reported. The total of this boot is kept
in the volatile property `vendor.sensors.talkman.steps_total`, written when the
counter is switched or stopped and at most once a minute while counting, so a
framework restart continues from it.

Limits:

- While the accelerometer or gyroscope is in use it shares the chip with the
  counter, and the chip's accelerometer then runs at 225 Hz.
- Steps made during a mode switch (accelerometer or gyroscope turning on or
  off) are lost.
- Loading the program resets the chip, so the HAL loads it when it starts, while
  nothing uses the sensor, and checks it by reading it back. A later start needs
  no reset. If the chip lost the program while the accelerometer or gyroscope is
  in use, the counter waits until both are off.
- If the counter fails to start or to be read, the HAL retries after 1, 2, 4 and
  8 seconds and gives up after the fifth failure, until the step counter is
  switched on again. The accelerometer and gyroscope work without it meanwhile.
- The counter's program may keep running in the chip after the counter is
  switched off by a rollback or after the probe tool crashed, and a warm reboot
  may not cut the power of the sensor. Power the phone off completely and take
  the battery out in those cases. A HAL of this version with the counter off also
  stops such a program when it starts.

`talkman-steps-probe` is a manual test tool. It is not part of the ROM image;
build it with `m talkman-steps-probe` and push it to the phone. Run it as root
with the framework stopped (`stop`), so that nothing else drives the chip:

```
talkman-steps-probe test [seconds] [image]  # first step: count and restore
talkman-steps-probe info                    # chip registers, reads only
talkman-steps-probe start [image]           # load, verify and count
talkman-steps-probe read                    # current count
talkman-steps-probe watch                   # count every second, with both clocks
talkman-steps-probe stop
talkman-steps-probe sleep
```

`test` saves the chip registers, loads and verifies the program, checks that the
accelerometer (about 1 g) and the gyroscope (at rest) still read while the DMP
runs, counts while you walk (60 s by default), then stops the DMP, puts the
registers back and reads them again. Errors and Ctrl-C restore too; an
interrupted test is not a result. Only one probe can run at a time.

`read` and `watch` take over a running counter and start one if none runs; they
do not restore anything. During suspend CLOCK_BOOTTIME goes on and
CLOCK_MONOTONIC stops, so a gap between the two shows that the phone slept.
Everything except `info` is refused if the chip is not the expected one, or
while Android is running unless `--force` is the first argument.

Exit codes: 0 ok, 1 usage, 2 I2C error, 3 wrong chip, 4 Android running, 5 bad
program file, 6 counter error, 7 registers not restored (STOP: power the phone
off completely, take the battery out and do not enable the counter; the same
after a crash, exit 128 and up), 8 no steps counted, 9 accelerometer or
gyroscope wrong, 10 interrupted, 11 another probe is running.

Host tests: `sh tests/run.sh` (module and probe; `TS_REAL_IMAGE=<file>` also
checks a real program) and `sh tests/run_hal.sh` (HAL; outside git set
`BASELINE_HAL=<sensors_hal.c without the counter>`).

## Ambient light (QPDS-T900)

Lux is computed as the Windows 10 Mobile driver does (`talkman_als.h`):
`GA * 52 * Cal / (t_ms * gain) * max(CH0 - B*CH1, C*CH0 - D*CH1)`, then the
correction table. GA/B/C/D, the table and this handset's factory `Cal` come from
`DPP:\MMO\Sensors\ALS_AVAGO_QPDST900.bin`, copied at boot by `init.talkman.rc` to
`/data/system/lumia/als_qpds_t900.bin`. Nothing per handset is in the ROM; without
a valid file the Windows driver defaults are used (also for a file that would
read a constant 0). The gain (1x/8x/16x/120x) switches automatically and starts
at 16x on every activation, integration time stays about 101 ms.

As in the Windows driver, the CH1 term is not taken from the sample itself but
from the mean CH1/CH0 ratio of the last 5 usable samples; a ratio jump of 10%
empties that history, and with no usable ratio the previous reading is repeated.
With CH0 full at 1x the value is rebuilt from CH1 (DynRangeExt in the DPP file),
otherwise it is the maximum.

NOT 1:1 with Windows: full scale is `cycles * 1024 - 1` (the driver compares
with `cycles * 1024`, which the chip never reaches, so its saturation handling
does not run); with CH0 full the value is not below what a full CH0 with the last
ratio means, nor below the previous reading; before the first usable sample
nothing is reported; steps under 1 lx are reported below 2 lx.

The factory correction table of a handset may lower the value above 60000 lx;
Windows does the same and the brightness curve is already at maximum from 3000 lx.

The brightness curve that uses these values is in
`overlay/frameworks/base/core/res/res/values/config.xml`.
The conversion was checked on a computer against the Windows formula.
