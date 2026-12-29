#
# Copyright (C) 2016 The Android Open-Source Project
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

#
# Everything in this directory will become public

# Boot animation: stock LineageOS (X-phone look dropped 26.11.2026).
TARGET_SCREEN_HEIGHT := 2560
TARGET_SCREEN_WIDTH := 1440

# setup dalvik vm configs.
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

PRODUCT_TAGS += dalvik.gc.type-precise

# Display
TARGET_SCREEN_DENSITY := 564

# Screen density
PRODUCT_AAPT_CONFIG := normal
PRODUCT_AAPT_PREF_CONFIG := xxxhdpi
PRODUCT_AAPT_PREBUILT_DPI := xxxhdpi xxhdpi xhdpi hdpi

# Dexpreopt
WITH_DEXPREOPT := true

# Permissions
# NOT 1:1 with Windows. Only for builds provisioned for UC120 host mode (3/4).
ifeq ($(TALKMAN_USB_HOST),true)
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.usb.host.xml
endif

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/handheld_core_hardware.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/handheld_core_hardware.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.bluetooth_le.xml \
    frameworks/native/data/etc/android.hardware.camera.flash-autofocus.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.camera.flash-autofocus.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.camera.front.xml \
    frameworks/native/data/etc/android.hardware.camera.full.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.camera.full.xml \
    frameworks/native/data/etc/android.hardware.camera.raw.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.camera.raw.xml \
    frameworks/native/data/etc/android.hardware.location.gps.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.location.gps.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.wifi.direct.xml \
    frameworks/native/data/etc/android.hardware.wifi.passpoint.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.wifi.passpoint.xml \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.sensor.compass.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.compass.xml \
    frameworks/native/data/etc/android.hardware.sensor.gyroscope.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.gyroscope.xml \
    frameworks/native/data/etc/android.hardware.sensor.light.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.light.xml \
    frameworks/native/data/etc/android.hardware.sensor.proximity.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.proximity.xml \
    frameworks/native/data/etc/android.hardware.sensor.barometer.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.sensor.barometer.xml \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.jazzhand.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.touchscreen.multitouch.jazzhand.xml \
    frameworks/native/data/etc/android.software.sip.voip.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.software.sip.voip.xml \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.usb.accessory.xml \
    frameworks/native/data/etc/android.hardware.audio.low_latency.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.audio.low_latency.xml \
    frameworks/native/data/etc/android.hardware.audio.pro.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.audio.pro.xml \
    frameworks/native/data/etc/android.hardware.telephony.cdma.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.telephony.cdma.xml \
    frameworks/native/data/etc/android.hardware.telephony.ims.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.telephony.ims.xml \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.telephony.gsm.xml \
    frameworks/native/data/etc/android.hardware.nfc.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.nfc.xml \
    frameworks/native/data/etc/android.hardware.nfc.hce.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.nfc.hce.xml \
    frameworks/native/data/etc/android.hardware.nfc.hcef.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.nfc.hcef.xml \
    frameworks/native/data/etc/com.android.nfc_extras.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/com.android.nfc_extras.xml  \
    frameworks/native/data/etc/android.hardware.ethernet.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.ethernet.xml \
    frameworks/native/data/etc/android.software.midi.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.software.midi.xml \
    frameworks/native/data/etc/android.software.verified_boot.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.software.verified_boot.xml \
    frameworks/native/data/etc/com.nxp.mifare.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/com.nxp.mifare.xml \
    frameworks/native/data/etc/android.hardware.opengles.aep.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.opengles.aep.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_0_3.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.hardware.vulkan.version.xml
# leftover MATCH b045cc4: no FPC. Do not PRODUCT_COPY_FILES
# android.hardware.fingerprint.xml (bullhead leftover). Dual SIM is not
# this product. Overlay leftover does not add FPC bools.

# APEX
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/ld.config.txt:$(TARGET_COPY_OUT_SYSTEM)/etc/swcodec/ld.config.txt

# Match the hardware's launch API; the build derives first_api_level from this.
PRODUCT_SHIPPING_API_LEVEL := 23

