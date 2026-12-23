# Microsoft fonts, sounds and two icons that the camera app (Aparat Lumia) reads at run time from
# /vendor/etc/lumiacamera/{fonts,sounds,icons}. They are not part of the app and not published:
# extract-all.sh copies them out of your own Lumia 950 files into proprietary/ (docs/port/camera.md).
# The app works without them (it falls back to system fonts and sounds), so a file that was not
# extracted is skipped here instead of stopping the build.
LUMIACAMERA_SRC := vendor/msft/talkman-camera-clark/proprietary/vendor/etc/lumiacamera
LUMIACAMERA_OUT := $(TARGET_COPY_OUT_VENDOR)/etc/lumiacamera
LUMIACAMERA_FILES := \
    fonts/segoeui.ttf \
    fonts/segoeuil.ttf \
    fonts/segoeuisl.ttf \
    fonts/seguisb.ttf \
    fonts/segoeuib.ttf \
    fonts/seguibl.ttf \
    fonts/segmdl2.ttf \
    fonts/CamMDL2.ttf \
    sounds/win_shutter.wav \
    sounds/win_shutterstart.wav \
    sounds/win_shutterstop.wav \
    sounds/win_videostart.wav \
    sounds/win_videostop.wav \
    sounds/win_aflock.wav \
    icons/win_jit_moments.png \
    icons/win_jit_rich_capture.png

PRODUCT_COPY_FILES += $(foreach f,$(LUMIACAMERA_FILES),\
    $(if $(wildcard $(LUMIACAMERA_SRC)/$(f)),$(LUMIACAMERA_SRC)/$(f):$(LUMIACAMERA_OUT)/$(f)))
