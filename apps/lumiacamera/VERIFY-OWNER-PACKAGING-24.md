# Verify the actual LineageOS 24 Clark APK packaging

`AparatLumia` is a `PRESIGNED` prebuilt in this device tree. A successful
application build or a successful ROM build does not prove that the same
APK was packaged. The pinned Android 17 Make rule can conditionally
uncompress embedded content or realign a presigned prebuilt. Such a rewrite
may invalidate its signature. Do not change signing policy or re-sign a
built APK to hide a packaging mismatch.

This optional, read-only gate complements the existing
[owner APK verifier](https://github.com/KrzysMak1/android_device_msft_talkman/pull/50)
and the normal owner ROM preflight/build and image checks. It is specific
to the LineageOS 24 Clark product, not Angler or a presumed 19.1 layout.

## On the owner's computer, after a real build

1. Preserve an unchanged copy of the exact source review checkout with its
   original APK and README. Build and verify the actual signed candidate
   with the owner APK verifier and the genuine SDK `apksigner` / `aapt2`,
   using the original signer. Follow the separate owner-local staging
   instructions; keep the actual verified candidate SHA-256, source pin
   and successful build record. This check is not a substitute for that
   signature and metadata verification.
2. Complete the selected `lineage_talkman-cp2a-userdebug` Clark build and
   its real `target-files-package` in a fresh output directory with the
   exact reviewed inputs. Stop concurrent build or file writers. The
   actual `module-info.json` for that same PRODUCT_OUT must exist. If the
   build did not produce it, generate the normal `m module-info` target
   on the owner machine with the same exact product and output; do not
   create, edit or substitute a module-info record yourself.
3. Run this standard-library Python 3.10+ tool on Linux, using canonical
   absolute paths and the **actual previously verified** candidate hash:

       python3 device/msft/talkman/tools/check-lumia-camera-packaging.py \
         --android-root /absolute/path/to/android \
         --product-out /absolute/path/to/android/out-review/target/product/talkman \
         --verified-sha256 "$VERIFIED_CANDIDATE_SHA256"

   `VERIFIED_CANDIDATE_SHA256` must be the value from the successful
   genuine owner APK verification, not a hash chosen from a failed build.
   The tool compares bytes against the supplied value; it cannot attest
   how that value was obtained or infer the candidate version or signer.
4. From the unchanged original verifier checkout, rerun the original
   owner APK verifier against the **actual installed staging APK** at
   `<PRODUCT_OUT>/system/app/AparatLumia/AparatLumia.apk` (candidate
   argument), the original APK (existing argument), the unchanged reviewed
   candidate source manifest (`--candidate-manifest`, the same manifest used
   in step 1), and your genuine SDK tools. Require the same actual qualified hash, app ID, version and
   signer. Neither tool repairs or re-signs APKs.

The packaging check expects one evaluated `AparatLumia` APPS module in
`<PRODUCT_OUT>/module-info.json`, the declared source directory
`device/msft/talkman/apps/lumiacamera`, one installed path, and exactly
matching SHA-256 for:

- `<Android root>/device/msft/talkman/apps/lumiacamera/AparatLumia.apk`;
- `<PRODUCT_OUT>/system/app/AparatLumia/AparatLumia.apk`;
- the unique `SYSTEM/app/AparatLumia/AparatLumia.apk` member of
  `<PRODUCT_OUT>/obj/PACKAGING/target_files_intermediates/lineage_talkman-target_files.zip`.

The layout follows the actual [pinned Make APPS recipe](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/app_prebuilt_internal.mk),
[installed path rules](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/base_rules.mk),
[module metadata generator](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/tasks/module-info.mk)
and [target-files / APK certificate metadata recipe](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/Makefile).
It additionally requires one exact `META/apkcerts.txt` record for
`AparatLumia.apk` with `certificate="PRESIGNED"`, empty `private_key` and
`partition="system"` (no compressed APK marker). These are declared build
metadata, not a cryptographic signature check.

A different/missing metadata layout, symlink or hardlink alias of inputs,
wrong hash, duplicated or ambiguous module/APK/ZIP record, nonregular
selected ZIP entry, bad CRC of a selected entry, or observed input
mutation blocks success. Only the two selected ZIP members are read;
no files are extracted. The conservative text limits are 256 MiB for
module-info and 16 MiB for apkcerts. Other layouts or unexpected metadata
need a new review, not a path or policy override. This does not inspect
all other APK package IDs, fully verify all ZIP members (use the normal
ROM checks), inspect the generated filesystem image, attest the selected
source tree or prior signature verification, or demonstrate a flashable
OTA, boot or physical camera behavior.

Tests: `python3 -B tools/tests/test_lumia_camera_packaging.py`. They use
neutral text, JSON and ZIP fixtures, never a genuine signed APK or ROM.
