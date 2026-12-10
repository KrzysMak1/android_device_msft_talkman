LOCAL_PATH := $(call my-dir)

# Off-mode charging screen with the original Windows (Lumia UEFI) battery bitmaps,
# replacing lineage_charger_animation (WITH_LINEAGE_CHARGER := false in lineage_talkman.mk).
# healthd reads /product/etc/res first (system/core/healthd/healthd_mode_charger.cpp).

include $(CLEAR_VARS)
LOCAL_MODULE := talkman_charger_battery_scale
LOCAL_MODULE_STEM := battery_scale.png
LOCAL_SRC_FILES := battery_scale.png
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT_PRODUCT_ETC)/res/images/charger
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman_charger_battery_fail
LOCAL_MODULE_STEM := battery_fail.png
LOCAL_SRC_FILES := battery_fail.png
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT_PRODUCT_ETC)/res/images/charger
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := talkman_charger_animation
LOCAL_MODULE_STEM := animation.txt
LOCAL_SRC_FILES := animation.txt
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT_PRODUCT_ETC)/res/values/charger
LOCAL_REQUIRED_MODULES := talkman_charger_battery_scale talkman_charger_battery_fail
include $(BUILD_PREBUILT)
