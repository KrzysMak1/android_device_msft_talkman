# microG (Services + Companion) as privileged system apps. Signature spoofing is LineageOS 19.1's
# built-in restricted variant (PackageManagerService.isMicrogSigned).
PRODUCT_PACKAGES += \
    GmsCore \
    FakeStore
