LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := sensors.talkman
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := sensors_hal.c talkman_steps.c talkman_mag_cal.c
LOCAL_SHARED_LIBRARIES := liblog libm
LOCAL_HEADER_LIBRARIES := libhardware_headers
# The calibration must round like the original: no fused multiply-add.
LOCAL_CFLAGS := -Wall -Wextra -Wno-unused-parameter -ffp-contract=off
include $(BUILD_SHARED_LIBRARY)

# Manual bring-up tool for the step counter. Not in PRODUCT_PACKAGES.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-steps-probe
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := talkman_steps_probe.c talkman_steps.c
LOCAL_CFLAGS := -Wall -Wextra -Wno-unused-parameter
include $(BUILD_EXECUTABLE)
