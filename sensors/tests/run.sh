#!/bin/sh
# Host tests of talkman_steps.c. TS_REAL_IMAGE=<file> also checks a real image.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
[ -n "${KEEP_TMP:-}" ] || trap 'rm -rf "$out"' EXIT
gcc -std=gnu99 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$here/.." \
    "$here/../talkman_steps.c" "$here/test_talkman_steps.c" -o "$out/test"
"$out/test"
# The probe tool: restore and STOP conditions, with the real module.
printf '#define PROP_VALUE_MAX 92\nint __system_property_get(const char *name, char *value);\n' > "$out/system_properties.h"
mkdir -p "$out/sys" && mv "$out/system_properties.h" "$out/sys/"
gcc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -g \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$out" -I"$here/.." \
    "$here/../talkman_steps.c" "$here/test_probe.c" -o "$out/probe_test"
"$out/probe_test"
