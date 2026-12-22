#!/usr/bin/env python3
"""Validate the Lineage SDK indicator overlay. Does not access a phone."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET


RESOURCE = 'config_deviceLightCapabilities'
# R1 LightsCapabilities.java: RGB notifications, RGB battery, battery indicator.
EXPECTED = 1 | 2 | 64


def check(root, aapt2):
    make = (root / 'device.mk').read_text().replace('\\\n', ' ')
    selected = []
    for line in make.splitlines():
        rule = re.fullmatch(r'\s*DEVICE_PACKAGE_OVERLAYS\s*([+:]?=)\s*(.*?)\s*', line.partition('#')[0])
        if rule:
            if rule[1] != '+=':
                selected.clear()
            selected.extend(rule[2].split())
    resource_dirs = []
    for path in selected:
        if path.startswith('$(LOCAL_PATH)/'):
            res = root / path.removeprefix('$(LOCAL_PATH)/') / 'lineage-sdk/lineage/res/res'
            if res.is_dir():
                resource_dirs.append(res)
    if len(resource_dirs) != 1:
        raise SystemExit(f'Expected one selected device overlay for lineage-res; found {resource_dirs}')
    res = resource_dirs[0]
    values = [node.text for file in sorted((res / 'values').glob('*.xml'))
              for node in ET.parse(file).findall(f"integer[@name='{RESOURCE}']")]
    if len(values) != 1 or int(values[0].strip(), 0) != EXPECTED:
        raise SystemExit(f'{RESOURCE}: expected {EXPECTED}, got {values}')
    if aapt2:
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            manifest, flat, apk = d / 'AndroidManifest.xml', d / 'compiled.zip', d / 'resources.apk'
            # Resource-only link. This is not a full framework/ROM build.
            manifest.write_text('<manifest package="lineageos.platform"/>\n')
            subprocess.run([aapt2, 'compile', '--dir', res, '-o', flat], check=True)
            subprocess.run([aapt2, 'link', '--manifest', manifest, '-o', apk, flat], check=True)
            dump = subprocess.check_output([aapt2, 'dump', 'resources', apk], text=True)
            if not re.search(rf'\binteger/{RESOURCE}\s*\n\s*\(\)\s+{EXPECTED}\s*$', dump, re.M):
                raise SystemExit(f'{RESOURCE}={EXPECTED} not found in AAPT2 resource table')
    print(f'PASS: selected Lineage indicator resource = {EXPECTED}' + (' (AAPT2 compile + link + dump)' if aapt2 else ' (source)'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--aapt2', help='also compile and link the selected overlay with this AAPT2 binary')
    args = parser.parse_args()
    check(args.root, args.aapt2)
