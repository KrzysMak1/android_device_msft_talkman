LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libactuator_talkman_bu24210
LOCAL_SRC_FILES := libactuator_talkman_bu24210.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_MODULE_TAGS := optional
include $(BUILD_SHARED_LIBRARY)

# ROM 24.11.2026: pinned to the bytes on the phone (32d8b17b, windows-rear-camera-20261030/
# native-af-candidate). A source build returns the same actuator profile but different ELF bytes.
include $(CLEAR_VARS)
LOCAL_MODULE := libactuator_talkman_bu24210_camera
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_SUFFIX := .so
LOCAL_SRC_FILES := rom/libactuator_talkman_bu24210_camera.so
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
LOCAL_MODULE_TAGS := optional
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := libactuator_talkman_bu24210_camcorder
LOCAL_SRC_FILES := libactuator_talkman_bu24210_camcorder.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_MODULE_TAGS := optional
include $(BUILD_SHARED_LIBRARY)
