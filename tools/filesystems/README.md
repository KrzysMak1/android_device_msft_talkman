# Optional filesystem profiles: acceptance prerequisites

Source checkpoint: Device19.1 `03f54edc179f086dbb0e9229e3f7c5023905d43d`, kernel19 `59ee54fdc6968424255488aee4a2076bf9940f70`. The existing ext4 profiles remain the reference. This directory is a host-only check, not a filesystem implementation, boot guarantee, formatter or installer.

## Non-negotiable gates

- Exact selected image type, kernel support (including recovery kernel), fstab type and partition destination agree. Keep the existing partition geometry and default profile. EROFS only for explicitly selected read-only system/vendor images; F2FS only for explicitly selected data. Do not convert an existing volume in place.
- Qualify actual generated images and supported format features with the matching filesystem tools, not merely the filesystem name. On disposable host regular files only, validate image creation/checking, labels/xattrs and image-size budgets. A host-tool check is not a kernel mount/boot test.
- Preserve existing data-encryption and verified-boot configuration per build variant; no security policy changes to facilitate a filesystem. `docs/INSTALL.md` documents that encryption is not working on the baseline, so neither encryption nor equivalent production security can be claimed from these tests.
- `BoardConfig.mk` keeps independently flashed recovery (`BOARD_SKIP_RECOVERY_PATCH := true`). An updated ROM recovery fstab does not replace the TWRP already installed. Actual owner recovery must be independently qualified to read both current and selected formats and safely restore the baseline. A source change is insufficient.
- Qualify full build, OTA/target-files filesystem metadata, image integrity checks and recovery behavior. Cross-filesystem upgrades are not proven safe; owner must maintain verified backups. Do not assume a smaller read-only image automatically increases the data partition.
- Actual phone acceptance requires boot, read/write semantics where applicable, persisted state, reboot, updater/recovery behavior, permissions/labels and existing hardware without regression. Benchmark only after compatibility and data integrity are established.

## Host-only contract check

`fstab_contract.py` accepts two owner-supplied flat text files and an explicit alternative profile. Apply separately to each selected runtime and recovery fstab against its own unchanged baseline. It requires exact removal of recognized ext4-only options, including errors=panic, and the filesystem-check flag for selected EROFS; F2FS retains the existing fs_mgr flags. It confirms the narrow source/target and mount-policy delta, not exhaustive filesystem-specific mount-option support, kernel compatibility, encryption, verified boot, recovery, OTA or runtime. It does not read block devices or invoke external commands. Additional mount-policy changes require separate review, not weakening this fixture.

For the explicit user-build system-only EROFS candidate, `--verified-system-erofs` checks the same system block path, readonly type, and exact correction of the historical `verify=<metadata>` spelling to Android 12L's recognized `verify` flag while retaining `wait`/`first_stage_mount`. This is a separate declaration review, not an activation selector. Actual signed system table/key, selected boot ramdisk, effective first-stage source and live mapping remain mandatory. Historical argument-bearing verification on a selected vendor or other unsupported target is not qualified; no vendor or baseline ext4 row is changed. Do not treat historical baseline text as evidence that verity was active.

`python3 -m unittest -v test_fstab_contract.py` in this directory runs synthetic text tests. No phone or disk image accessed.
