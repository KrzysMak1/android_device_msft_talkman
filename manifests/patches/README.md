# Local patches for Talkman

## msm8994 display

`setup.sh` applies the VSync poll-table patch after the pinned external patch phase reports success. The display patch only changes `hardware/qcom-caf/msm8994/display`; its history must include [`547dcd0`](https://github.com/dvg987/hardware_qcom_display/tree/547dcd0bbe974a3f7540f134de592e6687674bec). Exact contents of the old source (and absence of the new header) or exact contents of the already-updated pair are required. Unrelated upstream patches may remain in place. Unexpected source changes stop setup; do not overwrite them or refresh hashes without reviewing the display source.

The [19.1 first-boot report, 2026-11-26](https://github.com/KrzysMak1/talkman-port-notes/blob/c886b756f8826f287242146bcd917c48a3765181/android-19-port/first-boot-20261126/README.md) records HWC aborting before the lock screen: Bionic saw one row of three `pollfd`s while the count covered 24 entries. This same two-dimensional table occurs in the selected 24 HAL. The patch passes a single flat table with the same display/event order, timeout and callback selection. Unopened entries have `fd=-1` and clear event bits; descriptor 0 remains valid. No compiler checks are disabled.

## Generic audio HAL: no gain calibration without ACDB

`apply-audio-gain-cal.py` patches `hardware/qcom/audio` (history must include `e54c7e9`, `hal/msm8974/platform.c` unchanged). `platform_send_gain_dep_cal` returns early when the ACDB loader did not initialize; the function runs on every calibration step change and otherwise calls into the loader regardless. On 19.1 a mismatched loader crash-looped the audio HAL in this call. 24 uses the Cityman loader and tables, so this is a guard, not an observed 24 failure. The 19.1 change that selects the Lumia 950 ACDB loader ABI (`TALKMAN_WINDOWS_ACDB`) is deliberately not ported.

## Optional HIDL audio service transport

The selected R1 `android.hardware.audio.service` module in
`hardware/interfaces` (commit `a0221f11248a924532444fc7de85d41998b9fe1e`)
registers optional HIDL implementations in the same manner as the 19.1
service. On 19.1 the owner guarded this registration against opening
implementations without a declared transport. Port that guard only:
required audio/effects and the separate R1 external AIDL factory loop
remain unchanged. The final owner VINTF manifest is evaluated by the
standard service manager at runtime; no manifest declaration is added or
removed. The public device tree lacks a SoundTrigger HAL declaration
but the owner-local final manifest is not qualified here.

`setup.sh` applies the exact pinned source patch with
`apply-audio-optional-hidl.py` after the other local stages, before the
final explicit-ref checks. Unexpected source or incompatible base stops
setup. This is a source review only, not a confirmed 24 ACDB fault or
physical audio improvement.

## Legacy static RGB trigger ownership

The selected LineageOS AIDL lights implementation in `hardware/lineage/interfaces`
is pinned to `17defbdde35213d2fe2cb64815b128b0b690b10f`. Talkman's RGB PWM
LEDs use legacy default triggers but have no native timer, QCOM timed or breath
interface in the selected kernel source. A static brightness write alone does
not detach an active default trigger. The accepted 19.1 HAL explicitly claimed
all three triggers.

`apply-rgb-static-trigger.py` requires the pinned history and exact old or
patched file content. It applies the RGB claim only when the existing AIDL
fallback selects STATIC, the framework state is lit, all three devices have
the exact red/green/blue names and each independently lacks all timed and
breath modes. Existing AIDL arbitration and brightness writes remain unchanged.
The first OFF state without a previous lit state retains its old behavior;
trigger-write failures do not prevent brightness writes. This is not a full
battery-off policy fix, software blinking implementation, or handset result.

## Existing legacy Bluetooth filter patch

The selected public `hardware/qcom-caf/bt` checkout is pinned to
`2141b0040b518f9fcbb12be02cd9c962c5a8bc7e`. Its default property prefix
would not match the device's existing unprefixed init filter triggers.
The pinned external Talkman patch already corrects this source contract.
After the patcher reports success, pinned setup now checks the exact
existing `libbt-vendor/Android.bp` result (including the old-filter
definition). The original pin must be in the actual worktree history;
an exact applied worktree or committed result is accepted without
editing it. An unrelated history, symlink or unexpected file bytes stops
setup. `--latest` reports that this pinned test was not performed. No
donor change, property update or Bluetooth startup is performed by this
check; actual final HAL link and hardware behavior are not qualified.

## Optional thermal hardware-properties query

The pinned R1 `frameworks/base` library already separates optional
HardwarePropertiesManager information queries from the required thermal
manager service. The accepted 19.1 change avoided waiting for optional
HIDL thermal lookups. The local R1 patch uses an explicit typed Talkman
Soong bool to select non-waiting AIDL/HIDL lookups in that JNI file only.
Other products default to the exact original path; real thermal callbacks,
limits, temperature values and the required ThermalManagerService are unchanged.

`apply-optional-thermal-query.py` requires pinned ancestry and both exact
source preimages or the exact already-applied pair. Mixed/modified/staged
source, nonordinary index or symlinked paths stop setup. Like the other
local source stages it runs after the external patcher and requires exact
pinned source even with `--latest` (drift stops setup rather than assuming
compatibility). The Device BoardConfig flag and this patch must travel
together; an unpatched framework does not consume that flag.
No actual service/device test or full Android build has been performed.

## Offline regression tests

From the device tree, point the fixtures at an existing local checkout of the public display project containing the pinned commit. Only disposable clones are modified. A host C++ compiler, Git and Python 3 are needed.

```sh
export TALKMAN_TEST_DISPLAY_GIT=/absolute/path/to/hardware_qcom_display
export TALKMAN_TEST_AUDIO_GIT=/absolute/path/to/android_hardware_qcom_audio
export TALKMAN_TEST_INTERFACES_GIT=/absolute/path/to/android_hardware_interfaces
export TALKMAN_TEST_LINEAGE_INTERFACES_GIT=/absolute/path/to/android_hardware_lineage_interfaces
# Optional exact public preimages for the neutral two-file thermal test:
export TALKMAN_TEST_FRAMEWORKS_BASE_GIT=/absolute/path/to/android_frameworks_base
python3 -B -m unittest discover -s manifests/tests -p 'test_*.py'
```

This runs the actual setup entry point with stubbed sync/third-party patch reporting, the real local HWC patch, rerun and conflict gates, and a 24-slot poll test on an ordinary pipe. Without a local donor, the setup test checks that an empty project is rejected and the donor tests are skipped.

## Verification scope

The complete changed `hwc_vsync.cpp` was compiled as ARM32 and ARM64 objects for API 37 using the Android 17 R1 `r596125` Clang 22.0.2 (build 15071444), its Android libc++ headers, Bionic, the device kernel UAPI and the selected display HAL headers, with `-O2 -D_FORTIFY_SOURCE=3`. The compiled call on both ABIs uses 24 entries (8 display slots × 3 events). This is not a full Soong HAL link or a boot/display test. The 19.1 observation is historical; a failure or a successful display on 24 has not been observed on a phone.

## Optional HIDL 2.1 direct battery statistics query

Only an explicit `setup.sh <directory> --health-hidl21-stats` applies the
reviewed R1 HealthServiceWrapperHidl patch after the ordinary local stages.
The selected Talkman Health 2.1 HAL already reports design capacity from the
existing health snapshot; the direct 2.0 framework wrapper discarded that
field. Preserve the same captured HIDL 2.1 snapshot on SUCCESS, retain the
legacy 2.0 fallback for unsupported/non-death remote errors, and rethrow
DeadObjectException. No change to charging, shutdown, callback or AIDL paths;
no invented design capacity or battery health measurement.

This is a source-checkout opt-in, not a per-product runtime switch: other
products built from the same modified frameworks/base also see the reviewed
framework change. Use a separate qualification checkout. Omitting the flag
leaves a pristine checkout unchanged and **does not revert** a patch already
applied in that checkout. No-sync skips all local stages. Like the other
local helpers, `--latest` is accepted only with the pinned ancestor and exact
recognized source; mismatch stops setup without overwriting target edits.

## Optional QTI power headroom result reporting

Only explicit `setup.sh <directory> --power-headroom-result` applies
the reviewed public QTI Power.cpp patch after ordinary local stages,
and after the separately selected HIDL 2.1 stats patch if requested.
Negative CPU/GPU backend results now use the AIDL documented exception
for an unserviceable request, rather than reporting success without
setting the output. Valid results, support advertisement, hints, limits,
clocks and thermal/electrical behavior are unchanged. This is not
evidence that the backend supports headroom or that LOS24 runs on-device.

This is a source-checkout opt-in: products sharing the modified QTI
power checkout receive the change. Use a separate qualification checkout.
Omission leaves pristine source unchanged and does not revert prior
application. No-sync skips it; --latest requires the pinned ancestor and
exact recognized bytes, just as the other guarded local patches do.
