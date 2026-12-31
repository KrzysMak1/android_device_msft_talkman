#!/vendor/bin/sh
export PATH=/vendor/bin:$PATH
# Talkman PMI8994 smbcharger startup (on charger).
# Preserve negotiated USB input current/voltage and the kernel's DC ceiling.
# Do not overwrite an SDP host's advertised budget in minimal charger mode.

write() {
    [ -e "$1" ] || return 0
    echo -n "$2" > "$1"
}

chmod_rw() {
    [ -e "$1" ] || return 0
    chmod 0664 "$1"
    chown system system "$1"
}

# qpnp-smbcharger / dwc3 usb psy may not be up when on charger runs.
i=0
while [ "$i" -lt 50 ]; do
    [ -e /sys/class/power_supply/usb/current_max ] && \
        [ -e /sys/class/power_supply/dc/current_max ] && \
        [ -e /sys/class/power_supply/battery/charging_enabled ] && break
    i=$((i + 1))
    sleep 0.1
done

chmod_rw /sys/class/power_supply/usb/current_max
chmod_rw /sys/class/power_supply/usb/voltage_max
chmod_rw /sys/class/power_supply/dc/current_max
chmod_rw /sys/class/power_supply/dc/charging_enabled
chmod_rw /sys/class/power_supply/battery/charging_enabled
chmod_rw /sys/class/power_supply/battery/battery_charging_enabled

# Input limits come from source detection and qcom,dc-psy-ma in the kernel.
write /sys/class/power_supply/dc/charging_enabled 1

# Unsuspend USB+DC paths and keep batt FET on (Lineage charging control may clear later).
write /sys/class/power_supply/battery/charging_enabled 1
write /sys/class/power_supply/battery/battery_charging_enabled 1
