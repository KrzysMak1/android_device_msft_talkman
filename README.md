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
[install](docs/INSTALL.md) · [what works](#what-works-and-what-does-not-v27-tested-on-one-rm-1104) · [credits](CREDITS.md)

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

## What works and what does not (v27, tested on one RM-1104)

`v27` is the 27th test build of this 19.1 tree that was flashed on the phone.

Source in git is not a pass: every row below was checked on the phone. Other units of the RM-1104
(and the RM-1105 / RM-1118) are **not tested**; the camera code reads per-unit calibration from the
phone at run time and checks its structure.

| Area | State |
|---|---|
| Boot, display 1440x2560, touch, backlight | works |
| Screen colours | one page in Settings: Windows (Standard, Vivid, Cool), Android (Natural, Boosted), custom. The Windows calibration pipeline runs on the display hardware and is opt-in (`persist.sys.talkman.colour_win=1`); all modes were switched on the phone, the colours were not measured |
| Wi-Fi 2.4 / 5 GHz | works |
| Bluetooth (QCA6174): enable, scan, pair, A2DP | works |
| Modem, SIM, LTE registration and mobile data | works (see telephony notes) |
| Calls, SMS, MMS | tested with a second phone; DTMF, call waiting and long or Unicode SMS not tested |
| VoLTE / Wi-Fi Calling | **not possible** with this modem firmware (IMS bridge runs; the modem has no IMS profile for the tested carrier) |
| Audio: loudspeaker (TAS2553) | works; earpiece, microphones, headset and Bluetooth calls are not all verified (see `audio/`, `changes.md`) |
| USB charging, battery percent | works; currents, voltage steps and temperature zones follow the Windows driver, see the kernel README. A full charge cycle, a wall charger and the cold and hot zones are not tested yet |
| Vibration | HIDL 1.3 service with the levels, start pulse and notification pattern of Windows; runs on the phone, strength not compared |
| Automatic brightness | Windows curve and the light sensor's factory calibration, read from the phone's own DPP partition; not compared with a lux meter |
| microSD | FAT32, exFAT, NTFS, ext4; also as internal storage. A 256 GB card keeps the fast 1.8 V mode (DDR50) after sleep and reads 38-44 MB/s (it was 22). Apps no longer crash at boot while the card is being checked |
| Off-mode (power-off) charging | not working: an experiment caused a boot loop and is disabled (see `power/README.md`) |
| Qi charging, USB-PD, USB OTG, Display Dock, Continuum | not working / not started (hardware has no PD) |
| Rear camera (IMX230): preview, stills, Windows-derived AE/AWB/LSC/gamma/colour/ARC, OIS, flash (on/off only) | works, quality work continues |
| Rear camera: phase-detect AF (PDAF), native Windows sensor modes (DCC 2/3/11/12), continuous AF quality | **in progress**: the native modes work but are off by default; PDAF data now arrives in the native viewfinder, but the phase does not yet follow the lens position, so PDAF stays off |
| Front camera | preview works; image quality work continues |
| Iris scanner | not supported |
| Sensors (accelerometer, light, proximity, magnetometer, gyroscope, barometer) | work; calibration of several not verified |
| Step counter | not working yet. A Windows step backend (`persist.vendor.sensors.talkman.steps_backend=win`) has its interface here, but not the Windows algorithm: a stub counts nothing. The code for the sensor's own counter (DMP) is in the tree, off by default and **never run on a phone**; see `sensors/README.md` before you switch it on |
| NFC (PN547) | enables; tags and HCE not verified |
| GPS | GNSS engine runs; a fix outdoors is not verified. NMEA text is now read within the length the modem reports |
| Encryption (FBE) | not enabled |
| SELinux | permissive by default. With enforcing switched on at run time (31 December 2026) camera, video, Wi-Fi, Bluetooth and NFC switching, sensors and a memory card worked on one phone; calls, NFC tags, headsets and updates were not checked. Build with `TALKMAN_SELINUX_ENFORCING=true` to start enforcing (not booted yet) |
| Android 13+ | not possible: the 3.10 kernel has no eBPF |

The opt-in functions added on 27 December 2026 (brightness, Glance, camera, sensors, thermal, sound) are listed
in [changes.md](changes.md#opt-in-windows-functions-2026-12-27-installed-switches-off-not-tried). They are off and not tried yet.

Details and history: [changes.md](changes.md) (written for 18.1, still describes most of the hardware
work), per-component READMEs (`camera/*/README.md`, `power/README.md`, `telephony/README.md`,
`sensors/README.md`, `wifi/README-firmware.md`, `ims/README.md`).

### Known gaps in this repository

* The tree needs changes in other repositories (`frameworks/base`, `hardware/interfaces`,
  `hardware/qcom/*`, `lineage-sdk`, `system/*`, ...). They are in [patches/](patches/README.md) as one
  series per project; `patches/apply.sh` applies them. They were applied and built together on one
  tree only. `webview.apk` (a replaced Git-LFS binary) is not part of them.
* `extract-all.sh` rebuilds all but a handful of the proprietary files and installs the vendor
  makefiles; it does not yet regenerate everything: see "Known gaps" in `extract/sources.md`.
* The prebuilt camera helpers under `camera/**/rom/` and the camera app APK
  (`apps/lumiacamera/AparatLumia.apk`) are binaries; sources are in this tree and in `talkman_camera_app`.
  This APK contains no Microsoft fonts, sounds or icons: it reads them from `/vendor/etc/lumiacamera/`,
  where `extract-all.sh` puts them. This build (9668) is **not yet tested on a phone**; the phone runs a local build of 9671
  from the same sources plus the files above.
* Some documents (`changes.md`, `docs/xphone-*`) still describe the 18.1 branch; the 18.1 install
  procedure is kept as `docs/INSTALL-18.1-historical.md`.
* Camera constants measured on one unit (DNG matrices, noise model) are used as defaults for all units.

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
- [docs/updates.md](docs/updates.md): ROM variants and updates without a PC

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
