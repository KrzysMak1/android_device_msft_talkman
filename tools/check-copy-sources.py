#!/usr/bin/env python3
"""Every PRODUCT_COPY_FILES source named in device.mk and the vendor makefile exists.

A missing source stops the build only when ninja reaches it. As in the build,
the first rule for a destination wins, so a later rule for the same destination
is not checked (within one makefile every branch of a conditional is).

  python3 tools/check-copy-sources.py [--vendor /path/to/vendor/msft/talkman]
"""

import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
ENTRY = re.compile(r'^(\$\(LOCAL_PATH\)|\$\(DEVICE_PATH\)|device/msft/talkman|vendor/msft/talkman)'
                   r'/([^:$]+):([^:]+)(?::.*)?$')


def entries(makefile):
    text = re.sub(r'\\\n', ' ', makefile.read_text())
    for line in text.splitlines():
        for token in line.split('#')[0].split():
            match = ENTRY.match(token)
            if match:
                yield match.groups()


def missing(device, vendor=None):
    files = [device / 'device.mk']
    if vendor:
        files.append(vendor / 'talkman-vendor.mk')
    seen, result = {}, []
    for makefile in files:
        for prefix, source, destination in entries(makefile):
            in_vendor = prefix == 'vendor/msft/talkman' or (prefix == '$(LOCAL_PATH)' and makefile.parent == vendor)
            base = vendor if in_vendor else device
            found = base is None or (base / source).is_file()
            # The first makefile wins. Within one, both sides of a conditional are checked.
            if destination in seen and seen[destination] != makefile:
                continue
            seen[destination] = makefile
            if not found:
                result.append('%s: %s/%s' % (makefile.name, prefix, source))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--vendor', type=Path)
    result = missing(ROOT, parser.parse_args().vendor)
    print('\n'.join(result) if result else 'copy sources: all present')
    sys.exit(1 if result else 0)
