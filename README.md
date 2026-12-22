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

The build target is `lineage_talkman-cp2a-userdebug`.

## To move from lineage-19.1

- [ ] First build and first boot with the community base
- [ ] Rear and front camera: HAL, Windows-derived processing, tables read from the user's own phone
- [ ] Hill flash and torch (user space; the drivers are in the kernel)
- [ ] Camera app
- [ ] Audio: talkman mixer paths, speaker, calibration
- [ ] Power HAL and power script (touch boost values), thermal limits
- [ ] Telephony, IMS and data services fixes
- [ ] Sensors, GNSS, NFC, vibrator, lights
- [ ] Display colour, brightness curve, Vulkan
- [ ] `patches/` for frameworks and HALs that still apply to Android 17
- [ ] SELinux rules
- [ ] Extraction scripts for proprietary files

`README-talkman.md` lists what the community base already changed for the Lumia 950 and what it still lacks.

`bootchain/` holds the bootloader and recovery of the **Lumia 950 XL**. Never flash them on a Lumia 950.

## Credits

Almost everything here is the work of others: giannoccarol (Lorenzo Giannoccaro) for the Android 16/17 port,
Android4Lumia950 (djokcho, EpicLPer, sonic011gamer, j0sh1x and the community) for the Lumia trees, LineageOS,
Ultra-Legacy-Hippeastrum, davigamer987 and many more. See the credits in `README-talkman.md` and
`README-cityman.md`; the git history keeps the original authors.
