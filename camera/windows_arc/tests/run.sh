#!/bin/sh
# Host test of the cover weights and mixer (re16.cover).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CC:-gcc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  "$here/test_arc_cover.c" -o "$out/test" -lm
"$out/test"
