LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_sensor_ack
LOCAL_SRC_FILES := sensor_ack.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
# The optional stream worker has process lifetime.
LOCAL_LDFLAGS := -Wl,-z,nodelete
LOCAL_SHARED_LIBRARIES := liblog
include $(BUILD_SHARED_LIBRARY)
