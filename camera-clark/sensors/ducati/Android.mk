LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libmmcamera_ducati
LOCAL_SRC_FILES := ducati_lib.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -std=c11 -Wall -Wextra -Werror -fvisibility=hidden -DLOG_TAG=\"ducati_sensor\"
LOCAL_SHARED_LIBRARIES := libc libcutils liblog
LOCAL_MODULE_TAGS := optional
include $(BUILD_SHARED_LIBRARY)