# Linux 3.10 uses ashmem and the in-kernel lowmemorykiller.
PRODUCT_SYSTEM_PROPERTIES += \
    sys.use_memfd=false \
    ro.lmk.use_psi=false \
    ro.lmk.use_minfree_levels=true \
    ro.incremental.enable=false

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/cgroups.json:$(TARGET_COPY_OUT_VENDOR)/etc/cgroups.json \
    $(LOCAL_PATH)/configs/thermal-engine-talkman.conf:$(TARGET_COPY_OUT_VENDOR)/etc/thermal-engine-talkman.conf \
    $(LOCAL_PATH)/configs/thermal-engine-talkman-win.conf:$(TARGET_COPY_OUT_VENDOR)/etc/thermal-engine-talkman-win.conf

# FM
PRODUCT_PACKAGES += \
     FM2 \
     libqcomfm_jni \
     qcom.fmradio

# Audio
PRODUCT_PACKAGES += \
    android.hardware.audio@2.0-impl \
    android.hardware.audio.service \
    android.hardware.audio@6.0 \
    android.hardware.audio@6.0-impl \
    android.hardware.soundtrigger@2.0-impl \
    android.hardware.audio.effect@2.0-impl \
    android.hardware.audio.effect@6.0 \
    android.hardware.audio.effect@6.0-impl \
    audio.primary.msm8992 \
    audio.a2dp.default \
    audio.usb.default \
    audio.r_submix.default \
    libaudio-resampler \
    libqcomvoiceprocessing \
    libqcomvoiceprocessingdescriptors \
    libqcomvisualizer \
    libqcompostprocbundle \
    libvolumelistener

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    $(LOCAL_PATH)/audio/audio_output_policy.conf:$(TARGET_COPY_OUT_VENDOR)/etc/audio_output_policy.conf \
    $(LOCAL_PATH)/audio/audio_output_policy.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/audio_output_policy.conf \
    $(LOCAL_PATH)/audio/mixer_paths.xml:$(TARGET_COPY_OUT_VENDOR)/etc/mixer_paths.xml \
    $(LOCAL_PATH)/audio/mixer_paths.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/mixer_paths.xml \
    $(LOCAL_PATH)/audio/audio_platform_info.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_platform_info.xml \
    $(LOCAL_PATH)/audio/audio_platform_info.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/audio_platform_info.xml \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/audio_policy_volumes_drc.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/audio_policy_volumes_drc.xml \
    $(LOCAL_PATH)/audio/audio_policy_volumes_drc.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes_drc.xml \
    $(LOCAL_PATH)/audio/sound_trigger_mixer_paths.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/sound_trigger_mixer_paths.xml \
    $(LOCAL_PATH)/audio/sound_trigger_mixer_paths.xml:$(TARGET_COPY_OUT_VENDOR)/etc/sound_trigger_mixer_paths.xml \
    $(LOCAL_PATH)/audio/sound_trigger_mixer_paths_wcd9330.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/sound_trigger_mixer_paths_wcd9330.xml \
    $(LOCAL_PATH)/audio/sound_trigger_mixer_paths_wcd9330.xml:$(TARGET_COPY_OUT_VENDOR)/etc/sound_trigger_mixer_paths_wcd9330.xml \
    $(LOCAL_PATH)/audio/sound_trigger_platform_info.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/sound_trigger_platform_info.xml \
    $(LOCAL_PATH)/audio/sound_trigger_platform_info.xml:$(TARGET_COPY_OUT_VENDOR)/etc/sound_trigger_platform_info.xml \
    frameworks/av/services/audiopolicy/config/a2dp_audio_policy_configuration.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/a2dp_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/usb_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/default_volume_tables.xml \
    frameworks/av/services/audiopolicy/config/a2dp_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/a2dp_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \

# Bluetooth HAL — QCA Rome (qcom.bluetooth.soc=rome).
# btfw32.tlv / btnv32.bin are talkman rampatch_tlv_3.2.tlv / nvm_tlv_3.2.bin
# (talkman-vendor.mk). NVM tag 2 is zeros. MAC is not baked:
#   1. /persist/bdaddr.txt (ro.bt.bdaddr_path; installer DPP/QCOM/BT.PROVISION)
#   2. QCA OTP when persist is missing (g_use_otpmac analog: NVM zeros +
#      QCOM_BT_READ_ADDR_FROM_PROP so libbt-vendor does not overlay a random)
# Do not ship CAF/bullhead sample BD_ADDR (77:78:23:01:56:22).
PRODUCT_PACKAGES += \
    libbt-vendor \
    android.hardware.bluetooth@1.0-impl \
    init.talkman.bt.sh

