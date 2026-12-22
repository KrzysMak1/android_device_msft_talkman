# Lumia 950 (talkman), LineageOS 24.0 (Android 17)

Work in progress: this branch has never been built or booted. There is no release.

`lineage-24-talkman` starts from `lineage-24-cityman`, the Lumia 950 XL tree (`README-cityman.md` describes what
it carries: the Android 16 and 17 port, camera, iris, radio, audio). The two phones share most of the hardware,
the kernel (`Image.gz-dtb` has both DTBs) and the blobs. What changes on the Lumia 950:

| | Lumia 950 XL (cityman) | Lumia 950 (talkman) |
|---|---|---|
| SoC | MSM8994, 4 A53 + 4 A57, Adreno 430 | MSM8992, 4 A53 + 2 A57, Adreno 418 |
| `soc_id` | 207 | 251 |
| Firmware signature | HW_ID `009400E1` | HW_ID `009690E1` |
| Panel | Sergej, 5.7" | Duke, 5.2" (both 1440x2560) |
| Battery | 3340 mAh | 3000 mAh (BV-T5E) |
| Wi-Fi PCIe | RC1 | RC0 |
| Dual SIM model | RM-1116 | RM-1118 |

## Done in this branch

- Identity: `lineage_talkman`, `androidboot.hardware=talkman`, `init.talkman.*`, `fstab.talkman`,
  `sensors.talkman`, `lights.talkman`, `thermal.talkman`, `device/msft/talkman`, `vendor/msft/talkman`. Internal
  names (camera macros, SELinux types, radio and thermal service binaries, `CitymanParts`, `cityman-iris`) stay
  as they are, so changes from `lineage-24-cityman` still merge.
- Six CPUs: power script, cpusets, irqbalance, core_ctl (A57 range 1-2), input boost at 1.248 GHz, A57 up to
  1.824 GHz.
- thermal-engine and the AIDL thermal HAL on the MSM8992 tsens ids (cpu0-1 7, cpu2 9, cpu3 10, cpu4 13, cpu5 14).
- Power profile with the keys Android 17 reads (`cpu.core_speeds/core_power`, `cpu.suspend/idle`,
  `screen.*.display0`, `audio`, `video`; the old `cpu.speeds/cpu.active` keys counted the CPU as zero): bullhead
  MSM8992 values, Nexus 6P display values, 3000 mAh. Nothing measured on the phone. When merging
  `lineage-24-cityman`, keep this file: the cityman one is 4+4 MSM8994.
- Install safety: the zip stops when `/sys/devices/soc0/soc_id` is not 251 (the Lumia TWRPs run on both phones and
  report the same names); no LK or TWRP in the zip (`bootchain/` holds the Lumia 950 XL ones); no Updater list.
- Vendor (`lineage-24-talkman` of the vendor tree): ADSP and Venus firmware signed for the MSM8992; no MSM8994 MBA
  or modem, so the modem comes from the phone's modem partition.

## To do before a first build and boot

- Kernel DT (`msm8992-mmo-talkman.dts`, `msm8992-chi.dtsi`): the
  TAS2553 speaker amplifier is in `common/audio.dtsi`, but the Q6 Quaternary MI2S speaker DAI that the cityman adds
  in `cityman-audio.dtsi` is missing. Check Wi-Fi on RC0 (`&pcie0`) and the Duke panel. The camera nodes are no longer
  the Qualcomm MTP ones: `msm8992-chi.dtsi` includes `common/talkman-camera.dtsi` and the compat DTB carries the Lumia
  sensors.
- Audio: mixer paths and `audio_platform_info.xml` are the cityman ones (TAS2553 on Quaternary MI2S); the ACDB files
  are the Cityman ones. Talkman ACDB files and the speaker wiring are needed.
- perfd: the vendor ships the MSM8994 perfd of the OnePlus 2; check that it handles two A57s, else go back to the
  MSM8992 one of bullhead.
- Camera: the Lumia 950 stack is in `camera-clark/` (`TALKMAN_CAMERA_FAMILY=clark`), not built or tested; see
  [`docs/port/camera.md`](docs/port/camera.md).
