This is an actual IMX230 exposure-register extension, not a caps-only patch.
It loads the preserved Clark library at libmmcamera_mot_imx230_clark.so and
checks its precise ARM32 layout and callback addresses before replacing fill.
The public sensor name resolves through a symlink to this distinct-SONAME
module; a self-resolution guard rejects recursive loading.

The unchanged original gain calculation and fill program the coarse exposure
and frame length. This wrapper scales both together and adds documented IMX230
register0x3028 inside group hold. Short requests always clear the shift.
The manual maximum is approximately4s in the full-resolution600MHz mode.
Requests beyond the bounded398407-line range and unvalidated long HDR are
rejected. No actuator, OIS, firmware, GPIO or power settings are changed here.

Primary manufacturer implementation: meizuosc/m685 commit
b3b275a55d62afd3006604ec05a9cb5fc674c692,
drivers/misc/mediatek/imgsensor/src/mt6797/imx230sharp_mipi_raw/imx230sharpmipiraw_Sensor.c.
This validates the sensor mechanism; the Lumia implementation was separately
tested on RM-1104 on28October2026: full5344x4008 JPEGs at10ms(pass-through),
10ms(enabled),800ms,1s,2s,4s and10ms again. All fully decode and end at EOI;
boot ID stayed unchanged. The4s callback arrived after4449ms. Quantized
exposure writes, image responses and hashes are preserved in
work/camera-feature-restore/tests/longexp-*-oct28.

Enabled by default after those tests. Set persist.camera.talkman.longexp=0
before restarting the camera services to return the original descriptor and
callbacks unchanged. This is a recovery option, not a second implementation.

Remaining limitations: EXIF time/ISO still come from the donor metadata and
must not be treated as proof of actual long exposure. HDR with long exposure,
all video modes, arbitrary concurrent app transitions and optical IQ parity
need independent checks. Original calibration and original AF library remain
in use. Never increase max_linecount without installing the real fill wrapper.
