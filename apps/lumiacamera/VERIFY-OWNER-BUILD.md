# Owner-local Aparat Lumia build verification (19.1 and 24 Clark)

Both device builds install a pre-signed APK from this directory. They do
**not** build or automatically update the separate application source
repository. The current checked-in artifact is 9668. Updating the source
alone will not update the application in the ROM.

For the 9670 source review, start from the exact application PR source
commit 61020c17404cedca87c82deade165eb0b0ffc662 in
[talkman_camera_app](https://github.com/KrzysMak1/talkman_camera_app).
If using the separately reviewed owner fixes, follow the owner patch
reference in the [application review note](https://github.com/KrzysMak1/talkman_camera_app/pull/3);
the reviewed composed source tree is
bbaf635e324ece421e8cbf8ad2e70de5582778d8. Verify the actual source tree
and applicable patch before the build. Do not copy any unrelated
experimental renderer, tuning files or signing secrets.

On the owner machine, use JDK 17, Android SDK platform 36,
build-tools 36.0.0, existing Gradle wrapper 8.13 and official
dependencies. From a complete application source checkout, set JAVA_HOME
and ANDROID_HOME correctly and run:

    ./gradlew --no-daemon :app:testReleaseUnitTest :app:assembleRelease

The release build output is expected at
app/build/outputs/apk/release/app-release-unsigned.apk. Require the actual
successful Gradle result. Follow the application's existing signing
instructions using the maintainer's **same original signing key**.
Use zipalign before signing if required by the SDK instructions.
No key, signed or unsigned APK is requested for publication here.
If you no longer have the original signing key, stop; do not use a
debug key or change the device's signing or access policy.

## Verify the signed candidate before replacing the old artifact

Use your trusted local SDK build-tools (the same version directory).
From an unmodified exact device source checkout, before replacing the
existing APK or editing its README, run the standard-library Python
3.10+ verifier. Supply actual canonical absolute file paths, with no
symlink aliases. For example, on a Linux build host:

    python3 tools/verify-lumia-camera-apk.py \
      --existing "$PWD/apps/lumiacamera/AparatLumia.apk" \
      --candidate "/absolute/path/to/signed-9670.apk" \
      --apksigner "$ANDROID_HOME/build-tools/36.0.0/apksigner" \
      --aapt2 "$ANDROID_HOME/build-tools/36.0.0/aapt2"

This command is local and read-only; it never signs, copies or installs
anything. The supplied executables must be the genuine official SDK
tools. The verifier uses their documented
[apksigner verify](https://developer.android.com/tools/apksigner) and
[AAPT2 dump badging](https://developer.android.com/tools/aapt2) operations.
It checks the exact pinned original hash and README, both application
IDs, old versionCode 9668 and candidate 9670, valid old numeric SDK
metadata (minSdk at most 32) and candidate minSdk 24 / targetSdk 36,
the same single signing certificate SHA-256, successful signature
verification and hashes before and after the checks. Ambiguous signer,
reported SDK-range/v3.1 rotation, warnings, malformed output, wrong file, changed artifact or
failed command cause a nonzero result. It rejects a split or debuggable
candidate rather than treating it as the intended standalone release.
No SDK level overrides are passed to the signature verifier.

This is not a proof of which source tree was built, of the actual
long versionCode including versionCodeMajor, hidden signing lineage, runtime behavior or
Android 17/LineageOS 24 compatibility. AAPT2 badging reports ordinary
versionCode only. Keep the actual source-patch/build log and inspect the
candidate's source manifest separately. If upgrading an existing
installation, check its actual version too; do not downgrade. Do not
trust tool output from a substitute or untrusted executable. The
included tests use neutral parser/command fixtures, not a real signed
APK.

After a successful owner-local verification, recheck the reported
artifact SHA-256 before manual local integration. In each disposable
**owner-private ROM build checkout**, after the exact source pin and
existing owner preflight are verified:
- Preserve the original APK and README in the original pinned checkout.
- Manually place the verified signed candidate at the existing
  apps/lumiacamera/AparatLumia.apk module input, only in your owner
  build checkout. This tool deliberately does not do that.
- Update the owner-local README version and SHA-256 from the actual
  qualified candidate hash and record its actual source tree/build
  evidence. Do not invent a hash or disable the existing checksum test.
  If your build coordinator requires a clean pinned tree, record this
  explicit owner-local staging step in the coordinator rather than
  weakening it.
- Keep the existing PRESIGNED module and camera-family selection,
  signing certificate and NOTICE; for LineageOS 24 select Clark for the
  Lumia camera application. Do not publicly commit/transfer the new APK
  or change the public aggregate just to stage it.
- Build the intended products and verify their actual installed
  AparatLumia artifact and phone behavior. A successful verifier run
  does not replace the full Gradle/ROM build or physical camera tests.

The verifier expects original 9668 and the original README digest. Run
it before staging; it is not a generic update verifier for arbitrary
future versions. If another version is intentionally chosen, review
the release-specific expectations and actual artifact evidence first.