PRODUCT_VENDOR_PROPERTIES += \
    ro.bt.bdaddr_path=/persist/bdaddr.txt

# zram compressor. Unset by default: LZO. TALKMAN_ZRAM_COMP=lz4 is read by
# init.talkman.rc and needs a kernel with LZ4 zram.
ifneq ($(TALKMAN_ZRAM_COMP),)
PRODUCT_VENDOR_PROPERTIES += \
    ro.vendor.talkman.zram_comp=$(TALKMAN_ZRAM_COMP)
endif

# Charger
PRODUCT_PACKAGES += \
    charger \
    charger_res_images \
    talkman_charger_animation \
    init.talkman.charger.sh

# Camera — QCamera2 LOCAL_MODULE names from camera/
# Clark's sensor loader selects mot_imx230 and the real Ducati library.
# HAL is the clark (Moto X Style, MSM8992) lineage-18.1 QCamera2: its
# cam_intf ABI (CAM_INTF_PARM_MAX 213, metadata_buffer_t data at +216)
# matches the Clark mm-qcamera-daemon/liboemcamera blobs in vendor.
PRODUCT_PACKAGES += \
    camera.msm8992 \
    libmmcamera_interface \
    libmmjpeg_interface \
    libmmcamera_ducati \
    libmmcamera_mot_imx230_longexp \
    libtalkman_windows_color \
    libtalkman_windows_lsc \
    talkman-stock-lscd \
    libtalkman_windows_af \
    talkman-stock-afd \
    libtalkman_windows_awb \
    libtalkman_windows_gamma \
    libtalkman_sensor_ack \
    talkman-stock-awbd \
    talkman-icarosd \
    talkman-icaros-gpu \
    talkman-icaros-dng \
    talkman-icaros-arc \
    libtalkman_wineis_observer \
    libtalkman_wineis_warp \
    libtalkman_camera_compat \
    windows-rear-color.lcm \
    windows-front-color.lcm \
    libactuator_talkman_bu24210 \
    libactuator_talkman_bu24210_camera \
    libactuator_talkman_bu24210_camcorder \
    libqomx_core \
    android.hardware.camera.provider@2.4-impl \
    camera.device@1.0-impl \
    camera.device@3.2-impl \
    AparatLumia \
    msm8992_camera.xml \
    mot_imx230_chromatix.xml \
    msm8992_camera.xml.system \
    mot_imx230_chromatix.xml.system

# Display
PRODUCT_PACKAGES += \
    gralloc.msm8992 \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.composer@2.1-service \
    android.hardware.graphics.mapper@2.0-impl \
    hwcomposer.msm8992 \
    memtrack.msm8992 \
    android.hardware.memtrack@1.0-impl \
    android.hardware.memtrack@1.0-service

PRODUCT_SYSTEM_PROPERTIES += \
    debug.sf.disable_backpressure=1 \
    debug.sf.enable_gl_backpressure=1 \
    debug.sf.latch_unsignaled=1

# DRM
PRODUCT_PACKAGES += \
    android.hardware.drm@1.0-impl \
    android.hardware.drm@1.0-service \
    android.hardware.drm@1.4-service.clearkey

# Dumpstate HAL + board script (qpnp-fg bms / smbcharger battery+usb+dc)
PRODUCT_PACKAGES += \
    android.hardware.dumpstate@1.0-service.talkman \
    dumpstate_board.sh

# For android_filesystem_config.h
PRODUCT_PACKAGES += \
   fs_config_files

PRODUCT_PACKAGES += \
    android.hardware.gatekeeper@1.0-service.software

# General support
PRODUCT_PACKAGES += \
    libtinyxml

# GNSS HAL — gnss/1.0/default (nmeaCb); overrides AOSP 1.0-impl
PRODUCT_PACKAGES += \
    android.hardware.gnss@1.0-impl.talkman \
    android.hardware.gnss@1.0-service

