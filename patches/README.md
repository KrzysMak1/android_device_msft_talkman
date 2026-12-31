# AOSP / LineageOS patches of the talkman 19.1 port

The ROM changes files in projects that are not ours (`frameworks/base`, `hardware/qcom/*`,
`system/netd`, ...). They are shipped here as patch series, one folder per project, made on top of
the LineageOS `lineage-19.1` commit listed for that project in [BASES.txt](BASES.txt):

    patches/<project path>/NNNN-<subject>.patch      e.g. patches/frameworks/base/0003-CachedApp...patch

Apply all of them to a synced source tree with

    device/msft/talkman/patches/apply.sh [-n] [-c] [ANDROID_ROOT]

`-n` only checks, `-c` leaves the changes uncommitted instead of making one commit per patch. A
patch that is already in the tree is skipped, so the script can be run again. If a project's `HEAD`
is not the commit in `BASES.txt` the script warns; the patches may still apply (they are small),
otherwise merge by hand. The series were generated from the maintainers' tree with `git format-patch`
(every project there is a one-commit shallow clone of `lineage-19.1`, so the "base" is that clone's
`HEAD`) and checked by applying them to a copy of the base files: the result is byte for byte the
working tree, apart from four comments that named private note files.

## What is in it

| Project | Patches | Purpose |
|---|---|---|
| `frameworks/base` | 13 | native HAL1 `Camera.openLegacy`; DNG vendor-tag colour profile; app freezer on cgroup v1 (kernel 3.10); Lumia colour profile, Windows colour pipeline (DSPP) + PCC path + Extra dim fix; zygote waits for a memory card used as internal storage; camera key; microG signature spoofing on user builds; optional thermal HAL; opt-in Windows brightness; Glance with the Windows timeout and the real battery level; optional Glance exit without the wake animation |
| `frameworks/av` | 2 | native HAL1 client for `connectLegacy()` (cameraserver, 32-bit); optional AVC level preset |
| `frameworks/opt/telephony`, `frameworks/opt/net/ims` | 1 + 1 | legacy radio HAL data profiles; IMS binder state reset |
| `hardware/interfaces` | 1 | audio HAL service: check HIDL transport of optional services |
| `hardware/qcom/{audio,bt,display,gps,media}` | 3, 1, 2, 1, 1 | CAF msm8994 HALs for 12L (clang, C++17, vendor partition, headers, Windows ACDB) |
| `lineage-sdk`, `vendor/lineage` | 1 + 1 | `CAMERA_LAUNCH` default; charger modules guard |
| `packages/apps/Settings` | 4 | Display > Screen colours: Windows, Android and custom colours in one list; Display > Glance; fallback Wi-Fi country; brightness percent of the Windows slider |
| `packages/modules/adb` | 1 | adbd blocking FunctionFS fallback (no AIO on 3.10) |
| `bionic`, `build/make`, `system/core` | 1, 2, 2 | unaligned `DT_REL` reads; `BOARD_SKIP_RECOVERY_PATCH` and optional EROFS images; cgroup v1 freezer and F2FS format without quota files |
| `external/erofs-utils` | 1 | erofs-utils 1.8.4 as separate host tools (`mkfs.erofs.modern`) for the optional EROFS images |
| `system/vold` | 1 | mount point of a card used as internal storage is created after the filesystem check |
| `system/bpf`, `system/netd` | 1 + 1 | no-eBPF path (iptables + xt_qtaguid) for kernel 3.10 |

Code in these patches comes from or follows: AOSP / LineageOS (all base code), the Android 11
`CameraClient` / `CameraHardwareInterface` (HAL1), the Android 11 netd/adbd designs, the tuna netd
port `Oichkatzelesfrettschen/android_system_netd` (PR 3, cross-check for the no-eBPF netd) and
Linux 5.15 for the Binder freeze ABI. See `../CREDITS.md`.

## Things you should know before applying

* The 18.1-era patches `0001`..`0005` that used to be here are gone: `0001` (battery data node)
  is already in the kernel repository, `0003`..`0005` (gps, media, display) are contained in the
  new series for those projects. `0002-dts-talkman-camera-usbc-charger-audio.patch` is still
  here: it is a kernel DTS patch that neither applies nor reverses cleanly on the 19.1 kernel
  branch any more (partly landed, partly changed); treat it as history and look at the kernel
  repository instead.
* **Settings colour-profile pictures.** The four preview images are Microsoft assets from the
  Windows "Color profile" app and are not in the patch. `extract-all.sh` cuts them out of your own
  phone's `displaysettings.appx` into `extract/out/`, and `apply.sh` copies them into
  `res/drawable-nodpi/`. Without them it writes grey placeholder PNGs so Settings still builds.
* **Colour profile data.** `LumiaColorProfileController` and `LumiaSunlightController` contain constants derived from the
  Windows display driver data for this panel model (not per-unit), and reads the unit's own
  factory calibration at run time from `/data/system/lumia/linearDispCalProd.bin` (copied from
  the phone's DPP partition by the device's init script). Nothing per-unit is stored here.
* **Windows colour pipeline.** Off by default. It is switched on with
  `persist.sys.talkman.colour_win=1` and then used for the Windows profiles in Settings. It needs a
  kernel from the `lineage-19.1` branch with the `talkman_pp` node, `liblumiacolour_jni`
  (`colour/jni/`) and `/vendor/etc/lumia_colour_prior.bin`, which `extract-all.sh` makes from
  `ColorData.bin` of your phone. If one is missing, the simpler matrix is used.
* **Zygote (patch `0007`) and `system/vold` belong together and need the kernel branch `lineage-19.1`
  of 2026-12-23 or newer** (three `fs/pnode.c` fixes). On an older 3.10 kernel the two patches lead
  to a kernel panic at boot when a memory card is used as internal storage: it happened on our phone
  in 2 of 2 starts.
* `PackageManagerService` (patch `0006` of `frameworks/base`) lets microG spoof signatures on a
  release build. Skip that patch if you do not ship microG.
* Not exported (no clean base): `external/chromium-webview/prebuilt/arm/webview.apk` is a
  Git-LFS binary replaced by the maintainers (a newer WebView); fetch the WebView you want
  yourself. The kernel (`kernel/mmo/msm8994`) has its own repository. `device/msft/talkman`
  and `vendor/msft/talkman` are this repository and `extract/`.
* Kernel-side counterparts of some patches (Binder freezer ioctls for the app freezer, QTAGUID
  options for no-eBPF) are in the kernel repository, branch `lineage-19.1`.

RM-1104 / 4VM_08r only.
