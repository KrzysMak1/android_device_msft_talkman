# Camera: lineage-19.1 to 24

The lineage-19.1 Clark camera stack of the Lumia 950 next to the Angler one of
the 24 tree. **Nothing here was built or booted on Android 17.** The sepolicy
was compiled only outside the Android build (see Host checks).

States: ported, already in 24, not applicable, needs phone, needs framework
patch, open. "Ported" means the source or rule is in this tree, not that it works.

## Choosing the family

```sh
device/msft/talkman/camera-clark/apply-patches.sh .   # once, from the top of the tree
TALKMAN_CAMERA_FAMILY=clark m                         # default: angler
```

Only `angler` and `clark` are accepted; anything else stops the build
(`camera-family.mk`). A build has one family: the other one's modules and vendor
files are not visible to it. A clark build also stops while `bionic` is not
patched (`BoardConfigCamera.mk`; `TALKMAN_CAMERA_SKIP_LINKER_CHECK=true` skips
the check). angler needs no patch.

| | angler (default) | clark |
|---|---|---|
| HAL, interfaces, sensor modules | `camera/`, `camera-sensors/` | `camera-clark/` |
| Vendor files | pinned `vendor/msft/talkman` | the same without its Angler camera files, plus `vendor/msft/talkman-camera-clark/` (your extraction) |
| Init | `camera/init.talkman.camera.rc` | `camera-clark/rootdir/etc/init.talkman.camera{,.services}.rc` |
| Properties | `device.mk` (as before) | `camera-clark/properties.mk` |
| sepolicy | `sepolicy/` | also `camera-clark/sepolicy/` |
| Daemon target SDK | 27 | 25 |

Use a clean `out/` (or `m installclean`) when switching. `CITYMAN_CAMERA_*`
options belong to angler and stop a clark build.

## Vendor files for clark

Nothing binary, no Microsoft file or table and no calibration is in the
repository. From the device tree:

```sh
camera-clark/extract/extract-all.sh \
    --clark /path/to/proprietary_vendor_motorola \
    --lumia /path/to/your-lumia-950-files \
    --talkman19 /path/to/android_device_msft_talkman   # a lineage-19.1 checkout
```

| Group | Files | What you supply |
|---|---:|---|
| `clark`, `clark-patched` | 118 | `TheMuppets/proprietary_vendor_motorola`, `lineage-17.1` @ `e7d7ee73` |
| `camera-modified` | 12 | the same; `patchers/` rebuilds the camera changes |
| `lumia` | 20 | your own Lumia 950: camera and tuning files, OIS `.kar`, tables generated from them |
| `lcm` | 2 | made from the `lumia` files; needs the Python package `unicorn` |
| `talkman19` | 9 | the ARC (Lumia processing) binaries and the actuator tables of the 19.1 tree |
| `vendor-tree` | 8 | copied from `extract/vendor-tree/` |

Every file is checked against `extract/sha256-manifest.txt`. A clark build stops
with the names of the missing key files. The per-unit AF calibration and NVM
dumps are never needed for the build and must not be committed. Extraction of
the `clark`, `camera-modified` and `lumia` groups was **not run** for this port.

## Items

