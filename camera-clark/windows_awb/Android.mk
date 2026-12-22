LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_windows_awb
LOCAL_SRC_FILES := windows_awb_bridge.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libdl
include $(BUILD_SHARED_LIBRARY)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-stock-awbd
LOCAL_SRC_FILES := original_awb_worker.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_INIT_RC := talkman-stock-awb.rc
include $(BUILD_EXECUTABLE)
