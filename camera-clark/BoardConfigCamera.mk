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

# Without patches/bionic mm-qcamera-daemon faults (SIGBUS) in two ISP libraries,
# which only shows on the phone. TALKMAN_CAMERA_SKIP_LINKER_CHECK=true skips the
# check, for a bionic that reads unaligned DT_REL in another way.
ifneq ($(TALKMAN_CAMERA_SKIP_LINKER_CHECK),true)
ifneq ($(shell grep -qs unaligned_u32 bionic/linker/linker_relocate.cpp && echo yes),yes)
$(error TALKMAN_CAMERA_FAMILY=clark needs the bionic patch: run device/msft/talkman/camera-clark/apply-patches.sh <tree> (docs/port/camera.md))
endif
endif

# Without patches/packages/apps/CitymanParts the camera key starts the camera on
# release, not on press as on lineage-19.1.
ifneq ($(wildcard packages/apps/CitymanParts/keyhandler),)
ifneq ($(shell grep -rqs talkman_camera_key_windows packages/apps/CitymanParts/keyhandler && echo yes),yes)
$(error TALKMAN_CAMERA_FAMILY=clark needs the CitymanParts patch: run device/msft/talkman/camera-clark/apply-patches.sh <tree> (docs/port/camera.md))
endif
endif

# HIDL SensorService for the EIS observer and the AF posture reader.
DEVICE_FRAMEWORK_MANIFEST_FILE += $(DEVICE_PATH)/camera-clark/vintf/talkman-sensorservice.xml
