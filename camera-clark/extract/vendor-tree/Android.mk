# vendor/msft/talkman-camera-clark/, installed by camera-clark/extract/extract-all.sh. Makefiles
# only; proprietary/ is collected from the user's own sources. The build scan sees this file for
# both camera families, so it defines nothing unless clark is selected.
TALKMAN_VENDOR_PATH := $(call my-dir)
LOCAL_PATH := $(TALKMAN_VENDOR_PATH)
ifeq ($(TARGET_DEVICE),talkman)
ifeq ($(TALKMAN_CAMERA_FAMILY),clark)

# Wrap all rear (mot_imx230) and front (ov5693) ISP Chromatix 0x0304 blobs from
# untouched proprietary donors via .incbin; all new RE16 tuning props default to 0.
# Args: module suffix (after libchromatix_), is_rear (1/0), legacy_ltm_bpc (1/0), is_video (1/0).
define talkman-isp-provider
include $$(CLEAR_VARS)
LOCAL_PATH := $$(TALKMAN_VENDOR_PATH)
LOCAL_MODULE := libchromatix_$(1)
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := talkman_ltm_chromatix.c talkman_ltm_chromatix_data.S
LOCAL_CFLAGS := -fvisibility=hidden -DTALKMAN_ISP_NAME=\"$(1)\" -DTALKMAN_ISP_REAR=$(2) -DTALKMAN_ISP_LTM_LEGACY=$(3) -DTALKMAN_ISP_VIDEO=$(4)
LOCAL_ASFLAGS := -DTALKMAN_CHROMATIX_FILE=\"$$(abspath $$(LOCAL_PATH)/proprietary/vendor/lib/libchromatix_$(1).so)\"
LOCAL_ADDITIONAL_DEPENDENCIES := $$(LOCAL_PATH)/proprietary/vendor/lib/libchromatix_$(1).so
LOCAL_SHARED_LIBRARIES := liblog
include $$(BUILD_SHARED_LIBRARY)
endef

$(eval $(call talkman-isp-provider,mot_imx230_snapshot,1,1,0))
$(eval $(call talkman-isp-provider,mot_imx230_default_video,1,1,1))
$(eval $(call talkman-isp-provider,mot_imx230_video_4k,1,0,1))
$(eval $(call talkman-isp-provider,mot_imx230_hfr_120,1,0,1))
$(eval $(call talkman-isp-provider,mot_imx230_snapshot_night,1,0,0))
$(eval $(call talkman-isp-provider,mot_imx230_video_ihdr,1,0,1))
$(eval $(call talkman-isp-provider,mot_imx230_video_ihdr_4k,1,0,1))
$(eval $(call talkman-isp-provider,ov5693_video,0,0,1))
$(eval $(call talkman-isp-provider,ov5693_snapshot,0,0,0))

# Reuse each donor block and let CPP interpolate from its native AEC event.
# Args: module suffix, donor suffix, Video/VF tuning (0 or 1), optional front sensor prefix.
define talkman-cpp-provider
include $$(CLEAR_VARS)
LOCAL_PATH := $$(TALKMAN_VENDOR_PATH)
LOCAL_MODULE := libchromatix_$(if $(4),$(4),mot_imx230)_cpp_$(1)
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := talkman_cpp_chromatix.c talkman_cpp_chromatix_data.S
LOCAL_CFLAGS := -fvisibility=hidden -DTALKMAN_CPP_VIDEO=$(3) -DTALKMAN_CPP_FRONT=$(if $(4),1,0) -DTALKMAN_CPP_NAME=\"$(1)\"
LOCAL_ASFLAGS := -DTALKMAN_CPP_FILE=\"$$(abspath $$(LOCAL_PATH)/proprietary/vendor/lib/libchromatix_$(if $(4),$(4),mot_imx230)_cpp_$(2).so)\"
LOCAL_ADDITIONAL_DEPENDENCIES := $$(LOCAL_PATH)/proprietary/vendor/lib/libchromatix_$(if $(4),$(4),mot_imx230)_cpp_$(2).so
LOCAL_SHARED_LIBRARIES := liblog
include $$(BUILD_SHARED_LIBRARY)
endef

TALKMAN_CPP_VIDEO_PROFILES := video video_4k video_ihdr video_ihdr_4k hfr_120
TALKMAN_CPP_STILL_PROFILES := snapshot snapshot_night liveshot liveshot_video_4k \
    liveshot_video_ihdr liveshot_video_ihdr_4k
$(foreach profile,$(TALKMAN_CPP_VIDEO_PROFILES),$(eval $(call talkman-cpp-provider,$(profile),$(profile),1)))
$(foreach profile,$(TALKMAN_CPP_STILL_PROFILES),$(eval $(call talkman-cpp-provider,$(profile),$(profile),0)))
$(eval $(call talkman-cpp-provider,fullres_vf,snapshot,1))
$(eval $(call talkman-cpp-provider,preview,preview,1,ov5693))
$(eval $(call talkman-cpp-provider,video,video,1,ov5693))
$(eval $(call talkman-cpp-provider,snapshot,snapshot,0,ov5693))
$(eval $(call talkman-cpp-provider,liveshot,liveshot,0,ov5693))

endif
endif
