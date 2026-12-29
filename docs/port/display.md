# Display colour, LiveDisplay and Vulkan: lineage-19.1 to 24

State of the port of the Lumia 950 (talkman) fixes. **Nothing here was built or
booted on Android 17.** "19.1:" names a file of the lineage-19.1 device tree;
other paths are in this tree.

States: ported, already in 24, not applicable, needs phone, needs framework
patch, open. A framework patch here means a patch that is written and applies to
the pinned source, but that someone has to apply.

## Options

All off by default. They are environment variables, for example
`TALKMAN_LIVEDISPLAY=true m bacon`.

| Variable | What it turns on |
|---|---|
| `TALKMAN_DISPLAY_PATCHES=true` | Run `display/apply-patches.sh <tree>` first. Colour profile, PCC path, Extra dim (19.1 had all three on, and they worked on the phone there). |
| `TALKMAN_LIVEDISPLAY=true` | LiveDisplay RGB calibration service. |
| `TALKMAN_VULKAN_TESTS=true` | Four Vulkan check programs on the system partition. |

Always on, as bug fixes: Extra dim is hidden without the patches, and the Vulkan
driver and `libllvm-qgl.so` have the SELinux label that apps need to load them.

## Colour

| 19.1 item | State | Reason and paths |
|---|---|---|
| Extra dim black screen (19.1: `patches/frameworks/base/0004`, `ReduceBrightColorsTintController`) | ported, needs framework patch | The same code is in Android 17 and the 24 tree offered Extra dim. Now `overlay-color` hides it; `display/patches/frameworks/base/0001` fixes it and `display/overlay-patched` shows it again. Read from the source, not run on 24. |
| Lumia "Color profile": Standard, Vivid, Cool, Advanced (same patch, `LumiaColorProfileController`) | needs framework patch, then needs phone | `display/patches/frameworks/base/0003`. Display matrix at level 275, default Standard, `ro.talkman.color_profile`. Without the calibration file nothing changes. **Not 1:1 with Windows:** linear part only (the driver's polynomial, LUT and PA stages are missing), own white normalisation, saturated colours are approximate. |
| Transform in the display PCC (`persist.sys.talkman.colour_hw`) | needs framework patch, then needs phone | `display/patches/frameworks/base/0002`. Without the property the calls to SurfaceFlinger are the AOSP ones. External and virtual displays do not get the matrix while it is on. |
| Settings page (19.1: `patches/packages/apps/Settings`) | needs framework patch, then needs phone | `display/patches/packages/apps/Settings/0001`, Display > Color profile. **Not 1:1 with Windows:** the four preview pictures are Microsoft files and are left out. |
| Factory display calibration from DPP (19.1: `init.talkman.rc`, `talkman_dpp_file`) | ported, needs phone | `display/talkman-display-calibration.rc` copies `linearDispCalProd.bin` to `/data/system/lumia/`. 24 already mounts DPP read-only (`fstab.talkman`), so there is no second mount and no new type. `pureDispCalProd.bin` is not read by the code, so it is not copied. No calibration values are in the tree. |
| PCC node owner and label (19.1: `init.talkman.rc`, `genfs_contexts`) | ported | Same rc; `display/sepolicy-patched/`. Policy not compiled. |
| Natural / Boosted, Night Light (19.1: framework overlay) | already in 24, needs phone | `overlay-color`. Composed on the GPU unless the PCC patch is used. |
| `ro.surface_flinger.use_color_management` | not applicable | Android 17 SurfaceFlinger reports colour management itself. |
| Window blur off, Skia GL (`debug.hwui.renderer=skiagl`) | already in 24 | `supports_background_blur=0`, `debug.renderengine.backend=skiaglthreaded`; HWUI is not switched to Vulkan. |
| `persist.hwc.mdpcomp.enable=true` | open | Not in the 24 tree; not compared. Belongs to composition, not colour. |
| Display HAL patch (19.1: `patches/hardware/qcom/display`) | not applicable | Build fixes for the 19.1 HAL. 24 pins another msm8994 display tree. It has no colour code. |
| DNG colour profile (19.1: `patches/frameworks/base/0002`), `persist.camera.talkman.*color` | not applicable here | Camera. |
| `tools/misr` (PCC coefficient format check) | not applicable | Development tool; the format question was settled on 19.1 (two's complement). |

## LiveDisplay

| 19.1 item | State | Reason and paths |
|---|---|---|
| RGB calibration, HIDL `vendor.lineage.livedisplay@2.0-service-sysfs` | ported, needs phone | LineageOS 24.0 has an AIDL sysfs service in [hardware/lineage/interfaces](https://github.com/LineageOS/android_hardware_lineage_interfaces/tree/17defbdde35213d2fe2cb64815b128b0b690b10f/livedisplay/aidl/sysfs) (the manifest pin). `display/display.mk` enables only `DisplayColorCalibration`; VINTF fragment and init rc come with it. LineageOS labels `fb0/rgb`. Off by default: on 19.1 it ran but was never tried. |
| Manifest entry, `livedisplay/livedisplay.mk` | not applicable | Replaced by the AIDL fragment. |
| Denied directory search on 19.1 | ported | `display/sepolicy-livedisplay/`. |
| `config_enableLiveDisplay=false` (19.1 overlay) | ported, visibility only | The product overlay hides the unsupported LiveDisplay option only when `TALKMAN_LIVEDISPLAY` is not `true`. With explicit opt-in the SDK default remains unchanged. This does not switch any display setting, modify RGB calibration, or enable/disable hardware. Night Light and the ordinary Android color modes keep their existing separate overlay. |
| Sunlight, reading, adaptive backlight, picture adjustment | not applicable | The kernel has no such nodes; 19.1 did not enable them. |

## Vulkan

19.1 `vulkan/` holds own check programs (enumeration, offscreen drawing,
presentation), no loader, driver or wrapper. The driver is the Qualcomm
`vulkan.msm8992.so` of the vendor tree. On 19.1 enumeration, offscreen drawing
and presentation worked (Vulkan 1.0.49, single tests). 19.1 had no build switch:
`talkman-vulkan.mk` was always included.

| 19.1 item | State | Reason and paths |
|---|---|---|
| Driver blobs (`vulkan.msm8992.so`, `libllvm-qgl.so`) | already in 24 | Installed by the vendor tree (`hw/`). Not copied here. |
| Feature files `vulkan.level-0`, `version-1_0_3` | already in 24 | `device.mk`. |
| SELinux `same_process_hal_file` | ported | `sepolicy/file_contexts`. |
| Second copy of the driver outside `hw/` (19.1: `talkman-vulkan.mk`) | needs phone | 19.1 had its own `ld.config`. Android 17 should search `/vendor/lib64/hw`; not verified. If `cmd gpu vkjson` lists no device, look here. |
| `ro.hardware.vulkan=msm8992` | not applicable | The loader falls back to `ro.board.platform`, which is `msm8992`. |
| `vintf/vulkan.xml` | not applicable | A native entry without a service; the loader does not read it. |
| `talkman-vk-probe`, `-caps`, `-clear`, `-tri` | ported | `vulkan/`, behind `TALKMAN_VULKAN_TESTS`. Not built. The HAL part of the probe opens the vendor library from a system process, which the linker may refuse. |
| 32-bit probes, fence, memory, compute and other programs | not applicable | Extra bring-up tests; still in the 19.1 tree. |
| `talkman-vk-present` app, `talkman-vk-sfwin` | open | Window tests; the second uses private SurfaceFlinger interfaces. Not ported. |
| HWUI Vulkan | not applicable | The driver is 1.0 without `AHardwareBuffer`. Leave `ro.hwui.use_vulkan` unset. |

## What the 24 kernel must provide

The branch named in the manifest (`lineage-24.0-experimental`) has them in the
source; not booted.

- `/sys/class/graphics/fb0/rgb`: "r g b", 0 to 32768. Without it the
  LiveDisplay service aborts and restarts.
- `/sys/class/graphics/fb0/pcc_matrix` and `pcc_format`
  (`drivers/video/msm/mdss/mdss_mdp_overlay.c`), with the full-frame update
  after a change. Without them the framework falls back to the GPU.
- `rgb` and `pcc_matrix` are combined by the kernel, so LiveDisplay and the
  profile work together.
- `CONFIG_VFAT_FS` for DPP.

## Test on the phone, in this order

Without options:

1. `adb shell cmd gpu vkjson` lists one Adreno 418; no `avc: denied` for
   `vulkan.msm8992.so`.
2. Display settings: Natural, Boosted, Night Light. No Extra dim.

With `TALKMAN_DISPLAY_PATCHES=true`:

3. `ls -lZ /data/system/lumia/` shows `linearDispCalProd.bin` (544 bytes on 19.1).
4. `dumpsys color_display`, "Lumia color profile": `calibration: true`, a matrix.
5. `setprop persist.sys.talkman.colour_hw 0`, reboot: the four profiles and Extra
   dim on the GPU path.
6. Set it to 1, reboot: `cat /sys/class/graphics/fb0/pcc_matrix` is not the
   identity, no `PCC write failed` in logcat, colours look as in step 5.
7. Night Light, Extra dim and colour modes with each profile, over screen off and
   on. Compare frame statistics of both paths.

Then:

8. `TALKMAN_LIVEDISPLAY=true`: move the RGB sliders, together with a profile,
   reboot.
9. Against Windows: grey ramp and colour patches at equal brightness, best with a
   colorimeter. Screenshots do not show the PCC.
10. `TALKMAN_VULKAN_TESTS=true`: `talkman-vk-probe`, `-caps`, `-clear`, `-tri`.

## Host tests

- `sh tools/tests/talkman-display/run.sh`: the profile math and PCC
  coefficients from the patches, and the wiring of the options. No framework
  build.
- `tools/test-display-colors.py`: the colour overlay against the pinned
  framework and LineageOS resources.
- `python3 tools/tests/talkman-display/check_livedisplay_gate.py`: isolated
  Make condition evaluation (host temporary Makefile) and the one LiveDisplay visibility resource;
  no Android resource link, framework build, or display operations.