- Sensors: check I2C buses and addresses against the Lumia 950 DT (the HAL comes from the talkman one).
- Display and touch: verify auto-brightness on the Duke panel, multitouch contact
  size, rotation and wake on a real phone. The framework lux/backlight curve and
  Synaptics contact calibration are ported from the [19.1 Talkman baseline](https://github.com/KrzysMak1/android_device_msft_talkman/tree/f076a41f20280b1245ff5394fb38c4a926066720).
  The pinned Android 17 [brightness loader](https://github.com/LineageOS/android_frameworks_base/blob/a13cf5bff16adc794aabde96c1855f2851fcbd4f/services/core/java/com/android/server/display/config/DisplayBrightnessMappingConfig.java)
  reads these framework arrays when no display-specific curve overrides them.
  The [kernel driver](https://github.com/KrzysMak1/android_kernel_mmo_msm8994/blob/8acdafb525f38e5f7d60f9faf6bdc116049c174f/drivers/input/touchscreen/synaptics_i2c_rmi4.c)
  advertises the name used by the installed IDC. Run `python3 tools/test-talkman-panel.py`
  for a host-side packaging and settings check; it does not measure panel luminance
  or simulate the touch controller.
- Measure thermal steps, pop_mem and GPU sensor ids.
- LK and TWRP for the Lumia 950 with Android 16/17 support, then the `bootchain/` step and an Updater list.

## Credits

This branch builds on the work of others. Lumia 950 sources used here:

- **Android4Lumia950** (djokcho, EpicLPer, sonic011gamer, j0sh1x and the community): the talkman device tree
  (`Android4Lumia950/android_device_msft_talkman`, `lineage-18.1-talkman` @ `085f931`) that the cityman tree, and so
  this one, was forked from; the talkman vendor tree (`Android4Lumia950/android_vendor_msft_talkman`,
  `lineage-18.1-julian` @ `4bc7a01`); the commonized `android_kernel_mmo_msm8994` with the talkman DT.
- **sonic011gamer** (Android4Lumia950): the first talkman port on the Nexus 5X (bullhead) base, with the rename of
  the trees to talkman (`d2ede8f`), the talkman bring-up (`df8c18b`), AOD (`87836a7`) and the software gatekeeper
  (`5fb07a8`) in the device tree; the Lumia 950 blobs in the vendor tree (`637382e`), source of the MSM8992 ADSP
  and Venus firmware this branch ships; the MMO devicetree for talkman and cityman in the kernel (`4042ac3f974`).
- **EpicLPer** (Android4Lumia950): the AP I2C sensors HAL and the PN547 NFC configuration (`5f7c122`, `58be84b`),
  the magnetometer and gyroscope calibration (`09c43fd`), the GNSS NMEA fix (`74ddc9f`) and the mmo kernel build
  (`5ae46ed`) of the talkman device tree; the AP sensor I2C buses of the talkman DT (`7d96420fc1e`).
- **djokcho** (Android4Lumia950): maintainer of the talkman trees (merges `0caaaf0`, `085f931`, vendor `4bc7a01`);
  in the kernel the flashlight on both phones (`026ad243e88`) and the USB and charging fixes of the shared DT
  (`73fe86913b4`).
- **hiru**, **razorloves** and the LineageOS bullhead maintainers (Kevin F. Haggerty for the bullhead vendor
  import `8329d64`): the bullhead LineageOS 18.1 tree the talkman tree started from.
- **Google/LGE** (bullhead, Nexus 5X, MSM8992): the power script and the A57 frequency policy, the cpusets of the
  talkman tree, and the power profile values for CPU, audio DSP, video, modem, GPS, Wi-Fi, camera and flash
  (`device/lge/bullhead`, as kept in the talkman tree).
- **The Android Open Source Project** (Google, Nexus 6P): the display values of the power profile
  (`device/huawei/angler`, read from `LineageOS/android_device_huawei_angler` `lineage-17.1`), as on the cityman.
- **Qualcomm / Code Aurora Forum**: `msm8992.dtsi` (CPU frequency tables, tsens ids, `msm_thermal` sensors, GPU
  levels) and the MSM8992 `soc_id` in socinfo (Stepan Moskovchenko, `60a841a89af`), used for the thermal-engine
  rules, the thermal HAL and the install check.
- **Himanshu Raj** (hraj9258): the Hill flash over CCI (`a44648b956e`) and the pstore placement (`4dadc1ce859`) in
  the shared kernel; talkman camera work (gitlab.com/hraj9258/android_device_msft_talkman `lineage-18.1-talkman`
  @ `901b039`, github.com/hraj9258/android_kernel_mmo_msm8994 `talkman-cam-clean`), credited in
  `README-cityman.md` for the cityman camera and the reference for the talkman one.

Inherited from the Lumia 950 XL tree, with details in `README-cityman.md` (Credits): shadowofleaf96 (audio),
archienz (camera measurements on the Lumia 950), lk2nd (Stephan Gerhold and contributors), the OnePlus 2 ports
(LineageOS, mukul2259, _undead, davigamer987/dvg987), LineageOS and TheMuppets, LineageOS-UL, ximi-libra-test,
the Android4Lumia950 `lineage-21.0` kernel (j0sh1x, Yaroslav Zviezda/acroreiser, Derek, mukul2259),
WOA-Project/SynapticsTouch (Bingxing Wang and the LumiaWoA authors), Pierre-Hugues Husson (phhusson), krazey,
amikhasenko and ewan-xu (VoLTE), Samsung and Park Ju Hyung (arter97, exFAT), Huawei/Google (angler).

Consulted for the Lumia 950, not used in this branch so far: archienz/android_device_msft_talkman
(`lineage-18.1-talkman-hw` @ `e33ff2c`, radio and MBA notes), Mainline4Lumia (Sebastiano Barezzi, talkman on
Linux 5.15), WOA-Project/Specifics-Talkman (Windows drivers), Android4Lumia950/firmware-microsoft-talkman.
