# Credits and sources

This port stands on the work of many people and companies. This file lists what was used,
where it came from, and under which licence (as far as we could find out). If you are named
here and want something changed or removed, please open an issue.

**Licence status of community repositories.** Several community repositories have **no licence
file**. Without a licence, all rights stay with the author. For those we mark "no licence":
we list them because we learned facts, register values or measurements from them, and we give
credit. If any text or code of theirs was copied into this tree, it is only with the
permission or expectation described below, and we will remove or replace it on request.
Nothing from an unlicensed repository is redistributed as a file by this repository, except where a
row says so.

Vendor blobs are **not** published here. See [docs/EXTRACT.md](docs/EXTRACT.md) and
[extract/sources.md](extract/sources.md): each proprietary file is fetched by the user from
the original source and checked by SHA-256.

---

## 1. Operating system and base trees

| Source | URL | What was used | Licence |
|---|---|---|---|
| LineageOS Project | https://github.com/LineageOS | LineageOS 19.1 (Android 12L) base: `vendor/lineage`, `lineage-sdk`, all synced repositories; `android_hardware_sony_timekeep` (`lineage.dependencies`); `hardware/qcom` tree (audio, display, gps, media, bt for msm8994) | Apache-2.0 / per project |
| Android Open Source Project, Google | https://source.android.com | Android 12L (`android-12.1.0_r22`); VNDK v29 `libprotobuf-cpp-lite` (renamed copy by `drm/patch_widevine.py`); bionic, `system/*`, `frameworks/*`; Open Camera-independent DNG/Camera2 APIs | Apache-2.0 |
| Google, Nexus 5X (bullhead) factory image `OPM3.171019.014` | https://developers.google.com/android/images | Source of about 256 Qualcomm user-space files (RIL/QMI/IMS stack, Adreno, GNSS, DRM, audio). Only fetched by the user's own script, never redistributed here | Google / Qualcomm / LG terms on the download page |
| Code Aurora Forum / Qualcomm Innovation Center | https://www.codeaurora.org | `camera/QCamera2` HAL (derived from the CAF msm8992/8994 tree, BSD-style, see `camera/MODULE_LICENSE_BSD`), the Linux 3.10 msm8994 kernel family | BSD-3-Clause / GPL-2.0 |
| LG Electronics, Qualcomm | `self-extractors/` | Self-extractor templates and licence texts from the AOSP/LineageOS blob tooling | see `self-extractors/*/LICENSE` |

## 2. Lumia 950 community (device tree, kernel, vendor, firmware)

