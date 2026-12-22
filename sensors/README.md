# Talkman sensors HAL

Userspace I²C HAL for the buses enabled in
`android_kernel_mmo_msm8994` (`lineage-24.0-experimental`, compatibility DTB).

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

`sensors.talkman`, not `sensors.qcom`, `sensors.ssc`, or the legacy
`sensorhal/` inventory, is the AP-side HAL packaged by this product.

Gravity, linear acceleration, rotation vector, and the other
fusion types are produced by Android from accel + gyro + mag.
They are not extra chips.

## Evidence from the 19.1 Talkman baseline (2026-11-01)

The handset results below refer to 19.1 (`f076a41`), not to a tested 24.0 ROM.
This experimental port starts from the 19.1 HAL. It is not a superset of
the original 24.0 HAL at `7315bed`: it omits that implementation’s persisted
hard/soft-iron magnetometer calibration, stationary gyro bias estimation and
light sensor auto-ranging. The original 24.0 branch retains those features.
Compare both HALs on the same handset before promoting this variant.

For its raw AK09912 event, this variant leaves the signed, scaled axes unchanged.
It reports LOW for a finite nonzero vector, not MEDIUM or calibrated accuracy;
a zero or nonfinite vector is UNRELIABLE. As before, a not-ready or overflow
frame generates no event. This does not establish compass precision or a
working heading on 24.0.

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

The gyroscope runs at +/-2000 dps (16.4 counts per dps), matching its reported
range; `TS_GYRO_CONFIG_1` and `TS_GYRO_LSB_PER_DPS` in `talkman_steps.h` are
used by the HAL and the step counter. No gyroscope bias or calibration is
stored; a future one in raw counts would depend on this range.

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
The old GPIO sysfs exports must not compete with that kernel driver. The 24.0
port leaves the existing Android lid policy and settings untouched.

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

## Verifying the 24.0 port

The default `TALKMAN_COMPAT_DTBS=1` image selects `talkman-camera-duke.dtb`.
At kernel `8acdafb525f3`, its SHA-256 is
`937a740d154c3cd53364e075cb6635dbf5ce7e8e5785f01dca35f2f1a2a21c26`.
It contains enabled `i2c4` and `i2c7` aliases and an active-low gpio-keys
input with both switch codes. These are build inputs, not runtime results.

From the device tree, run `python3 sensors/check-product.py /path/to/selected.dtb`
with `fdtget` from the device-tree-compiler package available on PATH. It
checks the actual compiled DTB, Android init ownership and product metadata.

To validate this device's sensor feature declarations, run
`python3 sensors/check-feature-xml.py --frameworks-native /path/to/frameworks/native`.
The test evaluates the device Make recipe and reads the actual feature XMLs
from the pinned R1 checkout. Do not advertise a step counter or detector:
this AP HAL provides neither type, and the R1 sensor service does not add
one in software. [The 19.1 hardware report](https://github.com/KrzysMak1/talkman-port-notes/blob/c886b756f8826f287242146bcd917c48a3765181/android-19-port/RAPORT-SPRZETU-12L-20261203.md#L134-L146)
also records step counting as unsupported. Omitting these declarations does
not implement a pedometer or remove physical acceleration measurements.

On a running 24.0 image, `adb shell dumpsys sensorservice` should list the
Talkman sensors and their types. Record actual changes in a sensor logger
while rotating the phone, changing ambient light and covering the proximity
sensor. `adb shell getevent -pl` can identify the named Hall event device;
where readable, `adb shell getevent -lt /dev/input/eventN` shows transitions
when applying/removing a magnet at each switch. Check both the input codes
and OEM sensor values. Use a manometer/thermometer before claiming pressure
or die-temperature accuracy. No write to a GPIO, I2C bus, calibration or
Android setting is needed for these checks.

## Step counter (off by default, not yet tested on a phone)

The motion sensor has its own small processor (DMP) that can count steps. With
it the HAL lists a standard `TYPE_STEP_COUNTER` sensor, which needs the
activity recognition permission. Counting is expected to continue while the
phone is suspended; this has not been measured. The count is read once a second
while the phone is awake and nothing wakes the phone for it.

The step counter and step detector features are not declared until a phone has
confirmed it (`check-feature-xml.py` enforces this).

To enable it, set the property and reboot:

```
adb shell su -c 'setprop persist.vendor.sensors.talkman.steps true'
adb reboot
```

The DMP program is not in this repository. `tools/extract-talkman-dmp.py` cuts
it from your own Windows file and the build installs it as
`/vendor/etc/sensors/talkman-icm-dmp3.bin` (see `docs/port/step-counter.md`). Without the property or without a
valid file the sensor is not listed and the HAL behaves as before.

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
- If the counter fails to start or to be read, the HAL retries after 1, 2, 4
  seconds and so on, up to once a minute, and at once when the step counter is
  switched on again. The accelerometer and gyroscope work without it meanwhile.

`talkman-steps-probe` is a manual test tool. It is not part of the ROM image;
build it with `m talkman-steps-probe` and push it to the phone. Run it as root
with the framework stopped (`stop`), so that nothing else drives the chip:

```
talkman-steps-probe info           # chip registers, reads only
talkman-steps-probe start [image]  # load, verify and count
talkman-steps-probe read           # current count
talkman-steps-probe watch          # count every second, with both clocks
talkman-steps-probe stop
talkman-steps-probe sleep
```

`read` and `watch` take over a running counter and start one if none runs.
During suspend CLOCK_BOOTTIME goes on and CLOCK_MONOTONIC stops, so a gap
between the two shows that the phone slept. Everything except `info` is refused
if the chip is not the expected one, or while Android is running unless
`--force` is the first argument. Exit codes: 0 ok, 1 usage, 2 I2C error,
3 wrong chip, 4 Android running, 5 bad program file, 6 counter error.
