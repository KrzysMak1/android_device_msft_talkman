#!/vendor/bin/sh
# Talkman E7 (LUKA 29): applies the persist.vendor.camera.talkman.re16.* props to the Hill flash kernel
# parameters (variant kernel TALKMAN_HILL_FLASH=1).  Started by talkman-hill-flash.rc when
#   persist.vendor.camera.talkman.re16.hillflash=1   (boot / change)   or   ...re16.hillapply=1
# Does nothing (exit 0) without the variant kernel or with hillflash!=1.
# Order matters: stage 0 -> NVM read -> table -> parameters -> stage LAST (nothing may light before).
P=persist.vendor.camera.talkman.re16
M=/sys/module/msm_flash/parameters
H=/sys/module/hill/parameters
LOCK=/dev/talkman-hill-setup.lock
export PATH=/vendor/bin:$PATH
L() { log -t talkman-hill "$*"; }
get() { v=$(getprop $P.$1); if [ -n "$v" ]; then echo "$v"; else echo "$2"; fi; }
put() { [ -e "$2" ] && echo "$1" > "$2" 2>/dev/null || L "cannot write $1 to $2"; }
nvm_power_up() { case "$1" in "02=50 03=50 04=50 "*" 08=a0 "*|"02=50 03=50 04=50 "*" 08=03 "*) return 0 ;; esac; return 1; }

[ "$(get hillflash 0)" = 1 ] || exit 0
[ -e $M/hill_stage ] || { L "variant kernel absent: no $M/hill_stage"; exit 0; }
mkdir $LOCK 2>/dev/null || { L "another instance is running"; exit 0; }
trap 'rmdir $LOCK' EXIT
[ "$(get hillapply 0)" = 1 ] && setprop $P.hillapply 0

# 1. nothing may be lit while we configure
put 0 $M/hill_stage
put 0 $M/hill_win_mode
A=/sys/class/leds/flash-torch/hill_sensor_arm
sensor=$(get flashesensor 0)
photo=$(get flashphoto 0)
[ "$photo" = 1 ] || photo=0
# NOT 1:1 with Windows. One owner, synchronous evidence, tested setting only.
if [ "$photo" = 1 ]; then
    [ "$(cat "$M/hill_stage")" = 0 ] && [ "$sensor" = 1 ] &&
        [ "$(get flashcap 150)" = 50 ] && [ "$(get flashreqnvm 1)" = 1 ] &&
        [ "$(get flashms 8)" = 8 ] && [ "$(get flashsof 0)" = 0 ] &&
        [ -r "$M/hill_photo_result" ] && [ -w "$M/hill_flashphoto" ] || {
            L "flashphoto needs L2, 50 mA, 8 ms, flashsof=0 and photo kernel"
            exit 1
        }
fi
if [ -e "$M/hill_win_sensor" ]; then
    echo 0 > "$M/hill_win_sensor" || exit 1
    [ ! -e "$A" ] || echo 0 > "$A" || exit 1
    [ ! -e "$M/hill_flashphoto" ] || echo "$photo" > "$M/hill_flashphoto" || exit 1
elif [ "$sensor" = 1 ]; then
    L "missing sensor driver, keeping stage 0"
    exit 1
fi

# 2. NVM (Windows reads it at every start, in power-up state; hill_stage must be 0)
# One good read per boot is enough: later the torch leaves its level in 02..04 and a new read would
# be refused, which also drops the NVM that the driver already has.
case "$(cat $M/hill_win_status 2>/dev/null)" in *" nvm_state=1 "*) have=1 ;; *) have=0 ;; esac
if [ "$(get hillnvm 1)" = 1 ] && [ -e $M/hill_nvm_dump ] && [ $have = 0 ]; then
    if ! echo 1 > $M/hill_nvm_dump 2>/dev/null; then
        # The part powers up with 02..04=0x50, unlit, and Windows reads the NVM in that state. The
        # driver refuses any non-zero level, so override it for exactly this state and one read.
        # Lit parts (08 & 7 = 6 or 7) stay refused by the driver even then.
        r=$(cat $M/hill_win_regs 2>/dev/null)
        if nvm_power_up "$r"; then
            L "nvm: power-up state, reading ($r)"
            put 1 $M/hill_nvm_force
            echo 1 > $M/hill_nvm_dump 2>/dev/null || L "hill_nvm_dump failed"
            put 0 $M/hill_nvm_force
        else
            L "hill_nvm_dump failed ($r)"
        fi
    fi
    L "nvm: $(cut -c1-40 $M/hill_nvm 2>/dev/null)"
fi

# 3. B table (generated on the PC from this unit's own NVM dump, not part of this repository; the kernel validates it)
T=$(get flashtable /data/vendor/camera/hill_btable.txt)
if [ -r "$T" ]; then
    cat "$T" > $M/hill_win_table 2>/dev/null && L "table loaded from $T" || L "table REJECTED by the kernel ($T)"
else
    L "no table file $T (flash profile stays denied)"
fi

# 4. parameters (defaults = the safe ones)
put "$(get flashcap 150)" $M/flash_cap_ma_total
put "$(get flashms 8)" $M/hill_win_ms
put "$(get torchwin 1)" $M/hill_win_torch_level
put "$(get flashprime 1)" $M/hill_win_prime
put "$(get flashsof 0)" $M/flash_sof_sync
put "$(get torchmax 1)" $H/max_level
put "$(get flashreqnvm 1)" $M/hill_win_require_nvm
a=$(get flashack "")
[ -n "$a" ] && put "$a" $M/hill_win_ack
put "$(get flashmode 0)" $M/hill_win_mode
# The target selects a table row. Only the L2 LED attribute may arm a shot.
chmod 0666 $M/hill_win_target 2>/dev/null

# L1: ueventd owns coldplug. Reapply after every setup as well. Never
# change brightness here and never grant group write if chown failed.
B=/sys/class/leds/flash-torch/brightness
if [ -e "$B" ]; then
    chown system:camera "$B" && chmod 0660 "$B" || L "cannot set torch ownership/mode"
    restorecon "$B" || L "cannot restore torch label"
fi

if [ "$sensor" = 1 ]; then
    [ -e "$A" ] && chown system:camera "$A" && chmod 0220 "$A" &&
        restorecon "$A" && echo 1 > "$M/hill_win_sensor" || {
            L "sensor setup failed, keeping stage 0"
            exit 1
        }
fi

# 5. stage LAST: 1 = torch (tile) only; 2 = flash too (procedure step)
if [ "$photo" = 1 ]; then
    [ "$(cat "$M/flash_cap_ma_total")" = 50 ] &&
        [ "$(cat "$M/hill_win_ms")" = 8 ] &&
        [ "$(cat "$M/flash_sof_sync")" = 0 ] &&
        [ "$(cat "$M/hill_win_require_nvm")" = 1 ] &&
        [ "$(cat "$M/hill_flashphoto")" = 1 ] || {
            L "flashphoto readback failed, keeping stage 0"
            exit 1
        }
fi
put "$(get hillstage 1)" $M/hill_stage
L "applied: stage=$(cat $M/hill_stage) mode=$(cat $M/hill_win_mode) $(cat $M/hill_win_status 2>/dev/null)"
exit 0
