#!/bin/sh
# Host test of camera/eis/talkman_cpp_asfds.h.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    test_cpp_asfds.c -o "$out/t"
"$out/t"
