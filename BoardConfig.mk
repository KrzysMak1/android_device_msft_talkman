#
# Copyright (C) 2015 The Android Open-Source Project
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

DEVICE_PATH := device/msft/talkman

BUILD_BROKEN_DUP_RULES := true
# Qualcomm blobs read legacy property names (sys.listeners., radio.atfwd., net.r_rmnet, ...)
BUILD_BROKEN_VENDOR_PROPERTY_NAMESPACE := true
BUILD_BROKEN_USES_BUILD_COPY_HEADERS := true
# Android 12+: the vendor tree copies ELF blobs with PRODUCT_COPY_FILES.
BUILD_BROKEN_ELF_PREBUILT_PRODUCT_COPY_FILES := true

# cityman: a TWRP built for the Lumia 950 XL.
# angler: the Android4Lumia950 TWRP 3.7.0_9-0 is built from the Nexus 6P tree.
# bullhead: the Lumia 950 TWRP is built from the Nexus 5X tree.
# angler and bullhead are also real Nexus phones: releasetools.py stops the
# install when the Lumia DPP partition is missing. Since the same TWRPs run on
# both Lumias, releasetools.py also stops on a SoC other than the MSM8992.
TARGET_OTA_ASSERT_DEVICE := talkman,cityman,angler,bullhead

# Architecture
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-a
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_ABI2 :=
TARGET_CPU_VARIANT := cortex-a53

# Second architecture
TARGET_2ND_ARCH := arm
TARGET_2ND_ARCH_VARIANT := armv8-a
TARGET_2ND_CPU_ABI := armeabi-v7a
TARGET_2ND_CPU_ABI2 := armeabi
TARGET_2ND_CPU_VARIANT := cortex-a53

TARGET_USES_AOSP := true

# Bootloader
TARGET_NO_BOOTLOADER := true
TARGET_NO_RADIOIMAGE := true
TARGET_BOARD_PLATFORM := msm8992

# Qualcomm support: vendor/lineage maps msm8992 to hardware/qcom-caf/msm8994
# (display, audio, media), as on the MSM8992 libra LineageOS 20 tree.
BOARD_USES_QCOM_HARDWARE := true

# memfd_create is backported in the 3.10 kernel.
TARGET_HAS_MEMFD_BACKPORT := true

# Keep the device copy of dataservices (rmnetctl), the one LTE data runs
# with on the 3.10 kernel, instead of vendor/qcom/opensource/dataservices.
USE_DEVICE_SPECIFIC_DATASERVICES := true

WITH_DEXPREOPT := true
DONT_DEXPREOPT_PREBUILTS := true

TARGET_USE_AOSP_SURFACEFLINGER := true

# kernel
BOARD_KERNEL_BASE        := 0x00000000
BOARD_KERNEL_PAGESIZE    := 4096
BOARD_KERNEL_TAGS_OFFSET := 0x01E00000
BOARD_RAMDISK_OFFSET     := 0x02000000
BOARD_KERNEL_CMDLINE := console=ttyHSL0,115200,n8 androidboot.hardware=talkman boot_cpus=0-3
BOARD_KERNEL_CMDLINE += lpm_levels.sleep_disabled=1 msm_poweroff.download_mode=0
BOARD_KERNEL_CMDLINE += loop.max_part=7 androidboot.boot_devices=soc.0/f9824900.sdhci
BOARD_KERNEL_CMDLINE += androidboot.selinux=permissive
# 1 MB kernel log while Android 16 is being brought up
BOARD_KERNEL_CMDLINE += log_buf_len=1M
# No Lineage AudioFX: it runs as a persistent app
TARGET_EXCLUDES_AUDIOFX := true
BOARD_MKBOOTIMG_ARGS := --ramdisk_offset $(BOARD_RAMDISK_OFFSET) --tags_offset $(BOARD_KERNEL_TAGS_OFFSET)
#KERNEL_TOOLCHAIN := $(shell pwd)/prebuilts/arm64-gcc/bin
#KERNEL_TOOLCHAIN_PREFIX := aarch64-elf-
# Kernel: KrzysMak1/android_kernel_mmo_msm8994, branch lineage-24.0-experimental
# (mmo_defconfig).
# Image.gz-dtb carries the
# talkman and cityman DTBs (msm8992-mmo-talkman.dtb is the first one); LK2ND
# selects the one that matches the board.
# boot_cpus=0-3 starts only the A53 cluster; init.talkman.power.sh brings
# cpu4-5 (the two A57s of the MSM8992) online after the A57 policy is set.
# The talkman DTB keeps the msm8992.dtsi KTM limits.
TARGET_KERNEL_SOURCE := kernel/mmo/msm8994
TARGET_KERNEL_CONFIG := mmo_defconfig
TARGET_KERNEL_CLANG_COMPILE := false
BOARD_KERNEL_IMAGE_NAME := Image.gz-dtb
# Both Lumia DTBs in Image.gz-dtb.
TARGET_KERNEL_ADDITIONAL_FLAGS += TALKMAN_COMPAT_DTBS=1
# The Hill flash driver is built only when the build is started with
# TALKMAN_HILL_FLASH=true, as on lineage-19.1.
ifeq ($(TALKMAN_HILL_FLASH),true)
TARGET_KERNEL_ADDITIONAL_FLAGS += TALKMAN_HILL_FLASH=1
endif
TARGET_COMPILE_WITH_MSM_KERNEL := true
TARGET_KERNEL_ARCH := arm64
TARGET_KERNEL_HEADER_ARCH := arm64

