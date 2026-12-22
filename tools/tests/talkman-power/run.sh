#!/bin/sh
# Host test of the talkman power HAL extension values and of the matching
# init settings. Needs g++.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../../..
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -pthread -I"$here/stubs" \
    "$here/test_power.cpp" -o "$tmp/test"
"$tmp/test"
# The boot script and the screen-on trigger must write the same boost values.
for node in input_boost_freq input_boost_ms sched_boost_on_input; do
    boot=$(sed -n "s|^write /sys/module/cpu_boost/parameters/$node ||p" \
        "$root/rootdir/etc/init.talkman.power.sh")
    on=$(sed -n '/^on property:vendor.power.touchboost=1/,/^$/p' "$root/rootdir/etc/init.talkman.rc" |
        sed -n "s|^ *write /sys/module/cpu_boost/parameters/$node ||p")
    [ -n "$boot" ] && [ "$boot" = "$on" ] || { echo "FAIL $node: '$boot' / '$on'"; exit 1; }
done
echo "OK: init values match"
python3 "$here/check_thermal.py"