# GPS
PRODUCT_PACKAGES += \
    libgps.utils \
    libloc_core \
    libloc_eng \
    gps.msm8992 \
    talkman_gps_debug.conf

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/sec_config:$(TARGET_COPY_OUT_SYSTEM)/etc/sec_config \
    $(LOCAL_PATH)/gps/gps.conf:$(TARGET_COPY_OUT_SYSTEM)/etc/gps.conf \
    $(LOCAL_PATH)/gps/gps.conf:$(TARGET_COPY_OUT_VENDOR)/etc/gps.conf \
    vendor/msft/talkman/proprietary/etc/izat.conf:$(TARGET_COPY_OUT_VENDOR)/etc/izat.conf \
    vendor/msft/talkman/proprietary/etc/sap.conf:$(TARGET_COPY_OUT_VENDOR)/etc/sap.conf \
    vendor/msft/talkman/proprietary/etc/flp.conf:$(TARGET_COPY_OUT_VENDOR)/etc/flp.conf \
    vendor/msft/talkman/proprietary/etc/lowi.conf:$(TARGET_COPY_OUT_VENDOR)/etc/lowi.conf

# Health — health/HealthImpl.cpp pins charge_full, charge_full_design and
# cycle_count to the qpnp-fg "bms" node. The stock -impl cannot autodetect them
# because smbcharger's "battery" psy does not export those three properties.
# Recovery keeps base_vendor.mk's android.hardware.health@2.0-impl-default.
PRODUCT_PACKAGES += \
    android.hardware.health@2.1-impl-talkman \
    android.hardware.health@2.1-service

# HIDL
PRODUCT_PACKAGES += \
    libhidltransport \
    libhwbinder

# IMS
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ims/privapp-permissions-ims.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/privapp-permissions-ims.xml \
    $(LOCAL_PATH)/ims/privapp-permissions-talkman-ims-bridge.xml:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/permissions/privapp-permissions-talkman-ims-bridge.xml

PRODUCT_PACKAGES += \
    ims \
    TalkmanImsBridge \
    ims-ext-common \
    ims_ext_common.xml \
    com.android.ims.rcsmanager

# init
PRODUCT_PACKAGES += \
    init.talkman.rc \
    disable_configstore \
    init.talkman.usb.rc \
    init.talkman.sensors.rc \
    init.talkman.camera.rc \
    init.talkman.nfc.rc \
    init.talkman.gps.rc \
    fstab.talkman \
    ueventd.talkman.rc \
    init.recovery.talkman.rc \
    init.talkman.ramdump.rc \
    init.talkman.diag.rc \
    init.talkman.misc.rc \
    init.talkman.logd.rc \
    init.talkman.qcril-recover.sh \
    talkman-rild-wait.sh \
    talkman-uim-activate \
    talkman-iradio-on

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/rild.legacy.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/zz-talkman-rild.rc \
    $(LOCAL_PATH)/rootdir/etc/talkman-uim-start.sh:$(TARGET_COPY_OUT_VENDOR)/bin/talkman-uim-start.sh \
    $(LOCAL_PATH)/rootdir/etc/talkman-lid-default.sh:$(TARGET_COPY_OUT_VENDOR)/bin/talkman-lid-default.sh \
    $(LOCAL_PATH)/rootdir/etc/init.qcom.devwait.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.qcom.devwait.sh \
    $(LOCAL_PATH)/rootdir/etc/init.qcom.devstart.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.qcom.devstart.sh


include $(LOCAL_PATH)/rootdir/zram-fstab.mk
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/$(talkman_recovery_fstab):recovery/root/system/etc/recovery.fstab \
    $(LOCAL_PATH)/rootdir/$(talkman_runtime_fstab):$(TARGET_COPY_OUT_ROOT)/fstab.talkman \
    $(LOCAL_PATH)/rootdir/$(talkman_runtime_fstab):$(TARGET_COPY_OUT_RAMDISK)/fstab.talkman
