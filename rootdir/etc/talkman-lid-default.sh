#!/vendor/bin/sh
# Set the standard Android lid default once. Without a Hall driver no lid event
# ever arrives, so the value is harmless there. Runs in the shell domain.
# Existing user policy (NONE/SLEEP/LOCK) is preserved across future boots.
case "$(/system/bin/settings get global lid_behavior)" in
    null|'') /system/bin/settings put global lid_behavior 1 ;;
    *) exit 0 ;;
esac
