#
# Copyright 2015 The Android Open Source Project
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
#

# Lunch: lineage_talkman-userdebug (use lunch, not breakfast).
# Cellular/RIL is P2 — do not treat radio as P0 here.

# m37 lab ramdisk: must be set before vendor/lineage/config/common.mk
# (via common_full_phone). userdebug otherwise writes ro.adb.secure=1
# and the 7s MBA window stays authorizing (/data adb_keys not mounted).
ifneq ($(filter userdebug eng,$(TARGET_BUILD_VARIANT)),)
WITH_ADB_INSECURE := true
else
WITH_ADB_INSECURE :=
endif

# Off-mode charging screen uses the original Windows battery bitmaps
# (device/msft/talkman/charger), not lineage_charger_animation. Must be set
# before vendor/lineage/config/common_mobile.mk is inherited.
WITH_LINEAGE_CHARGER := false

$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/aosp_base_telephony.mk)
$(call inherit-product, vendor/lineage/config/common_full_phone.mk)

$(call inherit-product, device/msft/talkman/device.mk)
$(call inherit-product, vendor/msft/talkman/talkman-vendor.mk)

PRODUCT_NAME := lineage_talkman
PRODUCT_DEVICE := talkman
PRODUCT_BRAND := Microsoft
PRODUCT_MODEL := Lumia 950
PRODUCT_MANUFACTURER := Microsoft
PRODUCT_RESTRICT_VENDOR_FILES := false

# Keep the product alias while generating the fingerprint from this release.
PRODUCT_BUILD_PROP_OVERRIDES += PRODUCT_NAME=talkman


# Stock LineageOS look: no device wallpaper or SystemUI chrome overlays (26.11.2026).
