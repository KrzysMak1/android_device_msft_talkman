# Install LineageOS 19.1 on the Lumia 950 (talkman) - work in progress

> **Work in progress. There is no release and no public ROM zip.** This page says what you need
> to build the ROM and what the install looks like; it is not a tested, step-by-step recipe for
> other people's phones. The port was built and run on **one** RM-1104 (board 4VM_08r). The
> install **deletes Windows 10 Mobile / WOA** on the phone. Take a full backup first (eMMC image,
> EFS, DPP) and make sure you can restore it. You are responsible for your phone.

The earlier procedure for LineageOS 18.1 is kept as
[INSTALL-18.1-historical.md](INSTALL-18.1-historical.md). It explains the boot flow and the
partition layout in detail and lists failures that were met; read it as background, not as a
checklist for 19.1.

This is not an official LineageOS product. Do not redistribute proprietary files or a built zip
that contains them.

---

## 1. What you need

* A phone: Lumia 950 **RM-1104** (single SIM, `talkman`). The RM-1105 and the dual-SIM RM-1118
  (4VM_08d) are not this product and are untested.
* An unlocked boot chain with LK2ND, as in the 18.1 procedure: the community Android installer
  for the Lumia 950 (it also carries `modem.img`, `twrp.img` and the LK2ND payload) and
  WPinternals for unlocking and mass-storage mode. See the historical page for the flow.
* A built ROM zip. Build it yourself, see the [README](../README.md):
  1. sync LineageOS 19.1 with the local manifest ([local_manifest.xml](local_manifest.xml));
  2. collect the proprietary files with `extract/extract-all.sh` ([EXTRACT.md](EXTRACT.md));
  3. apply the AOSP patches with `device/msft/talkman/patches/apply.sh`
     ([patches/README.md](../patches/README.md));
  4. `lunch lineage_talkman-userdebug && m -j"$(nproc)" bacon`.
  The zip lands in `out/target/product/talkman/`.
* A TWRP that can flash it. The 19.1 ROM keeps the recovery in its own partition and does not put a
  recovery patch into `/vendor` (`BOARD_SKIP_RECOVERY_PATCH`, see `patches/build/make`), so the TWRP
  you flash once stays in place.

## 2. Install outline

1. Back up the phone (all of it). Keep the EFS and DPP dumps.
2. Boot the phone into mass storage and LK2ND as in the historical page (sections 1 to 3).
3. Put the Android partition layout and the modem image on the phone (historical page, sections 4
   to 6). Check `mba.b00` and `modem.mdt` inside the modem image before flashing: an empty image
   gives a phone without radio. The 19.1 ROM stores the modem payload in `/system/etc/firmware/talkman/`
   and links it into `/vendor/firmware/` (`extract/vendor-tree/modem-firmware-files.txt`), so the
   files must have been extracted before the build, not copied on the phone.
4. Boot TWRP (`fastboot boot twrp.img` from LK2ND, or the flashed recovery), push the zip and flash it.
   Wipe `/data` if you come from the 18.1 build; upgrading in place across Android versions was not tried.
5. First boot takes a few minutes. Wi-Fi, mobile data, the camera and the colour profile are the
   checks that tell you quickly whether the extraction was complete.

## 3. First boot checks

```
adb shell getprop ro.build.version.release        # 12
adb shell getprop ro.product.device               # talkman
adb shell ls /vendor/etc/camera/                  # windows-*.dcc and windows-*.bin present
adb shell dumpsys media.camera | head
adb logcat -b all -d | grep -i -E "denied|FATAL|vold|rild" | head
```

SELinux is **permissive** in this version. Missing proprietary files show up as `dlopen failed` or
`No such file` lines in logcat; run `extract-all.sh --verify-only` again to see which group is missing.

## 4. What to expect

See the status table in the [README](../README.md): Wi-Fi, Bluetooth, modem, calls and SMS, the
loudspeaker, the rear camera and the colour profile work; VoLTE, off-mode charging, USB OTG,
Display Dock, the iris scanner and encryption do not. Android 13 and later are not possible on the
3.10 kernel (no eBPF).

## 5. Do not publish

Do not publish dumps of your phone (EFS, DPP, camera NVM, `linearDispCalProd.bin`, backups) or the
built zip. The scripts of this repository never copy them into the source tree.
