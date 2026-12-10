# cgroups.json is already installed by device.mk. CachedAppOptimizer defaults
# to enabled after the Binder and kernel freezer capability checks succeed.
PRODUCT_COPY_FILES += \
    device/msft/talkman/configs/task_profiles.json:$(TARGET_COPY_OUT_VENDOR)/etc/task_profiles.json
