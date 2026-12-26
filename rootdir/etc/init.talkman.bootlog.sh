#!/vendor/bin/sh
# talkman boot black box (12L bring-up on kernel 3.10).
#
# Records each boot into /cache/talkman-bootlog/boot.0 (newest), boot.1, boot.2.
# /cache is not encrypted and TWRP mounts it, so a boot that never reaches the
# home screen (or a reboot loop) can still be read: adb pull /cache/talkman-bootlog
#
#   cmdline.txt, prev-pstore-*, prev-last_kmsg.txt   previous boot's crash traces
#   dmesg-first.txt                                  kernel log at post-fs
#   dmesg.txt                                        kernel log, refreshed every 5 s
#   logcat.txt*                                      logcat -b all (8 x 1 MiB)
#   state.txt                                        uptime + boot completion every 30 s
#   complete                                         written 2 min after boot_completed
#
# Stops 2 minutes after sys.boot_completed=1, or after 1 hour if boot never completes.
# Disable: setprop persist.vendor.talkman.bootlog 0

[ "$(getprop ro.debuggable)" = "1" ] || exit 0
[ "$(getprop persist.vendor.talkman.bootlog)" = "0" ] && exit 0

# /cache is system:cache 0770. The service is in the cache group.
umask 077
B=/cache/talkman-bootlog
mkdir -p "$B" || exit 1
# Query only /cache. Toybox df walks and stats unrelated mounts even with a path.
cache_free() {
    cache_stats=$(stat -f -c '%a %S' "$B" 2>/dev/null) || return 1
    set -- $cache_stats
    [ "$#" -eq 2 ] || return 1
    echo $(( $1 * $2 / 1024 ))
}
# Preserve earlier diagnostics and recovery/OTA space before any rotation.
free_kib=$(cache_free) || exit 0
[ "$free_kib" -ge 16384 ] || exit 0
rm -rf "$B/boot.2" || exit 1
if [ -d "$B/boot.1" ]; then
    mv "$B/boot.1" "$B/boot.2" || exit 1
fi
if [ -d "$B/boot.0" ]; then
    mv "$B/boot.0" "$B/boot.1" || exit 1
fi
D=$B/boot.0
mkdir "$D" || exit 1

cat /proc/cmdline > $D/cmdline.txt 2>&1
for f in /sys/fs/pstore/*; do
    [ -f "$f" ] && cat "$f" > "$D/prev-pstore-${f##*/}" 2>/dev/null
done
[ -r /proc/last_kmsg ] && cat /proc/last_kmsg > $D/prev-last_kmsg.txt 2>/dev/null
dmesg > $D/dmesg-first.txt 2>&1

# Flush only our files (fsync on /cache), never a global sync that waits on every device.
flush() {
    for f in "$@"; do
        [ -f "$f" ] && dd if=/dev/null of="$f" conv=notrunc,fsync 2>/dev/null
    done
}
flush $D/cmdline.txt $D/dmesg-first.txt $D/prev-*

LC=
restarts=0
reason=
i=0
end=0
while :; do
    # The switch is re-read every pass: persist.* is loaded from /data after post-fs.
    if [ "$(getprop persist.vendor.talkman.bootlog)" = "0" ]; then
        reason=disabled; break
    fi
    # Keep at least 16 MiB free on /cache (recovery and OTA use it too).
    free_kib=$(cache_free) || { reason=cache-stat-failed; break; }
    if [ "$free_kib" -lt 16384 ]; then
        reason=cache-full; break
    fi
    # (Re)start logcat once logd is up; a crashed logcat is restarted up to 3 times.
    if [ -n "$LC" ] && ! kill -0 $LC 2>/dev/null; then
        LC=
        restarts=$((restarts + 1))
    fi
    if [ -z "$LC" ] && [ $restarts -le 3 ] && [ -S /dev/socket/logdr ]; then
        logcat -b all -v threadtime -f $D/logcat.txt -r 1024 -n 8 &
        LC=$!
    fi
    dmesg > $D/dmesg.txt 2>&1
    if [ $((i % 6)) -eq 0 ]; then
        echo "uptime $(cat /proc/uptime) boot_completed=$(getprop sys.boot_completed)" >> "$D/state.txt"
    fi
    flush $D/dmesg.txt $D/state.txt $D/logcat.txt
    if [ $end -eq 0 ] && [ "$(getprop sys.boot_completed)" = "1" ]; then
        end=$((i + 24))
    fi
    [ $end -ne 0 ] && [ $i -ge $end ] && break
    [ $i -ge 720 ] && break
    i=$((i + 1))
    sleep 5
done

[ -n "$LC" ] && kill $LC 2>/dev/null
[ -n "$LC" ] && wait $LC 2>/dev/null
# A stop for cache pressure must not trigger another bulk log write.
case "$reason" in
    cache-full|cache-stat-failed) exit 0 ;;
esac
free_kib=$(cache_free) || exit 0
[ "$free_kib" -ge 16384 ] || exit 0
dmesg > $D/dmesg.txt 2>&1
echo "uptime $(cat /proc/uptime) boot_completed=$(getprop sys.boot_completed) stop=${reason:-normal} logcat_restarts=$restarts" > $D/complete
flush $D/dmesg.txt $D/complete $D/logcat.txt
exit 0
