# TALKMAN_CAMERA_FAMILY=clark only (camera-clark/device-camera.mk installs it).
ifeq ($(TALKMAN_CAMERA_FAMILY),clark)

LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := AparatLumia
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := APPS
LOCAL_MODULE_SUFFIX := $(COMMON_ANDROID_PACKAGE_SUFFIX)
LOCAL_CERTIFICATE := PRESIGNED
LOCAL_DEX_PREOPT := false
LOCAL_SRC_FILES := AparatLumia.apk
# Windows has a single camera app; the camera key and lock-screen launch must
# not stop at a chooser hidden behind the keyguard. As in lineage-19.1 (Snap,
# Camera2), plus the camera apps of the 24 products (Aperture, Arco).
LOCAL_OVERRIDES_PACKAGES := Snap Camera2 Aperture Arco
LOCAL_NOTICE_FILE := $(LOCAL_PATH)/NOTICE
include $(BUILD_PREBUILT)

endif
