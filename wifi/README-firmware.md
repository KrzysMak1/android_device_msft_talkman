# QCA6174 firmware for the current Talkman port

The running chip identifies as QCA6174_REV3_2. The host driver is 4.0.11.144,
with WMI TLV and HTT TLV. The old native firmware 4.3.1.60 caused a real MPSS
assertion in `coex_qmb.c:230` when LTE and Wi-Fi were active simultaneously.

The hardware-tested replacement is `WLAN.RM.4.4.1-00309-` from the QCA6174
hw3.0 firmware API6 package in the official linux-firmware repository. Its
metadata identifies WMI operation version4 (TLV) and HTT operation version3
(TLV). The running driver reports firmware4.4.1.309.

The original package and its redistribution terms are preserved in
`firmware-reference/`. The exact SHA256 is pinned by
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

The `qwlan30.bin` directly in this device directory is the preserved original
Windows **single-binary container**, not the active split-loader input. Its
four entries include mission OTP/firmware and separate UTF test entries.
The UTF entries must not be installed as mission firmware. The Windows mission
payloads were tried and rolled back because automatic Wi-Fi connectivity failed
with this Android host driver.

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
