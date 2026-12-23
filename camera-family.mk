#
# SPDX-License-Identifier: Apache-2.0
#
# Camera family of the build. HAL, mm-camera interfaces, daemon, sensor modules
# and tuning must all come from one family; see docs/port/camera.md.
#   angler: camera/, camera-sensors/, pinned vendor/msft/talkman
#   clark:  camera-clark/ (the lineage-19.1 stack), vendor files from
#           camera-clark/extract/extract-all.sh
# Without TALKMAN_CAMERA_FAMILY, clark is built when the extraction has written
# its vendor tree, else angler. BoardConfig.mk prints the choice.
# Included by device.mk, BoardConfig.mk and the product makefiles.

ifeq ($(origin TALKMAN_CAMERA_FAMILY),undefined)
ifneq ($(wildcard vendor/msft/talkman-camera-clark/talkman-camera-xml.mk),)
TALKMAN_CAMERA_FAMILY := clark
TALKMAN_CAMERA_FAMILY_REASON := vendor/msft/talkman-camera-clark found, set TALKMAN_CAMERA_FAMILY=angler to change
else
TALKMAN_CAMERA_FAMILY := angler
TALKMAN_CAMERA_FAMILY_REASON := no vendor/msft/talkman-camera-clark, run camera-clark/extract/extract-all.sh for clark
endif
endif
TALKMAN_CAMERA_FAMILY_REASON ?= set by TALKMAN_CAMERA_FAMILY

ifneq ($(words $(TALKMAN_CAMERA_FAMILY)),1)
$(error TALKMAN_CAMERA_FAMILY must be "angler" or "clark", not "$(TALKMAN_CAMERA_FAMILY)")
endif
ifeq ($(filter angler clark,$(TALKMAN_CAMERA_FAMILY)),)
$(error TALKMAN_CAMERA_FAMILY must be "angler" or "clark", not "$(TALKMAN_CAMERA_FAMILY)")
endif
