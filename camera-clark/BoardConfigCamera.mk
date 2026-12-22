#
# SPDX-License-Identifier: Apache-2.0
#
# Board settings of TALKMAN_CAMERA_FAMILY=clark (included by BoardConfig.mk).

# As on lineage-19.1, where the daemon runs with the pre-26 pthread error
# handling (libtalkman_camera_compat asks for target SDK 25).
TARGET_PROCESS_SDK_VERSION_OVERRIDE += \
    /vendor/bin/mm-qcamera-daemon=25

# The IMX230 wrapper library is built from source (lineage-19.1 defaults).
TALKMAN_PDAF_SENSOR_LAB := true
TALKMAN_WINGAINSPLIT_LAB := true

BOARD_SEPOLICY_DIRS += $(DEVICE_PATH)/camera-clark/sepolicy

-include vendor/msft/talkman-camera-clark/BoardConfigVendor.mk
