# Talkman camera: gate for bringing the 19.1 stack to 24

The 19.1 baseline ([device f076a41](https://github.com/KrzysMak1/android_device_msft_talkman/tree/f076a41f20280b1245ff5394fb38c4a926066720))
uses Clark QCamera2. Device 24 at 7315bed uses a different QCamera2 with the
[Angler vendor declaration](https://github.com/giannoccarol/android_vendor_msft_talkman/blob/c12546ad3fa10a687cd9709b5b3960a04aa97bd7/talkman-vendor.mk).
Both install a 32-bit camera stack under the same module names. The metadata
parameter count is 213 vs 192, and sensor exposure time is entry 143 vs 139.
The vendor daemon and HAL exchange these identifiers; changing an enum to make
the numbers agree is **not** a port.

## State (2026-12-22)

Steps 1 to 4 below are done in source: `camera-clark/`, selected with
`TALKMAN_CAMERA_FAMILY=clark`, next to the unchanged Angler stack. Not built,
not booted: step 2's build and link against a real tree, the check of the
produced image and all of step 5 are open. Details, platform patches and the
phone test order: [`docs/port/camera.md`](docs/port/camera.md).

## Early source check (no Android SDK or phone)

From the Android source root, for the current 24 configuration:

```sh
python3 device/msft/talkman/tools/check-camera-family.py --expect angler \
    --vendor-mk vendor/msft/talkman/talkman-vendor.mk
```

For comparison, pass the **selected** `--qcamera PATH/TO/camera/QCamera2` and
the vendor makefile(s) that install the daemon, sensor loader and OEM library.
19.1's source declaration is `extract/vendor-tree/talkman-camera-xml.mk`.
Use `--expect clark` when testing a Clark configuration. To test both pins:

```sh
python3 tools/test-camera-family.py "$DEVICE19/camera/QCamera2" \
    "$DEVICE19/extract/vendor-tree/talkman-camera-xml.mk" \
    camera/QCamera2 "$VENDOR24/talkman-vendor.mk"
```

This identifies **reviewed source declarations**, not installed ELF files.
It fingerprints the ordered enum, metadata header and camera vendor fragment,
rejects unknown revisions and duplicate core destinations, and never opens
anything mentioned in a vendor makefile. It does not evaluate arbitrary Make
conditions: pass the fragments actually selected by the product. A changed
vendor makefile needs re-review, not a blindly updated digest.

## Migration and acceptance order

1. Select the full Clark QCamera2 HAL1/HAL3, its matching mm-camera/mm-jpeg
   interfaces and Clark vendor camera family together. Keep the 24 Angler
   build available as a separate configuration; no two modules or vendor
   copies may claim the same library or daemon destination. Do not copy
   thermal or other non-camera files from the 19.1 vendor fragment.
2. Port modern framework integration around Clark, not Angler metadata into
   Clark. Build/link 32-bit HAL, interfaces and dependencies against the actual
   24 tree and kernel UAPI. Retain the 24 binderized provider unless independently
   qualified; 19.1's provider fragment is passthrough. Check 32-bit loader and
   vendor dependencies and a single `legacy/0` service in the produced image.
3. Use Talkman's rear `mot_imx230`, front Ducati, BU24210 actuator, AF/AWB/LSC
   and Icaros sources plus the matching vendor configuration. Resolve the real
   installed sensor list and generated calibration inputs; do not substitute
   Cityman defaults, publish private data, or invent an unverified camera ID.
   The [24 experimental kernel](https://github.com/KrzysMak1/android_kernel_mmo_msm8994/blob/8acdafb525f38e5f7d60f9faf6bdc116049c174f/arch/arm64/boot/dts/mmo/msm8992-chi.dtsi)
   already includes `common/talkman-camera.dtsi`. Verify the *built DTB*, not
   just a source filename. Preserve Hill flash's baseline opt-in and match
   the sensor module, userspace flash driver and kernel configuration.
4. Reconcile the existing `qcamerasvr` service rather than registering a
   second one. Validate provider startup, camera enumeration and device-node
   access under the target policy. Do not treat relaxing policy as a pass.
5. On the same RM-1104, compare with the baseline: cold boot enumeration,
   rear/front preview, Camera1 JPEG, Camera2 JPEG/DNG with valid image data,
   repeated capture/close/reopen, AF recovery, fixed front focus, video,
   OIS and the intended torch/flash mode if enabled on the reference. Record
   actual outputs, orientation, dimensions and save time, not just service
   names. Test the camera key and lock-screen intent with the intended app.

The separate [Aparat Lumia source](https://github.com/KrzysMak1/talkman_camera_app/tree/3676431a1c08e17760349cfe157609382b40ede9)
is a Gradle app, versionCode 9668 and target SDK 36. A manifest checkout alone
doesn't build it. Qualify an independently built and correctly signed release
before changing the ROM's default; installing an app cannot establish HAL parity.
