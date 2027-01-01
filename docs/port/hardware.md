# Lumia 950 hardware fixes: 19.1 to 24

Source: the 19.1 Talkman device tree, compared with this branch. **Nothing here was built, booted or run on
Android 17.** "Ported" means the change is in the tree and, where noted, passed a host test.

States: **ported**, **already** (already in 24), **n/a** (not applicable), **phone** (needs a phone),
**framework** (needs a framework patch), **open**.

## Touch boost and power HAL

| 19.1 item | State | Reason and files |
|---|---|---|
| Kernel input boost 1.5 s with `sched_boost_on_input` | ported, phone | `rootdir/etc/init.talkman.power.sh` (was 100 ms, A53 1248 MHz only). Needs a 24 kernel with `cpu_boost/parameters/sched_boost_on_input`; without it that one write fails. |
| A53 floor 960 MHz | ported | Same file and `power/power-ext-cityman.cpp` (perf locks `0x20C`/`0x20D` to `0x209`). The A53 table has no 1344 MHz step. |
| A57 floor 1248 MHz in the input boost | open, phone | **960 MHz here.** The kernel boost notifier raises the policy maximum to the floor (`cpufreq_verify_within_limits`), so 1248 would lift the 960 MHz A57 step of thermal-engine on every touch. 19.1 has this defect. 960 MHz was not measured; 19.1 measured 1248 equal to 1824. |
| Screen off: 40 ms, A53 only | ported | The HAL sets `vendor.power.touchboost` (also 0 in sustained performance); `rootdir/etc/init.talkman.rc` writes the nodes, `sepolicy/power_profile.te` allows it. Sepolicy not compiled. |
| Boost with core_ctl and perfd | already | core_ctl keeps at least one A57; the boost names cpu4 and cpu5, so either one covers the cluster. Power save takes both A57s offline, where the A57 floor has no effect. |
| GPU floor level 4 (300 MHz) while touching | ported, phone | Balanced profile; performance keeps level 2 (450 MHz), the cityman value. MSM8992 levels: 600, 490, 450, 367, 300, 180, 27 MHz (`msm8992-gpu.dtsi`). |
| GPU `default_pwrlevel` 4 | already | `init.talkman.power.sh`. |
| GPU floor against thermal limit | already | kgsl applies the thermal level over `min_pwrlevel`. |
| Interaction floor A57 1248 MHz | n/a | perf lock keeps 864 MHz (`0x1F08`) for 0.5 s, under every thermal step. |
| Launch floor A57 1248 MHz | already, open | `0x1F0C`. It can also exceed the 960 MHz step for 1.5 s (min-frequency locks raise the maximum). Left as both trees have it. |
| Interactive governor settings, `sched_upmigrate` 95/85 | already | Same values. |
| CPU and L2 retention disabled | ported | `init.talkman.power.sh`. |
| perfd profiles against MSM8992 | already, phone | `0x3DFD` keeps both A57s; `0x230E` 1440 MHz and `0x150C` 1248 MHz exist in the tables; `0x1509` rounds to 960 MHz, `0x230C` to 1248 MHz. The MSM8994 perfd itself is unchecked on two A57s. |
| Camera ARC floors kept across HAL commits (22.12) | n/a | 24 has no ARC worker or boost property. |
| Caps not rewritten on touch (22.12) | already | The 24 touch path takes only minimum and scheduler locks. See the A57 rows for floors that raise the maximum. |
| A53 cap lifted after battery saver (22.12) | already | Power save is a perf lock; releasing it restores the previous limit. |
| Repeated hints only extend the deadline (22.12) | n/a | The 24 HAL rate-limits and renews perf locks. |
| HIDL power HAL, `powerhint.xml`, LOW_POWER 960/768 MHz caps | n/a | 24 uses the QTI AIDL HAL; battery saver takes the A57s offline instead. |

## Thermal

| 19.1 item | State | Reason and files |
|---|---|---|
| `msm_therm` step throttling | ported | `configs/thermal-engine-talkman.conf`, `[MONITOR-BOARD-*]`: the lower of both trees at every temperature. See below. |
| No `xo_therm` or pid sections | already | 24 has monitor rules only. |
| 115 C CPU shutdown monitors | already | 24 has this and more (hotplug, board shutdown, battery, PMIC). |

Where the two trees disagreed (board sensor, temperature: 19.1 / earlier 24, result is the lower):

| Cluster | 19.1 | earlier 24 | now |
|---|---|---|---|
| A57 | 48: 1632, 52: 1344, 56: 960 | 50: 1440, 54: 1248, 58: 960 | 48: 1632, 50: 1440, 52: 1344, 54: 1248, 56: 960 MHz |
| A53 | 52: 1248, 56: 960 | 56: 1248, 60: 960 | 52: 1248, 56: 960 MHz |
| GPU | 52: 450, 56: 300 | 52: 490, 56: 367, 60: 300 | 52: 450, 56: 300 MHz |

The phone will throttle earlier than the cityman-derived file did. Measure before raising anything. The reporting
levels of the AIDL thermal HAL (`thermal-aidl/`) are unchanged.

To check on a phone: whether thermal-engine throttles through `scaling_max_freq` (then the launch floor above
can undo the 960 MHz step) or through the kernel's `msm_thermal` limit (which wins over every boost).

## Memory and storage

