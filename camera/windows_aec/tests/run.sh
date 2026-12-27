#!/bin/sh
# Host tests of the plain C camera headers: sh camera/windows_aec/tests/run.sh
# The *_unicorn.py tests are separate: they need the extracted Windows files.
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
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all "$here/test_antiband.c" -o "$out/test_antiband"
"$out/test_antiband"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all "$here/touch_roi_lifecycle_test.c" -o "$out/touch_roi_lifecycle_test"
"$out/touch_roi_lifecycle_test"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all "$here/rear_flash_win_test.c" -lm -o "$out/rear_flash_win_test"
"$out/rear_flash_win_test"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all -pthread -I"$here/hoststubs" "$here/aec_live_route_test.c" -lm -o "$out/aec_live_route_test"
"$out/aec_live_route_test"
