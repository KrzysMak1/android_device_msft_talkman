#!/bin/sh
# Host tests of the power HAL logic (Power.cpp) against a fake sysfs.
# CXX selects the compiler. POWER_SRC builds another copy of power/ (for example
# an older revision) with the same tests. TSAN=0 skips the thread sanitizer run.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=${POWER_SRC:-$here/..}
export POWERHINT_XML=${POWERHINT_XML:-$here/../../configs/powerhint.xml}
cxx=${CXX:-g++}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

build() { # name, extra flags
    name=$1
    shift
    flags="-std=c++17 -Wall -Wextra -Werror -g -pthread -I$here/stubs -I$src -I$here $*"
    # shellcheck disable=SC2086
    $cxx $flags -DloadPowerHintConfig=loadTestHintConfig -c "$src/Power.cpp" \
        -o "$out/$name-power.o"
    # shellcheck disable=SC2086
    $cxx $flags "$out/$name-power.o" "$src/HintConfig.cpp" "$here/fake_sysfs.cpp" \
        "$here/test_power.cpp" -o "$out/$name"
}

rc=0
build asan -fsanitize=address,undefined -fno-sanitize-recover=all
"$out/asan" || rc=1
if [ "${TSAN:-1}" = 1 ]; then
    build tsan -fsanitize=thread
    "$out/tsan" || rc=1
fi
exit $rc