# Kernel - prebuilt
#TARGET_FORCE_PREBUILT_KERNEL := true
#ifeq ($(TARGET_FORCE_PREBUILT_KERNEL),true)
#TARGET_PREBUILT_KERNEL := $(DEVICE_PATH)/prebuilts/kernel
#endif

# APEX

# Audio
BOARD_USES_ALSA_AUDIO := true
# Multi-session voice (voice_extn) starts a call only when the QTI telephony
# framework sends "vsid=...;call_state=..." parameters, which LineageOS never
# does: calls connected without any voice session in the DSP (no earpiece
# audio, no microphone). Without it the HAL starts the voice usecase itself
# when the mode changes to IN_CALL.
AUDIO_FEATURE_ENABLED_MULTI_VOICE_SESSIONS := false
AUDIO_FEATURE_ENABLED_SPKR_PROTECTION := false
USE_XML_AUDIO_POLICY_CONF := 1


# Bluetooth
BOARD_HAVE_BLUETOOTH := true
BOARD_HAVE_BLUETOOTH_QCOM := true
# The prebuilt wcnss_filter uses the wc_transport.* properties without
# the vendor. prefix, like init.talkman.rc.
QCOM_BT_USE_OLD_WCNSS_FILTER := true
BOARD_HAS_QCA_BT_ROME := true
WCNSS_FILTER_USES_SIBS := true

# Camera
BOARD_QTI_CAMERA_32BIT_ONLY := true
include $(DEVICE_PATH)/camera-family.mk
$(info talkman camera family: $(TALKMAN_CAMERA_FAMILY) ($(TALKMAN_CAMERA_FAMILY_REASON)))
ifeq ($(TALKMAN_CAMERA_FAMILY),clark)
include $(DEVICE_PATH)/camera-clark/BoardConfigCamera.mk
else
TARGET_PROCESS_SDK_VERSION_OVERRIDE += \
    /vendor/bin/mm-qcamera-daemon=27
endif
# Camera module tuning files (DCC) in the vendor tree, read at build time by
# camera-sensors/*/generate-*.py. The environment can point them elsewhere.
CITYMAN_CAMERA_DCC_DIR ?= vendor/msft/talkman/camera-dcc
CITYMAN_CAMERA_LUMIA20_DCC ?= $(CITYMAN_CAMERA_DCC_DIR)/0AEACA05.dcc
CITYMAN_CAMERA_FRONT_DCC ?= $(CITYMAN_CAMERA_DCC_DIR)/0A214000.dcc
CITYMAN_CAMERA_IRIS_DCC ?= $(CITYMAN_CAMERA_DCC_DIR)/0C086101.dcc

# Charger
BOARD_CHARGER_ENABLE_SUSPEND := true

# Display
BOARD_EGL_CFG := $(DEVICE_PATH)/configs/egl.cfg
MAX_EGL_CACHE_KEY_SIZE := 12*1024
MAX_EGL_CACHE_SIZE := 2048*1024
USE_OPENGL_RENDERER := true
TARGET_USES_ION := true
TARGET_USES_C2D_COMPOSITION := true
TARGET_USES_GRALLOC1_ADAPTER := true
TARGET_USES_HWC2 := true
TARGET_ADDITIONAL_GRALLOC_10_USAGE_BITS := 0x2000U | 0x02000000U
TARGET_DISABLE_POSTRENDER_CLEANUP := true
HAVE_ADRENO_SOURCE:= false

# LineageOS 24.0 libui drops gralloc 2 and 3 (require_gralloc4_or_newer); the
# msm8994 blobs only have mapper 2.0, so keep the legacy mappers.
$(call soong_config_set_bool,libui,legacy_gralloc,true)

# Keep optional hardware-properties queries independent of thermal service startup.
$(call soong_config_set_bool,talkman,optional_thermal_query,true)

