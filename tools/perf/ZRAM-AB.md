# Optional owner build-time zram size experiment (LOS 19.1)

Leave `TALKMAN_ZRAM_SIZE_MIB` unset for the existing behavior.
For an owner-built **eng/userdebug** A/B image, set the build variable before
the normal ROM build (same convention as the existing `TALKMAN_ZRAM_COMP`):

| Value (MiB) | Configured bytes |
|---|---:|
| 896 | 939524096 |
| 1152 | 1207959552 (existing debug fstab) |
| 1536 | 1610612736 |

The selector rejects other values, multiple values, or any nonempty choice in a
`user` build. The original debug and user fstab files remain byte-for-byte
unchanged. All three existing fstab destinations (vendor ETC prebuilt, root
copy and ramdisk copy) select the same source; there is no new destination.
The `user` fstab, recovery fstab, mounting flags, compressor, stream count,
swappiness, LMK and thermal settings are not changed.

Before building an alternative, record and retain the known-good baseline.
Compare separate reversible builds, keeping the compressor and other settings
identical. The LZO default and optional LZ4 setting are still independent of
the size. Inspect the built fstab and verify the actual device state before
interpreting the benchmark. Do not resize or reset an active swap device.
The size is logical swap capacity, not a reservation of that amount of RAM;
the actual compressed pool cost must still be measured.

Use the same phone, app components, temperature and power conditions.
Compare at least five complete matching rounds and app retention, cold starts,
UI p95, direct reclaim, major faults, swap counters, compressed-pool usage and
temperature together. Keep the existing size if there is no reproducible gain
or if the alternative worsens responsiveness. See README.md for benchmark
limitations and the effects of its owner-run A/B workload.

Source-only selection tests (GNU make + Python, no device required):
```
python3 tools/tests/test_zram_fstab_selection.py
```

This checks the actual root/ramdisk copy snippet and prebuilt module selection
with stand-in Android Make includes. It is not a full ROM build, runtime
qualification, or measured performance improvement.
