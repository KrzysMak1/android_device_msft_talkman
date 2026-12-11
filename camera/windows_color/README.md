System-wide Windows base color transfer for Lumia950 RM1104

The two tables `windows-rear-color.lcm` / `windows-front-color.lcm` are NOT stored in this
repository. `extract/extract-all.sh` computes them on your PC from your own phone's
`qccamcore8992.sys` and camera tuning files (`extract/lcmgen.py`, needs the Python package
`unicorn`, see `docs/EXTRACT.md`) and writes them into this directory before the build.

This is base CCM, not full Windows calibration or optical1:1 parity. The
source is the owner's stock qccamcore8992.sys plus0AEACA05.dcc(rear) and
0A214000/1.dcc(front). Original full parsers, converter, response projection,
CCT and CCM math produced the Q14 pre-WB generic tables using default NVM/AEC
inputs. A separately installed rear profile also uses this phone's parsed
original NVM, as described below. Original AWB statistics, tone, NR, LSC and
flash color are not replaced by this component. Explicit transforms/flash retain native
behavior. Invalid/missing tables fall back to the original ISP consumer.

Each file is a lossless row RLE of231361 Q8-response table points. All
462722 cells were reconstructed and compared exactly before installation.
The source profiles/revision results, hashes and ELF trampoline contracts
are recorded in packed-tables.json and bridge-build.json. The patched vendor
libmmcamera_isp_color_correct40.so requires libtalkman_windows_color.so.
Its hook is installed AFTER final ELF layout: actual entry0x3600, stub0xb000,
GLOB_DAT0xa000; the original six-byte prologue returns to0x3606. The earlier
October experiment patched the wrong relocated address and lacked the new
relocation. Do not restore that defective binary.

The installed helper is built by AOSP. Both real cameras passed independent
public Camera1/Camera2 frames, native HAL3 manual ISO/exposure and RAW16,
plus original-consumer register/cache comparisons. Default property
persist.camera.talkman.wincolor=1; set0 to retain donor CCM. Diagnostics
persist.camera.talkman.windiag=1 are temporary only(default0).

Reproduction and exact test evidence: work/camera-resume-20261104/color,
front-color, enumeration, hal3 and source-integration.json. The proprietary
original Windows files are retained privately; no public upload was made.

The separately installed owner rear profile uses the real checksum-valid768B
OTP parsed by the unmodified Windows primary driver into1932B. The stock
CTuning converter consumes that structure; native ARM and Unicorn agree.
Two opaque sensor-version output fields(+8/+a) are unknown outside the
original driver setup. They are excluded; perturbing them to0,ffffffff and
00020002 leaves all tested response/CCT/gains/CCM results identical.
This validates the color path only, not the unknown fields for other uses.
The owner profile is NOT embedded into the generic ROM table. It is stored
at/data/vendor/camera/windows-owner-rear-color.lcm and preferred when
persist.camera.talkman.ownercolor=1. Exact identities are generated in
color_table_identity.h; missing/invalid owner data falls back to generic
stock rear color. Restore the owner file from the private checkpoint when
restoring this phone. Do not substitute one phone's factory calibration for
another phone's. Opaque header metadata is not advertised as calibrated.

Current original-WB integration: see ../windows_lsc/README.md. The preferred owner path now passes the full original AWB result and reconstructed original CResults WB block, rather than rebuilding it from inverse final gains. Legacy tables and response queries remain fallbacks.
