LOCAL_PATH := $(call my-dir)
# Disabled: the OEM off-mode path reboot-loops on cable removal on this firmware.
# Preserve the prototype for offline analysis; never include it in normal ROMs.
ifeq ($(TALKMAN_ENABLE_EXPERIMENTAL_OFFMODE),true)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-offmode
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := talkman_offmode.c
LOCAL_INIT_RC := talkman-offmode.rc
LOCAL_SHARED_LIBRARIES := libc
LOCAL_MULTILIB := 64
LOCAL_CFLAGS := -Wall -Wextra -Werror
include $(BUILD_EXECUTABLE)
endif
