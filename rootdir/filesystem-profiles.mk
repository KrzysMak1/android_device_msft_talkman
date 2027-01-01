# Optional filesystem selector staging; not yet included by the product.
# Runtime/recovery/producer qualification is required before connecting it.
talkman_system_fs := $(or $(strip $(TALKMAN_SYSTEM_FS)),ext4)
talkman_data_fs := $(or $(strip $(TALKMAN_DATA_FS)),ext4)
ifneq ($(words $(talkman_system_fs)),1)
$(error TALKMAN_SYSTEM_FS must be empty, ext4 or erofs)
endif
ifeq ($(filter ext4 erofs,$(talkman_system_fs)),)
$(error TALKMAN_SYSTEM_FS must be empty, ext4 or erofs)
endif
ifneq ($(words $(talkman_data_fs)),1)
$(error TALKMAN_DATA_FS must be empty, ext4 or f2fs)
endif
ifeq ($(filter ext4 f2fs,$(talkman_data_fs)),)
$(error TALKMAN_DATA_FS must be empty, ext4 or f2fs)
endif
talkman_fs_suffix := $(if $(filter erofs,$(talkman_system_fs)),-erofs)$(if $(filter f2fs,$(talkman_data_fs)),-f2fs)
ifneq ($(talkman_fs_suffix),)
ifeq ($(filter eng userdebug,$(TARGET_BUILD_VARIANT)),)
$(error Optional filesystems require an eng/userdebug build)
endif
endif
talkman_runtime_fstab := etc/fstab$(talkman_fs_suffix).talkman
talkman_recovery_fstab := etc/recovery$(talkman_fs_suffix).fstab
