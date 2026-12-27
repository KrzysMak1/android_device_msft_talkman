#!/bin/sh
# Host tests of the REAL af_posture_sensor.cpp with ASan/UBSan and TSan.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cxx=${CXX:-g++}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

build() {
    name=$1
    shift
    $cxx -std=c++17 -Wall -Wextra -Werror -g -pthread \
        -I"$here/.." -I"$here/stubs_posture" "$@" \
        "$here/../af_posture_sensor.cpp" "$here/af_posture_sensor_test.cpp" \
        -o "$out/$name"
}

build asan -fsanitize=address,undefined -fno-sanitize-recover=all
"$out/asan"
if [ "${TSAN:-1}" = 1 ]; then
    build tsan -fsanitize=thread
    "$out/tsan"
fi
