# Host-only check: make -f tools/test-camera-includes.mk
# Parse the real Android.mk files, replacing only Android's module-registration
# hooks. This checks local header lookup, not compilation against Android.
ifeq ($(talkman_camera_record),yes)

# Capture immediately: LOCAL_MODULE and LOCAL_C_INCLUDES change at the next module.
camera_modules_seen := $(strip $(camera_modules_seen) $(LOCAL_MODULE))
camera_headers := $(if $(filter camera.msm8992,$(LOCAL_MODULE)),QCamera2HWI.h,qexif.h QOMX_JpegExtensions.h)
$(foreach h,$(camera_headers),$(if $(wildcard $(addsuffix /$(h),$(LOCAL_C_INCLUDES))),,$(error $(LOCAL_MODULE): cannot find $(h) in LOCAL_C_INCLUDES)))

else

test_mk := $(abspath $(lastword $(MAKEFILE_LIST)))
device_dir := $(abspath $(dir $(test_mk))/..)
my-dir = $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
CLEAR_VARS := /dev/null
BUILD_SHARED_LIBRARY := $(test_mk)
BUILD_EXECUTABLE := $(test_mk)
TARGET_ARCH := arm
TARGET_BOARD_PLATFORM := msm8992
talkman_camera_record := yes

include $(device_dir)/camera/QCamera2/Android.mk
# Same parent LOCAL_PATH as camera/QCamera2/stack/Android.mk provides.
LOCAL_PATH := $(device_dir)/camera/QCamera2/stack
include $(LOCAL_PATH)/mm-jpeg-interface/test/Android.mk

ifneq ($(sort $(camera_modules_seen)),camera.msm8992 mm-jpeg-interface-test mm-jpegdec-interface-test)
$(error Unexpected camera modules: $(camera_modules_seen))
endif

.PHONY: check
check:
	@echo "Local header paths OK: $(camera_modules_seen)"

endif
