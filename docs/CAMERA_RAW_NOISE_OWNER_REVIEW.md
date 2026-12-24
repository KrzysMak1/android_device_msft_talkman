# Optional owner-only RAW noise-metadata review

The source changes for LineageOS 19.1 and 24 are in the owner's private repository, not in this public PR.

- Repository: `talkman-private`
- Branch: `experiment/lineage-camera-raw-noise-review`
- Commit: `36e882fee765ea2afbc2620ecccf17fc9ffa672c`
- File: `camera-raw-noise-review/README.md`; separate `raw-noise-validity-19.patch` and `raw-noise-validity-24.patch` with exact base and expected tree instructions.

The review avoids producing derived RAW noise metadata from invalid sensitivity while preserving existing numeric ISO forwarding, valid register evidence and current renderer/default behavior. Four neutral source/host tests and 79 scalar checks passed on each actual reviewed source baseline. No actual RAW, APK, ROM, worker or handset was tested; no claim of improved physical optics. The latest 24 public target requires its genuine owner-generated inputs and separate build qualification. This change contains documentation only.
