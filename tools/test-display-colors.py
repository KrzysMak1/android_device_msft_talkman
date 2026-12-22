#!/usr/bin/env python3
"""Check the pinned Lineage color resources and link a reduced resource table with AAPT2."""

import argparse
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET

DEVICE = Path(__file__).resolve().parents[1]
PREFIX = 'device/msft/talkman/'
LOCAL = PREFIX + 'overlay-color'
COMMON = 'vendor/lineage/overlay/common'
REL = Path('frameworks/base/core/res/res')
KEYS = {'config_setColorTransformAccelerated', 'config_nightDisplayAvailable',
        'config_reduceBrightColorsAvailable', 'config_availableColorModes'}


def run(*args, **kw):
    return subprocess.check_output(args, text=True, **kw)


def selected(path):
    root = ET.Element('resources')
    for node in ET.parse(path).getroot():
        if node.get('name') in KEYS:
            root.append(node)
    return root


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--aapt2', type=Path, required=True)
    p.add_argument('--base-config', type=Path, required=True,
                   help='frameworks/base/core/res/res/values/config.xml')
    p.add_argument('--lineage-config', type=Path, required=True,
                   help='vendor/lineage/overlay/common/frameworks/base/core/res/res/values/config.xml')
    args = p.parse_args()
    # Model the inherited common product at its real position; the other product
    # files are not evaluated. This is not a full Kati/Soong product build.
    mk = f'''inherit-product = $(if $(filter vendor/lineage/config/common_full_phone.mk,$(1)),$(eval PRODUCT_PACKAGE_OVERLAYS += {COMMON}))
include {DEVICE}/lineage_talkman.mk
all: ; @echo $(PRODUCT_PACKAGE_OVERLAYS)
'''
    overlays = run('make', '--no-print-directory', '-s', '-f', '-', input=mk).split()
    if LOCAL not in overlays or overlays.index(LOCAL) >= overlays.index(COMMON):
        raise SystemExit('Talkman color overlay must precede inherited common overlay')
    base, common = selected(args.base_config), selected(args.lineage_config)
    if {r.get('name') for r in base} != KEYS:
        raise SystemExit('R1 base definitions missing; re-review inputs')
    if common.find("bool[@name='config_setColorTransformAccelerated']").text.strip() != 'true':
        raise SystemExit('unexpected Lineage baseline; re-review overlay ordering')
    # Use real base/common definitions, not invented equivalent resource values.
    # Link only these four names: unrelated framework resources require a full system build.
    tool = str(args.aapt2.resolve())
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        for name, res in [('base', base), ('common', common)]:
            v = tmp / name / 'values'; v.mkdir(parents=True)
            ET.ElementTree(res).write(v/'colors.xml', encoding='utf-8')
            run(tool, 'compile', '--dir', str(v.parent), '-o', str(tmp / (name+'.zip')))
        local_res = DEVICE / 'overlay-color' / REL
        run(tool, 'compile', '--dir', str(local_res), '-o', str(tmp/'local.zip'))
        manifest = tmp/'AndroidManifest.xml'; manifest.write_text('<manifest package="org.example.talkman"/>')
        def link(low_to_high):
            params = [tool, 'link', '--manifest', str(manifest), '-o', str(tmp/'colors.apk'), str(tmp/'base.zip')]
            for name in low_to_high:
                params += ['-R', str(tmp/(name+'.zip'))]
            run(*params)
            return run(tool, 'dump', 'resources', str(tmp/'colors.apk'))
        dump = link(['common', 'local'])
        def body(key):
            return dump.split('/'+key+'\n', 1)[1].split('resource ', 1)[0]
        for key in KEYS-{'config_availableColorModes'}:
            value = 'false' if key == 'config_setColorTransformAccelerated' else 'true'
            if '() '+value not in body(key):
                raise SystemExit(f'wrong effective value for {key}: {body(key)}')
        modes = body('config_availableColorModes')
        if 'size=2' not in modes or '[0, 1]' not in modes:
            raise SystemExit('wrong effective color modes: '+modes)
        # Negative control: swapping the order must actually restore Lineage's true claim.
        dump = link(['local', 'common'])
        if '() true' not in body('config_setColorTransformAccelerated'):
            raise SystemExit('negative control did not distinguish overlay order')
    print('PASS: effective fallback flags, Natural/Boosted, and reversed-order control')


if __name__ == '__main__':
    main()
