# Adopted volume readiness — source-only experiment for LineageOS 24

The LineageOS 19.1 v27 handset report (`46722fd04b3f97a0d98a4288b73080f0adc34dd7`, `changes.md`, 2026-12-23) describes app-start crashes while an adopted microSD is checked and prepared. The matching 19.1 vold patch avoids exposing the final `/mnt/expand/<uuid>` mount point during the filesystem check. The pinned 24 vold still creates this directory before checking the filesystem.

This draft contains a real R1 adaptation for **system/vold only**, based on LineageOS `98ced3cebfbd68ac216f0ed2a13e450fe237363c`, `model/PrivateVolume.cpp` (original SHA256 `12d9e39a244545e857d5cf141e55b06ab5fbfc89dca7dcd0ddcee3c7bd0fb970`; post-patch SHA256 `3b728ca3ced1b607cd9439457a3e8fa8c81857e53ea68307a97a0fbe2f05a10b`). ext4 uses a fresh private temporary directory outside the enumeration, checks it using the existing filesystem routine, then requires successful cleanup before creating the final mount point. F2FS checks before creating the final point. The existing final mount inputs, owners/modes, restorecon and data preparation remain unchanged. No security policy/permission changes. Temporary-directory failure, filesystem-check failure and unsuccessful cleanup fail closed with the existing I/O error convention.

The unique check directory avoids reusing a stale earlier check directory; failure to remove it prevents continuing into a second mount. This is an adaptation of the owner's tested 19.1 approach, **not** a claim of the same device behavior on 24.

**Do not enable/apply this patch in a normal product setup yet.** The owner-tested 19.1 fix also depends on three upstream `fs/pnode.c` fixes and a Zygote patch. Current R1 Zygote already waits for `user` and `user_de`, but it re-enumerates volumes at relabel and has separate SDK sandbox CE/DE isolation. Those current isolation and relabel contracts need separate review before activation; no change to them is included. No changes were made to setup scripts, policy, permissions, production mount handling or installed images. Do not copy 19.1 Zygote code blindly. Confirm the selected kernel source and existing R1 SELinux path/label contract first.

## Offline verification

Read-only patch check against the exact upstream vold checkout:

```sh
git -C /path/to/lineage-24/system/vold apply --check /path/to/PrivateVolume-r1.patch
```

The host test extracts only `PrivateVolume::doMount()` from a supplied source file and compiles it in a fixture that records ordinary metadata events. All mount/check/directory operations in the fixture are in-memory records, never real operations. Run the test against an isolated copy of the exact source before and after the patch:

```sh
python3 test-readiness.py /path/to/PrivateVolume.cpp
```

Baseline 1/14, candidate 14/14 (GCC UBSan). This covers success/repaired checks, unique temporary-directory failure, failed check/cleanup/prepare, final mount failure, unsupported format and metadata error, while preserving expected final operation ordering. Actual extracted source also compiled into two ARM64 and two ARM32 relocatable objects using the pinned Android R1 Clang r596125 and real Bionic/libc++ headers, with external declarations only. It is not a full vold DSO build, actual mount, app-start, Android ROM or device test. No production activation is implied.
