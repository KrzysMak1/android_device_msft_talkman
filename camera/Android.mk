# The other family is camera-clark/ (camera-family.mk).
ifeq ($(TALKMAN_CAMERA_FAMILY),angler)

LOCAL_PATH := $(call my-dir)
# my-dir changes after BUILD_PREBUILT: keep this directory.
TALKMAN_ANGLER_CAMERA_PATH := $(LOCAL_PATH)
include $(CLEAR_VARS)
LOCAL_MODULE := init.talkman.camera.rc
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := init.talkman.camera.rc
LOCAL_MODULE_PATH := $(TARGET_OUT_VENDOR_ETC)/init/hw
include $(BUILD_PREBUILT)

# TODO:  Find a better way to separate build configs for ADP vs non-ADP devices
ifneq ($(TARGET_BOARD_AUTO),true)
  ifneq ($(filter msm8992 msm8994,$(TARGET_BOARD_PLATFORM)),)
    ifneq ($(strip $(USE_CAMERA_STUB)),true)
      ifneq ($(BUILD_TINY_ANDROID),true)
        include $(call all-makefiles-under,$(TALKMAN_ANGLER_CAMERA_PATH))
      endif
    endif
  endif
endif

endif