# Dexpreopt (Enable dex-preoptimization to speed up first boot sequence)
ifeq ($(HOST_OS),linux)
  ifneq ($(TARGET_BUILD_VARIANT),eng)
    ifeq ($(WITH_DEXPREOPT),)
      WITH_DEXPREOPT_BOOT_IMG_AND_SYSTEM_SERVER_ONLY := false
      WITH_DEXPREOPT := true
    endif
  endif
endif

# GPS
BOARD_VENDOR_QCOM_GPS_LOC_API_HARDWARE := $(TARGET_BOARD_PLATFORM)
BOARD_VENDOR_QCOM_LOC_PDK_FEATURE_SET := true
TARGET_NO_RPC := true

# HIDL
PRODUCT_ENFORCE_VINTF_MANIFEST_OVERRIDE := true
# Not an A/B device: since Android 16 an unset AB_OTA_UPDATER means true and
# the OTA step then asks for META/ab_partitions.txt.
AB_OTA_UPDATER := false

# Non-A/B: LineageOS defaults to copying the full recovery image (24 MB) to
# vendor/etc/recovery.img, which overflows the vendor partition. Ship
# the recovery-from-boot patch instead (about 12 MB). It is applied only if
# persist.vendor.recovery_update is set, so TWRP stays in place by default.
BOARD_USES_FULL_RECOVERY_IMAGE := false

DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml
DEVICE_FRAMEWORK_COMPATIBILITY_MATRIX_FILE += $(DEVICE_PATH)/framework_compatibility_matrix.xml
DEVICE_MATRIX_FILE := $(DEVICE_PATH)/compatibility_matrix.xml
TARGET_FS_CONFIG_GEN += $(DEVICE_PATH)/config.fs

# Partitions
TARGET_USERIMAGES_USE_EXT4 := true
BOARD_BOOTIMAGE_PARTITION_SIZE := 33554432
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 33554432
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 3221225472
BOARD_SYSTEMIMAGE_JOURNAL_SIZE := 0
BOARD_USERDATAIMAGE_PARTITION_SIZE := 11649679360
# Android mounts the cache partition as /metadata (fstab.talkman); recovery and
# the OTA tools still see it as /cache (recovery.fstab) and size blocks from it.
BOARD_CACHEIMAGE_PARTITION_SIZE := 100663296
# Creates the /metadata mount point in the system root: first stage init
# mounts the cache partition there and moves the mount on switch_root.
BOARD_USES_METADATA_PARTITION := true
BOARD_CACHEIMAGE_FILE_SYSTEM_TYPE := ext4
# The cityman vendor partition (mmcblk0p54) is 260 MiB. The old value, 248 MiB,
# came from bullhead and left 12 MiB unused, and the image was so full that
# ext4's reserved clusters refused any write on the device.
BOARD_VENDORIMAGE_PARTITION_SIZE := 272629760
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
# About 1400 files: the default (one inode per block) spends ~15 MB of the
# partition on inode tables.
BOARD_VENDORIMAGE_EXTFS_INODE_COUNT := 4096
BOARD_FLASH_BLOCK_SIZE := 131072
TARGET_COPY_OUT_VENDOR := vendor

BOARD_USES_SECURE_SERVICES := true
BOARD_ROOT_EXTRA_FOLDERS := persist firmware
BOARD_ROOT_EXTRA_SYMLINKS := /vendor/bt_firmware:/bt_firmware

# Netd
TARGET_OMIT_NETD_TETHER_FTP_HELPER := true

# Peripheral manager
TARGET_PER_MGR_ENABLED := true

# Power
TARGET_USES_INTERACTION_BOOST := true
TARGET_USES_NON_LEGACY_POWERHAL := true
# Power hints through perf locks: the OnePlus 2 perfd client has no perf_hint
$(call soong_config_set,qtipower,mode_ext_lib,libpower_ext_cityman)
# Double tap to wake: F12 wakeup gesture of the Synaptics touch controller
$(call soong_config_set,qtipower,tap_to_wake_node,/sys/devices/soc.0/f9923000.i2c/i2c-1/1-004b/wake_gesture)

BOARD_SUPPRESS_SECURE_ERASE := true
TARGET_RECOVERY_FSTAB = $(DEVICE_PATH)/rootdir/etc/recovery.fstab

# Properties
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/product.prop

# Releasetools
TARGET_RELEASETOOLS_EXTENSIONS := $(DEVICE_PATH)

# SELinux
BOARD_SEPOLICY_DIRS += \
    $(DEVICE_PATH)/sepolicy
