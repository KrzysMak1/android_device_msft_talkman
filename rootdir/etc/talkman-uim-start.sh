#!/vendor/bin/sh
# Real single-slot USIM activation, Subscription OK and NAS primary radio mask.
# Runs alongside RIL so Android can show PIN prompts while initialization waits.
# Never supplies PIN/PUK, changes NV, fabricates card state or steals callbacks.
export PATH=/vendor/bin:$PATH
setprop sys.talkman.usim_init pending
attempt=0
read task_uptime task_unused </proc/uptime
task_started=${task_uptime%%.*}
while [ "$attempt" -lt 45 ]; do
    read task_uptime task_unused </proc/uptime
    if [ "$((${task_uptime%%.*} - task_started))" -ge 120 ]; then
        break
    fi
    if /vendor/bin/talkman-uim-activate --boot >/dev/null 2>&1; then
        setprop sys.talkman.usim_init done
        exit 0
    fi
    attempt=$((attempt + 1))
    sleep 2
done
setprop sys.talkman.usim_init timeout
exit 1
