#!/usr/bin/env bash
# Collect the files of the clark camera family (TALKMAN_CAMERA_FAMILY=clark).
#
#   ./camera-clark/extract/extract-all.sh --clark /path/to/proprietary_vendor_motorola \
#       --lumia /path/to/folder-with-your-lumia-files \
#       --talkman19 /path/to/android_device_msft_talkman
#
# Every source is optional and the script can be run again and again.
# Other options: --verify-only, --out DIR, --help. Guide: docs/port/camera.md.
# Some Windows tables need the Python package unicorn:
#   python3 -m pip install --target camera-clark/extract/.pylib unicorn
#
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

PY=""
for c in python3 python; do
  if command -v "$c" >/dev/null 2>&1 && "$c" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)' 2>/dev/null; then
    PY="$c"; break
  fi
done
if [[ -z "$PY" ]]; then
  echo "Python 3.8 or newer is needed. Install it first (see docs/port/camera.md)." >&2
  exit 1
fi
if ! command -v 7z >/dev/null 2>&1 && ! command -v 7zz >/dev/null 2>&1 && ! command -v 7za >/dev/null 2>&1; then
  echo "Warning: 7z (7-Zip) not found. It is needed for disk images." >&2
fi

# -I: ignore user site-packages and PYTHON* variables, so the run is repeatable.
exec "$PY" -B -I "$HERE/extract_all.py" "$@"
