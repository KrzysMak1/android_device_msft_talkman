#!/usr/bin/env python3
"""Check build-time contracts; does not open a phone, emulate a sensor, or test a ROM."""
import argparse
import pathlib
import shlex
import subprocess
import xml.etree.ElementTree as ET


def verify(product, dtb):
    errors = []

    def check(ok, what):
        if not ok:
            errors.append(what)

    def prop(node, key, kind='s'):
        return subprocess.check_output(['fdtget', '-t', kind, str(dtb), node, key], text=True).strip()

    for alias in ('i2c4', 'i2c7'):
        node = prop('/aliases', alias)
        check(prop(node, 'status') in ('ok', 'okay'), f'{alias}: disabled AP sensor bus')
    hall = '/talkman-hall-switches'
    check(prop(hall, 'compatible') == 'gpio-keys' and prop(hall, 'input-name') == 'Talkman Hall switches',
          'Wrong Hall driver or input name')
    for suffix, pin, code in [('front-lid', '42', '0'), ('rear-cover', '75', '16')]:
        node = f'{hall}/{suffix}'
        check(prop(node, 'gpios', 'u').split()[1:] == [pin, '1'] and
              prop(node, 'linux,input-type', 'u') == '5' and prop(node, 'linux,code', 'u') == code,
              f'{suffix}: unexpected GPIO, polarity or EV_SW code')
    fw = (product / 'device.mk').read_text()
    for unsupported in ('android.hardware.sensor.ambient_temperature.xml', 'android.hardware.sensor.hifi_sensors.xml'):
        check(unsupported not in fw, f'{unsupported}: unsupported feature advertised')
    check('sensors.talkman' in fw and 'android.hardware.sensors@1.0-impl' in fw, 'missing AP sensor HAL selection')
    hal = ET.parse(product / 'manifest.xml').find("hal[name='android.hardware.sensors']")
    check(hal is not None and hal.findtext('version') == '1.0' and hal.findtext('transport') == 'passthrough',
          'missing matching sensor passthrough HAL manifest')
    for path in (product / 'rootdir/etc').glob('*.rc'):
        for line in path.read_text().splitlines():
            if not line.lstrip().startswith('write /sys/class/gpio/export'):
                continue
            args = shlex.split(line, comments=True)
            if args[:2] == ['write', '/sys/class/gpio/export']:
                check(args[2:] not in (['42'], ['75']), f'{path.name}: init exports a kernel-owned Hall GPIO')
    if errors:
        raise SystemExit('\n'.join(errors))
    print('PASS: Talkman sensor build inputs (no runtime or hardware result)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dtb', type=pathlib.Path, help='Talkman DTB selected by the kernel build')
    parser.add_argument('--product', type=pathlib.Path, default=pathlib.Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    verify(args.product, args.dtb)
