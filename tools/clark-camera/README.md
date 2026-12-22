# Stage the 19.1 Clark camera sources for an R1 object check

This is **not** a camera backend switch. The stock 24 product, its Angler
vendor, split camera app and manifest are unchanged. Stage in a new scratch
directory, not over the device tree. No vendor firmware, APK, generated table
or object belongs in Git.

```sh
TOOL="$DEVICE24/tools/clark-camera"
python3 "$TOOL/prepare.py" --repo "$LOCAL_DEVICE_REPO" \
  --vendor-mk "$CLARK_VENDOR/talkman-camera-xml.mk" --out "$WORK/staged" \
  --owner-include "$OWNER_GENERATED_INCLUDES"

python3 "$TOOL/compile-objects.py" --stage "$WORK/staged" --android "$ANDROID_BUILD_TOP" \
  --kernel-include "$KERNEL_OUT/usr/include" --profile lineage-cp2a \
  --clang "$ANDROID_BUILD_TOP/prebuilts/clang/host/linux-x86/clang-r596125/bin/clang" \
  --owner-include "$OWNER_GENERATED_INCLUDES" \
  --relocatable-linker "$ANDROID_BUILD_TOP/prebuilts/clang/host/linux-x86/clang-r596125/bin/ld.lld" \
  --platform-companions --jpeg-core \
  --out "$WORK/objects"
```

* The local Git repository must already contain
  `f076a41f20280b1245ff5394fb38c4a926066720`. The stage reads only tracked
  source/build text from that commit, applies a commit-specific patch in
  isolation, and checks the declared camera family against the supplied
  vendor makefile(s). Repeat `--vendor-mk` for additional selected fragments.
  Angler, two producers of the same core file, or unknown camera declarations
  are rejected. This does **not** validate names against the installed ELF bytes.
* All donor makefiles are inert `*.mk.source` files. The staged code cannot
  register competing modules. No proprietary inputs are copied. The prerequisite
  `talkman_yboost_curve.h` is generated locally by the baseline extractor.
  Without `--owner-include`, the stage returns **3** after writing the public
  candidate; the object check reports the blocked translation unit without
  substituting a made-up curve. For an owner-assisted compilation put only
  the real generated header in a dedicated directory (no symlinks). The
  compiler verifies it against the baseline public manifest, makes it
  visible only to QCamera3Channel and prints no object hashes in this mode.
  The verifier first checks the exact public staging inventory and bytes,
  rejecting modified includes, traversing, symlinked or colliding source entries.
  Nothing overwrites an existing output tree.
* The compatibility patch changes the obsolete `android::String8::string()` and
  `isEmpty()` calls to `c_str()` and `empty()`. It also spells one stream
  thread label exactly as it already appeared after bounded formatting:
  `CAM_StrmAppDat` fits the donor's 15-byte array including NUL and matches
  the active 24 source. The original C TU fails on a guaranteed one-character
  truncation under the platform compiler configuration; the patched TU passes.
  It does not change the Clark
  metadata protocol, register settings, tuning, flash, or Android security rules.
* The object check uses the *actual* source lists for the three modules, the
  selected kernel's exported CAF/V4L2/ION UAPIs and R1 platform headers.
  It rejects non-ARM32 objects, writes its output privately and keeps going
  after a compiler error so missing dependencies are visible. `--relocatable-linker`
  is optional; when set it additionally runs `ld.lld -r` once per complete
  module and checks its expected symbols using `readelf`. It never links a
  fabricated shared library or supplies stub symbols.
* `--platform-companions` is a second, explicit check. It compiles the three
  reviewed R1 `frameworks/av/camera` sources already selected by the 24 HAL's
  build fragment: CameraMetadata, CameraParameters and VendorTagDescriptor.
  Their source pins are checked before compiling. They are added **only**
  to a second HAL relocatable group, not to the camera or JPEG interface modules.
