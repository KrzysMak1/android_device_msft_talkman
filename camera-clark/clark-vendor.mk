#
# SPDX-License-Identifier: Apache-2.0
#
# Vendor files of a clark build (inherited instead of talkman-vendor.mk): the
# pinned vendor/msft/talkman without its Angler camera files, plus the camera
# files from your own sources.

TALKMAN_CLARK_VENDOR := vendor/msft/talkman-camera-clark

# Everything extract-all.sh must have written before a build makes sense.
talkman_clark_need := \
    $(TALKMAN_CLARK_VENDOR)/talkman-camera-xml.mk \
    $(TALKMAN_CLARK_VENDOR)/Android.mk \
    $(TALKMAN_CLARK_VENDOR)/BoardConfigVendor.mk \
    $(TALKMAN_CLARK_VENDOR)/talkman_cpp_re16_data.h \
    $(TALKMAN_CLARK_VENDOR)/talkman_cpp_n1_data.h \
    $(TALKMAN_CLARK_VENDOR)/talkman_cpp_n1_knots_data.h \
    $(TALKMAN_CLARK_VENDOR)/talkman_isp_demosaic_data.h \
    $(TALKMAN_CLARK_VENDOR)/proprietary/vendor/bin/mm-qcamera-daemon \
    $(TALKMAN_CLARK_VENDOR)/proprietary/vendor/lib/libmmcamera2_sensor_modules.so \
    $(TALKMAN_CLARK_VENDOR)/proprietary/vendor/lib/liboemcamera.so \
    $(addprefix device/msft/talkman/camera-clark/, \
        actuators/talkman_bu24210/libactuator_talkman_bu24210_camcorder.c \
        actuators/talkman_bu24210/rom/libactuator_talkman_bu24210_camera.so \
        windows_arc/rom/talkman-icarosd \
        windows_arc/rom/talkman-icaros-gpu \
        windows_arc/rom/talkman-icaros-hdr-pair \
        windows_arc/rom/talkman-icaros-direct-analyzer \
        windows_arc/rom/talkman-icaros-arc \
        windows_color/windows-rear-color.lcm \
        windows_color/windows-front-color.lcm \
        sensors/ducati/ducati_dcc_tables.h \
        sensors/imx230_long_exposure/pdaf_dcc_regs.h \
        windows_gamma/windows_base_gamma_data.h \
        windows_gamma/windows_ltm_luts.h \
        windows_aec/tone_axis.h \
        QCamera2/HAL3/talkman_yboost_curve.h)
talkman_clark_missing := $(filter-out $(wildcard $(talkman_clark_need)),$(talkman_clark_need))
ifneq ($(strip $(talkman_clark_missing)),)
$(error TALKMAN_CAMERA_FAMILY=clark: missing $(talkman_clark_missing) - run device/msft/talkman/camera-clark/extract/extract-all.sh, see docs/port/camera.md)
endif

# The pinned makefile uses $(LOCAL_PATH), which product config sets to the
# directory of the inherited makefile: give it its own.
talkman_clark_local_path := $(LOCAL_PATH)
LOCAL_PATH := vendor/msft/talkman
include vendor/msft/talkman/talkman-vendor.mk

# Angler camera files of the pinned vendor project, by destination. The other
# files (radio, audio, sensors, thermal, ...) stay.
talkman_angler_camera := $(addprefix $(TARGET_COPY_OUT_VENDOR)/, \
    bin/mm-qcamera-daemon \
    lib/libmmcamera% lib64/libmmcamera% lib/libchromatix% lib/libactuator% lib/libflash_% \
    lib/liboemcamera.so lib/libmmjpeg.so lib/libmmqjpeg% \
    lib/libjpegdhw.so lib/libjpegehw.so lib/libjpegdmahw.so lib/libqomx_jpeg%)
PRODUCT_COPY_FILES := $(filter-out \
    $(foreach f,$(PRODUCT_COPY_FILES),\
        $(if $(filter $(talkman_angler_camera),$(word 2,$(subst :, ,$(f)))),$(f))), \
    $(PRODUCT_COPY_FILES))
# The := above expanded every entry, so the path can be restored now.
LOCAL_PATH := $(talkman_clark_local_path)

include $(TALKMAN_CLARK_VENDOR)/talkman-camera-xml.mk