| 19.1 item | State | Reason |
|---|---|---|
| zram 1.125 GiB LZO, swappiness 70 | open, phone | 24 keeps 1.5 GiB LZ4, swappiness 100 (`fstab.talkman`, `init.talkman.rc`), tuned with its lmkd settings. Neither was compared on a Lumia 950 on Android 17. |
| Optional LZ4 (`TALKMAN_ZRAM_COMP`) | already | 24 always selects LZ4. |
| `page-cluster` 0 | already | |
| In-kernel lowmemorykiller (`ro.lmk.use_psi=false`, minfree levels) | n/a | 24 uses lmkd with PSI; `system.prop` records that these values reboot-loop it. |
| Scheduler cfq, `read_ahead_kb` 2048 at boot, 128 after | already | |
| Cpusets for six CPUs | already | 24 gives background cpu0-1 (19.1: cpu0). No measurement favours either. |
| Dalvik heap profile | already | Same base profile; 24 overrides some sizes. |

## Display, haptics, lights, other

| 19.1 item | State | Reason and files |
|---|---|---|
| SurfaceFlinger durations 5.5/15.5 ms | ported, phone | `system.prop`. Measured on 12L only. |
| `debug.sf.latch_unsignaled`, backpressure props | n/a | Bullhead-era composer settings; not carried to the Android 17 SurfaceFlinger. |
| `ro.hwui.*` cache sizes | n/a | HWUI no longer reads them. |
| Window blur off, Skia GL | already | `supports_background_blur=0`. |
| Vibrator HIDL 1.0 (amplitude through `vtg_level`, click 20 ms) | ported, needs phone | Own AIDL service `android.hardware.vibrator-service.talkman` (`vibrator/`, interface version 2), with the drive logic of 19.1. See below. |
| Light HAL (backlight, RGB) | already | `android.hardware.light-service.lineage`. |
| LiveDisplay RGB, Windows colour profile | ported, off, phone | See `display.md`. |
| Bootlog black box on `/cache` (pstore, logcat) | open | 24 has its own, smaller `init.talkman.bootlog.sh` (off by default, `/data`; `TALKMAN_BOOTLOG=true` enables it from the first boot). The 19.1 one needs a new domain for `/cache` and pstore. |
| Dumpstate HIDL 1.0 board dump | open | Android 17 has no HIDL dumpstate; an AIDL service would be new code. |
| Health design capacity | already | `health/`. |
| LineageOS charging control on `battery_charging_enabled` | ported, off, phone | `TALKMAN_CHARGING_CONTROL=true`; see `platform.md`. Never use `charging_enabled` (suspends the inputs). |
| `init.talkman.charger.sh`, charger animation | n/a, phone | It re-enables charging paths that the kernel enables by default; input limits are left to the kernel. Check off-mode charging. |
| USB gadget scripts | already | `init.talkman.usb.rc`. |
| `cgroups.json`, `task_profiles.json` (3.10 freezer) | n/a | 24 handles this in its own port. |

## Vibration

**Not built or booted. The levels were not felt on a phone, and this is NOT 1:1
with Windows.** `vibrator/VibratorCore.*` has the drive logic of the 19.1 tree,
plus the completion of callbacks that AIDL asks for.

- Levels follow the Windows driver of this phone. Full strength is 1972 mV (17
  steps of 116 mV). Strength i of 255 is `i * 2300 / (255 * 116)` steps, rounded
  down, at least one step. A lower `vtg_default` is a lower ceiling.
- A start from rest runs at 3596 mV (or a lower `vtg_max`) for 20 ms, then the
  level goes back. Without a readable `vtg_max` there is no such kick. The HAL
  wants 100 ms of standstill before the next one (ours, not in Windows). A
  running motor gets no kick. The level is also written back when the HAL starts.
- Effect lengths (light, medium, strong, ms): click and double click 20/25/30
  (100 ms pause in the double click), tick 10/15/20, texture tick 10/12/15, pop
  15/20/25, heavy click 35/45/55, thud 60/80/100 at lower strength. Only the
  medium click (25 ms) comes from Windows (navigation bar).
- An `on()` request is at least 20 ms, at most 15 s.
- An accepted callback is completed once: when the motor stops, on `off()`, or
  when a new request replaces it after its requested time. A callback replaced
  while its request still runs is dropped (AIDL leaves this undefined), and so
  is one pending at service shutdown. Callbacks run without the core's lock.
- Effects: click, double click, tick, texture tick, thud, pop, heavy click.
  Capabilities: callbacks and amplitude. No composition (`CAP_COMPOSE_EFFECTS`),
  because an ERM starts and stops too slowly for short, precisely spaced
  primitives; no PWLE, external control or always-on.
- Version 2 of the interface is used because every framework matrix from level 7
  on lists it, and the newer versions add nothing an ERM can do.
- Properties, read when the HAL starts: `ro.vendor.talkman.vib.kick_ms` (20,
  0–30, 0: no kick), `min_pulse_ms` (20, 0–100), `effect_scale_pct` (100,
  50–200), `legacy` (`true`: the old 19.1 behaviour) and
  `persist.vendor.vibrator.talkman.safebrake` (off; `1` or `true` keeps the
  motor brake off the 3596 mV level, NOT 1:1 with Windows).
- The notification pattern is the default toast of Windows 10 Mobile
  (0, 200, 300, 200, 100, 200 ms); the long press and virtual key patterns are
  the 19.1 values (0, 5, 10).
- Check the effects by touch with `tools/haptics/`.

To check on the phone: `dumpsys vibrator_manager` (version, capabilities,
effects), `avc:` lines for `hal_vibrator_default`, that `vtg_level` is owned by
`system`, then `tools/haptics/talkman_haptics.py`, and VTS
`VtsHalVibratorTargetTest`.

## Host tests

`sh tools/tests/talkman-power/run.sh`: the HAL extension compiled with stubs (boost opcodes and
`vendor.power.touchboost`), matching init values, and the thermal steps against both earlier files. The GPU floor
write itself is not exercised (no kgsl node on a PC).

`vibrator/tests/run.sh` (core with fake nodes and clock, ASan/UBSan and TSan) and
`python3 -B -m unittest discover -s tools/haptics -p 'test_*.py'`.
