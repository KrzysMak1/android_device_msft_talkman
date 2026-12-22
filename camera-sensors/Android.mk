# Angler-family sensor modules (libflash_hill exists in both families).
ifeq ($(TALKMAN_CAMERA_FAMILY),angler)
LOCAL_PATH := $(call my-dir)
include $(call all-subdir-makefiles)
endif
