LOCAL_PATH := $(call my-dir)
# ROM 24.11.2026: pinned to the bytes on the phone (17f2da8e, full-plan/rear-video-iommu-20261118/
# geometry/candidate, built from imx230_longexp_wrapper.c + windows_geometry.c in this directory).
ifneq ($(filter true,$(TALKMAN_PDAF_SENSOR_LAB) $(TALKMAN_WINGAINSPLIT_LAB) $(TALKMAN_HILL_FLASH)),)
include $(CLEAR_VARS)
LOCAL_MODULE := libmmcamera_mot_imx230_longexp
LOCAL_SRC_FILES := imx230_longexp_wrapper.c windows_geometry.c winmodes.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libcutils libdl
LOCAL_MODULE_SYMLINKS := libmmcamera_mot_imx230.so
# E6 (LUKA 29): the Hill flash library is installed only with the variant.
ifeq ($(TALKMAN_HILL_FLASH),true)
LOCAL_REQUIRED_MODULES := libflash_hill talkman-hill-setup
endif
include $(BUILD_SHARED_LIBRARY)
else
include $(CLEAR_VARS)
LOCAL_MODULE := libmmcamera_mot_imx230_longexp
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_SUFFIX := .so
LOCAL_SRC_FILES := rom/libmmcamera_mot_imx230_longexp.so
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
# Keep a distinct SONAME from the original Clark library loaded by the wrapper.
LOCAL_MODULE_SYMLINKS := libmmcamera_mot_imx230.so
include $(BUILD_PREBUILT)
endif
