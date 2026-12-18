Aparat Lumia 9662, Open Camera 1.56.2 fork, GPLv3+.
Version 1.56.2-lumia.46-re16-e8b, package org.lineageos.lumiacamera, signed with
the maintainer's own certificate. No signing secrets are included in this device
tree.

AparatLumia.apk SHA-256:
4d2133d8a95d805ac67934de14c79adbd18812b9641122746f5e4a6fab72b7ae

The APK is built from the public sources only and contains no Microsoft
resources. The Windows camera assets (fonts, sounds, icons) are not inside it:
the app loads them at run time from /vendor/etc/lumiacamera/, a directory that
extract/extract-all.sh fills from your own Lumia files (see docs/EXTRACT.md).
Complete corresponding source: https://github.com/KrzysMak1/talkman_camera_app
(history of Open Camera plus our commits).
Base upstream commit 0dd4cbe78872df2c6e4eb6cee3fb0d5637b0f52e.

JPEG keeps real HAL1 controls. DNG/JPEG+DNG selects native Camera2; both
normal and high-resolution RAW outputs are considered. Format changes
restart the preview with the chosen camera preserved. Physical front focus
is fixed. All Windows catalogue options remain visible, with unported
software features explicitly inactive. This is not a claim of Windows 1:1 IQ.
