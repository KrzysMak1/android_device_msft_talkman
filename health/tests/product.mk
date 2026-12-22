# Check this device's own selections, not a full Kati/Soong build.
# Usage: make -f health/tests/product.mk
LOCAL_PATH := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
TARGET_DEVICE := talkman
include $(LOCAL_PATH)/device.mk

impl := android.hardware.health@2.1-impl-talkman
service := android.hardware.health@2.1-service
packages := $(filter android.hardware.health@% android.hardware.health-service%,$(PRODUCT_PACKAGES))

.PHONY: check
check:
	@test "$(sort $(packages))" = "$(sort $(impl) $(impl).recovery $(service))" && \
	    test "$(words $(packages))" = 3 || { \
	    echo "Expected vendor and recovery Talkman implementations and one vendor service; got $(packages)" >&2; exit 1; }
