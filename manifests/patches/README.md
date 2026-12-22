# Local patches for Talkman

## msm8994 display

`setup.sh` applies the VSync poll-table patch after the pinned external patch phase reports success. The display patch only changes `hardware/qcom-caf/msm8994/display`; its history must include [`547dcd0`](https://github.com/dvg987/hardware_qcom_display/tree/547dcd0bbe974a3f7540f134de592e6687674bec). Exact contents of the old source (and absence of the new header) or exact contents of the already-updated pair are required. Unrelated upstream patches may remain in place. Unexpected source changes stop setup; do not overwrite them or refresh hashes without reviewing the display source.

The [19.1 first-boot report, 2026-11-26](https://github.com/KrzysMak1/talkman-port-notes/blob/c886b756f8826f287242146bcd917c48a3765181/android-19-port/first-boot-20261126/README.md) records HWC aborting before the lock screen: Bionic saw one row of three `pollfd`s while the count covered 24 entries. This same two-dimensional table occurs in the selected 24 HAL. The patch passes a single flat table with the same display/event order, timeout and callback selection. Unopened entries have `fd=-1` and clear event bits; descriptor 0 remains valid. No compiler checks are disabled.

## Generic audio HAL: no gain calibration without ACDB

`apply-audio-gain-cal.py` patches `hardware/qcom/audio` (history must include `e54c7e9`, `hal/msm8974/platform.c` unchanged). `platform_send_gain_dep_cal` returns early when the ACDB loader did not initialize; the function runs on every calibration step change and otherwise calls into the loader regardless. On 19.1 a mismatched loader crash-looped the audio HAL in this call. 24 uses the Cityman loader and tables, so this is a guard, not an observed 24 failure. The 19.1 change that selects the Lumia 950 ACDB loader ABI (`TALKMAN_WINDOWS_ACDB`) is deliberately not ported.

## Offline regression tests

From the device tree, point the fixtures at an existing local checkout of the public display project containing the pinned commit. Only disposable clones are modified. A host C++ compiler, Git and Python 3 are needed.

```sh
export TALKMAN_TEST_DISPLAY_GIT=/absolute/path/to/hardware_qcom_display
export TALKMAN_TEST_VIBRATOR_GIT=/absolute/path/to/android_hardware_lineage_interfaces
export TALKMAN_TEST_AUDIO_GIT=/absolute/path/to/android_hardware_qcom_audio
python3 -B -m unittest discover -s manifests/tests -p 'test_*.py'
```

This runs the actual setup entry point with stubbed sync/third-party patch reporting, the real local HWC patch, rerun and conflict gates, and a 24-slot poll test on an ordinary pipe. Without a local donor, the setup test checks that an empty project is rejected and the donor tests are skipped.

## Verification scope

The complete changed `hwc_vsync.cpp` was compiled as ARM32 and ARM64 objects for API 37 using the Android 17 R1 `r596125` Clang 22.0.2 (build 15071444), its Android libc++ headers, Bionic, the device kernel UAPI and the selected display HAL headers, with `-O2 -D_FORTIFY_SOURCE=3`. The compiled call on both ABIs uses 24 entries (8 display slots × 3 events). This is not a full Soong HAL link or a boot/display test. The 19.1 observation is historical; a failure or a successful display on 24 has not been observed on a phone.


## Legacy vibrator: return an empty list rather than a query failure

The selected Lineage [legacy AIDL adapter](https://github.com/LineageOS/android_hardware_lineage_interfaces/blob/17defbdde35213d2fe2cb64815b128b0b690b10f/vibrator/aidl-legacy/Vibrator.cpp)
does not implement any predefined effects. Android 17’s
[`ValidateEffect` test](https://github.com/LineageOS/android_hardware_interfaces/blob/a0221f11248a924532444fc7de85d41998b9fe1e/vibrator/aidl/vts/VtsHalVibratorTargetTest.cpp)
expects a successful list query, then tests only the effects that the list reports as supported.
The patch returns a successful **empty** result; it does not advertise CLICK, change
`perform`, or alter any actuator, capability, intensity, callback, or timing behavior.
It is not a port of the 19.1 haptic effects.

After the display stage, setup patches only the exact pinned Lineage interfaces checkout.
An unreviewed `--latest` revision is left alone with an explicit skip message. On the
reviewed revision, unrecognized edits to the target stop setup without overwriting them.
The offline tests use both local donors above and a host compiler: the actual method
body is exercised with a real C++ vector and minimal stand-ins for Binder status and
effect type. This is not a run of VTS on a device.