# m39: first-stage ramdisk overlay. /odm is not a partition; second-stage
# parses /odm/etc/init. Start logd/adbd before the USB gadget. Do not copy
# /force_debuggable or ro.adb.secure=0 (m37 gadget-before-shell).
# m306: same overlay for qcril.db recover so a boot-only stay-class ram
# runs the m305 script without a vendor apply. Not /system/etc/init
# (that path is not in the hivegaps ramdisk). Do not put this .rc on
# vendor/etc/init — duplicate service if odm also imports it.
# m415/m425: talkman-rild-wait.sh + rild.legacy.rc at ramdisk root (same
# names as the sit pack). Not /odm/etc/init (m308 ENOENT). Vendor install
# is PRODUCT_PACKAGES talkman-rild-wait.sh; dumpstate_board.sh stays the
# battery dump.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.logd.rc:$(TARGET_COPY_OUT_RAMDISK)/odm/etc/init/init.talkman.logd.rc \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.qcril-recover.rc:$(TARGET_COPY_OUT_RAMDISK)/odm/etc/init/init.talkman.qcril-recover.rc \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.qcril-recover.sh:$(TARGET_COPY_OUT_RAMDISK)/odm/bin/init.talkman.qcril-recover.sh \
    $(LOCAL_PATH)/rootdir/etc/talkman-rild-wait.sh:$(TARGET_COPY_OUT_RAMDISK)/talkman-rild-wait.sh \
    $(LOCAL_PATH)/rootdir/etc/rild.legacy.rc:$(TARGET_COPY_OUT_RAMDISK)/rild.legacy.rc
#    $(LOCAL_PATH)/rootdir/etc/init.msm8992.sensor.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.msm8992.sensor.sh

# Keylayout / keychars
# gpio-keys: PM8994 GPIO3/4/5 VOLUME_UP/CAMERA/FOCUS (sidekeys.dtsi 115/766/528)
# qpnp_pon: KPDPWR POWER 116, RESIN VOLUME_DOWN 114 (msm-pm8994.dtsi pon_1/pon_2)
# synaptics_rmi4_i2c: F1A button-map 158/172/217 BACK/HOME/SEARCH (touch.dtsi)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/keylayout/gpio-keys.kl:$(TARGET_COPY_OUT_SYSTEM)/usr/keylayout/gpio-keys.kl \
    $(LOCAL_PATH)/keylayout/qpnp_pon.kl:$(TARGET_COPY_OUT_SYSTEM)/usr/keylayout/qpnp_pon.kl \
    $(LOCAL_PATH)/keylayout/synaptics_rmi4_i2c.kl:$(TARGET_COPY_OUT_SYSTEM)/usr/keylayout/synaptics_rmi4_i2c.kl \
    $(LOCAL_PATH)/keychars/synaptics_rmi4_i2c.kcm:$(TARGET_COPY_OUT_SYSTEM)/usr/keychars/synaptics_rmi4_i2c.kcm

# Keymaster HAL
PRODUCT_PACKAGES += \
    android.hardware.keymaster@3.0-impl \
    android.hardware.keymaster@3.0-service

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/keylayout/synaptics_rmi4_i2c.idc:$(TARGET_COPY_OUT_SYSTEM)/usr/idc/synaptics_rmi4_i2c.idc
# Light HAL — lcd-backlight + PMI8994 RGB + torch (led:flash_torch / torch_0)
PRODUCT_PACKAGES += \
    lights.talkman \
    android.hardware.light@2.0-service.talkman

# MBN
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.talkman.sh

# Media
PRODUCT_PACKAGES += \
    libc2dcolorconvert \
    libstagefrighthw \
    libOmxCore \
    libmm-omxcore \
    libOmxVdec \
    libOmxVdecHevc \
    libOmxVenc

PRODUCT_COPY_FILES += \
    frameworks/av/media/libstagefright/data/media_codecs_google_audio.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs_google_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_telephony.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs_google_telephony.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_video.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs_google_video.xml \
    $(LOCAL_PATH)/configs/media_codecs.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs.xml \
    $(LOCAL_PATH)/configs/media_codecs_performance.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs_performance.xml \
    $(LOCAL_PATH)/configs/media_profiles.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_profiles.xml \
    $(LOCAL_PATH)/configs/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml

# MSM IRQ Balancer configuration file
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/msm_irqbalance.conf:$(TARGET_COPY_OUT_VENDOR)/etc/msm_irqbalance.conf

