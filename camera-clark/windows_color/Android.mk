LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_windows_color
LOCAL_SRC_FILES := windows_color_bridge.c
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_C_INCLUDES := $(LOCAL_PATH)/../windows_lsc
LOCAL_SHARED_LIBRARIES := liblog libdl libtalkman_windows_lsc
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := windows-rear-color.lcm
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := windows-rear-color.lcm
LOCAL_MODULE_RELATIVE_PATH := camera
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := windows-front-color.lcm
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := windows-front-color.lcm
LOCAL_MODULE_RELATIVE_PATH := camera
include $(BUILD_PREBUILT)
