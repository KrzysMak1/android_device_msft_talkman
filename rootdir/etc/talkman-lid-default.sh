#!/vendor/bin/sh
# Set the standard Android lid default once, after a real Hall input is present.
# Existing user policy (NONE/SLEEP/LOCK) is preserved across future boots.
found=0
for entry in /sys/class/input/event*/device/name; do
    read name <"$entry"
    if [ "$name" = "Talkman Hall switches" ]; then found=1; break; fi
done
[ "$found" = 1 ] || exit 0
case "$(/system/bin/settings get global lid_behavior)" in
    null|'') /system/bin/settings put global lid_behavior 1 ;;
    *) exit 0 ;;
esac
