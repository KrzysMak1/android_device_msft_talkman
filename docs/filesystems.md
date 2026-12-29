# Optional EROFS and F2FS builds

Off by default: without these switches the ROM is ext4 as before. **Tested in an x86 emulator only, not on a phone yet.**

| Variable | Effect |
|---|---|
| `TALKMAN_SYSTEM_FS=erofs` | read-only LZ4 EROFS system and vendor (about 1.13 GB instead of 1.79 GB) |
| `TALKMAN_DATA_FS=f2fs` | F2FS user data. **Needs a formatted data partition, all data is lost** |
| `TALKMAN_KERNEL_SOURCE=<dir>` | kernel source with the `TALKMAN_ROM_FS` option |
| `TALKMAN_FS_EXTRA=true` | also quota, v1 file encryption, fs-verity, checksums, EROFS fragments and larger clusters |

Works for eng/userdebug builds. Apply `patches/` first (`build/make`, `system/core`, `external/erofs-utils`).
System and vendor must come from the same build. The recovery must know the same F2FS features as the ROM.
The extra features are not faster: larger clusters and fragments read more from the storage for a random access.
Do not combine EROFS `fragments` and `ztailpacking` without `dedupe`: mkfs.erofs 1.8.4 can write a wrong file.
