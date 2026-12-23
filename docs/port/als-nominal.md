# Experimental nominal light-sensor profile

The normal 24 build is unchanged. For a separate trial build, set
`TALKMAN_ALS_NOMINAL=true` when configuring and building the product. A single
selector pairs the APDS gain-normalized HAL with its matching framework curve;
without the option both use the stock 24 configuration. Use a fresh output
directory when switching variants. This is a build option, not a system property.

The target is the Lumia 950 RM-1104, QPDS-T900/APDS-9930 on bus 7 at 0x39.
The public 19.1 reference is
[`beaa225d`](https://github.com/KrzysMak1/android_device_msft_talkman/tree/beaa225d443e39c7feda95225b49bd8fa97039a1).
The profile reproduces that source's **nominal no-calibration** conversion,
ratio history, gain selection, settling and lux/backlight table. It neither
reads nor packages per-handset factory data. A reading at the wrong ID or
after failed discovery will not trigger extra writes or publish nominal lux.
The proximity path still uses the original PDATA threshold and produces
events independently of the light's settling time. No changes to the other sensors.

The optical path (including cover glass) can vary. Android 17 on this phone has
not been built, booted or measured with this change. Do not equate this profile
with factory-calibrated lux, physical display luminance or improved battery life.
Before promotion, on the same handset compare low-light behavior and light/dark
transitions against both the stock 24 profile and working 19.1, and verify
proximity events during repeated transitions and ALS enable/disable.

Host checks (no I/O on a device):
```sh
python3 sensors/tests/test_als_selection.py
sh sensors/tests/run_hal.sh      # actual module with fake bus/clock; needs git history
cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined \
   sensors/tests/test_als_nominal.c -lm -o /tmp/talkman-test-als && /tmp/talkman-test-als
```
