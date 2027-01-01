Aparat Lumia 9668, Open Camera 1.56.2 fork, GPLv3+.
Version 1.56.2-lumia.52-re16-w12, package org.lineageos.lumiacamera, signed with
the maintainer's own certificate. No signing secrets are included in this device
tree.

AparatLumia.apk SHA-256:
fbf66d1338880a2298e9da1c7d0aa27e9b4fc13d9a75b62d0c3a46ff620db982

The APK is built from the public sources only and contains no Microsoft
resources. The Windows camera assets (fonts, sounds, icons) are not inside it:
the app loads them at run time from /vendor/etc/lumiacamera/, a directory that
camera-clark/extract/extract-all.sh fills from your own Lumia files
(see docs/port/camera.md).
Complete corresponding source: https://github.com/KrzysMak1/talkman_camera_app
(history of Open Camera plus our commits).
Base upstream commit 0dd4cbe78872df2c6e4eb6cee3fb0d5637b0f52e.

JPEG keeps real HAL1 controls. DNG/JPEG+DNG selects native Camera2; both
normal and high-resolution RAW outputs are considered. Format changes
restart the preview with the chosen camera preserved. Physical front focus
is fixed. All Windows catalogue options remain visible, with unported
software features explicitly inactive. This is not a claim of Windows 1:1 IQ.

## In this tree

This tree still declares the earlier 9668 APK from the LineageOS 19.1 port.
The current `lineage-19.1` README declares 9678; that later artifact is not
staged or qualified here. The existing packaging selects this declared APK
with `TALKMAN_CAMERA_FAMILY=clark` only. On LineageOS 24 it has no
native HAL1 (`Camera.openLegacy`): its Camera1 path uses `Camera.open`. It uses
Camera2 by default (ARC on), as on 19.1.
