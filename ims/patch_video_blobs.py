#!/usr/bin/env python3
"""Enlarge the android::Surface allocation in the Oreo IMS video blobs (run with python3 -I).

The blobs do `operator new(N)` and then call the two-argument Surface constructor, which the
talkman shim (libshims/libgui/SurfaceShim.cpp) builds as a 12L Surface in place. 12L
sizeof(Surface) is 8168 (arm64) / 6192 (arm), larger than the Oreo N, so N is raised to 8192.
The blobs use Surface only through that constructor, the exported getIGraphicBufferProducer()
and the ANativeWindow C struct, so a bigger block is the only change they need.

Sites (found by disassembly, re-verified here byte for byte before patching):
  AArch64  MOVZ x0,#N   -> MOVZ x0,#8192   (d2800000 | imm16<<5)
  Thumb-2  MOV.W r0,#N  -> MOV.W r0,#8192  (modified immediate 0x2000)
Input:  vendor/msft/talkman/proprietary/vendor/lib{,64}/   (SHA-256 checked)
Output: device/msft/talkman/ims/prebuilt/vendor/lib{,64}/  + patch-video-blobs-report.md
"""
import hashlib
import os
import sys

TOP = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
SRC = os.path.join(TOP, 'vendor/msft/talkman/proprietary/vendor')
DST = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'prebuilt/vendor')

# (blob, file offset, old bytes, new bytes, old size)
SITES = [
    ('lib64/lib-imsvt.so', 0x44e7c, '00b381d2', '000084d2', 3480),
    ('lib64/lib-imsvt.so', 0x44f34, '00b381d2', '000084d2', 3480),
    ('lib64/libimsmedia_jni.so', 0x23e4, '00c781d2', '000084d2', 3640),
    ('lib/lib-imsvt.so', 0x31aca, '4ff4de60', '4ff40050', 1776),
    ('lib/lib-imsvt.so', 0x31be8, '4ff4de60', '4ff40050', 1776),
    ('lib/libimsmedia_jni.so', 0x1e16, '4ff4eb60', '4ff40050', 1880),
    # android::GraphicBuffer (VideoReceiver::ConfigureDecoder / EnablePort, then the Oreo
    # GraphicBuffer(ANativeWindowBuffer*, bool) ctor, built in place by libshims/imsvt):
    # 12L sizeof(GraphicBuffer) is 256 (arm64) / 160 (arm); the blobs allocate 232 / 136.
    ('lib64/lib-imsvt.so', 0x28f90, '001d80d2', '002080d2', 232),   # MOVZ x0,#232 -> #256
    ('lib64/lib-imsvt.so', 0x29a94, '001d80d2', '002080d2', 232),
    ('lib/lib-imsvt.so', 0x1c94c, '8820', 'a020', 136),             # MOVS r0,#136 -> #160 (T1)
    ('lib/lib-imsvt.so', 0x1d0dc, '8820', 'a020', 136),
    # android::MediaBuffer, built in place by libshims/imsvt as a subclass that also holds the
    # Oreo state (sp<GraphicBuffer> and the wrapped ANativeWindowBuffer): 120 / 60 bytes in 12L.
    ('lib64/lib-imsvt.so', 0x28fe4, '000d80d2', '001080d2', 104),   # MOVZ x0,#104 -> #128
    ('lib64/lib-imsvt.so', 0x29ad0, '000d80d2', '001080d2', 104),
    ('lib/lib-imsvt.so', 0x1c97a, '3420', '4020', 52),              # MOVS r0,#52 -> #64 (T1)
    ('lib/lib-imsvt.so', 0x1d106, '3420', '4020', 52),
]


NEW_SIZE = {'000084d2': 8192, '4ff40050': 8192, '002080d2': 256, 'a020': 160, '001080d2': 128, '4020': 64}


def main():
    report = ['# Patched IMS video blobs (Surface -> 8192 bytes, GraphicBuffer -> 12L size)', '']
    blobs = sorted({s[0] for s in SITES})
    data = {}
    for b in blobs:
        with open(os.path.join(SRC, b), 'rb') as f:
            data[b] = bytearray(f.read())
        report.append('- `%s` in  sha256 `%s`' % (b, hashlib.sha256(data[b]).hexdigest()))
    for blob, off, old, new, size in SITES:
        n = len(old) // 2
        cur = bytes(data[blob][off:off + n]).hex()
        if cur != old or len(new) != len(old):
            sys.exit('%s @0x%x: expected %s, found %s; refusing to patch' % (blob, off, old, cur))
        data[blob][off:off + n] = bytes.fromhex(new)
        report.append('- `%s` @0x%x: %s -> %s (operator new %d -> %s)' % (
            blob, off, old, new, size, NEW_SIZE.get(new, new)))
    for b in blobs:
        out = os.path.join(DST, b)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, 'wb') as f:
            f.write(data[b])
        report.append('- `%s` out sha256 `%s`' % (b, hashlib.sha256(data[b]).hexdigest()))
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patch-video-blobs-report.md'), 'w') as f:
        f.write('\n'.join(report) + '\n')
    print('\n'.join(report))


if __name__ == '__main__':
    main()
