#!/usr/bin/env python3
"""Talkman (MSM8992) files in the vendor tree: check them, add the ones it lacks.

The vendor files of this branch come from the prebuilt vendor tree pinned in
manifests/talkman.xml. This script carries only file names and SHA-256 values
(all from the lineage-19.1 device tree) and copies or converts files that you
already have. It downloads nothing.

  check VENDOR      MSM8992 ADSP, CPE, Venus and Bluetooth files are the Lumia
                    950 ones and no 950 XL boot firmware is present
  wifi VENDOR       the Wi-Fi set that works on lineage-19.1:
                    --bdwlan  bdwlan30.bin of the bullhead opm3.171019.014 vendor image
                    --ath10k  linux-firmware ath10k/QCA6174/hw3.0/firmware-6.bin
  nfc DEVICE        --dat  Windows/System32/nxppn547fw.dat of your phone, written
                    to nfc/src/owner-local (see nfc/OWNER-BUILD.md)

VENDOR is vendor/msft/talkman, DEVICE is device/msft/talkman. Run with python3 -I.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import sys

# Signed for the MSM8992 (or, for Bluetooth, the Lumia 950 calibration).
LUMIA_FIRMWARE = {
    'Data.msc':
        '0da49f6a12ce652024dda791305f08191f22a686f532cc707ab9fa28f675e74e',
    'adsp.b00':
        '0adb59af363de3214eb28690236b02dc3f9cc32afbe4f289e2c29736af276e41',
    'adsp.b01':
        'fbae2340b40dd3508811197c97628e9a2425bfab96ab10c4aeac39c3ecec50df',
    'adsp.b02':
        '0c5597409b15444dc1b61ed662afb70602dcc0d8d8347e69b7fc0ad1a8c04961',
    'adsp.b03':
        '134ef15bb507432346189f327507c1258020846ed7d3a36c8d79349d2fd29616',
    'adsp.b04':
        '2fe5843ff84525ce0867653ad26412a51e0de9e51c3e4f16d993117b562d9f3c',
    'adsp.b06':
        'ad8541a0a8444ab4e3cd28a34f0363f1dffaeaf582f2c42e0444a50f10cd0e34',
    'adsp.b08':
        '3eefc4790b52024832ea4c03c6e7a781f3ef9416866a959b2777fce101ad9d61',
    'adsp.b09':
        '031c7fbb49261b37e3e8d8f405b086fdd7bef59d4dab15bfc4aec9b0d1e3fc5e',
    'adsp.b10':
        '082c550e1916a5ba60b66caabc9d50ff1caa48a37672b4ff4fe9c9e96ec5a6dc',
    'adsp.b11':
        '8d899fbc8beaf29c2bf413d1ec901dab3d26e109ae4a70790774d084485da978',
    'adsp.b12':
        '86dfe08b42bd8fef491fedeafa4e20c086eaa470188738147dc277754bf6dfc1',
    'adsp.b13':
        '0dc8a5c32e73e0217f93ac59cb681e15bbc14fa465120daf35dd86e84078daa0',
    'adsp.b14':
        '3fabfebfe0b2d265c506bb3101fac0c6c44fd4295454a5cc94149bd6aa026910',
    'adsp.b15':
        'f96b31310a61686d862a2f4511826b100a6f179dc172c0f61997d021fbd97dcb',
    'adsp.mdt':
        'fd429b8d5be82717196ca1f9615f81d31a4e7db474aa3893a3267cef196f96fe',
    'btfw32.tlv':
        '38903769d644bef500b34518fd875b681cc03b2a507056d7bf75528ecbc9c82c',
    'btnv32.bin':
        '8b94525337d9dc9e91258074b7dbdcbf50f0d45f206cb57d785e19776b49a776',
    'cpe.b02':
        '02e52dc22b03073d41aa1e61beace31b695258de2e1fc55074fd6bcd324077d5',
    'cpe.b04':
        '47f0149b43961165c5fa224dbd2d1e956cf0a26b86d15ee3e12652c2a6e013ca',
    'cpe.b05':
        '8748fccc3c639cc9ccf8ac13cfb829bbdd35cdb2c515aee5200fc260d042962c',
    'cpe.b06':
        'c1c9b5435f892c3918e9bb772f6d1808b5851af3e4aed6e2fb139a3523f6ba68',
    'cpe.b08':
        'b1e8213d28599949a21c8a4c0b6f6c2b198b12eaebfc206081f96956939b75e6',
    'cpe.b10':
        'e9314fe32c4fee7a60509c6e22337bf2d3c98672c4a0cc28c5a122e65f2b547e',
    'cpe.b11':
        '6979e10b361ca417bb7b58448ac27f02d7667cb832ec06a890f4097c719a6e7b',
    'cpe.b12':
        '9ff86f76f092990758a53eb6d5dbe55a8b379e6e31b8a441a684764ad60e60cb',
    'cpe.b14':
        'a14c1480ffb19421714ae089ac033fd9f3ea6ab6b4531e47057c1f49148ac135',
    'cpe.b16':
        '0928317bf93b4bae29045e513a920f90cdc05f041ada9fc4b3a0eb903018159a',
    'cpe.b18':
        '9e2dea277854efee7e65e198fcbd73c1ef95e0662ff3a480ec9645c5ab0359b9',
    'cpe.b20':
        'e3430129e467ae260dc0298fd8b44b175bf1a8fa922ae1930b800a97325a1dd3',
    'cpe.b21':
        '363cca3cd5020082e570dc81f4054c332e3d2242af2b237a29990b8ac9c9211d',
    'cpe.mdt':
        '5161bd938f149cacaa31179ec03ee0cd25f681bceb0ba2ba42b6bafafb808a33',
    'venus.b00':
        'd520a61bf1edd5547aed1745f57c0f243720ff27d8c53649c7dcb0eeb1063825',
    'venus.b01':
        'adea00c6ed66549921ab2fe8f7bc87407461583c9e886003e8d69434a3e2a142',
    'venus.b02':
        '4da4d50ab679ddf835b7dfc8e772c16d10754695d993133ddcc0c05add452f44',
    'venus.b03':
        'f40ca9ec8dbc0ba79f705b3b535cdafb359b20f449550abf0c2224244296868c',
    'venus.b04':
        '43b09596e1496809aaa964b34c146580f0566c86bc9d7218a1288fd15fb93424',
    'venus.mdt':
        '96bf9c3a530f6144fbbc7d3aea4965e493c6a4e97d21651ebdb40300ec655bb9',
}

# name: (lineage-19.1 SHA-256, SHA-256 in the pinned vendor tree, from the 950 XL)
WIFI = {
    'bdwlan30.bin': ('5a76ae61625aebfad8aa5098d4041c0bf4377a63b60adff7a3fe7c23f9f3e14f',
                     '126e1918872bab62d8f7b6b5d9d712d68cb341e15fb727ba5e199cc941077664'),
    'qwlan30.bin': ('df2d6fd7a989e054bab2b0db1adc8cf2427ca82419b28dc6c8a270365b8cfaa2',
                    'f84fd11d406af4d2c5580b25ed770718970f38c7b736fcfc2a18fbe578c6d751'),
    'otp30.bin': ('67ae61cd999e69eae2be749130f8d7638a9d74bb39e18df5995418e148b3a9ca',
                  '3eeb1f1d4074f4eecac3f299fca592bef1a0a2f16afad95c669a952debd6e212'),
}
ATH10K_SHA256 = '04d3bad5efa3f9fbe3ba53fd3e25fa9b0585ed227eea8111303b4e08861f979d'
# nfc/src/libpn547_fw.c generated from the Lumia 950 nxppn547fw.dat.
PN547_C_SHA256 = 'fab10a82e70cdc5689cfce38b184da2113b7da103d2fc9f3303ee49ae6d2bc55'
FIRMWARE = Path('proprietary/vendor/firmware')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError('not a regular file: %s' % path)
    return path.read_bytes()


def check(vendor):
    folder = vendor / FIRMWARE
    if not folder.is_dir():
        raise ValueError('no %s in %s' % (FIRMWARE, vendor))
    problems = []
    for name, want in sorted(LUMIA_FIRMWARE.items()):
        path = folder / name
        if not path.is_file():
            problems.append('missing: ' + name)
        elif digest(path.read_bytes()) != want:
            problems.append('not the Lumia 950 file: ' + name)
    # The modem and MBA load from the phone's own modem partition.
    for path in sorted(folder.iterdir()):
        if path.name.startswith(('mba.', 'modem.')):
            problems.append('boot firmware must not be in the vendor tree: ' + path.name)
    for name, (lumia, xl) in sorted(WIFI.items()):
        path = folder / name
        have = digest(path.read_bytes()) if path.is_file() else None
        state = {lumia: 'lineage-19.1 file', xl: '950 XL file', None: 'missing'}.get(have, 'unknown file')
        print('wifi %s: %s' % (name, state))
    return problems


def ath10k_split(package):
    """qwlan30.bin and otp30.bin out of the public linux-firmware ath10k package."""
    if digest(package) != ATH10K_SHA256:
        raise ValueError('wrong firmware-6.bin revision (sha256 %s)' % digest(package))
    if not package.startswith(b'QCA-ATH10K\0'):
        raise ValueError('bad ath10k magic')
    offset, fields = 12, {}
    while offset + 8 <= len(package):
        key, size = struct.unpack_from('<II', package, offset)
        offset += 8
        if key in fields or size > len(package) - offset:
            raise ValueError('bad ath10k container')
        fields[key] = package[offset:offset + size]
        offset += (size + 3) & ~3
    return {'qwlan30.bin': fields[3], 'otp30.bin': fields[4]}


def install_wifi(vendor, parts):
    """Write verified files over the 950 XL ones. Nothing is written on any refusal."""
    folder = vendor / FIRMWARE
    if not folder.is_dir():
        raise ValueError('no %s in %s' % (FIRMWARE, vendor))
    for name, data in parts.items():
        lumia, xl = WIFI[name]
        if digest(data) != lumia:
            raise ValueError('%s is not the lineage-19.1 file (sha256 %s)' % (name, digest(data)))
        path = folder / name
        if path.is_symlink() or (path.exists() and digest(path.read_bytes()) not in (lumia, xl)):
            raise ValueError('refusing to replace an unknown %s' % name)
    for name, data in sorted(parts.items()):
        (folder / name).write_bytes(data)
        print('installed ' + name)


def pn547_c_array(dat):
    """The C source of libpn547_fw.so, byte for byte as lineage-19.1 generates it."""
    rows = ['0x%02x' % b for b in dat]
    body = ',\n'.join(', '.join(rows[i:i + 16]) for i in range(0, len(rows), 16))
    size = '0x%02x, 0x%02x' % (len(dat) & 255, len(dat) >> 8)
    return ('/* Talkman PN547 download image from WOA nxppn547fw.dat (FirmwareMap 5 and 8). */\n'
            'const unsigned char gphDnldNfc_DlSequence[] = {\n' + body + '\n};\n\n'
            'const unsigned char* gphDnldNfc_DlSeq = gphDnldNfc_DlSequence;\n\n'
            'const unsigned char gphDnldNfc_DlSeqSz[] = {\n    ' + size + '\n};\n').encode('ascii')


def install_nfc(device, dat):
    source = pn547_c_array(dat)
    if digest(source) != PN547_C_SHA256:
        raise ValueError('this nxppn547fw.dat is not the one lineage-19.1 was built from')
    folder = device / 'nfc/src/owner-local'
    if not folder.parent.is_dir() or folder.is_symlink():
        raise ValueError('no regular nfc/src directory in %s' % device)
    target = folder / 'libpn547_fw.c'
    if target.is_symlink() or (target.exists() and target.read_bytes() != source):
        raise ValueError('refusing to replace a different %s' % target)
    folder.mkdir(exist_ok=True)
    target.write_bytes(source)
    print('wrote %s; add enable-32 or enable-64 beside it to use it' % target)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('check').add_argument('vendor', type=Path)
    wifi = commands.add_parser('wifi')
    wifi.add_argument('vendor', type=Path)
    wifi.add_argument('--bdwlan', type=Path)
    wifi.add_argument('--ath10k', type=Path)
    nfc = commands.add_parser('nfc')
    nfc.add_argument('device', type=Path)
    nfc.add_argument('--dat', type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        if args.command == 'check':
            problems = check(args.vendor)
            for line in problems:
                print(line, file=sys.stderr)
            return 1 if problems else 0
        if args.command == 'wifi':
            parts = ath10k_split(read(args.ath10k)) if args.ath10k else {}
            if args.bdwlan:
                parts['bdwlan30.bin'] = read(args.bdwlan)
            if not parts:
                raise ValueError('give --bdwlan and/or --ath10k')
            install_wifi(args.vendor, parts)
        else:
            install_nfc(args.device, read(args.dat))
    except (OSError, ValueError, KeyError) as error:
        print('talkman-vendor-files: %s' % error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
