LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_windows_af
LOCAL_SRC_FILES := af_live_bridge.c ../windows_aec/ais_probe.c ../windows_aec/ais_adapter_hook.S ../windows_aec/native_controls.c ../windows_aec/aec_live.c
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := liblog libdl
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-stock-afd
LOCAL_SRC_FILES := original_af_worker.c af_posture_sensor.cpp
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror
LOCAL_INIT_RC := talkman-stock-af.rc
LOCAL_SHARED_LIBRARIES := liblog libhidlbase libutils android.frameworks.sensorservice@1.0 android.hardware.sensors@1.0
include $(BUILD_EXECUTABLE)
