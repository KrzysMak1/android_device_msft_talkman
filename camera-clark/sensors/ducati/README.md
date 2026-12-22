Ducati 0x2140 / die0x03BB is the original Lumia950 front sensor. Register
tables come from Windows0A214000/1.dcc (805init, eight49-register modes),
with measured9.6MHz MCLK and SMIA gain limits. All eight original modes are
enabled, including DPCM10-to8 with actual CSI decoding. Real CSI2 preview,
2592x1944 JPEG and1920x1080/1280x720 films were tested; full FFmpeg decoding
passed. The short fixed-rate films averaged29.37fps. This is a nominal30fps
mode, not a claim of zero dropped frames.

Integer FLL gives29.98..29.99fps for the original30fps modes. Clark compares
requested30 literally, so max_fps uses nominal30 only within0.1%; no PLL,
frame-length or pixel data is changed by that normalization. Otherwise the
picker falls back to fullRAW10 mode0 at17.42fps. Set
persist.camera.ducati.dpcm=0 before camera enumeration for the old four-mode
RAW10 fallback. It cannot provide full-resolution1080p at30fps.

Eight explicitly named OV5693 chromatix dependencies remain provisional.
Original0A214000/1 Windows base CCM is now applied globally by windows_color
for preview/stills/video when native flash is OFF and no explicit transform
is requested. The two stock revisions have identical base-color results.
This does not port complete stock AWB/AEC/LSC/NR or establish optical parity.
Native Camera2 manual sensor control, RAW16 and in-memory DNG encoding passed.
The stock17.42fps fullRAW10 mode is a Camera2 high-resolution output; apps
must include getHighResolutionOutputSizes(RAW_SENSOR), not only normal sizes.
DCC extraction, exact hashes, ABI assertions and live tests are preserved in
work/camera-feature-restore and work/camera-resume-20261104.
