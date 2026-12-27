LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := sensors.talkman
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := sensors_hal.c talkman_steps.c talkman_mag_cal.c talkman_motion.c
LOCAL_SHARED_LIBRARIES := liblog libm
LOCAL_HEADER_LIBRARIES := libhardware_headers
# The calibration must round like the original: no fused multiply-add.
LOCAL_CFLAGS := -Wall -Wextra -Wno-unused-parameter -ffp-contract=off
# The Windows step and gesture algorithms are not in this repository. Without
# them the stubs are built: no Windows steps and no Windows gestures.
ifneq ($(wildcard $(LOCAL_PATH)/talkman_winsteps_algo.c),)
LOCAL_SRC_FILES += talkman_winsteps.c talkman_winsteps_algo.c
else
LOCAL_SRC_FILES += talkman_winsteps_stub.c
LOCAL_CFLAGS += -DTALKMAN_WINSTEPS_STUB=1
endif
ifneq ($(wildcard $(LOCAL_PATH)/talkman_wingest.c),)
LOCAL_SRC_FILES += talkman_wingest.c
else
LOCAL_SRC_FILES += talkman_wingest_stub.c
endif
include $(BUILD_SHARED_LIBRARY)

# Manual bring-up tool for the step counter. Not in PRODUCT_PACKAGES.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-steps-probe
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := talkman_steps_probe.c talkman_steps.c
LOCAL_CFLAGS := -Wall -Wextra -Wno-unused-parameter
include $(BUILD_EXECUTABLE)
