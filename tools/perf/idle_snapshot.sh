#!/system/bin/sh
# Device side of "talkman_perf.py idle". Pushed to /data/local/tmp/talkman_perf.
#
#   sh idle_snapshot.sh run          wait for unplug, save start.txt, wait for
#                                    USB/DC power, save end.txt, exit
#   sh idle_snapshot.sh snap FILE    save one snapshot now
#
# While the phone is unplugged nothing here runs on a timer: the script blocks
# reading the Android event log, which wakes nobody. It reads only; the single
# thing it writes outside its own folder is a self-expiring wake lock taken for
# the first 35 s, so that the fuel gauge refreshes before the baseline.
# TP_ROOT and TP_DIR exist so that the unit tests can run this on a PC.

R="${TP_ROOT:-}"
D="${TP_DIR:-/data/local/tmp/talkman_perf}"
PSY="$R/sys/class/power_supply"

plugged() {
    for p in "$PSY/usb/present" "$PSY/dc/present"; do
        [ "$(cat "$p" 2>/dev/null)" = "1" ] && return 0
    done
    return 1
}

section() {
    echo "@@$1"
    cat "$R$2" 2>/dev/null
    echo
}

charge() {
    for s in bms battery; do
        for a in charge_counter capacity capacity_raw status; do
            section "$s/$a" "/sys/class/power_supply/$s/$a"
        done
    done
}

snap() {
    {
        # These two clocks must be read back to back: /proc/uptime includes
        # suspend (CLOCK_BOOTTIME), timer_list "now" does not (CLOCK_MONOTONIC).
        section uptime /proc/uptime
        echo "@@monotonic"
        grep -m 1 "now at" "$R/proc/timer_list" 2>/dev/null
        echo "@@epoch"
        date +%s
        section boot_id /proc/sys/kernel/random/boot_id
        charge
        # This read blocks while a wakeup event is in progress (USB does that).
        echo "@@wakeup_count"
        timeout 2 cat "$R/sys/power/wakeup_count" 2>/dev/null
        section suspend_stats /sys/kernel/debug/suspend_stats
        section rpm_stats /sys/kernel/debug/rpm_stats
        section wakeup_sources /sys/kernel/debug/wakeup_sources
        echo "@@airplane"
        settings get global airplane_mode_on 2>/dev/null
        echo "@@wifi"
        settings get global wifi_on 2>/dev/null
        echo "@@done"
    } > "$1.tmp"
    mv "$1.tmp" "$1"
}

run() {
    echo $$ > "$D/pid"
    while plugged; do
        sleep 2
    done
    # Value is "name timeout_in_ns": it expires even if this script is killed.
    echo "talkman_perf 60000000000" 2>/dev/null > "$R/sys/power/wake_lock"
    sleep 35
    snap "$D/start.txt"
    echo "talkman_perf" 2>/dev/null > "$R/sys/power/wake_unlock"

    rm -f "$D/events"
    mkfifo "$D/events" || exit 1
    logcat -b events -v epoch -T 1 -s battery_status > "$D/events" 2>/dev/null &
    echo $! > "$D/logcat_pid"
    exec 3< "$D/events"
    while ! plugged; do
        read -r line <&3 || break
    done
    if plugged; then
        snap "$D/end.txt"
        # The gauge value may predate the last suspend (too high) and charging
        # raises it again, so keep more samples; the PC takes the lowest.
        sleep 5
        charge > "$D/later1.txt"
        sleep 30
        charge > "$D/later2.txt"
    fi
    kill "$(cat "$D/logcat_pid")" 2>/dev/null
    rm -f "$D/events"
}

case "$1" in
    run) run ;;
    snap) snap "$2" ;;
    *) echo "usage: $0 run | snap FILE" >&2; exit 2 ;;
esac
