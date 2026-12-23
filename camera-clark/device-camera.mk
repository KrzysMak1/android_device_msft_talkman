#
# SPDX-License-Identifier: Apache-2.0
#
# Product packages of TALKMAN_CAMERA_FAMILY=clark (included by device.mk). The
# vendor blobs are added by clark-vendor.mk.

ifneq ($(filter true,$(CITYMAN_CAMERA_SMIA_EXPERIMENTAL) $(CITYMAN_CAMERA_FRONT_VS6955) $(CITYMAN_CAMERA_IRIS)),)
$(error TALKMAN_CAMERA_FAMILY=clark: the CITYMAN_CAMERA_* options belong to the angler family)
endif

# HAL, mm-camera interfaces and JPEG. Binderized provider, one legacy/0
# instance, as for the angler family (lineage-19.1 ran it passthrough).
PRODUCT_PACKAGES += \
    camera.msm8992 \
    libmmcamera_interface \
    libmmjpeg_interface \
    libqomx_core \
    android.hardware.camera.provider@2.4-impl \
    android.hardware.camera.provider@2.4-service \
    camera.device@1.0-impl \
    camera.device@3.2-impl \
    vendor.qti.hardware.camera.device@1.0 \
    init.talkman.camera.rc \
    init.talkman.camera.services.rc \
    libtalkman_camera_compat

# Sensors, lens actuator and camera XML. libflash_hill and talkman-hill-setup
# come with TALKMAN_HILL_FLASH=true only.
PRODUCT_PACKAGES += \
    libmmcamera_ducati \
    libmmcamera_mot_imx230_longexp \
    libactuator_talkman_bu24210 \
    libactuator_talkman_bu24210_camera \
    libactuator_talkman_bu24210_camcorder \
    msm8992_camera.xml \
    mot_imx230_chromatix.xml

# Windows stages (AF, AE/AWB, LSC, gamma, colour, ARC/Icaros, EIS).
PRODUCT_PACKAGES += \
    libtalkman_sensor_ack \
    libtalkman_windows_af \
    talkman-stock-afd \
    libtalkman_windows_awb \
    talkman-stock-awbd \
    libtalkman_windows_lsc \
    talkman-stock-lscd \
    libtalkman_windows_gamma \
    libtalkman_windows_color \
    windows-rear-color.lcm \
    windows-front-color.lcm \
    talkman-icarosd \
    talkman-icaros-gpu \
    talkman-icaros-dng \
    talkman-icaros-arc \
    libtalkman_wineis_observer \
    libtalkman_wineis_warp

# The camera app of lineage-19.1, and the only one of a clark build (its module
# overrides the others). The Microsoft fonts, sounds and icons it can use come
# from the owner's phone and are optional.
PRODUCT_PACKAGES += AparatLumia
ifneq ($(wildcard vendor/msft/talkman-camera-clark/talkman-lumiacamera.mk),)
$(call inherit-product, vendor/msft/talkman-camera-clark/talkman-lumiacamera.mk)
endif

# Camcorder profiles of lineage-19.1 (rear IMX230 up to 4K30, front Ducati).
# Android reads the _V1_0 file in /vendor/etc. The codec list is
# ../configs/media_codecs.xml with the 11 encoder input buffers of lineage-19.1.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/camera-clark/configs/media_codecs.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_codecs.xml \
    $(LOCAL_PATH)/camera-clark/configs/media_profiles.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/media_profiles.xml \
    $(LOCAL_PATH)/camera-clark/configs/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/camera-clark/actuators/talkman-ois.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/talkman-ois.rc

include $(LOCAL_PATH)/camera-clark/properties.mk

# Camera key as on lineage-19.1 (patches/packages/apps/CitymanParts).
PRODUCT_SYSTEM_PROPERTIES += ro.config.talkman_camera_key_windows=true
