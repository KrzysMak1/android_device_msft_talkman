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

# Opt-in filesystem experiments. Unset keeps ext4 everywhere.
#   TALKMAN_SYSTEM_FS=erofs  read-only LZ4 system and vendor
#   TALKMAN_DATA_FS=f2fs     userdata (needs a formatted partition)
# The boot image must carry a kernel built with the matching filesystem.
talkman_system_fs := $(or $(strip $(TALKMAN_SYSTEM_FS)),ext4)
talkman_data_fs := $(or $(strip $(TALKMAN_DATA_FS)),ext4)
talkman_recovery_fstab := recovery.fstab
ifeq ($(filter ext4 erofs,$(talkman_system_fs)),)
$(error TALKMAN_SYSTEM_FS must be empty, ext4 or erofs)
endif
ifeq ($(filter ext4 f2fs,$(talkman_data_fs)),)
$(error TALKMAN_DATA_FS must be empty, ext4 or f2fs)
endif
talkman_fs_suffix := $(subst $(space),,$(addprefix -,$(filter-out ext4,$(talkman_system_fs) $(talkman_data_fs))))
ifneq ($(talkman_fs_suffix),)
ifneq ($(talkman_runtime_fstab),etc/fstab.talkman)
$(error TALKMAN_SYSTEM_FS/TALKMAN_DATA_FS need an eng/userdebug build with the default zram size)
endif
talkman_runtime_fstab := etc/fstab$(talkman_fs_suffix).talkman
talkman_recovery_fstab := recovery$(talkman_fs_suffix).fstab
endif