| 19.1 item | State | Reason and paths |
|---|---|---|
| QCamera2 HAL1 and HAL3, mm-camera and mm-jpeg interfaces, `libqomx_core` | ported, needs phone | `camera-clark/`. Changed for Android 17 headers and libraries; host syntax check only. Media extensions are set per module. |
| Runtime fixes of the 24 HAL (`MSG_NOSIGNAL`, `SIGPIPE`, `RTLD_NODELETE`, stream app data) | ported | The NV21 preview change of the Angler HAL was not carried over; check the preview format. |
| `mot_imx230` wrapper (long exposure, PDAF, gains), Ducati front sensor, BU24210 actuator, camera XML | ported, needs phone | Chromatix wrappers are built from the extracted Clark libraries. |
| Compat library, sensor ACK | ported, needs phone | |
| OIS start (`talkman-ois.rc`) | ported, needs phone | Needs the `.kar` firmware and the kernel driver. |
| Windows AF, AE/AWB, LSC, gamma, colour stages, workers | ported, needs phone | Host tests of these are not in the public 19.1 tree, so none were run. |
| ARC / Icaros daemon and workers | ported, needs phone | Own `talkman_arc` domain. Without the app nothing sends it requests from apps. |
| EIS (`wineis`, warp preload), AF posture | ported, needs phone | Use HIDL `android.frameworks.sensorservice@1.0`, unchanged. Still built and registered by `system_server`, which needs it declared: the framework manifest of LineageOS 23.0, and of an Android 17 fork of `system/libhidl`, declares it up to FCM level 8 (this tree: 5). The pinned AOSP `system/libhidl` was not readable: check `lshal` for `ISensorManager/default`. |
| GLES use (`talkman_clarity.h`, ARC workers) | ported, needs phone | Only LL-NDK `libEGL` / `libGLESv3`. No private platform library and no OpenCL loading in own code. |
| Clark `libOpenCL.so` | open | The Clark fragment installs it, as on 19.1; whether it fits the Adreno driver of 24 was not checked. |
| Camera provider | already in 24 | Binderized provider, one `legacy/0`. 19.1's passthrough provider is not used. |
| `qcamerasvr` | ported | One definition per family. Restarts on media/servicemanager restarts come from `init.cityman.services.rc`. |
| Properties and their defaults | ported | Same names and values as 19.1, see below. |
| sepolicy | ported, needs phone | Additions only; cameraserver rules moved to `hal_camera_default`. No permissive domain. Declares `vendor_camera_data_file` and `camera_config_file`, which 19.1 had in `sepolicy/`. `hal_camera_default_tmpfs` does not clash: no pinned policy declares it. |
| Hill flash | ported, off, open | As on 19.1: `TALKMAN_HILL_FLASH=true` **and** `persist.vendor.camera.talkman.re16.hillflash=1`. No current, protection or `hill_nvm_force` changed (ceiling 600 mA total). `talkman-hill-setup.sh` now runs in its own domain `talkman_hill` (`camera-clark/sepolicy/hill.te`) with each Hill parameter labelled; `hill_nvm_force` is not writable for it. It uses vendor tools only and no `restorecon`. The label of the torch LED rests on a guessed sysfs path (`ls -Z` on the phone). |
| ARC CPU/GPU clock floor (`re16.arcworker=1`) | ported, off, needs phone | Writes the same `min_pwrlevel` as the 24 power HAL; check that they do not fight. |
| Aparat Lumia app | not applicable here | Not bundled. Its SELinux domain (`lumia_camera_app`) and the rules that let it talk to `talkman_arc` were not ported; they belong to whoever bundles the app. |
| Stage L2 and W13 | open | Other work; only what 19.1 had at `b92703f5` is here. |

## Properties where 19.1 disagrees with itself

`system.prop` of 19.1 sets the PDAF switches to 0, `vendor.prop` sets them to 1:
`persist.camera.talkman.{pdaf,pdafall,pdafbottom,pdafdiag,pdafmotor,pdafprobe}`
and `persist.camera.pdaf.enable`. Both are carried into the same partitions, so
`vendor/build.prop` wins as on 19.1: **PDAF is on**. Check this on the phone
(`getprop`).

## Platform patches

`camera-clark/apply-patches.sh <tree>` applies `camera-clark/patches/`. It can be
run again; `FAIL` means the source moved. `manifests/setup.sh` does not run it.
Run it after `setup.sh`.

