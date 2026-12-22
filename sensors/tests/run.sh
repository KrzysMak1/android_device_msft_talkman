#!/bin/sh
# Host tests of talkman_steps.c. TS_REAL_IMAGE=<file> also checks a real image.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
gcc -std=gnu99 -Wall -Wextra -Werror -g -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$here/.." \
    "$here/../talkman_steps.c" "$here/test_talkman_steps.c" -o "$out/test"
"$out/test"
