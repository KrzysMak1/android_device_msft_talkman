LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_windows_lsc
LOCAL_SRC_FILES := lsc_client.c lsc_isp_bridge.c linear_isp_bridge.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libdl
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-stock-lscd
LOCAL_SRC_FILES := full_wb_worker.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_INIT_RC := talkman-stock-lsc.rc
include $(BUILD_EXECUTABLE)
