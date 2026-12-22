# Platform: lineage-19.1 to 24

Patches, vendor files, build and first boot of the Lumia 950 (talkman). **Nothing
here was built or booted on Android 17.**

States: ported, already in 24, not applicable, needs phone, needs framework
patch, open, camera / display (other port work).

## lineage-19.1 `patches/`

"Applies" means `git apply --check` on the source this branch pins. Projects
that exist only on android.googlesource.com were not fetched.

| 19.1 patch | State | Reason |
|---|---|---|
| `bionic`: unaligned `DT_REL` | camera | Applies. 19.1 needs it for re-laid-out camera libraries. |
| `build/make`: `BOARD_SKIP_RECOVERY_PATCH` | already in 24 | `BOARD_USES_FULL_RECOVERY_IMAGE := false`; the recovery patch is applied only on request. |
| `frameworks/av` 0001 HAL1 client, 0002 AVC level | camera | 0001 not ported; 0002 in `camera-clark/patches/`. |
| `frameworks/base` 0001 `openLegacy`, 0002 DngCreator, 0005 camera key | camera | 0002 in `camera-clark/patches/`. 24's key handler replaces 0005. |
| `frameworks/base` 0003 freezer, `system/core` freezer | needs framework patch, open | Android 17 wants the cgroup v2 freezer. Not a boot problem; kernel support was not checked. |
| `frameworks/base` 0004, `packages/apps/Settings` colour profile | display | |
| `frameworks/base` 0006 microG | already in 24 | LineageOS has it. |
| `frameworks/opt/net/ims` | not applicable | 24 uses PhhIms. |
| `frameworks/opt/telephony` `setDataProfile` | not applicable | The radio wrapper is HIDL 1.4, which has the call. |
| `hardware/interfaces` audio optional transport | open, phone | Android 17 still opens the optional services without the check. The 19.1 symptom was ACDB state being torn down; see whether the audio service restarts. |
| `hardware/qcom/audio` | ported in part | Added `manifests/patches/msm8994-audio-gain-cal-guard.patch`. The Windows ACDB loader ABI is not ported: 24 loads Cityman ACDB with another loader. |
| `hardware/qcom/bt`, `display`, `gps`, `media` | already in 24 | The pinned forks and `talkman-manifests` patches cover the build problems. |
| `lineage-sdk` `CAMERA_LAUNCH` | camera | Not needed without 0005. |
| `packages/modules/adb` blocking FunctionFS | not applicable, needs phone | Applies, but the 24 kernel has FunctionFS AIO. Check adb first. |
| `system/bpf`, `system/netd` | not applicable | The 24 kernel has eBPF and cgroup BPF; the legacy patches cover 3.10. |
| `vendor/lineage` charger guard | not applicable | 24 uses `charger_res_images`. |
| `0002-dts-talkman-...` | not applicable | Kernel change; the kernel is prepared separately. |

Of the pinned external patches, all applied or were already there on the
fetched projects. Four AOSP projects were not checked.

## Other 19.1 platform items

| 19.1 item | State | Reason and paths |
|---|---|---|
| Charging control on `battery_charging_enabled` | ported, off, needs phone | `TALKMAN_CHARGING_CONTROL=true m`. Lineage AIDL health service, `sepolicy-chargingcontrol/`. Never `charging_enabled`; no limit is changed. |
| Boot log | ported in part, off | `TALKMAN_BOOTLOG=true m` logs to `/data/vendor/bootlog` from the first boot. The 19.1 `/cache` and pstore logger is open. |
| Dumpstate board dump | open | Needs a new AIDL service. Not needed to boot. |
| Vibrator amplitude (`vtg_level`) | open | The pinned adapter is already patched by `apply-vibrator-effect-list.py`; amplitude needs a second patch on it or an own AIDL HAL, and a phone to tune. |
| Off-mode charging | needs phone | `on charger` and `/system/bin/charger` exist in `init.talkman.rc`. |
| `updater/`, `microg/`, `freezer/`, `apps/` | open or other port work | Not needed to boot. |

## Vendor files

24 does not build them from your files: `manifests/talkman.xml` pins the
prebuilt tree `giannoccarol/android_vendor_msft_talkman` @ `c12546a`.
Compared with the 19.1 hash list:

