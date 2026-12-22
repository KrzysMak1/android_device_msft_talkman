LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_windows_gamma
LOCAL_SRC_FILES := windows_gamma_bridge.c windows_ltm_hook.c windows_tone_index.c isp_program_observer.c isp_ioctl_observer.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libdl
include $(BUILD_SHARED_LIBRARY)
