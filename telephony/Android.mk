LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-uim-activate
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := talkman_uim_activate.c
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include
LOCAL_SHARED_LIBRARIES := libc libdl
LOCAL_MULTILIB := 64
LOCAL_CFLAGS := -Wall -Wextra -Werror
include $(BUILD_EXECUTABLE)
