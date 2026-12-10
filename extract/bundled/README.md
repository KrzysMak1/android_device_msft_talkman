# Bundled files from the community ROM

These 6 files are shipped in this repository because no other source for them is known.

| File | What it is |
|---|---|
| `priv-app/CNEService/CNEService.apk` | Qualcomm Connectivity Engine service |
| `priv-app/atfwd/atfwd.apk` | Qualcomm AT command forwarding |
| `priv-app/qcrilmsgtunnel/qcrilmsgtunnel.apk` | Qualcomm RIL message tunnel |
| `vendor/app/datastatusnotification/datastatusnotification.apk` | Qualcomm data status notification |
| `vendor/lib/libtime_genoff.so`, `vendor/lib64/libtime_genoff.so` | Qualcomm time-of-day offset library |

**Origin.** Copied unchanged from the earlier unofficial community build
`lineage-18.1-20260522-UNOFFICIAL-talkman.zip` (LineageOS 18.1 for Lumia 950, XDA thread
https://xdaforums.com/t/rom-unofficial-lineageos-18-1-for-lumia-950-talkman.4689984/).
The apps there are de-odexed. They are Qualcomm software; the original build they come from
was not identified (they are not byte-identical to the Nexus 5X `OPM3.171019.014` image).

**Copyright.** Qualcomm Technologies, Inc. All rights remain with the owner. They are included
only so that the ROM can be built; if you are the rights holder and want them removed, open an
issue and they will be replaced with extraction instructions.

`extract-all.sh` copies them into `vendor/msft/talkman/proprietary/` and checks their SHA-256
like every other file.
