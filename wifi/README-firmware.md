# QCA6174 firmware for the current Talkman port

The running chip identifies as QCA6174_REV3_2. The host driver is 4.0.11.144,
with WMI TLV and HTT TLV. The old native firmware 4.3.1.60 caused a real MPSS
assertion in `coex_qmb.c:230` when LTE and Wi-Fi were active simultaneously.

The hardware-tested replacement is `WLAN.RM.4.4.1-00309-` from the QCA6174
hw3.0 firmware API6 package in the official linux-firmware repository. Its
metadata identifies WMI operation version4 (TLV) and HTT operation version3
(TLV). The running driver reports firmware4.4.1.309.

The original package and its redistribution terms are kept in
`firmware-reference/`; `extract-all.sh` uses that file by default. The exact SHA256 is pinned by
`extract-verified-firmware.py`. To reproduce the two source payloads, run:

```
python device/msft/talkman/wifi/extract-verified-firmware.py \
  --package device/msft/talkman/wifi/firmware-reference/firmware-6.bin \
  --output vendor/msft/talkman/proprietary/vendor/firmware
```

This extracts only native BMI SGMT firmware and OTP payloads, after checking
the complete package hash, version, bounds and protocol ABI. It does not
change board data, calibration, MAC provisioning, modem firmware or NV.
The vendor makefile already copies these two native files to `/vendor/firmware`.

The phone's own Windows driver ships a different `qwlan30.bin`
(`Windows\System32\Drivers\qwlan30.bin`, 1068368 bytes, SHA-256
`3b7e5f8279ac3ae9f2abd9ebc4265da1dda57cc5fc2464d5f4d0806d89e575ba`): a single-binary
container, not the split-loader input. Its four entries include mission OTP/firmware and
separate UTF test entries. The UTF entries must not be installed as mission firmware. The
Windows mission payloads were tried and rolled back because automatic Wi-Fi connectivity
failed with this Android host driver. That container (and the Windows `bdwlan30.bin`, 8124 bytes,
SHA-256 `53016024e0311024fa661cf10c607370e2ce296f350d487429dc402562f7b395`) is not part of this
repository and the build does not use it. `bdwlan30.bin` (board data) comes from
the Nexus 5X image, the Bluetooth `rampatch_tlv_3.2.tlv` / `nvm_tlv_3.2.bin` from the Clark
files; `extract/extract-all.sh` collects all of them (see `docs/EXTRACT.md`).
`WCNSS_cfg.dat` is the Qualcomm default of the Nexus 5X image (`system.img`,
`/etc/firmware/wlan/qca_cld/WCNSS_cfg.dat`); the script puts it into this directory.

Verified on the development phone: simultaneous LTE and connected Wi-Fi without
the former modem assertion, including a normal reboot with automatic real USIM
activation, LTE registration and Wi-Fi connection while the screen was dozing.
Two complete subsequent screen-off/wake and routing checks passed. Default HTTP
traffic uses Wi-Fi; after disabling Wi-Fi it uses LTE; re-enabling Wi-Fi restores
the Wi-Fi default. A real `NET_CAPABILITY_MMS` request obtains a cellular bearer
while Wi-Fi remains the default. This also passed with mobile-data-always-on
disabled, avoiding a persistent ordinary cellular Internet bearer during Wi-Fi.
No MMS message was sent. One earlier wake attempt encountered a rejected Wi-Fi
roam and automatically reconnected; it did not restart the modem or Android.
Bounded observations and remaining long-term validation limits are recorded in
`<workspace>/archiwum/telefonia/wyniki/lte-wifi-checkpoint-20261101/RAPORT.md` in the main workspace.
