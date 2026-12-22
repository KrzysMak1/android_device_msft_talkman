# Lumia 950 display colour, LiveDisplay and Vulkan options. See docs/port/display.md.
# All are environment variables, off by default; BoardConfig.mk reads them too.

# Set only after display/apply-patches.sh patched frameworks/base and Settings.
# The properties have the values of lineage-19.1.
ifeq ($(TALKMAN_DISPLAY_PATCHES),true)
PRODUCT_SYSTEM_PROPERTIES += \
    ro.talkman.color_profile=true \
    persist.sys.talkman.colour_hw=1

PRODUCT_COPY_FILES += \
    device/msft/talkman/display/talkman-display-calibration.rc:$(TARGET_COPY_OUT_SYSTEM)/etc/init/talkman-display-calibration.rc
endif

# RGB calibration in LiveDisplay. Needs fb0/rgb in the kernel: without the node
# the service aborts.
ifeq ($(TALKMAN_LIVEDISPLAY),true)
$(call soong_config_set_bool,livedisplay_sysfs,enable_dcc,true)

PRODUCT_PACKAGES += \
    vendor.lineage.livedisplay-service.sysfs
endif

# Vulkan 1.0 checks in vulkan/ (on the system partition). The driver and the
# feature files are there without this.
ifeq ($(TALKMAN_VULKAN_TESTS),true)
PRODUCT_PACKAGES += \
    talkman-vk-probe \
    talkman-vk-caps \
    talkman-vk-clear \
    talkman-vk-tri
endif
