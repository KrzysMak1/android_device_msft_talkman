#
# SPDX-License-Identifier: Apache-2.0
#
# Camera family of the build. HAL, mm-camera interfaces, daemon, sensor modules
# and tuning must all come from one family; see docs/port/camera.md.
#   angler (default): camera/, camera-sensors/, pinned vendor/msft/talkman
#   clark:            camera-clark/ (the lineage-19.1 stack), vendor files from
#                     camera-clark/extract/extract-all.sh
# Included by device.mk, BoardConfig.mk and the product makefiles.

TALKMAN_CAMERA_FAMILY ?= angler

ifneq ($(words $(TALKMAN_CAMERA_FAMILY)),1)
$(error TALKMAN_CAMERA_FAMILY must be "angler" or "clark", not "$(TALKMAN_CAMERA_FAMILY)")
endif
ifeq ($(filter angler clark,$(TALKMAN_CAMERA_FAMILY)),)
$(error TALKMAN_CAMERA_FAMILY must be "angler" or "clark", not "$(TALKMAN_CAMERA_FAMILY)")
endif
