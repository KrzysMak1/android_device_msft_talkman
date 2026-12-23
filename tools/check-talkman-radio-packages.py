#!/usr/bin/env python3
"""Describe five Talkman product-package declarations; never run build or device code."""

import argparse
import hashlib
import re
from pathlib import Path
import sys


LIBS = ('libcityman_ds_target', 'libcityman_ril_init')
UIM = 'talkman-uim-activate'
HISTORICAL = ('cityman-uim-bootstrap', 'cityman-ims-profile')
TRACKED = (*LIBS, UIM, *HISTORICAL)
# Fingerprints of public build metadata reviewed at eefcf5c5. Fail closed if
# a future rule adds a conditional, changes module class, or replaces a source.
# Only the publicly documented empty shim is read, never the activation source.
SHIMS = ('libshims/Android.mk', '2e7e97abecefd3e9570afffd58c2909b7176b858f5115e007765b92f1a887658')
STUB = ('libshims/cityman_ril_stub.c', '79b43356552d1fe75c2aedd58757e72c6e27831fb260889bfa75b288bf3b972a')
TELEPHONY = ('telephony/Android.bp', 'd7e919fc698a33078c90f6ac69cad4029929bf42bc01b8c4ab927e0fa716f140')


def known_file(root, reviewed):
    relative, expected = reviewed
    path = root / relative
    if not path.is_file():
        return 'MISSING_INPUT', relative
    # Do not follow a checkout link outside the supplied tree, or read a
    # replacement larger than these small, reviewed text files.
    if not path.resolve().is_relative_to(root.resolve()) or path.stat().st_size > 8192:
        return 'UNKNOWN', relative + ' differs from the reviewed input'
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        return 'UNKNOWN', relative + ' differs from the reviewed input'
    return None


def declaration(name, device, kernel):
    if name == UIM:
        issue = known_file(device, TELEPHONY)
        if issue:
            return issue
        if not (device / 'telephony/talkman_uim_activate.c').is_file():
            return 'MISSING_INPUT', 'telephony/talkman_uim_activate.c'
        return 'SOURCE_DECLARATION', 'telephony/Android.bp: cc_binary and named input present; implementation not inspected'
    if name in LIBS:
        if not (kernel / 'Makefile').is_file():
            return 'UNKNOWN', 'no kernel checkout marker (Makefile)'
        if (kernel / 'tools/cityman-ril/Android.mk').exists():
            return 'UNKNOWN', 'kernel recipe takes precedence; review the selected donor declaration separately'
        for entry in (SHIMS, STUB):
            issue = known_file(device, entry)
            if issue:
                return issue
        return 'EMPTY_DECLARATION', 'libshims/Android.mk: reviewed empty stand-in, not a radio implementation'
    return 'UNKNOWN', 'historical package selected; review its actual provider'


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--packages', type=Path, required=True, help='whitespace-separated evaluated PRODUCT_PACKAGES (not device.mk)')
    p.add_argument('--device', type=Path, default=Path('device/msft/talkman'))
    p.add_argument('--kernel', type=Path, default=Path('kernel/mmo/msm8994'))
    args = p.parse_args()
    try:
        tokens = args.packages.read_text(encoding='utf-8').split()
        if not all(re.fullmatch(r'[A-Za-z0-9_.@/+\-]+(?::(?:32|64))?', t) for t in tokens):
            print('Expected evaluated PRODUCT_PACKAGES names, not Make syntax or build logs.', file=sys.stderr)
            return 2
        selected = {t.split(':', 1)[0] for t in tokens}
        failure = False
        for name in TRACKED:
            if name in selected:
                state, reason = declaration(name, args.device, args.kernel)
                failure |= state in ('MISSING_INPUT', 'UNKNOWN')
            else:
                state, reason = 'NOT_SELECTED', 'not in the supplied package list'
            print(f'{name}: {state} ({reason})')
        print('runtime: NOT_VERIFIED (no phone, Soong link or image inspection)')
        if not selected.intersection(TRACKED):
            print('No tracked packages in supplied list; check product and input.', file=sys.stderr)
            return 2
        return int(failure)
    except (OSError, UnicodeError) as err:
        print(err, file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
