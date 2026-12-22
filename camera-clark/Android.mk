# The lineage-19.1 Clark camera stack, built with TALKMAN_CAMERA_FAMILY=clark
# (camera-family.mk, docs/port/camera.md).
ifeq ($(TALKMAN_CAMERA_FAMILY),clark)

LOCAL_PATH := $(call my-dir)
TALKMAN_CAM_PATH := $(LOCAL_PATH)

include $(CLEAR_VARS)
LOCAL_MODULE := init.talkman.camera.rc
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := rootdir/etc/init.talkman.camera.rc
LOCAL_MODULE_PATH := $(TARGET_OUT_VENDOR_ETC)/init/hw
include $(BUILD_PREBUILT)

# init.svc.* triggers belong to system init, not to the vendor script.
include $(CLEAR_VARS)
LOCAL_MODULE := init.talkman.camera.services.rc
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := rootdir/etc/init.talkman.camera.services.rc
LOCAL_SYSTEM_EXT_MODULE := true
LOCAL_MODULE_PATH := $(TARGET_OUT_SYSTEM_EXT_ETC)/init
include $(BUILD_PREBUILT)

# mm-qcamera-daemon SensorName mot_imx230. No CameraId 1. No slave-id.
include $(CLEAR_VARS)
LOCAL_MODULE := msm8992_camera.xml
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := msm8992_camera.xml
LOCAL_MODULE_PATH := $(TARGET_OUT_VENDOR_ETC)/camera
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := mot_imx230_chromatix.xml
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := mot_imx230_chromatix.xml
LOCAL_MODULE_PATH := $(TARGET_OUT_VENDOR_ETC)/camera
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := msm8992_camera.xml.system
LOCAL_MODULE_STEM := msm8992_camera.xml
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := msm8992_camera.xml
LOCAL_MODULE_PATH := $(TARGET_OUT_ETC)/camera
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := mot_imx230_chromatix.xml.system
LOCAL_MODULE_STEM := mot_imx230_chromatix.xml
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := mot_imx230_chromatix.xml
LOCAL_MODULE_PATH := $(TARGET_OUT_ETC)/camera
include $(BUILD_PREBUILT)

# all-subdir-makefiles calls my-dir after BUILD_PREBUILT and fails kati.
# Pass this file's path explicitly.
ifneq ($(TARGET_BOARD_AUTO),true)
  ifneq ($(filter msm8992 msm8994,$(TARGET_BOARD_PLATFORM)),)
    ifneq ($(strip $(USE_CAMERA_STUB)),true)
      ifneq ($(BUILD_TINY_ANDROID),true)
        include $(call all-makefiles-under,$(TALKMAN_CAM_PATH))
      endif
    endif
  endif
endif

endif
