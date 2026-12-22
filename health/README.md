# Talkman fuel-gauge reporting

The stock Health 2.1 service and all charger behavior stay in place. Its
passthrough implementation adds only the design-capacity reading for the BV-T5E
pack. The regular `battery` supply has no design-capacity attribute; the
separate `bms` supply is not discovered as a battery by Android. In
[`qpnp-fg.c`](https://github.com/KrzysMak1/android_kernel_mmo_msm8994/blob/8acdafb525f38e5f7d60f9faf6bdc116049c174f/drivers/power/qpnp-fg.c)
`charge_full_design` returns the profile capacity in µAh. It is not a measurement
of wear or remaining charge.

A valid stock reading wins. With a present pack and no valid stock reading,
the HAL tries `/sys/class/power_supply/bms/charge_full_design`. As on the
[19.1 Talkman baseline](https://github.com/KrzysMak1/android_device_msft_talkman/blob/f076a41f20280b1245ff5394fb38c4a926066720/health/HealthImpl.cpp),
the fallback must be within 20% of 3,000,000 µAh. An absent battery, unreadable
file, malformed number or out-of-range value reports zero (unknown), never a
hardcoded estimate. This does not expose the driver’s per-bucket cycle count as
a pack cycle count, or reinterpret its learning accumulator as remaining energy.

Host regression: `sh health/tests/run.sh` (C++17; temporary files only).
For a synced Android tree, use the normal Talkman lunch target and build
`m android.hardware.health@2.1-impl-talkman android.hardware.health@2.1-service`.
A successful host regression is not a service, device or charging test.
