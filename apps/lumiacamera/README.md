Aparat Lumia 9678, Open Camera 1.56.2 fork, GPLv3+.
Version 1.56.2-lumia.58-re16-x11, package org.lineageos.lumiacamera, signed with
the maintainer's own certificate. No signing secrets are included in this device
tree.

AparatLumia.apk SHA-256:
0a19b7a43c81e84ca65f081280caf0ffd5b85bc922d8866d1d6f520e9becbf30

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
