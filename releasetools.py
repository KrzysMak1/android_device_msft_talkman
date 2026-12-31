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
import re

def FullOTA_Assertions(info):
  AllowBullheadRecovery(info)
  return

def AllowBullheadRecovery(info):
  # The TWRP 3.7.0_9 port for the Lumia 950 calls itself bullhead (Nexus 5X). Accept it, but only
  # with the model name and the partition sizes of the Lumia, so a real Nexus 5X is still refused.
  end = ' || abort("E3004:'
  found = [i for i, s in enumerate(info.script.script)
           if s.startswith('assert(getprop("ro.product.device") == "talkman"') and s.count(end) == 1]
  if len(found) != 1:
    raise ValueError("device assertion not found")
  sizes = "".join(' && read_file("/sys/class/block/mmcblk0p%d/size") == "%d\\n"' % x
                  for x in ((37, 69632), (52, 532480), (53, 6291456)))
  lumia = (' || (getprop("ro.product.device") == "bullhead" && getprop("ro.product.model") == "Lumia 950"'
           + sizes + ')')
  s = info.script.script[found[0]]
  info.script.script[found[0]] = s.replace(end, lumia + end)

def FullOTA_InstallEnd(info):
  AddVariant(info)
  OTA_UpdateFirmware(info)
  return

def IncrementalOTA_InstallEnd(info):
  OTA_UpdateFirmware(info)
  return

def AddVariant(info):
  # Shown in recovery and read by updater/make_updater_json.py.
  prop = info.input_zip.read("SYSTEM/build.prop").decode("utf-8")
  m = re.search(r"^ro\.talkman\.variant=([a-z0-9-]+)$", prop, re.M)
  if not m:
    raise ValueError("SYSTEM/build.prop has no ro.talkman.variant")
  info.script.Print("Variant: " + str(m.group(1)))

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