# LineageOS 24.0 (Android 17) for the Lumia 950 (talkman)

> **Starting point only.** This branch has never been built or booted. There is nothing to flash.
> The working ROM is on [`lineage-19.1`](https://github.com/KrzysMak1/android_device_msft_talkman/tree/lineage-19.1).

The branch collects what is needed to move the Lumia 950 work from LineageOS 19.1 to the newest LineageOS:

| Part | Source |
|---|---|
| LineageOS | `lineage-24.0`, Android `17.0.0_r1`, every project pinned on 2026-12-22 in `manifests/lineage-24.0-20261222.xml` |
| Device tree | `giannoccarol/android_device_msft_talkman`, `lineage-24-talkman` @ `0d6a1473`, with its full history |
| Kernel | `KrzysMak1/android_kernel_mmo_msm8994`, `lineage-24.0-experimental` (Linux 3.10; includes the 19.1 camera and flash drivers) |
| Vendor files, legacy HALs, patches | pinned in `manifests/talkman.xml` |

LineageOS itself is about 1240 repositories, so it is downloaded by the manifest and not stored here.
`lineage-24.2` exists upstream, but on 2026-12-22 its manifest was still the 24.0 one and
`vendor/lineage` had no such branch.

## Download

```
git clone -b lineage-24.0 https://github.com/KrzysMak1/android_device_msft_talkman
android_device_msft_talkman/manifests/setup.sh ~/lineage-24            # pinned versions
android_device_msft_talkman/manifests/setup.sh ~/lineage-24 --latest   # today's lineage-24.0
```

To test the integration changes rather than silently syncing the baseline device
tree, use the same integration checkout for the setup scripts and its exact
device commit. The example also pins the kernel to the revision tested in the
standalone kernel build (not a verified ROM or phone boot). Use a fresh build directory:

```sh
git clone --branch experiment/talkman-24-integration \
  https://github.com/KrzysMak1/android_device_msft_talkman.git talkman-bootstrap
device_sha=$(git -C talkman-bootstrap rev-parse --verify HEAD)
kernel_sha=ba2a58da45c4f2561457bb0007c93197d3b989c7
talkman-bootstrap/manifests/setup.sh "$HOME/lineage-24-integration" \
  --device-ref "$device_sha" --kernel-ref "$kernel_sha"
cd "$HOME/lineage-24-integration"
source build/envsetup.sh
lunch lineage_talkman-cp2a-userdebug
m
```

Either override can be used alone. For example,
`--device-ref experiment/talkman-24-integration` tracks that device branch at sync time;
`--kernel-ref lineage-24.0-experimental` tracks the kernel branch instead of a
fixed commit. Short branch names, full `refs/heads/...` names, or full 40-hex
commits are accepted. Each commit must be fetchable from its own repository.

After sync and before patches, setup checks that each explicitly selected
checkout is clean and its HEAD matches the requested SHA (or the fetched branch
tip). The verified SHAs are printed. Without the corresponding option the
original device branch (`lineage-24.0`) or kernel branch
(`lineage-24.0-experimental`) is left as declared. `--latest` only changes the
Lineage platform snapshot. No-sync mode only writes the manifest; it cannot
verify a checkout. Selecting a kernel revision does not change its configuration.

The build target is `lineage_talkman-cp2a-userdebug`.

## To move from lineage-19.1

"In source" means that the change is in this branch and passed host tests where they exist. **Nothing was built or booted.**
Each document lists what was moved, what was left out and what to test on the phone.

| Area | State | Document |
|---|---|---|
| First build and first boot | not done; blockers and a checklist are listed | [`docs/port/platform.md`](docs/port/platform.md) |
| Power, touch boost, thermal limits | in source | [`docs/port/hardware.md`](docs/port/hardware.md) |
| Vibrator (amplitude, effects) | in source; levels from the Windows driver as in 19.1, most effect lengths estimated, not felt on a phone | [`docs/port/hardware.md`](docs/port/hardware.md) |
| Dumpstate | open | [`docs/port/platform.md`](docs/port/platform.md) |
| Telephony, data, audio routes, Wi-Fi, GPS | in source; calls, Lumia audio calibration and the second SIM slot are open | [`docs/port/connectivity.md`](docs/port/connectivity.md) |
| Step counter, gyroscope | in source, step counter off by default | [`docs/port/step-counter.md`](docs/port/step-counter.md) |
| Colour profile, LiveDisplay, Vulkan checks | in source, build options, off by default | [`docs/port/display.md`](docs/port/display.md) |
| Framework and HAL patches | audited, partly moved | [`docs/port/platform.md`](docs/port/platform.md) |
| Vendor files | prebuilt; a checker, Wi-Fi and NFC tool added | [`docs/port/platform.md`](docs/port/platform.md) |
| Camera, Hill flash, camera app | ported in source, not built; the 19.1 stack and app are used once its vendor files are extracted, else Angler | [`docs/port/camera.md`](docs/port/camera.md) |

`README-talkman.md` lists what the community base already changed for the Lumia 950 and what it still lacks.

`bootchain/` holds the bootloader and recovery of the **Lumia 950 XL**. Never flash them on a Lumia 950.

## Credits

Almost everything here is the work of others: giannoccarol (Lorenzo Giannoccaro) for the Android 16/17 port,
Android4Lumia950 (djokcho, EpicLPer, sonic011gamer, j0sh1x and the community) for the Lumia trees, LineageOS,
Ultra-Legacy-Hippeastrum, davigamer987 and many more. See the credits in `README-talkman.md` and
`README-cityman.md`; the git history keeps the original authors.
