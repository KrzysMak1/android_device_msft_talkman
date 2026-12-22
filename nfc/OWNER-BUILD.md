# Optional local PN547 library

Normal builds do **not** add `libpn547_fw` to the product. This option is only
for an operator who already has a trusted, device-matched source for that
library and knows the bitness of the process that loads the legacy NFC HAL.
Do not infer that ABI merely from the phone's 64-bit CPU. If either the source
or the ABI is uncertain, leave the option off.

The local input slot is `nfc/src/owner-local/libpn547_fw.c`, relative to this
device tree. Opt in by placing exactly one empty marker, `enable-32` or
`enable-64`, beside that source. This entire directory is git-ignored; do not
publish its contents or build outputs. Markers and source must be local regular
files, not links. Remove the marker to opt out. Use a fresh product output
directory when changing modes so a previous image cannot be mistaken for a
fresh selection.

Opt-in selects that source, never the tracked source, and requests only the
chosen ABI at `/vendor/firmware/libpn547_fw.so`. The legacy PN547 HAL default is
[`/system/vendor/firmware/libpn547_fw.so`](https://android.googlesource.com/platform/external/libnfc-nci/+/121096a3511ea4ac559dea3ef7d39f0df00c97a6%5E%21/).
Opt-in does not change HAL selection or NFC configuration. The selector only
checks input presence and ambiguity, not payload authenticity, ABI compatibility
or hardware function. Verify your source independently, then check the
installed product artifact before considering a handset test.

Run `python3 tools/check-pn547-selection.py` from the device tree to exercise
the Make selection with empty filenames in a temporary directory. This check
does not read a firmware input, compile a library or use a phone.
