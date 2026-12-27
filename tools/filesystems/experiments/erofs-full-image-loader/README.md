# EROFS static non-A/B full-image loader (review only)

This is an experimental platform patch for exact LineageOS 19.1
build/make `ec4184bcd771e59d3d108115507587444697be38`. Review it with the
image-output prerequisite in Device #94. It is not automatically applied.
Do not use it to generate or install an owner/device OTA yet.

## What this source path does

* Requires matching explicit EROFS system/vendor image metadata and recovery
  fstab on a static, non-A/B, non-AVB layout. With the existing full OTA
  path, each EROFS partition must declare legacy verity and a matching
  named block device; an unverified vendor is deliberately unsupported.
* Rejects EROFS incremental updates, enabled mutable addon.d backup/restore,
  unsigned OTA mode, missing post-install verification, device-specific
  replacement of its validated block diff, and stale per-file block maps.
  It never switches off backup, signing or verification.
* Compares the extracted image byte-for-byte to its unique ZIP member, uses
  actual `simg2img` for sparse inputs (with declared capacity bounds), checks
  the raw EROFS magic and extent, and uses the existing raw `FileImage` and
  full-block diff. The declared verified partition extent must be complete;
  it does not pad or truncate already-produced signed bytes.
* Leaves the ordinary ext4 full-image path and the existing verification and
  signing routines unchanged. The loader's metadata/magic/extent checks are
  **not** themselves cryptographic signature verification.

## Read-only synthetic fixture test

Use the exact unmodified source tree and genuine already-built native tools.
The script verifies upstream file hashes, copies the required sources into a
temporary tree and applies the review patch there only. Supply a small,
neutral raw/sparse EROFS pair with identical expanded bytes. Nothing is
mounted or flashed, and no OTA generator/updater is invoked.

```sh
python3 test_portable_loader.py --build-make /path/to/lineage/build/make \
    --neutral-raw /path/to/neutral.raw.img --neutral-sparse /path/to/neutral.sparse.img \
    --simg2img /path/to/simg2img
```

For the separate synthetic signed-image test, additionally supply all four of:
`--synthetic-signed-raw`, `--synthetic-signed-sparse`,
`--synthetic-verity-verifier` and `--synthetic-public-key` (public mincrypt
key from a disposable fixture, never owner signing keys).

Local evidence: 23/23 neutral/route tests passed. Real 2 MiB synthetic
Android 12L legacy V1/FEC images (raw and sparse) passed the native verifier,
then official BlockImageDiff full transfer reconstructed all 512 blocks
exactly, including tree/metadata/FEC; reconstructed raw passed the native
verifier as well. A separate 256 KiB single-level tree fixture was rejected
by the unchanged native verifier; that failure remains unresolved for such
small images. The larger fixture deliberately uses a fixture-only table
device path; it says nothing about an owner's actual signed table.

## Remaining activation gates

The selected kernel EROFS driver, real owner signed-image parameters/table
device, full ROM and recovery block updater (including independently flashed
TWRP), secure rollback and immutable add-on strategy still need qualification.
Do not weaken the existing legacy verification or replace/remove mutable
add-ons silently. This is source and host-tool evidence, not a supported
installation path, and the original ext4 configuration remains unchanged.
