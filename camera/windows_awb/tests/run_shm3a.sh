#!/bin/bash
# NOT 1:1 with Windows. Host transport tests and Android ARM32 object checks.
set -eu
cd "$(dirname "$0")/.."
ulimit -c 0
out=$(mktemp -d /tmp/shm3a.XXXXXX)
trap 'rm -rf "$out"' EXIT
base=(-g -no-pie -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-attributes
 -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -I../windows_aec/tests/hoststubs
 -ffunction-sections -fdata-sections -pthread)
for mode in "${@:-normal}"; do
 echo "== $mode =="
 case "$mode" in
 normal) flags=(-O2) ;;
 asan) flags=(-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all) ;;
 arm)
  A=${ANDROID_BUILD_TOP:?run lunch first}
  # No donor table in this checkout. Only a declaration for the compiler,
  # no definition/data. This object check is never linked or installed.
  echo 'extern const struct tone_row tone_axis[1];' >"$out/tone_axis.h"
  for f in ../windows_aec/aec_live windows_awb_bridge original_awb_worker ../windows_lsc/full_wb_worker; do
   echo "$f"
   "$A/prebuilts/clang/host/linux-x86/clang-r416183b1/bin/clang" --target=armv7a-linux-androideabi32 \
    -Os -Wall -Wextra -Werror -fvisibility=hidden -isystem "$A/bionic/libc/include" \
    -isystem "$A/bionic/libc/kernel/uapi" -isystem "$A/bionic/libc/kernel/uapi/asm-arm" \
    -isystem "$A/bionic/libc/kernel/android/uapi" -isystem "$A/system/logging/liblog/include" \
    -I"$out" -c "$f.c" -o "$out/${f##*/}.o"
   file -b "$out/${f##*/}.o"
  done
  continue ;;
 *) exit 2 ;;
 esac
 for f in AE WB; do
  gcc "${base[@]}" "${flags[@]}" -D"$f" -c tests/bridge_test.c -o "$out/$f.o"
 done
 gcc "${base[@]}" "${flags[@]}" tests/shm3a_test.c "$out/AE.o" "$out/WB.o" \
  -Wl,--gc-sections,--wrap=main -lm -o "$out/channel"
 "$out/channel"
done