| Files | State | Reason |
|---|---|---|
| MSM8992 ADSP, CPE, Venus, Bluetooth | already in 24 | Same hashes as 19.1. |
| MBA and modem | already in 24 | Deliberately absent; loaded from the phone's modem partition. |
| `bdwlan30.bin`, `qwlan30.bin`, `otp30.bin` | ported (tool), needs phone | The tree has the 950 XL ones. `tools/talkman-vendor-files.py wifi` installs the 19.1 set from your bullhead vendor image and the public ath10k package. |
| PN547 firmware library | ported (tool), optional | `talkman-vendor-files.py nfc` writes `nfc/src/owner-local`; see `nfc/OWNER-BUILD.md`. |
| Lumia 950 ACDB (8 files) | open | Needs a matching loader and HAL ABI. 24 uses Cityman ACDB. |
| Sensor and camera files | other port work | |
| `SynaFWVendor1.img` | not applicable | The kernel does not request it. |

```sh
python3 -I tools/talkman-vendor-files.py check ../../../vendor/msft/talkman
python3 -I tools/talkman-vendor-files.py wifi ../../../vendor/msft/talkman \
    --bdwlan bullhead-vendor/firmware/bdwlan30.bin --ath10k firmware-6.bin
python3 tools/check-copy-sources.py --vendor ../../../vendor/msft/talkman
```

`wifi` changes the vendor git checkout; `repo sync` may then refuse to update it.

## Blockers, most important first

| Blocker | State | What to do |
|---|---|---|
| No recovery for the 950 that installs Android 17 | open | The talkman zip ships no LK or TWRP, the installer's TWRP cannot run Android 16 zips, and `bootchain/` is for the **950 XL only**. Settle how to install before building. |
| Nothing has been built | open | Modules from AOSP projects and the kernel headers were not resolved against a full tree. |
| PMI8994 safety timer | open, kernel | The boot-tested talkman DTB used with `TALKMAN_COMPAT_DTBS=1` has `qcom,charging-timeout-mins = 768`. 19.1 sets 0 after charging latched off until USB was removed (slow charger, screen on). |
| Data of Android 16 or older, cache not ext4 | already in 24 | The zip stops. Format Data, and format cache as ext4. |
| Partition sizes and names | already in 24 | Fit the 950 layout in `docs/INSTALL-18.1-historical.md`. |

Doubtful, not changed (no proof that 24 is wrong):

- `manifest.xml` has `target-level="5"`, while the oldest compatibility matrix in the pinned
  `hardware/interfaces` is level 7. The VINTF check of the build may complain.
- `boot_cpus=0-3` (19.1: `0-5`); the power script brings cpu4-5 up.
- No `androidboot.usbconfigfs=0`; the USB script uses `android_usb`. Check if adb does not appear.
- `write /sys/bus/i2c/devices/2-0020/check_fw` in init is a bullhead leftover; the 950 touch is on `i2c-1`.
- Service `bugreport` points at `/vendor/bin/dumpstate`, and `cnss_diag` is not shipped.

## First boot checklist

1. Back up the phone, at least `modemst1`, `modemst2`, `modem`, `persist`, `DPP`.
2. Keep a way back: the 19.1 zip and a recovery or mass storage mode that works.
3. Never flash anything from `bootchain/`.
4. `manifests/setup.sh`; stop on any `FAIL`. Run the two vendor commands above.
5. Build with `TALKMAN_BOOTLOG=true` (and `userdebug`).
6. Format Data, cache as ext4, then install.
7. No adb after 10 minutes: read `/data/vendor/bootlog` from recovery or mass storage.
8. Then check: adb; touch and display; `dmesg` for `modem ONLINE`; audio service not
   restarting; Wi-Fi and Bluetooth; charging on a wall charger and on a PC port, and
   off-mode charging. Watch the temperature and battery on the first hours.

## Host tests

`tools/tests/test_talkman_vendor_files.py`, `tools/tests/test_check_copy_sources.py`,
`manifests/tests/` (set `TALKMAN_TEST_AUDIO_GIT` and the other donors, see
`manifests/patches/README.md`).
