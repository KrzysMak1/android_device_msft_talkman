Aparat Lumia9607, Open Camera1.56.2 fork, GPLv3+.
Package org.lineageos.lumiacamera, signed with the maintainer's own certificate.
No signing secrets are included in this device tree. Complete corresponding
source: https://github.com/KrzysMak1/talkman_camera_app (history of Open Camera plus our commits).
Base upstream commit0dd4cbe78872df2c6e4eb6cee3fb0d5637b0f52e.

JPEG keeps real HAL1 controls. DNG/JPEG+DNG selects native Camera2; both
normal and high-resolution RAW outputs are considered. Format changes
restart the preview with the chosen camera preserved. Physical front focus
is fixed. All Windows catalogue options remain visible, with unported
software features explicitly inactive. This is not a claim of Windows1:1 IQ.
