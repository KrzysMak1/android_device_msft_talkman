# Module definitions follow the public community vendor repo Android4Lumia950/android_vendor_msft_talkman.
# Published copy: extract/vendor-tree/ of the talkman device tree. extract-all.sh installs it as
# vendor/msft/talkman/. It holds makefiles only; the proprietary files are collected by
# extract-all.sh into proprietary/ (see docs/EXTRACT.md).
TALKMAN_VENDOR_PATH := $(call my-dir)
LOCAL_PATH := $(TALKMAN_VENDOR_PATH)
ifeq ($(TARGET_DEVICE),talkman)

include $(CLEAR_VARS)
LOCAL_MODULE := CNEService
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/priv-app/CNEService/CNEService.apk
LOCAL_CERTIFICATE := platform
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := APPS
LOCAL_DEX_PREOPT := false
LOCAL_MODULE_SUFFIX := .apk
LOCAL_PRIVILEGED_MODULE := true
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := atfwd
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/priv-app/atfwd/atfwd.apk
LOCAL_CERTIFICATE := platform
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := APPS
LOCAL_DEX_PREOPT := false
LOCAL_MODULE_SUFFIX := .apk
LOCAL_PRIVILEGED_MODULE := true
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := qcrilmsgtunnel
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/priv-app/qcrilmsgtunnel/qcrilmsgtunnel.apk
LOCAL_CERTIFICATE := platform
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := APPS
LOCAL_DEX_PREOPT := false
LOCAL_MODULE_SUFFIX := .apk
LOCAL_PRIVILEGED_MODULE := true
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := cneapiclient
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/framework/cneapiclient.jar
LOCAL_CERTIFICATE := PRESIGNED
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := JAVA_LIBRARIES
LOCAL_MODULE_SUFFIX := .jar
LOCAL_ENFORCE_USES_LIBRARIES := false
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := qcrilhook
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/framework/qcrilhook.jar
LOCAL_CERTIFICATE := PRESIGNED
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := JAVA_LIBRARIES
LOCAL_MODULE_SUFFIX := .jar
LOCAL_ENFORCE_USES_LIBRARIES := false
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := rcsimssettings
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/framework/rcsimssettings.jar
LOCAL_CERTIFICATE := PRESIGNED
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := JAVA_LIBRARIES
LOCAL_MODULE_SUFFIX := .jar
LOCAL_ENFORCE_USES_LIBRARIES := false
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := rcsservice
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/framework/rcsservice.jar
LOCAL_CERTIFICATE := PRESIGNED
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := JAVA_LIBRARIES
LOCAL_MODULE_SUFFIX := .jar
LOCAL_ENFORCE_USES_LIBRARIES := false
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := libtime_genoff
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES_64 := proprietary/vendor/lib64/libtime_genoff.so
LOCAL_SRC_FILES_32 := proprietary/vendor/lib/libtime_genoff.so
LOCAL_MULTILIB := both
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_SUFFIX := .so
LOCAL_VENDOR_MODULE := true
LOCAL_SHARED_LIBRARIES := libc++ libc libcutils libdl liblog libm
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := datastatusnotification
LOCAL_MODULE_OWNER := lge
LOCAL_SRC_FILES := proprietary/vendor/app/datastatusnotification/datastatusnotification.apk
LOCAL_CERTIFICATE := platform
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := APPS
LOCAL_DEX_PREOPT := false
# The manifest's com.qualcomm.qcrilhook is registered by etc/permissions/qcrilhook.xml.
LOCAL_ENFORCE_USES_LIBRARIES := false
LOCAL_MODULE_SUFFIX := .apk
LOCAL_VENDOR_MODULE := true
include $(BUILD_PREBUILT)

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

# Payload storage is system; the kernel keeps the same vendor firmware names.
# Keep the path saved above: BUILD_PREBUILT includes may change LOCAL_PATH.
TALKMAN_MODEM_FIRMWARE_FILES := $(strip $(shell cat $(TALKMAN_VENDOR_PATH)/modem-firmware-files.txt))
$(foreach talkman_modem_name,$(TALKMAN_MODEM_FIRMWARE_FILES),\
    $(call symlink-file,$(TARGET_OUT)/etc/firmware/talkman/$(talkman_modem_name),/system/etc/firmware/talkman/$(talkman_modem_name),$(TARGET_OUT_VENDOR)/firmware/$(talkman_modem_name)))
ALL_DEFAULT_INSTALLED_MODULES += $(addprefix $(TARGET_OUT_VENDOR)/firmware/,$(TALKMAN_MODEM_FIRMWARE_FILES))

endif
