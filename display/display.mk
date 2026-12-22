# Lumia 950 display colour options. See docs/port/display.md.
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
