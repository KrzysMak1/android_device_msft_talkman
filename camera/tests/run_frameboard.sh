#!/bin/bash
# NOT 1:1 with Windows. Host ABI/concurrency and actual endpoint tests.
set -eu
ulimit -c 0
export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0}
cd "$(dirname "$0")"
out=$(mktemp -d /tmp/talkman-board.XXXXXX)
trap 'rm -rf "$out"' EXIT
base=(-g -no-pie -Wall -Wextra -Werror -pthread)
for mode in normal asan tsan; do
    echo "== $mode =="
    case $mode in
        normal) flags=(-O2) ;;
        asan) flags=(-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all) ;;
        tsan) flags=(-O1 -fsanitize=thread -Wno-tsan) ;;
    esac
    gcc "${base[@]}" "${flags[@]}" frameboard_test.c -o "$out/stress"
    "$out/stress"
    if [[ $mode == tsan ]]; then continue; fi
    opts=(-DTALKMAN_FB_TEST '-DFB_DIR="."' -I../windows_aec/tests/hoststubs
          -Wno-attributes -Wno-misleading-indentation -ffunction-sections -fdata-sections
          -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast)
    for endpoint in AWB AE; do
        gcc "${base[@]}" "${flags[@]}" "${opts[@]}" -D"$endpoint" -c frameboard_endpoints.c -o "$out/$endpoint.o"
    done
    gcc "${base[@]}" "${flags[@]}" "${opts[@]}" frameboard_paths.c "$out"/*.o -lm \
        -Wl,--gc-sections,--wrap=open,--wrap=rename,--wrap=unlink -o "$out/paths"
    mkdir "$out/$mode"
    (cd "$out/$mode" && ../paths)
done
