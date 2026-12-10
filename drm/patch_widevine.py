#!/usr/bin/env python3
"""Let the Oreo Widevine plugin load on 12L (run with python3 -I).

libwvdrmengine.so (vendor/lib{,64}/mediadrm) imports protobuf-lite 3.0 symbols
(GoogleOnceInitImpl, Arena::AddListNode, internal::empty_string_, ...) that the 12L system
libprotobuf-cpp-lite.so no longer exports, so the bionic linker refuses to load it and the
device has no Widevine. The VNDK v29 libprotobuf-cpp-lite.so (prebuilts/vndk/v29) exports
all of them. The DRM HAL process (android.hardware.drm@1.0-service, 32-bit) does not link
protobuf itself, so giving the plugin its own copy does not mix two protobuf versions.

Same-length string edits in .dynstr only (verified, nothing else moves):
  libwvdrmengine.so      DT_NEEDED "libprotobuf-cpp-lite.so" -> "libprotobuf-cpp-lv29.so"
  v29 protobuf copy      DT_SONAME "libprotobuf-cpp-lite.so" -> "libprotobuf-cpp-lv29.so"
Output: device/msft/talkman/drm/prebuilt/vendor/lib{,64}/ + patch-widevine-report.md
"""
import hashlib
import os
import subprocess
import sys

TOP = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
HERE = os.path.dirname(os.path.abspath(__file__))
OLD = b'libprotobuf-cpp-lite.so\x00'
NEW = b'libprotobuf-cpp-lv29.so\x00'
assert len(OLD) == len(NEW)

JOBS = [
    ('vendor/msft/talkman/proprietary/vendor/lib/mediadrm/libwvdrmengine.so', 'lib/mediadrm/libwvdrmengine.so', 'NEEDED'),
    ('vendor/msft/talkman/proprietary/vendor/lib64/mediadrm/libwvdrmengine.so', 'lib64/mediadrm/libwvdrmengine.so', 'NEEDED'),
    ('prebuilts/vndk/v29/arm/arch-arm-armv7-a-neon/shared/vndk-core/libprotobuf-cpp-lite.so', 'lib/libprotobuf-cpp-lv29.so', 'SONAME'),
    ('prebuilts/vndk/v29/arm64/arch-arm64-armv8-a/shared/vndk-core/libprotobuf-cpp-lite.so', 'lib64/libprotobuf-cpp-lv29.so', 'SONAME'),
]


def dynstr_range(path):
    out = subprocess.run(['readelf', '-SW', path], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        f = line.replace('[ ', '[').split()
        if len(f) > 5 and f[1] == '.dynstr':
            off, size = int(f[4], 16), int(f[5], 16)
            return off, off + size
    sys.exit(f'{path}: no .dynstr')


def dyn_entry(path, tag):
    out = subprocess.run(['readelf', '-dW', path], capture_output=True, text=True, check=True).stdout
    return [l.split('[')[1].rstrip(']') for l in out.splitlines() if f'({tag})' in l]


def main():
    report = ['# Widevine on 12L: protobuf-lite 3.0 for libwvdrmengine', '']
    for src, dst, tag in JOBS:
        sp = os.path.join(TOP, src)
        data = bytearray(open(sp, 'rb').read())
        if data.count(OLD) != 1:
            sys.exit(f'{src}: expected exactly one "{OLD[:-1].decode()}", found {data.count(OLD)}; refusing')
        i = data.find(OLD)
        lo, hi = dynstr_range(sp)
        if not (lo <= i and i + len(OLD) <= hi):
            sys.exit(f'{src}: string at 0x{i:x} is outside .dynstr 0x{lo:x}-0x{hi:x}; refusing')
        if 'libprotobuf-cpp-lite.so' not in dyn_entry(sp, tag):
            sys.exit(f'{src}: DT_{tag} is not libprotobuf-cpp-lite.so; refusing')
        data[i:i + len(OLD)] = NEW
        out = os.path.join(HERE, 'prebuilt/vendor', dst)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        open(out, 'wb').write(data)
        got = dyn_entry(out, tag)
        if 'libprotobuf-cpp-lv29.so' not in got:
            sys.exit(f'{out}: DT_{tag} check failed: {got}')
        report.append(f'- `{dst}` ({tag}) from `{src}`: in `{hashlib.sha256(open(sp, "rb").read()).hexdigest()[:16]}` '
                      f'@0x{i:x} -> out `{hashlib.sha256(data).hexdigest()[:16]}`')
    open(os.path.join(HERE, 'patch-widevine-report.md'), 'w').write('\n'.join(report) + '\n')
    print('\n'.join(report))


if __name__ == '__main__':
    main()
