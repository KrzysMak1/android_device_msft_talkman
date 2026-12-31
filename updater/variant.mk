# One ROM release has several packages. Each phone must only see the package of its own variant,
# so every variant has its own update list. The variant is fixed when the ROM is built.
#
#   TALKMAN_SYSTEM_FS / TALKMAN_DATA_FS   see rootdir/zram-fstab.mk (default ext4)
#   TALKMAN_SERVICES=microg|vanilla|gms   default microg; gms needs vendor/gapps
#
# Variant names: ext4-microg, ext4-vanilla, erofs-f2fs-microg, ...
include device/msft/talkman/rootdir/zram-fstab.mk

talkman_services := $(or $(strip $(TALKMAN_SERVICES)),microg)
ifeq ($(filter microg vanilla gms,$(talkman_services)),)
$(error TALKMAN_SERVICES must be empty, microg, vanilla or gms)
endif
ifeq ($(talkman_services),microg)
$(call inherit-product, device/msft/talkman/microg/microg.mk)
endif
ifeq ($(talkman_services),gms)
ifeq ($(wildcard vendor/gapps/arm64/arm64-vendor.mk),)
$(error TALKMAN_SERVICES=gms needs vendor/gapps/arm64/arm64-vendor.mk)
endif
$(call inherit-product, vendor/gapps/arm64/arm64-vendor.mk)
endif

talkman_variant := $(or $(patsubst -%,%,$(talkman_fs_suffix)),ext4)-$(talkman_services)

# The Updater asks for talkman-19.1-VARIANT.json (updater_server_url in the Updater overlay). It
# fills {device} from ro.updater.next_device, which is used for nothing else. The whole address
# does not fit into lineage.updater.uri (91 bytes); that property still overrides it for tests.
PRODUCT_SYSTEM_PROPERTIES += \
    ro.talkman.variant=$(talkman_variant) \
    ro.updater.next_device=$(talkman_variant)

# Private additions for one phone (never set for a release).
ifneq ($(TALKMAN_LOCAL_MK),)
include $(TALKMAN_LOCAL_MK)
endif
