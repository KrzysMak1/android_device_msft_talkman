#!/bin/sh
# Host check for the production BMS fallback. Does not read the host battery.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror "$here/design_capacity_test.cpp" \
    "$here/../DesignCapacity.cpp" -o "$tmp/test"
"$tmp/test" "$tmp/charge_full_design"