# NFC — PN547 (nfc/src/libpn547_fw.c). Init fragment is init.talkman.nfc.rc.
PRODUCT_PACKAGES += \
    com.android.nfc_extras \
    Tag \
    NfcNci \
    libpn547_fw \
    init.talkman.nfc.rc

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/nfc/libnfc-nci.conf:$(TARGET_COPY_OUT_VENDOR)/etc/libnfc-nci.conf \
    $(LOCAL_PATH)/nfc/libnfc-nxp.conf:$(TARGET_COPY_OUT_VENDOR)/etc/libnfc-nxp.conf \
    $(LOCAL_PATH)/nfc/nfcee_access.xml:system/etc/nfcee_access.xml

# Overlay: device configuration only. The look is stock LineageOS / Android 12L; the
# X-phone UI (overlays, RROs, glass, apps, wallpaper, boot animation) was dropped on
# 26.11.2026 and is archived in android-19-port/xphone-archive-20261126.
# The first overlay wins, so the Glance values come before the defaults.
ifeq ($(TALKMAN_GLANCE),true)
DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay-glance
PRODUCT_ENFORCE_RRO_EXCLUDED_OVERLAYS += $(LOCAL_PATH)/overlay-glance
# Windows Glance behaviour (switch-off timeout, night mode); Settings > Display > Glance.
PRODUCT_SYSTEM_PROPERTIES += persist.sys.talkman.glance=1
endif
DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay
PRODUCT_ENFORCE_RRO_EXCLUDED_OVERLAYS += $(LOCAL_PATH)/overlay

# Adreno 418: no SurfaceFlinger window blur, HWUI on Skia GLES (no Vulkan).
PRODUCT_SYSTEM_PROPERTIES += \
    persist.sys.sf.disable_blurs=1 \
    persist.sys.talkman.colour_hw=1 \
    ro.surface_flinger.supports_background_blur=0 \
    debug.hwui.renderer=skiagl

# Privapp Whitelist
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/privapp-permissions-talkman.xml:system/etc/permissions/privapp-permissions-talkman.xml

# Power HAL — MSM8992 sysfs (A57 cap 1824000 kHz). Not perfd-less SUCCESS stub.
PRODUCT_PACKAGES += \
    android.hardware.power@1.0-service.talkman

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/powerhint.xml:$(TARGET_COPY_OUT_VENDOR)/etc/powerhint.xml \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.power.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.talkman.power.sh

# Qseecomd configuration file
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.qseecomd.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.talkman.qseecomd.sh

# Boot black box for the 12L bring-up (/cache/talkman-bootlog, readable from TWRP)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/etc/init.talkman.bootlog.sh:$(TARGET_COPY_OUT_VENDOR)/bin/init.talkman.bootlog.sh

# RenderScript HAL
PRODUCT_PACKAGES += \
    android.hardware.renderscript@1.0-impl

# librmnetctl/rmnetcli vendor rmnet_data QMI. rild itself comes from
# build/make/target/product/telephony_vendor.mk. Single SIM (RM-1104).
PRODUCT_PACKAGES += \
    telephony-ext \
    qti-telephony-hidl-wrapper \
    qti_telephony_hidl_wrapper.xml \
    qti-telephony-utils \
    qti_telephony_utils.xml \
    librmnetctl \
    rmnetcli

PRODUCT_BOOT_JARS += \
    telephony-ext

PRODUCT_VENDOR_PROPERTIES += \
    persist.radio.snapshot_enabled=1 \
    persist.radio.snapshot_timer=10

# Sensors — AP I2C HAL (not sensors.qcom / ADSP)
PRODUCT_VENDOR_PROPERTIES += persist.vendor.sensors.talkman.idle=0
PRODUCT_PACKAGES += \
    sensors.talkman \
    android.hardware.sensors@1.0-impl

# Shims
PRODUCT_PACKAGES += \
    libaudioclient_shim \
    libcutils_shim \
    libtalkman_sensor_compat \
    libtalkman_pm_vndbinder \
    libtalkman_surface_shim \
    libtalkman_imsvt_shim

# TimeKeep
PRODUCT_PACKAGES += \
    timekeep \
    TimeKeep

