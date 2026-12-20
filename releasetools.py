# Copyright (C) 2009 The Android Open Source Project
# Copyright (c) 2011, The Linux Foundation. All rights reserved.
# Copyright (C) 2017-2022 The LineageOS Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import common
import hashlib
import re

def FullOTA_InstallBegin(info):
  OTA_RequireLumia(info)
  OTA_RequireMsm8992(info)
  OTA_RequireExt4Metadata(info)
  OTA_RequireCleanFromOlderAndroid(info)
  OTA_ProductLink(info)
  return

# backuptool.sh (GApps and other addon.d scripts) looks for ro.lineage.version
# in /product/etc/build.prop unless /product is a symlink, in which case it
# uses $S/product. Here product is a folder of the system image and the
# Android 16 TWRP has no /product at all, so backup and restore were skipped
# ("Incompatible ROM version: 23") and GApps broke after an update. Give the
# recovery a /product link to the folder backuptool.sh mounts, before it runs.
PRODUCT_LINK = (
    "[ -e /product ] || [ -L /product ] || { "
    "if [ -d /mnt/system ]; then m=/mnt/system; "
    "elif [ -d /system_root ]; then m=/system_root; else m=/system; fi; "
    "ln -s $m/system/product /product; }")

def OTA_ProductLink(info):
  info.script.AppendExtra('run_program("/sbin/sh", "-c", "%s");'
                          % PRODUCT_LINK.replace('"', '\\"'))
  return

# The device names accepted above include angler and bullhead, because the
# Lumia TWRPs are built from the Nexus 6P and 5X trees. A real Nexus has no DPP
# (Lumia provisioning) partition: stop there before anything is written.
DPP_BLOCK = "/dev/block/platform/soc.0/f9824900.sdhci/by-name/DPP"

def OTA_RequireLumia(info):
  info.script.AppendExtra('ui_print("Checking for a Lumia...");')
  info.script.AppendExtra(
      '(run_program("/sbin/sh", "-c", "test -e %s") == 0) || abort("%s");'
      % (DPP_BLOCK,
         "This zip is for the Lumia 950 XL and 950: no Lumia DPP partition "
         "was found on this phone. Nothing was written."))
  return

# The Lumia 950 XL (cityman, MSM8994, soc_id 207) and the Lumia 950 (talkman,
# MSM8992, soc_id 251) share TWRP builds, so the device name the recovery
# reports does not tell them apart. Stop when the recovery kernel reports a SoC
# other than the MSM8992. A recovery without soc0 is let through.
SOC_ID_CHECK = ("[ ! -r /sys/devices/soc0/soc_id ] || "
                "[ \"$(cat /sys/devices/soc0/soc_id)\" = 251 ]")

def OTA_RequireMsm8992(info):
  info.script.AppendExtra('ui_print("Checking for a Lumia 950 (MSM8992)...");')
  info.script.AppendExtra(
      '(run_program("/sbin/sh", "-c", "%s") == 0) || abort("%s");'
      % (SOC_ID_CHECK.replace('\\', '\\\\').replace('"', '\\"'),
         "This zip is for the Lumia 950 (talkman). This phone has another "
         "SoC: it is probably a Lumia 950 XL, which needs the cityman zip. "
         "Nothing was written."))
  return

def FullOTA_InstallEnd(info):
  OTA_UpdateFirmware(info)
  OTA_UpdateBootchain(info)
  return

# Android 17 cannot start on the data of Android 16 or an older ROM, and the
# Android 16 builds' GApps do not carry over. When the system partition holds
# an older Android (SDK 36 or lower) and /data still holds Android data, stop
# before writing anything: the user has to Format Data first. An empty or
# unreadable system partition, a formatted /data and updates between Android
# 17 builds pass.
SYSTEM_BLOCK = "/dev/block/platform/soc.0/f9824900.sdhci/by-name/system"
USERDATA_BLOCK = "/dev/block/platform/soc.0/f9824900.sdhci/by-name/userdata"
OLDER_ANDROID_CHECK = (
    "s=/tmp/cityman-oldsys; d=/data; sdk=; mkdir -p $s; "
    "if mount -o ro %s $s 2>/dev/null; then "
    "sdk=$(sed -n 's/^ro.build.version.sdk=//p' $s/system/build.prop $s/build.prop 2>/dev/null | head -n 1); "
    "umount $s; fi; "
    "if ! grep -q ' /data ' /proc/mounts; then d=/tmp/cityman-olddata; mkdir -p $d; "
    "mount -o ro %s $d 2>/dev/null || exit 0; fi; "
    "r=0; if [ -n \"$sdk\" ] && [ \"$sdk\" -le 36 ] && [ -e $d/system/packages.xml ]; then r=1; fi; "
    "[ $d = /data ] || umount $d; exit $r" % (SYSTEM_BLOCK, USERDATA_BLOCK))

