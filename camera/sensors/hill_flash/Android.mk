# SPDX-License-Identifier: Apache-2.0
# Talkman E6 (LUKA 29): userspace flash library "hill" for Clark's sensor library.
# Built/installed only through libmmcamera_mot_imx230_longexp when the ROM is
# built with TALKMAN_HILL_FLASH=true; no product package lists it.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libflash_hill
LOCAL_SRC_FILES := hill_flash.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -fvisibility=hidden
include $(BUILD_SHARED_LIBRARY)

# Talkman E7 (LUKA 29): applies the re16.* props to the Hill kernel parameters (init rc + script).
# Installed only through libmmcamera_mot_imx230_longexp when TALKMAN_HILL_FLASH=true.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-hill-setup
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_SUFFIX := .sh
LOCAL_SRC_FILES := talkman-hill-setup.sh
LOCAL_VENDOR_MODULE := true
LOCAL_INIT_RC := talkman-hill-flash.rc
include $(BUILD_PREBUILT)
