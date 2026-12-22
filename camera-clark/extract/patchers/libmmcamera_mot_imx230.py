#!/usr/bin/env python3
"""libmmcamera_mot_imx230.so (rear IMX230 sensor descriptor): 26 data bytes changed in the Clark file.

Same length, only constants of the sensor description are edited (rounds: work/camera-fix-20261027
for the address, work/camera-feature-restore 28 Oct 2026 for the rest; eaca-candidate/
build-eaca-libraries.py and rear-pdaf-fnumber/manifest.json):

1. I2C slave address 0x34 -> 0x20: the IMX230 of this phone answers at 0x20 (parity-audit.md).
2. Actuator name "mot_lc898212xd" -> "talkman_bu24210": the sensor loads our EACA/BU24210 lens
   driver libactuator_talkman_bu24210*.so instead of the Motorola LC898212 one.
3. lens.f_number 2.0f -> 1.9f (Lumia 950 rear aperture, a fixed optical value).
4. is_pdaf_supported 1 -> 0 in six sensor modes: the PDAF calibration is not available on this
   phone, phase AF is not operational, contrast AF is used and uncalibrated PDAF is not advertised.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import engine  # noqa: E402

TARGET = 'vendor/lib/libmmcamera_mot_imx230.so'
SRC_SHA256 = 'c06fed0592375fd9df50020baec7d8ebd4143d884c44369d8fc9221ce315075e'   # pristine Clark (TheMuppets/proprietary_vendor_motorola e7d7ee73)
DST_SHA256 = 'ed19614098936486bbe9320d74a12956580f0dd52614e95abf557eecd3301ca4'   # sha256-manifest.txt, group camera-modified

EDITS = [
    # (offset, old bytes, new bytes, why)
    (0x50ac, '34', '20', 'sensor I2C slave address 0x34 -> 0x20'),
    (0x5048, '6d6f745f6c63383938323132786400', '74616c6b6d616e5f62753234323130', 'actuator name mot_lc898212xd -> talkman_bu24210'),
    (0x5664, '00000040', '3333f33f', 'lens.f_number 2.0 -> 1.9'),
    (0x5ca4, '01', '00', 'mode[0].is_pdaf_supported 1 -> 0'),
    (0x5cdc, '01', '00', 'mode[1].is_pdaf_supported 1 -> 0'),
    (0x5d14, '01', '00', 'mode[2].is_pdaf_supported 1 -> 0'),
    (0x5d4c, '01', '00', 'mode[3].is_pdaf_supported 1 -> 0'),
    (0x5dbc, '01', '00', 'mode[5].is_pdaf_supported 1 -> 0'),
    (0x5df4, '01', '00', 'mode[6].is_pdaf_supported 1 -> 0'),
]


def patch(data):
    return engine.checked(data, SRC_SHA256, DST_SHA256, lambda d: engine.apply_edits(d, EDITS))


if __name__ == '__main__':
    sys.exit(engine.main(patch))