# Thermal HAL
PRODUCT_PACKAGES += \
    thermal.talkman \
    android.hardware.thermal@2.0-service.talkman \
    thermal-engine-wrapper

# VNDK
PRODUCT_EXTRA_VNDK_VERSIONS := 29

PRODUCT_COPY_FILES += \
    prebuilts/vndk/v29/arm/arch-arm-armv7-a-neon/shared/vndk-core/libprotobuf-cpp-lite.so:$(TARGET_COPY_OUT_VENDOR)/lib/libprotobuf-cpp-lite-v29.so \
    prebuilts/vndk/v29/arm64/arch-arm64-armv8-a/shared/vndk-core/libprotobuf-cpp-lite.so:$(TARGET_COPY_OUT_VENDOR)/lib64/libprotobuf-cpp-lite-v29.so \
    prebuilts/vndk/v29/arm64/arch-arm64-armv8-a/shared/vndk-sp/libcutils.so:$(TARGET_COPY_OUT_SYSTEM)/lib64/libcutils-v29.so

# Widevine: the Oreo libwvdrmengine needs protobuf-lite 3.0 symbols; it links a renamed v29 copy
# (device/msft/talkman/drm/patch_widevine.py, android-19-port/audit/README-elf-20261126.md).
PRODUCT_COPY_FILES += \
    device/msft/talkman/drm/prebuilt/vendor/lib/libprotobuf-cpp-lv29.so:$(TARGET_COPY_OUT_VENDOR)/lib/libprotobuf-cpp-lv29.so \
    device/msft/talkman/drm/prebuilt/vendor/lib64/libprotobuf-cpp-lv29.so:$(TARGET_COPY_OUT_VENDOR)/lib64/libprotobuf-cpp-lv29.so

# VTS {Library used for VTS profiling (only for userdebug and eng builds)}
ifneq (,$(filter userdebug eng, $(TARGET_BUILD_VARIANT)))
PRODUCT_PACKAGES += \
    libvts_profiling \
    libvts_multidevice_proto
endif

# USB HAL
PRODUCT_PACKAGES += \
    android.hardware.usb@1.0-service

# OEM Unlock reporting
PRODUCT_SYSTEM_PROPERTIES += \
    ro.oem_unlock_supported=1

# Vibrator HAL — qpnp-haptic timed_output (/sys/class/timed_output/vibrator/enable)
# HIDL 1.3 (with 1.0-1.2) is the sysfs service (hwbinder). AOSP 1.0-impl is
# passthrough and would collide with it.
PRODUCT_PACKAGES += \
    android.hardware.vibrator@1.3-service.talkman

# Wi-Fi — QCA6174 on PCIe0.
# CNSS (cnss_pci.c QCA6174_FW_3_0/3_2) request_firmware("qwlan30.bin") with
# firmware_class.path=/vendor/firmware. talkman-vendor.mk copies talkman
# native SGMT qwlan30.bin / otp30.bin and the validated board file there.
# The 1068368 B Windows qwlan30.bin is a single-binary container (not in this tree);
# the active split-file loader uses the ABI-matched payloads in vendor instead.
# See wifi/README-firmware.md for the pinned 4.4.1.309 package and validation.
# WCNSS_qcom_cfg.ini is talkman 2x2. MAC is not baked: talkman_wlan_mac
# installs /vendor/firmware/wlan/qca_cld/wlan_mac.bin -> /persist/wlan_mac.bin
# (installer provision.sh copies DPP/QCOM/WLAN.PROVISION, qcacld format).
# Missing persist -> QCA OTP (g_use_otpmac=1). Do not ship Intf* samples.
PRODUCT_PACKAGES += \
    android.hardware.wifi@1.0-service \
    libwpa_client \
    hostapd \
    wificond \
    wpa_supplicant \
    wpa_supplicant.conf \
    talkman_wlan_mac \
    talkman-wifi-country.rc \
    TalkmanWifiCountryOverlay

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf \
    $(LOCAL_PATH)/wifi/p2p_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/p2p_supplicant_overlay.conf \
    $(LOCAL_PATH)/wifi/hostapd_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/hostapd_overlay.conf \
    $(LOCAL_PATH)/wifi/hostapd.conf:$(TARGET_COPY_OUT_VENDOR)/etc/hostapd/hostapd_default.conf \
    $(LOCAL_PATH)/wifi/WCNSS_cfg.dat:$(TARGET_COPY_OUT_SYSTEM)/etc/firmware/wlan/qca_cld/WCNSS_cfg.dat \
    $(LOCAL_PATH)/wifi/WCNSS_qcom_cfg.ini:$(TARGET_COPY_OUT_SYSTEM)/etc/firmware/wlan/qca_cld/WCNSS_qcom_cfg.ini \
    $(LOCAL_PATH)/wifi/WCNSS_cfg.dat:$(TARGET_COPY_OUT_VENDOR)/firmware/wlan/qca_cld/WCNSS_cfg.dat \
    $(LOCAL_PATH)/wifi/WCNSS_qcom_cfg.ini:$(TARGET_COPY_OUT_VENDOR)/firmware/wlan/qca_cld/WCNSS_qcom_cfg.ini

