#!/vendor/bin/sh
# Bring-up aid for Android 16: keep the kernel log, the process list and the
# properties on /data every 5 s for 30 min, so a boot that never reaches adb
# can be read back over USB mass storage. Remove once A16 boots reliably.
d=/data/vendor/bootlog

# Keep the same 16 MiB observed reserve as the 19.1 boot diagnostics.
# Query only the output filesystem, and compare blocks rather than multiplying
# the possibly large free-block count by its size.
space_ok() {
    stats=$(stat -f -c '%a %S' "$1" 2>/dev/null) || return 1
    set -- $stats
    [ "$#" -eq 2 ] || return 1
    case "$1" in ''|*[!0-9]*) return 1 ;; esac
    case "$2" in ''|*[!0-9]*) return 1 ;; esac
    [ "$2" -gt 0 ] || return 1
    [ "$1" -ge "$(( 16777215 / $2 + 1 ))" ]
}

# Flush only the files we captured; do not globally sync unrelated devices.
flush() {
    for f in "$@"; do
        [ -f "$f" ] && dd if=/dev/null of="$f" conv=notrunc,fsync 2>/dev/null
    done
}

n=0
while [ $n -lt 360 ]; do
    # In the loop: the service can start before /data is mounted.
    # R1 post-fs-data creates /data/vendor before loading persist properties.
    if [ -d /data/vendor ]; then
        space_ok /data/vendor || exit 0
        mkdir -p "$d" || exit 1
        space_ok "$d" || exit 0
        dmesg > "$d/dmesg.txt" 2>&1
        ps -A > "$d/ps.txt" 2>&1
        getprop > "$d/props.txt" 2>&1
        cat /proc/uptime > "$d/uptime.txt"
        flush "$d/dmesg.txt" "$d/ps.txt" "$d/props.txt" "$d/uptime.txt"
    fi
    sleep 5
    n=$((n + 1))
done
