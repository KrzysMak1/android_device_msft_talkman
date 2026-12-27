#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
STUBS="$ROOT/windows_af/tests/stubs"
OUT=/tmp/talkman_camsched_test

echo "[1/2] C11 + ASan/UBSan test of talkman_camsched.h"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$STUBS" "$ROOT/tests/camsched_test.c" -o "${OUT}_c"
"${OUT}_c"

echo "[2/2] C++17 + ASan/UBSan test of talkman_camsched.h"
c++ -std=c++17 -x c++ -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$STUBS" "$ROOT/tests/camsched_test.c" -o "${OUT}_cpp"
"${OUT}_cpp"
