# Updates without a PC

Every ROM variant (`ext4-microg`, `erofs-f2fs-vanilla`, ...) has its own update list, so a phone only sees the
package of its own variant. `updater/variant.mk` sets the variant when the ROM is built (`TALKMAN_SYSTEM_FS`,
`TALKMAN_DATA_FS`, `TALKMAN_SERVICES=microg|vanilla|gms`; `gms` needs your own `vendor/gapps`).

The Updater reads `talkman-19.1-<variant>.json` from the latest GitHub release of this repository. There is no
release yet, so it reports that nothing was found. Make the lists with `updater/make_updater_json.py`; it refuses
test keys, a different signing key, an older build date and missing variants. Tests: `updater/test_make_updater_json.py`.

Sign releases with your own keys and keep them: recovery and the Updater accept only updates signed with the key of
the installed ROM.

Checked on one phone on 31 December 2026: download, signature check and installation of an ext4 package by the
Updater and TWRP 3.7.0, with user data kept. **Not checked:** updates on EROFS or F2FS.