# only include verity on user builds for LineageOS
# fstab-verity.talkman is copied to root/ramdisk/vendor etc above.
ifeq ($(TARGET_BUILD_VARIANT),user)
PRODUCT_SYSTEM_VERITY_PARTITION := /dev/block/platform/soc.0/f9824900.sdhci/by-name/system
#PRODUCT_VENDOR_VERITY_PARTITION := /dev/block/platform/soc.0/f9824900.sdhci/by-name/vendor
$(call inherit-product, build/target/product/verity.mk)
endif

# Fallback if talkman-camera-xml.mk is absent. Before inherit-product
# (that overwrites LOCAL_PATH).
ifeq ($(wildcard vendor/msft/talkman/talkman-camera-xml.mk),)
ifneq ($(wildcard $(LOCAL_PATH)/configs/msm8992_camera.xml),)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/msm8992_camera.xml:$(TARGET_COPY_OUT_VENDOR)/etc/camera/msm8992_camera.xml \
    $(LOCAL_PATH)/configs/msm8992_camera.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/camera/msm8992_camera.xml
endif
endif

$(call inherit-product-if-exists, hardware/qcom/msm8994/msm8992.mk)
$(call inherit-product-if-exists, vendor/qcom/gpu/msm8994/msm8994-gpu-vendor.mk)
$(call inherit-product, device/msft/talkman/talkman-vulkan.mk)
# DSP/OIS/camera XML COPY_FILES stay in the vendor fragments.
ifneq ($(wildcard vendor/msft/talkman/talkman-dsp.mk),)
$(call inherit-product, vendor/msft/talkman/talkman-dsp.mk)
endif
ifneq ($(wildcard vendor/msft/talkman/talkman-ois.mk),)
$(call inherit-product, vendor/msft/talkman/talkman-ois.mk)
endif
ifneq ($(wildcard vendor/msft/talkman/talkman-camera-xml.mk),)
$(call inherit-product, vendor/msft/talkman/talkman-camera-xml.mk)
endif
# Windows fonts/sounds/icons of the camera app (extracted from the owner's phone, see docs/EXTRACT.md).
ifneq ($(wildcard vendor/msft/talkman/talkman-lumiacamera.mk),)
$(call inherit-product, vendor/msft/talkman/talkman-lumiacamera.mk)
endif

# R05: original Windows OIS mode at camera open (see camera/actuators/talkman-ois.rc).
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/camera/actuators/talkman-ois.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/talkman-ois.rc

# microG (owner request 25.11.2026): privileged GmsCore + Companion, see microg/README in android-19-port
$(call inherit-product, $(LOCAL_PATH)/microg/microg.mk)

# Cached-apps freezer on cgroup v1 + Binder freeze (android-19-port/freezer). Android enables it
# only when the kernel reports /acct/freezer.killable=1 and BINDER_FREEZE works.
$(call inherit-product, $(LOCAL_PATH)/freezer/freezer.mk)

# LiveDisplay RGB calibration (MDSS PCC).
$(call inherit-product, $(LOCAL_PATH)/livedisplay/livedisplay.mk)

# LineageOS Charging control HAL (battery protection, see BoardConfig.mk).
PRODUCT_PACKAGES += \
    vendor.lineage.health-service.default
