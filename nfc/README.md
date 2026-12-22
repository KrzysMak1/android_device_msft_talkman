# Cityman NFC configs

For the optional Talkman build input and its host-only selector check, see [OWNER-BUILD.md](OWNER-BUILD.md).

### Android 17 stack selection

Talkman inherits [the platform NFC package selector](https://github.com/LineageOS/android_build/blob/90d006387398ae6899145e6531a304500cfa0f70/target/product/base_system.mk#L358-L366).
The cp2a release inherits [the ap3a flag selecting `com.android.nfcservices`](https://android.googlesource.com/platform/build/release/+/c85f4aebe46714235599a9bd6430a0fe30c6e8d5/flag_values/ap3a/RELEASE_PACKAGE_NFC_STACK.textproto).
[That APEX contains `NfcNciApex`](https://github.com/LineageOS/android_packages_modules_Nfc/blob/d242f590ed98cad862fb88b063bb91b58e2a2266/apex/Android.bp#L43-L47); [this and standalone `NfcNci`](https://github.com/LineageOS/android_packages_modules_Nfc/blob/d242f590ed98cad862fb88b063bb91b58e2a2266/NfcNci/Android.bp#L66-L110) use the [same app manifest](https://github.com/LineageOS/android_packages_modules_Nfc/blob/d242f590ed98cad862fb88b063bb91b58e2a2266/NfcNci/AndroidManifest.xml#L17-L20).
Do not add a second standalone app in the device product. On a release that selects `NfcNci` instead, the same platform rule installs it.

Run `python3 tools/test-nfc-stack.py --base-system /path/to/build/make/target/product/base_system.mk` to check both Make branches. This verifies package selection, not NFC service startup, tag reads or payments on hardware.

Kernel side lives in `android_kernel_mmo_msm8994` (`lineage-18.1-cityman`):
`nq-nci` binds the PN547 on I²C6 as `/dev/pn547`.

These two files are the userspace half:

| File | Why it differs from the old overlay |
|---|---|
| `libnfc-nxp.conf` | PLL / 19.2 MHz (BBCLK2), NFC-A 106 kbit/s RF block, Classic keys |
| `libnfc-nci.conf` | `LEGACY_MIFARE_READER=1`, Kovio poll `0x77`, presence-check 0 |

NTAG / Type 2 and ISO-DEP (Wallet) work from the kernel alone.
Mifare Classic 1K NDEF needs these configs.

Antenna is the back cover, Qi / center — not the top edge.
Leave extra NFC reader apps closed; two clients on the PN547 can
wedge `com.android.nfc`.
