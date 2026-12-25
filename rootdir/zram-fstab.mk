# Single runtime fstab selection used by product root/ramdisk copies and
# the vendor ETC prebuilt. Unset is the original variant-specific fstab.
# Only owner-built debug experiments can choose another zram disk size.
talkman_runtime_fstab := etc/fstab.talkman
talkman_zram_size_mib := $(strip $(TALKMAN_ZRAM_SIZE_MIB))

ifeq ($(TARGET_BUILD_VARIANT),user)
talkman_runtime_fstab := etc/fstab-verity.talkman
endif

ifneq ($(talkman_zram_size_mib),)
ifneq ($(TARGET_BUILD_VARIANT),eng)
ifneq ($(TARGET_BUILD_VARIANT),userdebug)
$(error TALKMAN_ZRAM_SIZE_MIB is only supported for eng/userdebug experiments)
endif
endif
ifeq ($(talkman_zram_size_mib),896)
talkman_runtime_fstab := etc/fstab-zram896.talkman
else ifeq ($(talkman_zram_size_mib),1152)
# Existing debug fstab, no content change.
else ifeq ($(talkman_zram_size_mib),1536)
talkman_runtime_fstab := etc/fstab-zram1536.talkman
else
$(error TALKMAN_ZRAM_SIZE_MIB must be empty, 896, 1152, or 1536)
endif
endif
