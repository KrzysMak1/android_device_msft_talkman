LOCAL_PATH := $(call my-dir)

# The GPU tool is pinned to the binary the return kit (Aparat 9643, android-return-20261121/install.py) installs on the
# phone: camera-parity-20261113/full-plan/arc-service-9641-20261122/candidate,
# built by its build.py from the service and GPU harness sources.
# The fallback harness talkman-icaros-arc is the R02 binary already on the phone
# (r02-arc-20261118/awb-live/svc/candidate). See rom-current-20261124/REPORT.md.

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icarosd
LOCAL_SRC_FILES := talkman_icarosd.c
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror
LOCAL_SHARED_LIBRARIES := libdl liblog libm
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_INIT_RC := talkman-icarosd.rc
LOCAL_REQUIRED_MODULES := talkman-icaros-stock
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-temp-gpu),)
LOCAL_REQUIRED_MODULES += talkman-icaros-temp-gpu
endif
LOCAL_REQUIRED_MODULES += talkman-icaros-hdr-pair talkman-icaros-direct-analyzer talkman-hwjpeg
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-worker),)
LOCAL_REQUIRED_MODULES += talkman-icaros-worker
endif
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-llf),)
LOCAL_REQUIRED_MODULES += talkman-icaros-llf
endif
include $(BUILD_EXECUTABLE)

# E8: hardware JPEG encoder helper for the ARC render (protocol v8, opt-in
# persist.vendor.camera.talkman.re16.hwjpeg). Same mm_jpeg_interface / OMX path as the camera HAL.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-hwjpeg
LOCAL_SRC_FILES := talkman_hwjpeg.c
LOCAL_CFLAGS := -Os -Wall -Wextra -Werror -D_ANDROID_
LOCAL_C_INCLUDES := \
    frameworks/native/include/media/openmax \
    $(LOCAL_PATH)/../QCamera2/stack/common \
    $(LOCAL_PATH)/../mm-image-codec/qexif \
    $(LOCAL_PATH)/../mm-image-codec/qomx_core
LOCAL_HEADER_LIBRARIES := generated_kernel_headers
LOCAL_SHARED_LIBRARIES := libmmjpeg_interface liblog libcutils
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
include $(BUILD_EXECUTABLE)

# Keep the deployed v19 service executable on the property-off path.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-stock
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icarosd
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)

# Local ARM32 harness built from the pinned ARC source by the temperature kit.
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-temp-gpu),)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-temp-gpu
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-temp-gpu
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
LOCAL_MODULE_SYMLINKS := talkman-icaros-temp-analyzer talkman-icaros-temp-fnf talkman-icaros-temp-hdr
include $(BUILD_PREBUILT)
endif

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-gpu
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-gpu
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
LOCAL_MODULE_SYMLINKS := talkman-icaros-analyzer talkman-icaros-fnf talkman-icaros-hdr
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-dng
LOCAL_SRC_FILES := talkman_icaros_dng.c
LOCAL_CFLAGS := -Wall -Wextra -Werror
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
include $(BUILD_EXECUTABLE)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-arc
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-arc
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)

# Produced by known-fixes/tests/build-hdr-worker.sh from the pinned temp2 harness.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-hdr-pair
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-hdr-pair
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)


# Same Analyzer harness, with an inherited output memfd for the single still.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-direct-analyzer
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-direct-analyzer
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)

# N5 (pkt 24): Persistent Analyzer GPU worker keeping Icaros InitShaders=1 +
# HasPipe("Analyzer_Gpu", 1) warm across consecutive stills (re16.arcworker=1).
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-worker),)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-worker
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-worker
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)
endif

# LowLightFusion renderer (protocol v2 mode 9, talkman_icaros_llf.c). Like the worker it links
# shaders translated from your own Icaros.dll, so it is not built here and not shipped. Without
# rom/talkman-icaros-llf the service answers a night pair with an error, no fused photo.
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-llf),)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-llf
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-llf
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)
endif