| Author / project | URL | What was used | Licence |
|---|---|---|---|
| **Android4Lumia950** (community organisation, XDA thread "[ROM][UNOFFICIAL] LineageOS 18.1 for Lumia 950 (talkman)") | https://github.com/Android4Lumia950/android_device_msft_talkman , https://github.com/Android4Lumia950/android_kernel_mmo_msm8994 , https://github.com/Android4Lumia950/android_vendor_msft_talkman , https://github.com/Android4Lumia950/firmware-microsoft-talkman , https://xdaforums.com/t/rom-unofficial-lineageos-18-1-for-lumia-950-talkman.4689984/ | The original device tree, kernel and vendor tree for LineageOS 18.1 (everything here started from it); 14 vendor files that exist only in the community vendor repo (`extract/sources.md`, group `community`); 6 files bundled in `extract/bundled/` come from the community 18.1 build zip; Windows firmware repository (ACDB, DSP, touch) used through `lineage.dependencies` | Kernel: GPL-2.0 (Linux). Device tree: no licence file found. Vendor: proprietary files of Qualcomm / Microsoft / others |
| **sonic011gamer** (Android4Lumia950 kernel) | https://github.com/Android4Lumia950/android_kernel_mmo_msm8994 | The `mmo` device trees for talkman and cityman in the kernel (`arch/arm64/boot/dts/mmo/`) | GPL-2.0 (Linux) |
| **archienz** | https://github.com/archienz/android_device_msft_talkman , https://github.com/archienz/android_kernel_mmo_msm8994 | The 18.1 device tree and kernel fork (`lineage-18.1-talkman-hw`, `lineage-18.1-talkman`) that this repository continues, including its full git history. Camera bring-up for the IMX230, charger, audio, X-phone UI work | Same as the tree above; kernel GPL-2.0 |
| **EpicLPer** | https://github.com/EpicLPer/Lumia950-Camera-Bringup , https://github.com/EpicLPer/Lumia950-NFC-Fix , https://github.com/EpicLPer/Lumia950-Audio-Fix , https://github.com/EpicLPer/ipa-netmgr | CCI and CSI measurements of the rear and front camera, NFC patch ideas (PN547 timeouts), audio fixes, modem lifecycle and QMI UIM request sequence from `ipa-netmgr` (referenced in `telephony/`). Compared in `docs/EPICLPER-COMPARE.md`, `docs/CAMERA-IDENT.md`. See the note on authorship in the README | Camera/NFC/audio code GPL-2.0; notes CC0; `ipa-netmgr` LGPL-2.1 |
| **hraj9258** | https://gitlab.com/hraj9258/android_device_msft_talkman (`lineage-18.1-talkman`) and https://github.com/hraj9258/android_kernel_mmo_msm8994 | Findings for the Lumia 950 camera: IMX230 sensor, Hill flash driver and register map, actuator ABI (cfg 204 bytes, `ACTUATOR_VCM_BE`), chromatix and AF tuning approach, CAMIF geometry and black level | **No licence** for the device repository (all rights reserved). Kernel repository (GitHub shows no SPDX id, but it is Linux, so GPL-2.0 applies) |
| **giannoccarol** | https://github.com/giannoccarol/android_device_msft_cityman , https://github.com/giannoccarol/cityman-camera , https://github.com/giannoccarol/android_kernel_mmo_msm8994 | Lumia 950 XL (cityman) work: Hill flash in the kernel (commits `a44648b956e`, `b3338725837`, `9332bd6100d`), VS6955 front sensor notes, CSI lane map for the IMX230 mode table, Arco camera app ideas | Kernel: Linux, GPL-2.0 (GitHub shows no SPDX id); files with `SPDX GPL-2.0-only` GPL-2.0; device repo has **no licence file**; `cityman-camera` GPL-3.0 |
| **ET-dev-ops** | https://github.com/ET-dev-ops/Lumia950XL-Camera | Reverse-engineering reports of the Windows 10 Mobile camera drivers (DCC format, mode selection, CSI programming, AEC command order) | **No licence**; used as reading material only |
| **leojukic03** | https://github.com/leojukic03/lumia-iris-notes | CSI and regulator facts from Windows for the iris camera | **No licence**; reading material only |
| **andrew-lE2A** | https://github.com/andrew-lE2A/LumiaFaceID | Iris scanner facts (Toshiba CK71) for a later stage | No licence for most files; iris kernel driver GPL-2.0 |
| Microsoft / Nokia | (Windows 10 Mobile on the user's own phone) | Firmware, camera DCC tuning files, drivers (`qccamcore8992.sys`, `Icaros.dll`, `msvcr120.dll`) are read from the **user's own phone** by `extract-all.sh --lumia`. Our camera code re-implements and calls this behaviour. No Microsoft file is stored here, except the derived items listed in the next rows | Microsoft proprietary |
| Microsoft (fonts and UI assets of Windows 10 Mobile / Windows Camera) | user's own phone, `extract/sources.md` group `lumia` | Segoe UI fonts (`segoeui*.ttf`, `seguisb`, `seguibl`), Segoe MDL2 (`segmdl2.ttf`), the Windows Camera icon font `CamMDL2.ttf`, shutter / video / AF-lock sounds from `Windows\Media` and two first-use icons from the Windows Camera appxbundle (`Microsoft.WindowsCamera.appxbundle`); the four Settings colour-profile pictures from `displaysettings.appx`. All are read from the user's own phone and used unchanged by the camera app and Settings; none is stored here | Microsoft proprietary |
| Microsoft / NXP | `Windows\System32\nxppn547fw.dat` of the user's phone | NXP PN547 NFC firmware download image, converted by `extract/winfw.py` to the C array `libpn547_fw.c` on the user's machine; not stored here | NXP / Microsoft proprietary |
| Microsoft (Icaros GPU code) | `Icaros.dll` of the user's phone | The GLSL shaders in `camera/windows_arc/rom/talkman-icaros-gpu*` were translated by this project from the Icaros DXBC shaders; the binaries are built by the project and shipped as ROM helper files. They embed behaviour and constants of the Microsoft code | Microsoft proprietary (derived) |
| Motorola (Moto X Style / Pure "clark") | see section 3 | The autofocus tuning tables in `camera/actuators/talkman_bu24210/libactuator_talkman_bu24210_{camera,camcorder}.c` were extracted from the Clark `libactuator_mot_lc898212xd_*.so` and are compiled into the project's BU24210 actuator library (`rom/`) | Motorola / Qualcomm proprietary (derived) |

## 3. Vendor files (not stored here)

| Source | URL | What | Licence |
|---|---|---|---|
| TheMuppets, `proprietary_vendor_motorola`, branch `lineage-17.1`, commit `e7d7ee73da86b24f2cf626fc7438491bb7dc15b2` | https://github.com/TheMuppets/proprietary_vendor_motorola | Motorola Moto X Style / Pure "clark" blobs: `mm-camera`, `mot_imx230`, chromatix, `thermal-engine`, BT NVM, `libacdb*`, `libaptX` (137 files) | Motorola / Qualcomm proprietary |
| Google Nexus 5X factory image, 8.1.0 `OPM3.171019.014` | https://developers.google.com/android/images | About 256 Qualcomm and LG user-space files, plus the source of our patched IMS and Widevine files | Proprietary (Google, Qualcomm, LG) |
| linux-firmware, `ath10k/QCA6174/hw3.0/firmware-6.bin` | https://gitlab.com/kernel-firmware/linux-firmware | Wi-Fi firmware (copy and licence text in `wifi/firmware-reference/`) | Qualcomm Atheros redistribution licence |
| Microsoft, Qualcomm, Nokia, Mitsumi, Sony, Toshiba, NXP | | Hardware and firmware of the Lumia 950: modem, ADSP, CPE, Venus, touch, OIS firmware (BU24210), IMX230, PN547 | Proprietary |

## 4. Applications and prebuilt open-source components

| Project | URL | What was used | Licence |
|---|---|---|---|
| **Open Camera** by Mark Harman | https://opencamera.org.uk , https://sourceforge.net/projects/opencamera/ (base commit `0dd4cbe78872df2c6e4eb6cee3fb0d5637b0f52e`) | Base of "Aparat Lumia" (`apps/lumiacamera/`). Source history and our changes: https://github.com/KrzysMak1/talkman_camera_app | GPL-3.0-or-later |
| **microG** (GmsCore, FakeStore) | https://github.com/microg/GmsCore | `microg/` installs the unmodified official release `v0.3.18.252432` (GmsCore downloaded by `microg/fetch-microg.sh`, SHA-256 checked) | Apache-2.0 |
| **Unicorn** engine (Python package `unicorn`) | https://www.unicorn-engine.org | The only extra build-time dependency of the extract flow: `extract/lcmgen.py` runs the original Windows camera code in the emulator on the user's machine (`pip install unicorn`). Not included in this repository | GPL-2.0 |
| WPinternals | https://github.com/ReneLergner/WPinternals | Named in `docs/EXTRACT.md` as a way to read the phone; not included | MIT |
| libqmi / ModemManager | https://github.com/linux-mobile-broadband/libqmi | Referenced as protocol knowledge for the QMI work | LGPL-2.1 |
| Widevine | Google | The Oreo Widevine plugin from the Nexus 5X image is patched at the user's side by `extract-all.sh` (`widevine-patched` group, same recipe as `drm/patch_widevine.py`) | Google proprietary |

## 5. Patches to AOSP / LineageOS projects (`patches/`)

| Source | What was used | Licence |
|---|---|---|
| AOSP and LineageOS (`lineage-19.1`) | Base code of every patched project (`frameworks/base`, `frameworks/av`, `system/netd`, `system/bpf`, `system/core`, `bionic`, `build/make`, `packages/apps/Settings`, `packages/modules/adb`, `lineage-sdk`, `vendor/lineage`, `hardware/interfaces`, `hardware/qcom/*`); the patches are our changes on top | Apache-2.0 / per project |
| AOSP / LineageOS 18.1 (Android 11) | `api1/CameraClient`, `device1/CameraHardwareInterface` (native camera HAL1 client) and the adbd blocking FunctionFS transport, ported to 12L; netd iptables / xt_qtaguid design (Android 11) | Apache-2.0 |
| **Oichkatzelesfrettschen**, `android_system_netd` PR 3 (tuna no-eBPF port) | Cross-check of which BPF paths a no-eBPF netd has to skip | Apache-2.0 (netd) |
| Linux 5.15, `drivers/android/binder.c` and UAPI | ABI and semantics of `BINDER_FREEZE` / `BINDER_GET_FROZEN_INFO` used by the app freezer | GPL-2.0 |
| CAF / Qualcomm Innovation Center | `hardware/qcom/{audio,bt,display,gps,media}` msm8994 HAL code that the patches build on | BSD-3-Clause / Apache-2.0 |
| Microsoft / Nokia (Windows 10 Mobile "Color profile" app and display driver) | Behaviour and some panel constants re-implemented in `LumiaColorProfileController`; the four preview pictures are read from the user's own phone, not shipped | Microsoft proprietary |

## 6. Licences

The device tree itself (makefiles, scripts, our own source files) is licensed under the
**Apache License 2.0**, as the LineageOS device trees are; see [LICENSE](LICENSE). A file that
carries its own licence header or a `MODULE_LICENSE_*` marker keeps that licence (for example the
CAF-derived camera HAL, BSD-style; kernel headers and patches, GPL-2.0). Files derived from
community repositories without a licence are listed in section 2. Third-party binaries and
firmware stay under their owners' terms.

## 7. People

* The maintainers of this repository, who did the 19.1 port, camera work, telephony, power and audio changes,
  with the help of AI assistants (Claude, Codex, Grok) used for code, review and documentation.
* The XDA and GitHub community of the Lumia 950 / Lumia 950 XL (see the sections above).
* The LineageOS, AOSP, microG and Open Camera contributors.

This file is a best effort. Pull requests that add a missing credit are welcome.