| 19.1 patch | State | Effect for camera |
|---|---|---|
| `bionic` 0001 unaligned `DT_REL` | patch, unchanged | **Required for clark**: without it `libmmcamera_isp_linearization40.so` and `libmmcamera_isp_mesh_rolloff44.so` fault (`SIGBUS`) on the 3.10 kernel. The build stops without it. |
| `frameworks/av` 0002 AVC level preset | patch, rebased | With `debug.stagefright.talkmanavc=1` (set by clark): AVC Main, two B frames, level from size and rate, 1080p60 and 720p60. AOSP path without the property. Whether the encoder takes it needs the phone. |
| `frameworks/base` 0002 DngCreator colour profile | patch, unchanged | Acts only on the vendor tag of the clark HAL with the known profile. Without it DNG files carry the stock matrices: **not 1:1 with Windows**. |
| `frameworks/av` 0001 native HAL1 client, `frameworks/base` 0001 `Camera.openLegacy` | not ported, open | See below. |
| `frameworks/base` 0005 camera key | not needed | The key handler of this tree (CitymanParts, `config_deviceKeyHandlerLibs`) takes scan codes 528 and 766 before `PhoneWindowManager`'s camera case. |
| `lineage-sdk` `CAMERA_LAUNCH` default | not needed | It adds the default 0 and only fed 0005. Applies, but changes nothing without an overlay. |

### Camera key: 19.1 against the 24 key handler

With a camera app in front both keys go to the app, as on 19.1. Otherwise the 24
handler starts the camera on release, not on press, and from the lock screen or
with the screen off after 0.8 s (19.1: 1 s), with a short vibration. **Not 1:1
with Windows.** Read from the source, not tried.

### Native HAL1 is missing

The 19.1 patch (about 3500 lines) brought back `CameraClient` and
`CameraHardwareInterface`, which Android 12 removed. On the pinned Android 17
`cameraserver` a rewrite would also have to:

- accept HIDL device version 1.0 in `CameraProviderManager` (only major 3 now);
- create the client in `CameraService::makeClient` (1.0 is rejected);
- add `ICameraService.connectLegacy` and its client side;
- adapt the old classes to `AttributionSourceState`, string camera ids and the
  present `BasicClient` interface.

That cannot be judged without a build, so there is no patch.
`ICameraDevice@1.0` still exists in `hardware/interfaces`.

What it means for the app (`LumiaControls.openCamera`): `openLegacy(id, 0x100)`
throws `Unsupported HAL version`, the app catches it and uses `Camera.open`,
which goes through `Camera2Client`. The vendor Camera1 parameters are not there
(`manual-focus-*`, `manual-exposure-modes`, `exposure-time`, manual white
balance, `cur-focus-scale`, `cur-iso`), so those controls and the contrast AF
diagnostic do not work in Camera1. Use the app's Camera2 controller (sensor
exposure and ISO, lens focus distance, `org.lineageos.lumia.camera.kelvin`); the
app already switches to Camera2 once when its ARC processing is on, which is the
default on talkman. `persist.camera.talkman.nativehal1=1` stays set and has no
effect. **Not 1:1 with Windows** where the app relied on HAL1.

## What the 24 kernel must provide

`KrzysMak1/android_kernel_mmo_msm8994`, `lineage-24.0-experimental` (checked at
`ba2a58da45c`, source reading only) already has these; nothing was changed there.

| Need | Where |
|---|---|
| Camera and flash drivers of 19.1 | `drivers/media/platform/msm`, `drivers/leds`, `include/media`, `include/uapi/media` (same as 19.1 but one debug line in `vidc`) |
| `talkman_eaca_ois_mode` / `_runtime` (actuator, OIS) | `talkman_eaca_actuator.inc` |
| `camif_front_line_pad` | `msm_isp44.c` |
| `msm_sensor` parameter `talkman_cci_ack_last` | `msm_sensor.c` |
| Nodes `mot_imx230`, `ducati`, `microsoft,talkman-eaca-actuator`, `qcom,camera@0..2`, `led:flash_0/1`, `led:torch` | `arch/arm64/boot/dts/mmo/compat/talkman-camera-duke.dtb`, used with `TALKMAN_COMPAT_DTBS=1` (set by this tree); actuator supply change of 2026-12-12 included |
| Hill flash driver | built with `TALKMAN_HILL_FLASH=1`, which `TALKMAN_HILL_FLASH=true` passes; the DTB then comes from `make-talkman-hill-dtb.sh` |

