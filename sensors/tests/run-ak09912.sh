#!/bin/sh
# Linux host; use the headers from the platform tree selected for the build.
set -eu
top=${1:?"supply the Android platform checkout"}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -O2 -ffunction-sections -fdata-sections -D_GNU_SOURCE \
    -I"$top/hardware/libhardware/include_all" -I"$top/system/core/libcutils/include" \
    -I"$top/system/core/libsystem/include" -I"$top/system/logging/liblog/include" \
    "$here/ak09912_event_test.c" -Wl,--gc-sections,--wrap=ioctl -lm -pthread -o "$tmp/test"
"$tmp/test"
