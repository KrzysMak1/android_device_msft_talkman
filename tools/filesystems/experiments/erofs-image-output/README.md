# EROFS target-files image output: review-only prerequisite

This small platform patch targets LineageOS 19.1 build/make at
`ec4184bcd771e59d3d108115507587444697be38`. It is stored here for explicit
review, not in the automatically applied patch series.

The existing EROFS image builder does not create per-file block maps, but
`CreateImage` requests and writes one for system/vendor images. The patch stops
requesting that nonexistent output only for the existing EROFS dispatch.
A pre-existing map path (including a dangling symlink) is rejected before
building a new EROFS image, rather than bundled or deleted. Existing image
short-circuit paths are not changed; prebuilt images still need separate
qualification. Normal ext4 and other filesystem paths remain unchanged.

## Isolated test

Use an already-built local `mkfs.erofs` that supports lz4hc and an exact
build/make checkout. The probe checks the two upstream Git blob identities,
applies the patch only to a temporary copy, then uses the actual source
`CreateImage`, `OutputFile` and `ImagePropFromGlobalDict` functions. It uses
a real neutral EROFS filesystem image and explicitly synthetic ext4 and
metadata-recording boundaries. It does not sign images, read signing keys,
build or flash a ROM, or mount anything.

```sh
python3 test_image_output.py --build-make /path/to/lineage/build/make \
    --mkfs /path/to/mkfs.erofs
```

Append `--baseline` to exercise the unmodified source (expected red).
Local isolated tests: seven cases, stock six failures/errors and one pass,
candidate 7/7. This includes system/vendor ZIP output, directory output,
stale/dangling map rejection, unchanged ext4 output and unchanged forwarded
metadata/size bookkeeping. The EROFS test generator was built from exact
erofs-utils AOSP12L b4b786ca611bc01daeab3a9e40db03885840ee20 with host LZ4;
the test does not assert that Android-specific metadata or signing worked.

## Not a usable EROFS ROM or OTA

Do not change the default filesystem or use this as a flash/install guide.
The full non-A/B OTA parser, actual sparse/raw image and signed verity/FEC
coverage, correct recovery partition mapping, immutable addon.d policy,
legacy recovery/TWRP support, and a complete qualified EROFS kernel driver
are separate, outstanding work. In particular, this patch does **not** make
`m bacon` or OTA installation work with EROFS; it does not skip backup,
integrity checks or signature verification. Existing signed-image and OTA
policies are untouched.
