# LiveDisplay colour calibration (RGB) through the MDSS DSPP PCC block.
# Kernel nodes: /sys/class/graphics/fb0/{rgb,pcc_matrix,pcc_format}
# (drivers/video/msm/mdss/mdss_mdp_overlay.c, android-19-port/livedisplay).
PRODUCT_PACKAGES += \
    vendor.lineage.livedisplay@2.0-service-sysfs
