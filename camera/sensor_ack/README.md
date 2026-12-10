# Completed sensor writes

The pinned ARM32 Clark sensor module forwards its ioctl import through tlio0.
The original call, return value and errno are preserved. No additional sensor
ioctl or register write is issued. A confirmed native GET_SENSOR_INFO response
binds mot_imx230/ducati to character-device identity across subsequent opens.
Only the exact current17/8-register exposure layouts are published; failures,
unknown writes, lost identity, power cycles and stale queries invalidate data.
A redundant successful single0104=0 release preserves an existing confirmation,
without refreshing its time or resurrecting invalid data. Only the exact rear
sequential WB pair0b90/0b92 (two2-byte entries) also preserves exposure evidence.
The retained manufacturer imx230_awb_gain source independently identifies these
as separate R/B colour gains;020e exposure DG or any other shape invalidates.
Native ordered write diagnostics are retained in the execution evidence.

This records a kernel-reported completed write, not electrical readback or a
sensor-applied-frame tag. Observation timestamps are userspace monotonic time.
No consumer may claim physical frame correspondence from this record alone.
The original code/rodata/PLT/unwind/data addresses and bytes remain unchanged.
Only the import/dependency and that import's LIBC version requirement change.

Diagnostic persist.camera.talkman.ackdiag=1 enables bounded logcat records.
Normal operation leaves it unset. Producer/getter are available to the global
camera process; calibration and image processing are unchanged by this module.

Build/patch/tests/evidence: work/camera-parity-20261113/full-plan/sensor-ack.

V1 remains72bytes and keeps its32s maximum-age API. New216-byte register query
V2 copies the actual complete table atomically with its confirmed summary,
checks a live current-session device/generation, and preserves the original
completion timestamp even for steady manual exposure longer than32s.

Sensors publish read-only192-byte PROGRAM V3 histories (32 entries); legacy
32-byte gain V1 and48-byte PROGRAM V2 are unchanged. The global AE/WB bridge
matches all136 table bytes, including zero unused entries, and orders the
PROGRAM and completed native write in the current stream. Failed matching
retains the native path. No rounded-gain inversion or hash-only proof is used.
This still does not determine the physical image that used the exposure.
