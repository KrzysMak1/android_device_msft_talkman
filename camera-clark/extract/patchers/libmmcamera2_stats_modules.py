#!/usr/bin/env python3
"""libmmcamera2_stats_modules.so (3A statistics module): manual white balance fix and the two AWB hooks.

Pristine Clark -> shipped file, three groups of edits (same length, no relayout):

1. Manual white balance (work/camera-feature-restore/manual-wb-candidate, manifest.json):
   the Clark code at 0x13d66 calls a derived-CCT callback ("ldr r0,[r4,#0x14]; blx r6") whose
   result is unavailable for manual gains; it becomes "movs r0,#0; str r0,[r7]" so manual WB
   gains are used as given. Automatic white balance is unchanged. Intermediate sha256 of the
   pristine file with only this edit: 909282cb... (the input of camera/windows_awb/patch_stats_awb.py).
2. AWB init/done hooks (camera/windows_awb/patch_stats_awb.py, round work/camera-awb-solver-20261107):
   awb_port_init (0x1524c, first 8 bytes) and awb_port_deinit (0x15218, first 4 bytes) are
   replaced by a branch to our trampolines, which load /vendor/lib/libtalkman_windows_awb.so with
   dlopen/dlsym, call talkman_awb_port_init/_done, and fall back to the displaced original
   instructions. The two trailing bytes pairs after the init branch are NOPs.
3. The trampolines live in the zero padding that follows the first (read+execute) segment, and
   that segment's file/memory size in the program header (0x84, 0x88) is extended to cover them.
   The 332 bytes below are the assembled output of the trampoline source embedded in
   patch_stats_awb.py (clang, armv7a thumb); they are our code, not Clark code.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import engine  # noqa: E402

TARGET = 'vendor/lib/libmmcamera2_stats_modules.so'
SRC_SHA256 = 'cc31eeb3a4aaec594c98eea16a1d9a610320448b90b737d48b15619b59d12d93'   # pristine Clark (TheMuppets/proprietary_vendor_motorola e7d7ee73)
DST_SHA256 = 'ae3b79054459c96c5826acd84cb122d0091c8d7dad22d46833746511efb2bdc3'   # sha256-manifest.txt, group camera-modified

TRAMPOLINES = (
    '2de9ff410ff2f00041f20201dff854307b441b689847e0b104460ff20211dff8'
    '48307b441b68984705463db1009801990ff23c020132a847064600e000262046'
    'dff828307b441b68984715b10096bde8ff81009801990ff21803013398470090'
    'bde8ff81301e0000261e0000081e0000204b2de9f04387b0daf78eb92de9ff41'
    '0ff2740041f20201dff854307b441b689847e0b104460ff29c01dff848307b44'
    '1b68984705463db1009801990ff23c020132a847064600e000262046dff82830'
    '7b441b68984715b10096bde8ff81009801990ff21803013398470090bde8ff81'
    'b41d0000aa1d00008c1d000010b50446daf736b9e07802002f76656e646f722f'
    '6c69622f6c696274616c6b6d616e5f77696e646f77735f6177622e736f007461'
    '6c6b6d616e5f6177625f706f72745f696e69740074616c6b6d616e5f6177625f'
    '706f72745f646f6e650000bf'
)

EDITS = [
    # (offset, old bytes, new bytes, why)
    (0x13d66, '6069b047', '00203860', 'manual WB: drop the derived-CCT callback (movs r0,#0; str r0,[r7])'),
    (0x15218, '10b50446', '25f08ebe', 'awb_port_deinit: branch to talkman_awb_port_done trampoline'),
    (0x1524c, '404b2de9f04387b0', '25f036be00bf00bf', 'awb_port_init: branch to talkman_awb_port_init trampoline + 2 NOPs'),
    (0x3aebc, '00' * 332, TRAMPOLINES, 'new hook trampolines in the zero padding after the RX segment'),
    (0x84, 'bcae', '08b0', 'program header 1 (RX) p_filesz low half: now covers the trampolines'),
    (0x88, 'bcae', '08b0', 'program header 1 (RX) p_memsz low half: now covers the trampolines'),
]


def patch(data):
    return engine.checked(data, SRC_SHA256, DST_SHA256, lambda d: engine.apply_edits(d, EDITS))


if __name__ == '__main__':
    sys.exit(engine.main(patch))
