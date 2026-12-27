#!/bin/bash
# Run from any directory. Set SOCKETPAIR_HOST=1 only in a restricted
# sandbox without bind/sendto/getsockopt. All generated files go in /tmp.
set -eu
cd "$(dirname "$0")/.."
ulimit -c 0
out=$(mktemp -d /tmp/af-shm.XXXXXX)
trap 'rm -rf "$out"' EXIT
base=(-g -no-pie -Wall -Wextra -Werror -Wno-misleading-indentation -Itests/stubs -I. -pthread)
shim=()
worker=()
if [[ ${SOCKETPAIR_HOST:-0} == 1 ]]; then
 shim=(-include tests/socketpair_host.h)
 worker=(-DTALKMAN_SOCKETPAIR_HOST)
fi
for mode in "${@:-normal}"; do
 echo "== $mode =="
 case "$mode" in
 normal) flags=(-O2) ;;
 asan) flags=(-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all) ;;
 tsan) flags=(-O1 -fno-omit-frame-pointer -fsanitize=thread) ;;
 arm)
  A=${ANDROID_BUILD_TOP:?run lunch first}
  for f in af_live_bridge original_af_worker; do
   "$A/prebuilts/clang/host/linux-x86/clang-r416183b1/bin/clang" --target=armv7a-linux-androideabi32 \
    -Os -Wall -Wextra -Werror -fvisibility=hidden -isystem "$A/bionic/libc/include" \
    -isystem "$A/bionic/libc/kernel/uapi" -isystem "$A/bionic/libc/kernel/uapi/asm-arm" \
    -isystem "$A/bionic/libc/kernel/android/uapi" -isystem "$A/system/logging/liblog/include" \
    -I. -c "$f.c" -o "$out/$f.o"
   file -b "$out/$f.o"
  done
  continue ;;
 *) exit 2 ;;
 esac
 gcc "${base[@]}" "${flags[@]}" "${worker[@]}" -ffunction-sections -fdata-sections \
  -Wl,--gc-sections,--wrap=main -Wno-attributes -Wno-int-to-pointer-cast \
  tests/af_shm_test.c -lm -o "$out/channel"
 "$out/channel"
 gcc "${base[@]}" "${flags[@]}" "${shim[@]}" tests/af_retry_test.c -lm -o "$out/retry"
 "$out/retry"
 for f in af_restore_sof_progress af_caf_exp_norm; do
  gcc "${base[@]}" "${flags[@]}" "tests/${f}_test.c" -lm -o "$out/$f"
  "$out/$f"
 done
done
