# Camera: lineage-19.1 to 24

The lineage-19.1 Clark camera stack of the Lumia 950 next to the Angler one of
the 24 tree. **Nothing here was built or booted on Android 17, and no sepolicy
was compiled.**

States: ported, already in 24, not applicable, needs phone, needs framework
patch, open. "Ported" means the source or rule is in this tree, not that it works.

## Choosing the family

```sh
TALKMAN_CAMERA_FAMILY=clark m      # default: angler
```

Only `angler` and `clark` are accepted; anything else stops the build
(`camera-family.mk`). A build has one family: the other one's modules and vendor
files are not visible to it.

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
| EIS (`wineis`, warp preload), AF posture | ported, needs phone | Use HIDL `android.frameworks.sensorservice@1.0`. Android 17 registers it only if the framework manifest declares it; check `lshal`. If it is missing, both need the AIDL `libsensorndkbridge`. |
| GLES use (`talkman_clarity.h`, ARC workers) | ported, needs phone | Only LL-NDK `libEGL` / `libGLESv3`. No private platform library and no OpenCL loading in own code. |
| Clark `libOpenCL.so` | open | The Clark fragment installs it, as on 19.1; whether it fits the Adreno driver of 24 was not checked. |
| Camera provider | already in 24 | Binderized provider, one `legacy/0`. 19.1's passthrough provider is not used. |
| `qcamerasvr` | ported | One definition per family. Restarts on media/servicemanager restarts come from `init.cityman.services.rc`. |
| Properties and their defaults | ported | Same names and values as 19.1, see below. |
| sepolicy | ported, needs phone | Additions only; cameraserver rules moved to `hal_camera_default`. No permissive domain. Never compiled: `hal_camera_default_tmpfs` may clash with platform policy. |
| Hill flash | ported, off, open | As on 19.1: `TALKMAN_HILL_FLASH=true` **and** `persist.vendor.camera.talkman.re16.hillflash=1`. No current, protection or `hill_nvm_force` changed (ceiling 600 mA total). `talkman-hill-setup.sh` is started as root by init without its own domain; under enforcing Android 17 it will most likely not start. |
| ARC CPU/GPU clock floor (`re16.arcworker=1`) | ported, off, needs phone | Writes the same `min_pwrlevel` as the 24 power HAL; check that they do not fight. |
| Aparat Lumia app | not applicable here | Not bundled. Its SELinux domain (`lumia_camera_app`) and the rules that let it talk to `talkman_arc` were not ported; they belong to whoever bundles the app. |
| Stage L2 and W13 | open | Other work; only what 19.1 had at `b92703f5` is here. |

## Properties where 19.1 disagrees with itself

`system.prop` of 19.1 sets the PDAF switches to 0, `vendor.prop` sets them to 1:
`persist.camera.talkman.{pdaf,pdafall,pdafbottom,pdafdiag,pdafmotor,pdafprobe}`
and `persist.camera.pdaf.enable`. Both are carried into the same partitions, so
`vendor/build.prop` wins as on 19.1: **PDAF is on**. Check this on the phone
(`getprop`).

## Platform patches (19.1 `patches/`)

"Applies" is `git apply --check` on the LineageOS branches this port pins. None
is added to `manifests/patches`.

| 19.1 patch | State | Effect for camera |
|---|---|---|
| `bionic` 0001 unaligned `DT_REL` | needs framework patch | Applies. **Required for clark**: without it `libmmcamera_isp_linearization40.so` and `libmmcamera_isp_mesh_rolloff44.so` fault (`SIGBUS`) on the 3.10 kernel. Apply it before the first clark boot. |
| `frameworks/av` 0001 native HAL1 client | needs framework patch, open | Does not apply; has to be rewritten for Android 17's cameraserver. Until then `persist.camera.talkman.nativehal1=1` has no framework side and Camera1 goes through `Camera2Client`. **Not 1:1 with Windows** where the app uses native HAL1. |
| `frameworks/av` 0002 AVC level preset | needs framework patch, open | Does not apply. `debug.stagefright.talkmanavc=1` does nothing. |
| `frameworks/base` 0001 `Camera.openLegacy` | needs framework patch, open | Does not apply; only useful with `av` 0001. |
| `frameworks/base` 0002 DngCreator colour profile | needs framework patch | Applies. Without it DNG files carry the stock matrices: **not 1:1 with Windows**. |
| `frameworks/base` 0005 camera key | needs framework patch, open | Does not apply. `gpio-keys.kl` maps the button (`FOCUS`, `CAMERA`); hold-to-launch from the lock screen as in Windows is missing unless the 24 key handler provides it (not checked): **not 1:1 with Windows**. |
| `lineage-sdk` `CAMERA_LAUNCH` default | needs framework patch | Reported to apply in [platform.md](platform.md); only useful with 0005. |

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

- The `bionic` patch above.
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
   linker error or `SIGBUS`, no denial.
3. `dumpsys media.camera`: both cameras, rear and front characteristics.
4. Rear preview, then front preview: orientation, format, frame rate.
5. Camera1 JPEG, then Camera2 JPEG and DNG; check the images, not the file names.
6. Repeated capture, close and reopen; `sys.boot_completed` and a media restart.
7. AF: tap, continuous, recovery; PDAF on and off; front fixed focus.
8. AE, AWB, LSC, colour: indoor, outdoor, low light; front low light.
9. Video 1080p and 4K, EIS, OIS.
10. Flash and torch at the default current; watch the temperature.
11. ARC with the app, when the app is there.
12. Hill flash only after all of the above, with its own procedure and both
    opt-ins; never above 600 mA total.
13. Camera key and lock screen.

## Host checks

| Check | Result |
|---|---|
| `python3 -m unittest discover -s tools/tests` (includes `test_camera_family_switch.py`: both values, one of each core module and daemon, wrong value fails) | OK |
| `tools/test-camera-family.py` with `camera-clark` and `camera`, and with the 19.1 sources | 6 cases OK |
| `make -f tools/test-camera-includes.mk` | OK (angler) |
| Syntax-only compile with clang 18 for ARM32, LineageOS 24 headers and kernel headers, stub generated headers | 68 C/C++ units OK. Not compiled: `talkman_wineis_observer.cpp`, `af_posture_sensor.cpp` (generated HIDL headers), the framework camera classes, assembly, chromatix wrappers. |

A syntax check is not a build: no linking, no Soong or Make rules, an older clang.
