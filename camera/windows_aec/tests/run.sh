#!/bin/sh
# Host tests of the plain C camera headers: sh camera/windows_aec/tests/run.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all "$here/fnf_stats_test.c" -o "$out/fnf_stats_test"
"$out/fnf_stats_test" "$out/record.bin"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all "$here/touch_roi_test.c" -o "$out/touch_roi_test"
"$out/touch_roi_test"