def OTA_RequireCleanFromOlderAndroid(info):
  info.script.AppendExtra('ui_print("Checking for Android 16 or older data...");')
  info.script.AppendExtra(
      '(run_program("/sbin/sh", "-c", "%s") == 0) || abort("%s");'
      % (OLDER_ANDROID_CHECK.replace('\\', '\\\\').replace('"', '\\"'),
         "This is Android 17 and the phone still has the data of Android 16 "
         "or an older ROM. Android 17 needs a clean install: in TWRP do "
         "Wipe > Format Data, wipe cache and Dalvik, then flash this zip "
         "again. Nothing was written."))
  return

# The cache partition is mounted as /metadata, ext4 only. A phone coming from
# another ROM or a custom partition layout can have anything else there; then
# /metadata stays read-only, aconfigd cannot write the flag storage,
# flag-guarded permissions such as android.permission.RANGING disappear and
# system_server crashes in a loop. Formatting it here could destroy data on a
# repartitioned phone, so stop before writing anything and tell the user.
METADATA_BLOCK = "/dev/block/platform/soc.0/f9824900.sdhci/by-name/cache"

def OTA_RequireExt4Metadata(info):
  cmd = 'blkid %s | grep -q \'TYPE="ext4"\'' % METADATA_BLOCK
  info.script.AppendExtra('ui_print("Checking the cache (/metadata) file system...");')
  info.script.AppendExtra(
      '(run_program("/sbin/sh", "-c", "%s") == 0) || abort("%s");'
      % (cmd.replace('\\', '\\\\').replace('"', '\\"'),
         "The cache partition (/metadata) is not ext4. Format it as ext4 "
         "in TWRP (Wipe > Advanced Wipe > Cache > Repair or Change File "
         "System > Change File System > EXT4), then flash this zip again. "
         "Nothing was written."))
  return

# The Updater reboots to the recovery partition with the install command in
# misc. The official installer left two things that cannot do that: its LK
# (Android4Lumia950 lk2nd 80dcd67) does not start the recovery partition on a
# reboot to recovery, and its TWRP cannot run Android 16 zips (old kernel, A16
# vendor libraries in its shell). bootchain/cityman-bootchain.sh replaces
# them, only when it finds exactly those files: the LK in aboot (keeping the
# official one as emmc_appsboot.mbn.official) and the recovery partition when
# it is empty or holds the old TWRP. Anything else is left as it is. Runs
# last: the ROM is already installed. See bootchain/README.md.
LK_OFFICIAL_SHA256 = (
    "392cabea0594c0b37f3986527ad95b6b480a554a81b7621587f9c1f11cf2fa6f")
# twrp.img of the official installer: sha256 of its 35651584 bytes
TWRP_OLD_SHA256 = (
    "02a9c3105f50033dbb72b9948befe9be74299ee2ca1b09ea594e40ad168b9704")
TWRP_OLD_SIZE = 35651584
BOOTCHAIN_FILES = ("emmc_appsboot.mbn", "twrp-cityman-a16.img",
                   "cityman-bootchain.sh")