SELINUX_IGNORE_NEVERALLOWS := true
# Display options, off by default (docs/port/display.md)
ifeq ($(TALKMAN_DISPLAY_PATCHES),true)
BOARD_SEPOLICY_DIRS += $(DEVICE_PATH)/display/sepolicy-patched
endif
ifeq ($(TALKMAN_LIVEDISPLAY),true)
BOARD_SEPOLICY_DIRS += $(DEVICE_PATH)/display/sepolicy-livedisplay
endif
# LineageOS Charging control, off by default (device.mk). Do not use
# battery/charging_enabled: it suspends the USB and DC inputs. The path must be
# set, otherwise the HAL's own fallback list includes that node.
ifeq ($(TALKMAN_CHARGING_CONTROL),true)
$(call soong_config_set,lineage_health,charging_control_charging_path,/sys/class/power_supply/battery/battery_charging_enabled)
BOARD_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy-chargingcontrol
endif
# Iris unlock face HAL (vendor/cityman-iris, see device.mk)
ifeq ($(CITYMAN_CAMERA_IRIS),true)
BOARD_SEPOLICY_DIRS += vendor/cityman-iris/hal/sepolicy
endif

# Android 16 has no LD_SHIM_LIBS: the blobs that need a shim are patched to
# load it (vendor/msft/talkman/README-cityman-a16.md).



# Telephony
TARGET_USES_ALTERNATIVE_MANUAL_NETWORK_SELECT := true

# Wifi
BOARD_HAS_QCOM_WLAN := true
BOARD_WLAN_DEVICE := qcwcn
WPA_SUPPLICANT_VERSION := VER_0_8_X
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
BOARD_WPA_SUPPLICANT_PRIVATE_LIB := lib_driver_cmd_$(BOARD_WLAN_DEVICE)
BOARD_HOSTAPD_DRIVER := NL80211
BOARD_HOSTAPD_PRIVATE_LIB := lib_driver_cmd_$(BOARD_WLAN_DEVICE)
WIFI_DRIVER_FW_PATH_STA := "sta"
WIFI_DRIVER_FW_PATH_AP  := "ap"
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
# The AIDL Wi-Fi HAL replaces the static chip modes with the driver's dynamic
# combination (kV3) after configuring the chip in mode 0 (kV1Sta), then
# rejects every request with "Chip not configured in a mode yet". Declare the
# STA/AP combination explicitly, as on the OnePlus 2 tree.
WIFI_HAL_INTERFACE_COMBINATIONS := {{{STA}, 1}}, {{{AP}, 1}}
WIFI_AVOID_IFACE_RESET_MAC_CHANGE := true


# NFC
BOARD_NFC_CHIPSET := pn547
BOARD_NFC_HAL_SUFFIX := msm8992
BOARD_NFC_DEVICE := "/dev/pn547"

-include vendor/msft/talkman/BoardConfigVendor.mk

# Opt-in kernel compilation only; the EXT4 product, fstabs and OTA stay unchanged.
# What would make it unsafe is collected first, outside the option below.
talkman_erofs_other_fs := $(filter-out ext4,$(strip $(TALKMAN_SYSTEM_FS) $(TALKMAN_DATA_FS)))
talkman_erofs_hill := $(filter true 1,$(strip $(TALKMAN_HILL_FLASH))) \
    $(filter TALKMAN_HILL_FLASH=1,$(TARGET_KERNEL_ADDITIONAL_FLAGS))
ifeq ($(strip $(TALKMAN_KERNEL_EROFS)),true)
ifneq ($(talkman_erofs_other_fs),)
$(error EROFS kernel compile-only requires unchanged EXT4 image and fstab)
endif
ifneq ($(filter-out ext4,$(strip $(BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE) $(BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE) $(BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE) $(BOARD_CACHEIMAGE_FILE_SYSTEM_TYPE))),)
$(error EROFS kernel compile-only requires unchanged EXT4 board filesystem types)
endif
ifneq ($(strip $(TARGET_USERIMAGES_USE_EXT4)),true)
$(error EROFS kernel compile-only requires the regular EXT4 userimage default)
endif
ifneq ($(filter true,$(TARGET_USERIMAGES_USE_EXT2) $(TARGET_USERIMAGES_USE_EXT3) $(TARGET_USERIMAGES_USE_F2FS)),)
$(error EROFS kernel compile-only cannot qualify non-EXT4 userimage selections)
endif
ifneq ($(strip $(talkman_erofs_hill)),)
$(error EROFS kernel compile-only requires Hill disabled)
endif
ifneq ($(strip $(KERNEL_CONFIG_OVERRIDE)),)
$(error EROFS kernel compile-only cannot qualify an overridden kernel config)
endif
TARGET_KERNEL_CONFIG_EXT += $(DEVICE_PATH)/configs/erofs-compile.config
ifneq ($(lastword $(strip $(TARGET_KERNEL_CONFIG_EXT))),$(DEVICE_PATH)/configs/erofs-compile.config)
$(error EROFS kernel compile-only fragment must be last)
endif
endif
