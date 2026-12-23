#!/bin/sh
# Host test of NmeaSentence.h with ASan/UBSan. OLD_GNSS_CPP=<file> runs the same
# test against the copy loop of an older Gnss.cpp (it must fail).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cxx=${CXX:-g++}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags="-std=c++17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover=all"

if [ -n "${OLD_GNSS_CPP:-}" ]; then
    {
        echo '#include <string>'
        echo '#include <string.h>'
        echo 'static std::string copyNmea(const char* nmea, int length) {'
        echo '    if (nmea == nullptr) return std::string();'
        sed -n '/static constexpr size_t kMaxNmea/,/owned\[n\] = .\\0.;/p' "$OLD_GNSS_CPP"
        echo '    return std::string(owned, n);'
        echo '}'
    } > "$out/old_copy.h"
    flags="$flags -DOLD_COPY -I$out"
fi
# shellcheck disable=SC2086
$cxx $flags "$here/NmeaSentenceTest.cpp" -o "$out/test"
"$out/test"
