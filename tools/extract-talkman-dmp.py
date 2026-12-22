#!/usr/bin/env python3
"""Cut the motion sensor DMP program out of your own qcadsp8992.mbn.

The step counter (sensors/README.md) needs it. The file is not part of this
repository; take it from Windows\\System32 of your own phone's files.
"""
import argparse
import hashlib
from pathlib import Path
import sys

OFFSET = 10625800
LENGTH = 7165
SHA256 = "0e9e807b1ff818dc177640eb8c5a643b3f5536c6f2221a4586d0bb9d7c9535ac"
DEFAULT_OUT = "vendor/msft/talkman/proprietary/vendor/etc/sensors/talkman-icm-dmp3.bin"


def extract(source, out):
    data = Path(source).read_bytes()[OFFSET:OFFSET + LENGTH]
    if len(data) != LENGTH or hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError(f"{source}: the expected program is not at offset {OFFSET}; "
                         "nothing written")
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", help="qcadsp8992.mbn")
    parser.add_argument("-o", "--output", default=DEFAULT_OUT,
                        help="default, relative to the Android source root: %(default)s")
    args = parser.parse_args()
    try:
        extract(args.source, args.output)
    except (OSError, ValueError) as error:
        sys.exit(str(error))
    print("Wrote", args.output)


if __name__ == "__main__":
    main()
