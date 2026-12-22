#!/bin/sh
# Host check of telephony/talkman_uim_activate.c.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CC:-cc} -D_GNU_SOURCE -std=gnu11 -Wall -Wextra -Wno-misleading-indentation -I"$here/../include" "$here/uim_test.c" -ldl -o "$out/uim_test"
"$out/uim_test" > "$out/log" || { cat "$out/log"; exit 1; }
tail -n 1 "$out/log"
