#!/bin/sh
# Host tests of VibratorCore with ASan/UBSan and TSan.
# CXX selects the compiler. TSAN=0 skips the thread sanitizer run.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cxx=${CXX:-g++}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

build() { # name, extra flags
    name=$1
    shift
    $cxx -std=c++17 -Wall -Wextra -Werror -g -pthread -I"$here/.." "$@" \
        "$here/../VibratorCore.cpp" "$here/test_core.cpp" -o "$out/$name"
}

build asan -fsanitize=address,undefined -fno-sanitize-recover=all
"$out/asan"
# The weak-amplitude test has to fail with the mapping of the old HAL.
if "$out/asan" --legacy weakAmplitude >/dev/null 2>&1; then
    echo "weakAmplitude passed with the old mapping" >&2
    exit 1
fi
echo "weakAmplitude fails with the old mapping, as it should"
if [ "${TSAN:-1}" = 1 ]; then
    build tsan -fsanitize=thread
    "$out/tsan"
fi