Check the built DTB, not only the source.

## Open before a first clark build

- `camera_config_file` also labels `/system/etc/camera`, where clark installs two
  XML files. The platform `sepolicy_tests` expect a system file type there; that
  test was not run.
- The torch LED path in `camera-clark/sepolicy/file_contexts` (see Hill flash).
- Vendor image size and inodes (`272629760` bytes, 4096 inodes): the clark files
  were not measured against them.
- `msm8992` thermal, QMI and fastcv libraries now come from the pinned vendor
  tree, not from the files 19.1 paired with these blobs.
- `talkman_dng_profile.h` holds colour matrices measured on one unit (public in
  19.1); other units may differ.

## Phone test order

Same phone, compared with 19.1. Keep a way back. Collect `logcat`, `dmesg` and
SELinux denials at each step and stop at the first failure.

1. Angler build first: it must behave as before this change.
2. Clark boot: `qcamerasvr` running, provider running, one `legacy/0`, no
   linker error or `SIGBUS`, no denial; `lshal` lists `ISensorManager/default`.
3. `dumpsys media.camera`: both cameras, rear and front characteristics.
4. Rear preview, then front preview: orientation, format, frame rate.
5. Camera1 JPEG, then Camera2 JPEG and DNG; check the images, not the file names.
6. Repeated capture, close and reopen; `sys.boot_completed` and a media restart.
7. AF: tap, continuous, recovery; PDAF on and off; front fixed focus.
8. AE, AWB, LSC, colour: indoor, outdoor, low light; front low light.
9. Video 1080p and 4K, EIS, OIS. Then 1080p60, and with
   `debug.stagefright.talkmanavc=0` if recording fails.
10. Flash and torch at the default current; watch the temperature.
11. ARC with the app, when the app is there.
12. Camera key: app in front, home screen, lock screen, screen off.
13. Hill flash only after all of the above, with its own procedure and both
    opt-ins; never above 600 mA total. First `ls -Z` on
    `/sys/class/leds/flash-torch/brightness` and the `hill*` parameters, then
    `logcat -s talkman-hill` and denials of `talkman_hill`.

## Host checks

| Check | Result |
|---|---|
| `python3 -m unittest discover -s tools/tests` (includes `test_camera_family_switch.py`: both values, one of each core module and daemon, wrong value fails) | OK |
| `tools/test-camera-family.py` with `camera-clark` and `camera`, and with the 19.1 sources | 6 cases OK |
| `make -f tools/test-camera-includes.mk` | OK (angler) |
| Both patch scripts on the pinned sources, alone and after the `talkman-manifests` patches; second run | `OK`, then `DONE` |
| `tools/tests/test_camera_clark_linker_check.py`, `test_camera_clark_hill_policy.py` | OK |
| Policy: pinned `system/sepolicy`, Lineage common, `sepolicy/`, iris and `camera-clark/sepolicy/` with m4 and checkpolicy 3.5 (two new policy capabilities and `nlmsg` rules removed, release flags set to true) | Compiles; clark adds no `neverallow` failure to the 257 the angler build of this harness has. No `checkfc`, no `sepolicy_tests`. |
| `DngCreator` profile lookup against the pinned camera headers; parser rejection paths | OK (the whole file was not compiled; `linker` and `StagefrightRecorder` not at all) |
| Syntax-only compile with clang 18 for ARM32, LineageOS 24 headers and kernel headers, stub generated headers | 68 C/C++ units OK. Not compiled: `talkman_wineis_observer.cpp`, `af_posture_sensor.cpp` (generated HIDL headers), the framework camera classes, assembly, chromatix wrappers. |

A syntax check is not a build: no linking, no Soong or Make rules, an older clang.
