# Talkman offline storage measurement

The selected LineageOS 19.1 init (device commit 03f54edc) sets eMMC
`noop`, read-ahead 128 KiB and I/O accounting on during boot, then
`cfq`, slice_idle 0, read-ahead 2048 KiB and I/O accounting off in the
later fs tuning action. The kernel supports multiple schedulers. There is
no current comparable measurement proving a different setting is better.

This standalone tool summarizes pre-existing text snapshots of
`/proc/diskstats` from the exact selected Linux 3.10 format. It runs only
on the host, with Python standard library. It does not collect data,
access ADB, run a benchmark, mount/unmount media, change any setting,
write the phone, or touch filesystem contents. No production config
changes are included. The caller must know actual accounting was enabled
for the entire window; ordinary post-boot snapshots may not be usable.

    python3 disk_window.py before.txt after.txt --device mmcblk0 --seconds 10.2 --iostats-enabled-throughout

The input files must describe the same physical device, same boot,
same card if removable, and an accurately timed monotonic interval,
with no I/O in flight at the boundaries. The same major/minor does
not prove a card or boot has not changed. The tool rejects missing or
duplicate device rows, malformed fields, mismatched IDs, counter
decreases, and active I/O at the boundaries. Reset/wrap intervals
are intentionally excluded rather than guessed. Linux 3.10 diskstats
sectors are 512 bytes, not necessarily the device logical sector size.

The output includes read/write IOPS, MiB/s, mean per-I/O milliseconds,
busy percent and mean queue depth. Null latency means no completed I/O.
An interval with no completions provides no evidence of throughput or
latency improvement. This is aggregate block-layer activity, not file
or app attribution, percentiles, flash durability, cache hit rate or
a direct measurement of app performance. Never add parent and partition
or device-mapper counters; that would double-count activity.

Before considering a tuning change, compare at least three matched
windows on each setting, alternate order, keep workload, temperature,
charging, card, free space and other settings constant. Repeat another
day if the results overlap. Assess latency and throughput together,
especially during camera save and concurrent app activity. Use
`tools/perf` for existing app/frame measurements and record the actual
scheduler/read-ahead and accounting state separately. Do not infer a
storage setting from a single window or disable write barriers,
encryption or other existing durability settings.

Tests (synthetic text only):

    python3 -m unittest -v test_disk_window

Host tests are not a handset benchmark.
