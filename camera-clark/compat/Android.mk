LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libtalkman_camera_compat
LOCAL_SRC_FILES := camera_legacy_runtime.c
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -fvisibility=hidden
LOCAL_SHARED_LIBRARIES := libdl liblog
include $(BUILD_SHARED_LIBRARY)

# Explicitly built diagnostic, not a product package; no device-node access.
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-camera-coordinate-test
LOCAL_UNINSTALLABLE_MODULE := true
LOCAL_SRC_FILES := mapper_coordinates_test.cpp ../QCamera2/HAL3/QCamera3CropRegionMapper.cpp
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Werror -Wno-unused-parameter -DHAL3 -DVANILLA_HAL
LOCAL_C_INCLUDES := $(LOCAL_PATH)/../QCamera2 $(LOCAL_PATH)/../QCamera2/HAL3 \
    $(LOCAL_PATH)/../QCamera2/HAL $(LOCAL_PATH)/../QCamera2/stack/common \
    $(LOCAL_PATH)/../QCamera2/util frameworks/native/include/media/hardware \
    $(LOCAL_PATH)/../mm-image-codec/qomx_core $(LOCAL_PATH)/../mm-image-codec/qexif \
    frameworks/native/include/media/openmax system/media/camera/include \
    hardware/qcom-caf/msm8994/media/libstagefrighthw frameworks/av/camera/include \
    system/media/private/camera/include
LOCAL_HEADER_LIBRARIES := display_headers generated_kernel_headers media_plugin_headers
# libcamera_client is a system library; same handling as the HAL.
LOCAL_SRC_FILES += ../../../../../frameworks/av/camera/CameraMetadata.cpp
LOCAL_SHARED_LIBRARIES := liblog libutils libcutils libbinder libhardware \
    libui libcamera_metadata libmmcamera_interface
include $(BUILD_EXECUTABLE)