* `--jpeg-core` additionally compiles the original `libqomx_core` C source
  with its own local `-Werror -g -O0` flags. It is not linked into the
  JPEG module. The verifier compares the two *separate* relocatable symbol
  tables: all four `OMX_*` entries must be imported by the actual JPEG group
  and defined by the matching QOMX core. This does not load an OMX component.
* The Clark sensor loader also requires `libtalkman_sensor_ack`. The stage
  includes its source unchanged and compiles it as a separate module. It
  observes completed sensor calls; failures are not reported as successful.
  The legacy daemon separately requires `libtalkman_camera_compat`; no
  supported implementation of that runtime dependency has been qualified.
  It is not staged, and an empty library with the right name is not a fix.

## What was measured

Source pins: device 24 `7315bed` (its R1 manifest), kernel `8acdafb`,
Bionic `ff3bb04`, system/core `65d661b`, system/logging `336e170`,
libhardware `d7f1327`, frameworks/av `a4cbc7e`, frameworks/native
`2366c0f`, system/media `f150131`, CAF display `547dcd0` and media
`e76c745`. The default `lineage-cp2a` preflight uses the product-selected
Android Clang **r596125** (22.0.2, build 15071444), its platform ARM libc++,
and C `gnu23` / C++ `gnu++20`. Both Clang and LLD for the results below came
from that revision of the official
[Android 17 R1 prebuilt tree](https://android.googlesource.com/platform/prebuilts/clang/host/linux-x86/+/refs/tags/android-17.0.0_r1/clang-r596125/).
The common libc++ include tree matched Git ID
`c411c9d2ba1f37de555323cacdb03714befdb956`; the platform ARM target
configuration matched `14135fe3214d7b7ce2b8995fb0be917d75ace507`.

Compiler selection comes from the
[Lineage cp2a release flag](https://github.com/LineageOS/android_vendor_lineage/blob/01802561b81812b6ffb5870d32c21f36d8bbb6de/release/flag_values/cp2a/RELEASE_BUILD_CLANG_VERSION.textproto).
[Make](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/binary.mk#L471-L485)
consumes the
[Soong default standards](https://github.com/LineageOS/android_build_soong/blob/e25cd8c9937ec7a739a209a310986064d4785dce/cc/config/global.go#L427-L430);
the Clark modules do not select older dialects. Alternative profiles are
`aosp-r1` (r584948, same dialects) and `clang19-diagnostic` (external Clang 19,
r584948 platform headers, GNU C11/C++17). They are not substitutes for the
Lineage-selected toolchain. The verifier reports compiler and optional linker
versions separately and rejects an incorrect Android compiler revision.
`--resource-dir` supports a relocated matching compiler with its original
resource headers. The default profile reads the pinned Soong global,
device, C++ and no-override compiler settings, and the platform ARM flags
selected by the device: 32-bit ARMv8-A, Cortex-A53, softfp, NEON, Thumb-2.
The native Make modules do not specify an SDK or min-SDK, so
[Make's current-platform target](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/core/binary.mk#L203-L208)
is `armv7a-linux-androideabi10000`, **not** the NDK API-37 target used by
the comparison profiles. This is a compiler target string, not an Android SDK
override, product property, relaxation of vendor restrictions or runtime
compatibility claim. These are isolated compiler invocations with the
reviewed module defines, not generated Soong commands or a product link.

| Independent module | Public inputs only | With verified local tuning header | Relocatable group's definitions; unresolved external names |
|---|---:|---:|---|
| `libmmcamera_interface` | 6/6 C | 6/6 | `camera_open`, `get_num_of_cameras`; 49 |
| `libmmjpeg_interface` | 7/7 C | 7/7 | `jpeg_open`; 48 |
| `camera.msm8992` | 21/22 C++ | 22/22 | `HMI`; 336 |
| Additional `libtalkman_sensor_ack` | 1/1 C | 1/1 | `talkman_sensor_ack_latest_v1`; 41 |
| Optional `libqomx_core` | 1/1 C | 1/1 | `OMX_Init`, `OMX_Deinit`, `OMX_GetHandle`, `OMX_FreeHandle`; 12 |

**Reading a public-only run:** omit `--owner-include` from both commands.
`prepare.py` leaves the public stage in place and exits **3** for the missing
tuning header. With `--platform-companions --jpeg-core`, `compile-objects.py`
then exits **1**: **39/40** objects compile; only `HAL3/QCamera3Channel.cpp`
is blocked, so its HAL relocatable groups are incomplete. Check the named
failure and counts rather than treating every nonzero exit as expected.
These counts concern the candidate Clark sources, not the active Angler product.

All resulting objects reported ARMv8, Thumb-2 and ARMv8 NEON ELF attributes.
The local run validated the generated header against the baseline extractor's
public manifest. No tuning material is included here.

All three R1 platform companion objects compiled separately. The second HAL
group retained `HMI`: their actual definitions satisfied 155 of the original
336 unresolved symbol names (17 metadata and 138 camera parameters). They
introduced 57 other unresolved names, leaving **238**. VendorTagDescriptor
is a companion, not a direct provider of one of those 155 names. This is not a
valid reason to add the system `libcamera_client` to a vendor process.

**The product link is not ready.** A compatible implementation of the
daemon's remaining runtime dependency is needed. Also still required:
actual shared-library and vendor-namespace linking (in
particular the CameraMetadata/CameraParameters integration), verified Clark
daemon/sensor/OEM packaging, a 24 product build, provider startup, and RM-1104
tests of images, autofocus, DNG, video and flash. Passing the 35 core object
compilations, the five additional objects or the six relocatable links does
not establish hardware parity.

## Separate Talkman sensor source check

`qualify-sensors.py` checks the **selected 19.1 Clark** sensor source, not
24's optional Angler sensor stack. It reads pinned Git source files and the
real Android.mk source lists/flags. The two rear source-selection variables
are on in 19.1 BoardConfig. It first rejects non-Clark vendor declarations
and cross-compiles a public, ARM32 descriptor-layout witness: the two
families' descriptor sizes, tuning field offsets and exposure field offsets
differ. The two device-tree Git pins serve different purposes: `f076a41`
(19.1) supplies the Clark sensor sources and the reference vendor declaration
`extract/vendor-tree/talkman-camera-xml.mk`; `7315bed` (24.0) supplies the
Angler descriptor header only for the comparison witness, not for any Clark
translation unit. The active 24 manifest selects a separate vendor repository
at `c12546ad` (Angler), **not** the Clark reference declaration.

```sh
python3 "$TOOL/qualify-sensors.py" --repo "$LOCAL_DEVICE_REPO" \
  --vendor-mk "$CLARK_VENDOR/talkman-camera-xml.mk" --android "$ANDROID_BUILD_TOP" \
  --kernel-include "$KERNEL_OUT/usr/include" \
  --toolchain "$ANDROID_BUILD_TOP/prebuilts/clang/host/linux-x86/clang-r596125" \
  --rear-header "$LOCAL_GENERATED/pdaf_dcc_regs.h" \
  --front-header "$LOCAL_GENERATED/ducati_dcc_tables.h" --out "$PRIVATE_WORK/sensor-objects"
```

The optional front and rear headers must match the donor's public extraction
manifest. Only the matching TU(s) see one dedicated include directory.
Neither header is copied. Do not share the private output directory:
objects may incorporate local data. The summary emits no object hashes.
For a public-only run omit both header options. With the reviewed toolchain
and source pins, `qualify-sensors.py` exits **1** with **3/6** compiled
(rear geometry, BU24210 actuator driver and camcorder profile). This is an
incomplete object check, not a passing sensor test. Adding only the rear
header enables two more and adding only the front enables one more. With
both, **6/6 passed** in the owner-assisted object check. The still-camera
actuator profile is selected as a prebuilt, so it is excluded; optional
Hill flash is not a default and is not included in this count. These checks
do not validate a final DSO or the phone's focus, image output or flash.
