# LineageOS 19.1 (Android 12L) for Lumia 950 (talkman) — work in progress

Device tree for the Microsoft Lumia 950 (`talkman`, RM-1104, board 4VM_08r, Qualcomm MSM8992,
Adreno 418) running **LineageOS 19.1**. Branch: `lineage-19.1`.

> **Status: work in progress. This is not a finished ROM and there is no release yet.**
> The tree is published so that others can read it, reuse parts of it and help. It was built and
> tested on **one** RM-1104. Do not flash anything from it unless you know how to restore your
> phone (take a full backup first). You are responsible for your own phone.

This is **not** an official LineageOS product. The phone did not ship with Android.
The device tree starts from the community LineageOS 18.1 work (see [CREDITS.md](CREDITS.md)).

The main difference from the 18.1 tree is the camera: the exposure, white balance, autofocus,
lens shading, colour, gamma and Rich Capture (ARC) processing of the Windows 10 Mobile camera were
reverse-engineered and re-implemented, and they use the Windows tuning files read from your own
phone. The research behind it is in [talkman-port-notes](https://github.com/KrzysMak1/talkman-port-notes).

**Quick links:** [build](#how-to-build) · [collect the proprietary files](docs/EXTRACT.md) ([PL](docs/EXTRACT.pl.md)) ·
[install](docs/INSTALL.md) · [what works](#status-at-a-glance) · [camera switches](#camera-switches) · [credits](CREDITS.md)

Almost no proprietary file is included. You collect them from sources you obtain yourself, and a
script checks every file by SHA-256: see [docs/EXTRACT.md](docs/EXTRACT.md). The exceptions, all
listed in [CREDITS.md](CREDITS.md):

- 6 Qualcomm files in `extract/bundled/` (apps and `libtime_genoff.so` copied unchanged from the
  community 18.1 ROM; the exact origin is unknown, see the origin note in `extract/bundled/README.md`);
- `drm/prebuilt/vendor/lib*/libprotobuf-cpp-lv29.so`: the AOSP VNDK v29 protobuf-lite library with a
  renamed SONAME (Apache-2.0);
- `microg/prebuilt/FakeStore.apk`: microG FakeStore (Apache-2.0), see `microg/prebuilt/NOTICE.md`;
- `prebuilts/kernel`: a kernel image built from the published kernel source (GPL-2.0);
- `camera/**/rom/` helper binaries built by this project; some of them embed data derived from
  Windows or Motorola files (see CREDITS.md, sections 2 and 3).

Related repositories (all under https://github.com/KrzysMak1):

| Repository | Branch | Role |
|---|---|---|
| `android_device_msft_talkman` | `lineage-19.1` | This device tree |
| `android_kernel_mmo_msm8994` | `lineage-19.1` | Linux 3.10 kernel with our changes (GPL-2.0) |
| `talkman_camera_app` | `talkman` | "Aparat Lumia" camera app, Open Camera fork (GPL-3.0+) |
| `talkman-port-notes` | `main` | Reverse-engineering reports, patches for other repositories, flashing tools (`flash-route/`, `flash-12l*`, `tools/`); https://github.com/KrzysMak1/talkman-port-notes |

There is no `android_vendor_msft_talkman`: the vendor tree is generated on your machine by
`extract/extract-all.sh`.

---

## Status at a glance

State of 22 December 2026. The rows say what was seen **on one RM-1104**. A feature that only exists
in the code is not counted as working. Other units of the RM-1104 and the RM-1105 / RM-1118 are not
tested.

| Mark | Meaning |
|---|---|
| ✅ | works, seen on the phone |
| 🟡 | works with a known gap, or only partly checked |
| 🧪 | code is ready, not tested on a phone, off by default |
| ❔ | not tested yet |
| ❌ | does not work |

### Phone and system

| Area | State | Details |
|---|---|---|
| Boot, display 1440x2560, touch | ✅ | multi-touch not checked separately |
| Lumia colour profile, night light, extra dim | ✅ | done by the display hardware (PCC), with the phone's own factory calibration |
| Adaptive brightness | 🟡 | light sensor works; the curve is not calibrated |
| Always-on screen (Glance) | 🟡 | works without the low-power mode of the panel |
| Wi-Fi 2.4 / 5 GHz | ✅ | Wi-Fi Direct and Miracast not tested |
| Bluetooth | ✅ | scan, pairing and A2DP; calls over Bluetooth not tested |
| NFC | 🟡 | turns on; tags and card emulation not tested |
| GPS | 🟡 | the engine runs; a fix outdoors is not confirmed |
| microSD, MTP, adb | ✅ | |
| Hardware video codec, Widevine L3 | ✅ | |
| SELinux | 🟡 | permissive; rules are still being collected |
| Encryption (FBE) | ❌ | not enabled |

### Telephony

| Area | State | Details |
|---|---|---|
| Modem, SIM, LTE, mobile data | ✅ | |
| Calls, SMS, MMS | 🟡 | tested with a second phone; DTMF, call waiting and long or Unicode SMS not tested |
| VoLTE, Wi-Fi Calling | ❌ | not possible with this modem firmware: it has no IMS profile for the tested carrier |

### Sound, sensors, power

| Area | State | Details |
|---|---|---|
| Loudspeaker, microphones | ✅ | |
| Vibration | ❔ | new service (HIDL 1.3): levels, effects and minimum lengths are estimates, never felt on a phone; see [Vibration](#vibration) |
| Earpiece, 3.5 mm headset | 🟡 | not all paths checked |
| Accelerometer, light, proximity, compass, gyroscope, barometer | 🟡 | data arrives; calibration of several is not checked |
| Step counter | 🧪 | runs inside the motion sensor, see [sensors/README.md](sensors/README.md) |
| Iris scanner | ❌ | not supported |
| USB charging, battery readings, thermal control | ✅ | |
| Standby power use | 🟡 | about 99 mA on 27 November (Wi-Fi on, no SIM card), which is high; the modem traffic is the suspect. Not measured again since |
| Quick Charge 2.0, Qi | ❔ | |
| Charging while switched off | ❌ | an experiment caused a boot loop and was removed, see [power/README.md](power/README.md) |
| USB OTG, Display Dock, Continuum | ❌ | |

### Camera

| Area | State | Details |
|---|---|---|
| Rear and front preview, photos, 1080p video | ✅ | |
| Windows exposure, white balance, lens shading, colour, gamma | ✅ | the original Windows algorithms, fed with your phone's own calibration |
| Rich Capture (ARC) photos | ✅ | slower than Windows: about 7 s from the shutter to the saved file in the last test |
| Native Windows sensor modes of the IMX230 | 🟡 | the preview mode works; off by default |
| Autofocus: continuous and touch | 🟡 | focus at digital zoom and hunting in dim light are fixed on the phone behind switches (below) |
| Phase-detect autofocus (PDAF) | 🟡 | phase data follows the lens and can move it; on plain surfaces the sensor often reports too little confidence, so contrast autofocus finishes the job. Not compared with Windows yet |
| Shutter pressed while the camera is still focusing | ❌ | the photo can be blurred or not taken; a fix is being worked on in the camera app |
| Optical stabilisation (OIS) | ✅ | |
| Flash and torch, default kernel | 🟡 | simple on / off only |
| Three-LED flash driver ("Hill"), optional kernel | 🟡 | torch works in seven levels; the photo flash with the Windows profile gives no light yet |
| Windows-style video stabilisation (EIS), HDR pair, Low Light Fusion | 🟡 | present, not compared with Windows |
| Zero shutter lag (ZSL), shorter photo path | 🧪 | |

This branch stays on Android 12L: Android 13 and later need eBPF, which this branch's kernel does not have.
An untested start of Android 17 is on the [`lineage-24.0`](https://github.com/KrzysMak1/android_device_msft_talkman/tree/lineage-24.0) branch.

## Camera switches

New camera work is controlled by properties so that it can be compared with the old behaviour.
Most of them are called `persist.vendor.camera.talkman.re16.<name>`, are off by default and are
described in [changes.md](changes.md). These were useful in the phone tests of 20 and 21 December:

| `<name>` | Effect seen on the phone |
|---|---|
| `arcworker` | keeps the Rich Capture process alive; press to saved file went from about 9.4 s to 7.2 s |
| `afzoom`, `afwinbf` | sharp focus at 2x and 4x zoom; without them the picture was out of focus |
| `afaedark` | stops the focus loop and the brightness flicker in dim light |
| `clarity` | clearer preview; no change in the saved photo |

```
adb root
adb shell setprop persist.vendor.camera.talkman.re16.afzoom 1
adb reboot
```

Set the value to `0` to go back. Change one switch at a time. `system.prop` and `vendor.prop` list
what this tree turns on by itself; this is a test configuration, not a final choice.

## How the port is built

| Layer | Where it comes from |
|---|---|
| Android | LineageOS 19.1 plus the series in [patches/](patches/README.md) (no-eBPF network path, cgroup v1 freezer, HAL1 camera client, colour profile page, ...) |
| Kernel | Linux 3.10.108 (Qualcomm CAF, Android4Lumia950, archienz), [separate repository](https://github.com/KrzysMak1/android_kernel_mmo_msm8994) |
| Qualcomm user space | mostly Nexus 5X (`bullhead`) files, checked by hash |
| Camera base | Moto X Style (`clark`) libraries with our HAL, sensor and tuning code |
| Camera look | Windows 10 Mobile algorithms and tuning, read from **your own** phone's files |
| Modem, DSP, touch, Bluetooth firmware | your own Lumia's Windows files |

### Where things are

| Folder | Content |
|---|---|
| `camera/QCamera2/` | camera HAL (HAL1 and HAL3) |
| `camera/windows_{aec,awb,af,lsc,gamma,color}/` | the Windows camera algorithms, one folder each, most with a README |
| `camera/windows_arc/` | Rich Capture (ARC), HDR and Low Light Fusion rendering |
| `camera/sensors/`, `camera/actuators/`, `camera/eis/` | sensor modes and flash, lens and OIS, video stabilisation |
| `sensors/` | sensors HAL, step counter and its test tool |
| `telephony/`, `ims/`, `dataservices/` | SIM start-up, IMS bridge, mobile data |
| `power/`, `thermal/`, `health/`, `lights/`, `vibrator/`, `livedisplay/` | hardware services |
| `extract/` | collects the proprietary files and checks each one by SHA-256 |
| `patches/` | changes to other AOSP / LineageOS projects |
| `sepolicy/` | SELinux rules |
| `apps/lumiacamera/` | the built camera app |
| `docs/` | install and extraction guides |

---

## How to build

Linux, ext4 file system, at least 300 GB free, 16 GB RAM or more. Do not use NTFS.

1. Install the AOSP build requirements and `repo`, then fetch LineageOS 19.1:

   ```
   mkdir -p ~/android/lineage && cd ~/android/lineage
   repo init -u https://github.com/LineageOS/android.git -b lineage-19.1 --git-lfs
   ```

2. Add the local manifest (device, kernel, firmware) and sync:

   ```
   mkdir -p .repo/local_manifests
   # save docs/local_manifest.xml from this repository as .repo/local_manifests/talkman.xml
   repo sync -c -j8
   ```

   The example is [docs/local_manifest.xml](docs/local_manifest.xml). `lineage.dependencies` lists
   the same repositories.

3. Collect the proprietary files (about one hour, mostly downloads). Follow
   [docs/EXTRACT.md](docs/EXTRACT.md) ([PL](docs/EXTRACT.pl.md)), then run:

   ```
   device/msft/talkman/extract/extract-all.sh --help
   ```

   It writes `vendor/msft/talkman/` and checks every file against `extract/sha256-manifest.txt`.
   You need a Nexus 5X factory image, the Moto X Style ("clark") blobs, and files from your own
   RM-1104 (a mounted MainOS partition or a copy of the firmware repository).

4. Download microG (not stored in git, 108 MB):

   ```
   device/msft/talkman/microg/fetch-microg.sh
   ```

5. Apply the patches for the other repositories, then build:

   ```
   device/msft/talkman/patches/apply.sh
   ```

   ```
   source build/envsetup.sh
   lunch lineage_talkman-userdebug
   m -j"$(nproc)" bacon
   ```

6. Install: read [docs/INSTALL.md](docs/INSTALL.md) first (19.1, work in progress). The boot flow
   (LK2ND, TWRP, partitions) is described in [docs/INSTALL-18.1-historical.md](docs/INSTALL-18.1-historical.md).
   **Back up everything first.** The 19.1 flashing tools are in `talkman-port-notes` (https://github.com/KrzysMak1/talkman-port-notes, branch `main`).

Set `ANDROID_SERIAL` to the adb serial of your phone before using the scripts in `vulkan/`;
they no longer contain a default.

---

## Vibration

The motor is an ERM on the PMI8994 (2300 mV). The service in `vibrator/` maps
strength to 1392–2300 mV, starts longer pulses at full level, makes `on()`
pulses at least 40 ms long and implements click, double click, tick, texture
tick, thud, pop and heavy click. It does not compose primitives: an ERM starts
and stops too slowly for that. **All numbers are estimates, not felt on a
phone, and not 1:1 with Windows.** To tune them by touch, use
[`tools/haptics/`](tools/haptics/README.md).

| Property (read when the service starts) | Default | Range |
|---|---|---|
| `ro.vendor.talkman.vib.hold_mv`, level of the weakest strength | 1392 | 116–2204 |
| `ro.vendor.talkman.vib.kick_ms`, full level at the start (0 = off) | 50 | 0–200 |
| `ro.vendor.talkman.vib.min_pulse_ms` (0 = off) | 40 | 0–100 |
| `ro.vendor.talkman.vib.effect_scale_pct`, length of the effects | 100 | 50–200 |
| `ro.vendor.talkman.vib.legacy`, `true` = the old behaviour | false | |

Host tests: `vibrator/tests/run.sh`.

## Known gaps in this repository

* The patches in [patches/](patches/README.md) were applied and built together on one tree only.
  `webview.apk` (a replaced Git-LFS binary) is not part of them.
* `extract-all.sh` rebuilds all but a handful of the proprietary files, see "Known gaps" in
  [extract/sources.md](extract/sources.md).
* The camera app APK and the helpers under `camera/**/rom/` are binaries. Their sources are here and in
  `talkman_camera_app`. The APK contains no Microsoft fonts, sounds or icons. This build is not
  tested on a phone.
* The Rich Capture worker is published as source only: its binary would contain translated Microsoft
  shaders. Without it the build leaves the worker out.
* The three-LED flash driver is built only with `TALKMAN_HILL_FLASH=true`.
* Camera constants measured on one unit (DNG matrices, noise model) are used as defaults for all units.
* Parts of `changes.md` and `docs/xphone-*` still describe the 18.1 branch.

---

## Reporting problems

Open an issue in this repository. Say which model (RM-1104 / RM-1105 / RM-1118), which build, and
attach a log (`adb logcat`, `adb shell dmesg`) **after removing your IMEI, phone number and serial
number** from it.

---

## Privacy: per-phone data stays on your phone

Camera calibration (NVM/OTP), the display factory calibration (DPP) and modem EFS/NV are different in
every phone. The ROM reads them at run time. Nothing of that kind is stored in this repository, and
`extract-all.sh` never copies it either. Do not publish such files from your own phone.

## Documents

* [docs/EXTRACT.md](docs/EXTRACT.md): how to collect the proprietary files.
* [docs/INSTALL.md](docs/INSTALL.md): installation outline for 19.1 (work in progress); [docs/INSTALL-18.1-historical.md](docs/INSTALL-18.1-historical.md): the 18.1 procedure.
* [patches/README.md](patches/README.md): the AOSP / LineageOS patch series.
* [CREDITS.md](CREDITS.md): all sources, authors and licences.
* [changes.md](changes.md): description of the tree.
* [extract/sources.md](extract/sources.md): technical table of every proprietary file and where it comes from.

## Licence

Our own files carry their SPDX header or follow the licence of the tree they come from (Apache-2.0
for Android parts, BSD for the CAF camera code, GPL-2.0 for kernel code, GPL-3.0+ for the camera app).
Third-party material and its licence status are listed in [CREDITS.md](CREDITS.md).

---

## Git author mistake (apology)

This note is kept from the 18.1 history of this repository.

Some commits on `lineage-18.1-talkman-hw` show the GitHub user **EpicLPer**. EpicLPer did **not** write those commits. The owner **archienz** did. The automated assistant (Grok) is at fault.

The local git `user.name` / `user.email` on that clone was set to EpicLPer's identity. Git copies those two strings into every commit. The push used **archienz** credentials. GitHub then attached the commits to EpicLPer because the email matched.

That is a configuration error. It is not EpicLPer's work. It is not a fork of EpicLPer's camera notes as a drop-in tree. Sorry.

The local git user on that repository was changed to **archienz**. Old commit objects still contain the wrong author, because history is not rewritten.
