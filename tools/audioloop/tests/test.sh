#!/bin/sh
set -eu
cd "$(dirname "$0")"
bin="$(mktemp)"
trap 'rm -f "$bin"' EXIT
cc -std=gnu11 -I. "${1:-../audioloop.c}" mock_aaudio.c -lm -o "$bin"
ok=0; total=0
for scenario in normal start-in start-out partial-quiet partial-tone partial-write write-error sample-rate channel-count format; do
    total=$((total+1))
    if result=$(SCENARIO="$scenario" "$bin" 2>/dev/null); then status=0; else status=$?; fi
    if [ "$scenario" = normal ]; then
        if [ "$status" = 0 ] && printf '%s' "$result" | grep -q 'frames 144000'; then ok=$((ok+1)); else echo "FAIL $scenario"; fi
    else
        if [ "$status" != 0 ] && ! printf '%s' "$result" | grep -q 'quiet:'; then ok=$((ok+1)); else echo "FAIL $scenario"; fi
    fi
done
echo "$ok/$total"
[ "$ok" = "$total" ]
