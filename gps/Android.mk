# Android 11 reads /etc/gps_debug.conf, rather than config_gpsParameters.
# Override the framework's empty sample without changing shared framework code.
LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman_gps_debug.conf
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_PATH := $(TARGET_OUT_ETC)
LOCAL_MODULE_STEM := gps_debug.conf
LOCAL_SRC_FILES := gps.conf
LOCAL_OVERRIDES_MODULES := gps_debug.conf
include $(BUILD_PREBUILT)
