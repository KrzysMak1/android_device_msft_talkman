LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_wineis_observer
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := talkman_wineis.c talkman_wineis_observer.cpp
LOCAL_CFLAGS := -Wall -Wextra -Werror -ffp-contract=off -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libm libutils libhidlbase \
    android.frameworks.sensorservice@1.0 android.hardware.sensors@1.0
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_wineis_warp
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := talkman_wineis.c talkman_wineis_warp.c talkman_wineis_clark.c
LOCAL_CFLAGS := -Wall -Wextra -Werror -ffp-contract=off -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := libdl liblog libm
include $(BUILD_SHARED_LIBRARY)
