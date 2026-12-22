# Published copy: extract/vendor-tree/ of the talkman device tree. extract-all.sh installs it as
# vendor/msft/talkman/. It holds makefiles only; the proprietary files are collected by
# extract-all.sh into proprietary/ (see docs/EXTRACT.md).
PRODUCT_COPY_FILES += \
    vendor/msft/talkman/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev11_Trial_Mitsumi_ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev11_Trial_Mitsumi_ST-Karma.kar \
    vendor/msft/talkman/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev17_2_Trial_Mitsumi_ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev17_2_Trial_Mitsumi_ST-Karma.kar \
    vendor/msft/talkman/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev52_ES1.0_Mitsumi_ST-Mersu.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev52_ES1.0_Mitsumi_ST-Mersu.kar \
    vendor/msft/talkman/proprietary/vendor/firmware/bu24214_Karma15_dl_ds1_8x1_rev3_Mitsumi-ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24214_Karma15_dl_ds1_8x1_rev3_Mitsumi-ST-Karma.kar
