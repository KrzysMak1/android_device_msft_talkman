#!/usr/bin/env python3
"""Offline extraction of the pinned, hardware-tested QCA6174 firmware API6.

Does not contact or modify a phone. Outputs native BMI SGMT payloads; leaves
board/calibration data unchanged. Both protocol versions and payload hashes
are checked before writing any output.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

PACKAGE_SHA256 = '04d3bad5efa3f9fbe3ba53fd3e25fa9b0585ed227eea8111303b4e08861f979d'
SOURCE = 'https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/ath10k/QCA6174/hw3.0/firmware-6.bin'

def extract(package):
    data = package.read_bytes()
    if hashlib.sha256(data).hexdigest() != PACKAGE_SHA256:
        raise ValueError('Unexpected firmware package; refusing an unvalidated revision')
    if not data.startswith(b'QCA-ATH10K\0'):
        raise ValueError('Invalid firmware API magic')
    offset, fields = 12, {}
    while offset + 8 <= len(data):
        key, size = struct.unpack_from('<II', data, offset)
        offset += 8
        if key in fields or size > len(data) - offset:
            raise ValueError('Duplicate or truncated firmware IE')
        fields[key] = data[offset:offset + size]
        offset += (size + 3) & ~3
    if offset != len(data):
        raise ValueError('Trailing or truncated firmware data')
    if fields.get(0) != b'WLAN.RM.4.4.1-00309-' or fields.get(5) != struct.pack('<I', 4) or fields.get(6) != struct.pack('<I', 3):
        raise ValueError('Unexpected firmware version or WMI/HTT ABI')
    outputs = {'qwlan30.bin': fields[3], 'otp30.bin': fields[4]}
    if len(outputs['qwlan30.bin']) != 681821 or len(outputs['otp30.bin']) != 24429:
        raise ValueError('Unexpected native payload size')
    if any(not value.startswith(b'SGMT') for value in outputs.values()):
        raise ValueError('Native BMI SGMT payload missing')
    return outputs

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    outputs = extract(args.package)
    args.output.mkdir(parents=True, exist_ok=True)
    records = []
    for name, value in outputs.items():
        (args.output / name).write_bytes(value)
        records.append({'file': name, 'size': len(value), 'sha256': hashlib.sha256(value).hexdigest()})
    manifest = {'source': SOURCE, 'package_sha256': PACKAGE_SHA256,
                'version': 'WLAN.RM.4.4.1-00309-', 'wmi_op_version': 4,
                'htt_op_version': 3, 'board_data_modified': False, 'files': records}
    (args.output / 'wlan-firmware-provenance.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print('Verified QCA6174 native firmware and OTP extracted')

if __name__ == '__main__':
    main()
