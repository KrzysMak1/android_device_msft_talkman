#!/system/bin/sh
# NOT 1:1 with Windows: read-only camera scheduling & thermal snapshot for Talkman.
# Usage from host:
#   adb shell sh < device/tools/camsched-check.sh
# Makes no changes to properties, priorities, cpusets, governors or thermal limits.

echo "=== camsched properties ==="
if command -v getprop >/dev/null 2>&1; then
    printf "camsched=%s camcpu=%s streaming=%s\n" \
        "$(getprop persist.vendor.camera.talkman.re16.camsched)" \
        "$(getprop persist.vendor.camera.talkman.re16.camcpu)" \
        "$(getprop vendor.camera.talkman.streaming)"
else
    echo "getprop unavailable"
fi

if [ -r /proc/sys/kernel/sched_upmigrate_min_nice ]; then
    printf "sched_upmigrate_min_nice=%s\n" "$(cat /proc/sys/kernel/sched_upmigrate_min_nice 2>/dev/null)"
fi

echo "=== cpuset summary ==="
for g in talkman-camera system-background foreground top-app; do
    d="/dev/cpuset/$g"
    if [ -d "$d" ]; then
        cpus=$(cat "$d/cpus" 2>/dev/null)
        mems=$(cat "$d/mems" 2>/dev/null)
        tasks=$(wc -l < "$d/tasks" 2>/dev/null | tr -d ' ')
        printf "%-18s cpus=%-10s mems=%-4s tasks=%s\n" "$g" "${cpus:-?}" "${mems:-?}" "${tasks:-?}"
    fi
done

echo "=== camera processes (per thread) ==="
printf "%-6s %-6s %-26s %-4s %-5s %-18s %-12s %s\n" \
    "PID" "TID" "NAME" "POL" "NICE" "CPUSET" "CPUS_ALLOW" "WCHAN"

found=0
for pdir in /proc/[0-9]*; do
    [ -r "$pdir/comm" ] || continue
    pid=${pdir#/proc/}
    pcomm=$(cat "$pdir/comm" 2>/dev/null)
    cmdline=$(tr '\0' ' ' < "$pdir/cmdline" 2>/dev/null)
    case "$pcomm" in
        mm-qcamera-daem*|talkman-stock-*|talkman-icaros*|talkman-hwjpeg|cameraserver|camera.provider*|android.hardwar*)
            if [ "$pcomm" = "android.hardwar" ]; then
                case "$cmdline" in
                    *camera.provider*) ;;
                    *) continue ;;
                esac
            fi
            ;;
        *)
            continue
            ;;
    esac
    found=1
    # Derive full binary basename (comm truncates at 15 chars, colliding afd/awbd).
    set -- $cmdline
    bin=${1##*/}
    [ -n "$bin" ] || bin="$pcomm"
    case "$cmdline" in
        *windows-awb-front*|*" front"*) bin="${bin}(front)" ;;
        *windows-awb-rear*) bin="${bin}(rear)" ;;
    esac
    for tdir in "$pdir"/task/[0-9]*; do
        [ -r "$tdir/stat" ] || continue
        tid=${tdir##*/}
        tcomm=$(cat "$tdir/comm" 2>/dev/null)
        if [ "$tid" = "$pid" ]; then
            label="$bin"
        else
            label="${bin}:${tcomm}"
        fi
        statline=$(cat "$tdir/stat" 2>/dev/null)
        rest=${statline##*\) }
        # After ") ", field 1 is state (stat field 3), field 17 is nice (stat field 19),
        # field 39 is policy (stat field 41).
        set -- $rest
        nice=${17:-?}
        pol=${39:-?}
        cpuset=$(cat "$tdir/cpuset" 2>/dev/null)
        [ -n "$cpuset" ] || cpuset="?"
        cpus_allow="?"
        if [ -r "$tdir/status" ]; then
            while IFS= read -r line; do
                case "$line" in
                    Cpus_allowed_list:*)
                        cpus_allow=${line#Cpus_allowed_list:}
                        cpus_allow=$(echo "$cpus_allow")
                        break
                        ;;
                esac
            done < "$tdir/status"
        fi
        wchan=$(cat "$tdir/wchan" 2>/dev/null)
        [ -n "$wchan" ] || wchan="-"
        printf "%-6s %-6s %-26s %-4s %-5s %-18s %-12s %s\n" \
            "$pid" "$tid" "$label" "$pol" "$nice" "$cpuset" "$cpus_allow" "$wchan"
    done
done
if [ "$found" -eq 0 ]; then
    echo "(no matching camera processes found)"
fi

echo "=== thermal ==="
tcount=0
for z in /sys/class/thermal/thermal_zone*; do
    [ -r "$z/type" ] && [ -r "$z/temp" ] || continue
    ztype=$(cat "$z/type" 2>/dev/null)
    ztemp=$(cat "$z/temp" 2>/dev/null)
    case "$ztype" in
        msm_therm|quiet_therm|xo_therm*|pm8994_tz|tsens_tz_sensor*|battery|cpu*|gpu*|soc*)
            printf "%-20s %s\n" "$ztype" "$ztemp"
            tcount=$((tcount + 1))
            ;;
    esac
done
if [ "$tcount" -eq 0 ]; then
    for z in /sys/class/thermal/thermal_zone*; do
        [ -r "$z/type" ] && [ -r "$z/temp" ] || continue
        printf "%-20s %s\n" "$(cat "$z/type" 2>/dev/null)" "$(cat "$z/temp" 2>/dev/null)"
    done
fi