LK_STATUS = "/tmp/cityman-lk.status"
RECOVERY_STATUS = "/tmp/cityman-recovery.status"
LK_MESSAGES = (
    ("updated", "Bootloader (LK) updated. The official one is kept in aboot "
                "as emmc_appsboot.mbn.official."),
    ("current", "Bootloader (LK) already up to date."),
    ("other", "Bootloader (LK) is not the official one: left as it is."),
    ("skipped", "Bootloader (LK) left as it is (aboot not usable or full)."),
    ("badfile", "Bootloader (LK) file in the zip is damaged: left as it is."),
    ("restored", "Bootloader (LK) could not be written: the official one is "
                 "back in place."),
    ("broken", "WARNING: the bootloader (LK) could not be written or put "
               "back. Do not reboot. Copy emmc_appsboot.mbn.official over "
               "emmc_appsboot.mbn in the aboot partition (vfat) from the "
               "TWRP shell, then reboot."),
)
RECOVERY_MESSAGES = (
    ("updated", "Recovery: Android 16 TWRP written."),
    ("current", "Recovery: Android 16 TWRP already there."),
    ("other", "Recovery: not the installer TWRP, left as it is."),
    ("skipped", "Recovery: partition not usable, left as it is."),
    ("badfile", "Recovery: TWRP image in the zip is damaged, left as it is."),
    ("failed", "Recovery: writing the Android 16 TWRP failed. The ROM is "
               "installed; flash twrp-cityman-a16.img to recovery from "
               "fastboot."),
)

def OTA_UpdateBootchain(info):
  names = info.input_zip.namelist()
  # talkman: no LK or TWRP of its own yet (device Android.mk adds none).
  if not any("RADIO/" + f in names for f in BOOTCHAIN_FILES):
    info.script.Print("Bootloader (LK) and recovery left as they are.")
    return
  data = {}
  for f in BOOTCHAIN_FILES:
    if "RADIO/" + f not in names:
      raise common.ExternalError(
          "RADIO/%s is missing from the target files (device Android.mk)" % f)
    data[f] = info.input_zip.read("RADIO/" + f)
    common.ZipWriteStr(info.output_zip, "install/bootchain/" + f, data[f])
  lk_sha = hashlib.sha256(data["emmc_appsboot.mbn"]).hexdigest()
  twrp_sha = hashlib.sha256(data["twrp-cityman-a16.img"]).hexdigest()

  s = info.script
  for f in BOOTCHAIN_FILES:
    s.AppendExtra('package_extract_file("install/bootchain/%s", "/tmp/%s");'
                  % (f, f))
  sh = '"/sbin/sh", "/tmp/cityman-bootchain.sh"'

  s.Print("Checking the recovery partition...")
  s.AppendExtra('run_program(%s, "recovery", "/tmp/twrp-cityman-a16.img", '
                '"%s", "%s", "%d", "%s");'
                % (sh, twrp_sha, TWRP_OLD_SHA256, TWRP_OLD_SIZE,
                   RECOVERY_STATUS))
  AddStatusMessages(s, RECOVERY_STATUS, RECOVERY_MESSAGES, "Recovery")

  s.Print("Checking the bootloader (LK)...")
  s.AppendExtra('run_program(%s, "lk", "/tmp/emmc_appsboot.mbn", "%s", '
                '"%s", "%s");' % (sh, LK_OFFICIAL_SHA256, lk_sha, LK_STATUS))
  AddStatusMessages(s, LK_STATUS, LK_MESSAGES, "Bootloader (LK)")
  return

def AddStatusMessages(script, status, messages, name):
  for word, msg in messages:
    script.AppendExtra(
        'ifelse(run_program("/sbin/sh", "-c", "grep -qx %s %s") == 0, '
        'ui_print("%s"));' % (word, status, msg))
  script.AppendExtra(
      'ifelse(run_program("/sbin/sh", "-c", "test -s %s") == 0, "", '
      'ui_print("%s not checked."));' % (status, name))

def IncrementalOTA_InstallEnd(info):
  OTA_UpdateFirmware(info)
  return

def IncrementalOTA_Assertions(info):
  AddModemAssertion(info, info.target_zip)
  return

def AddImage(info, basename, dest):
  path = "IMAGES/" + basename
  if path not in info.input_zip.namelist():
    return

  data = info.input_zip.read(path)
  common.ZipWriteStr(info.output_zip, basename, data)
  info.script.Print("Patching {} image unconditionally...".format(dest.split('/')[-1]))
  info.script.AppendExtra('package_extract_file("%s", "%s");' % (basename, dest))

def OTA_UpdateFirmware(info):
  modem_file = "INSTALL/firmware-update/NON-HLOS.bin"
  if modem_file not in info.input_zip.namelist():
    return

  info.script.AppendExtra('ui_print("Patching modem image unconditionally...");')
  info.script.AppendExtra('package_extract_file("install/firmware-update/NON-HLOS.bin", "/dev/block/bootdevice/by-name/modem");')
  return