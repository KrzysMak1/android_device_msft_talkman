# Android 17 R1: ordinary file-copy fallback on the legacy kernel

The selected `frameworks/native@2366c0f273df2d37a667e96c1c267d3459bf4568`
implements `copy_simple_file` in `cmds/installd/utils.cpp`. Its loop directly
calls `copy_file_range` through the selected Bionic syscall wrapper; the
Talkman 3.10 public hardware aggregate (`19b358780d40318dea7ed0511b7ab991c6571622`)
has no implementation at the canonical ARM64 or AArch32 syscall slots.
The caller in `InstalldNativeService.cpp` copies regular files through
already-open descriptors; without the syscall a nonempty copy fails.
This is a specific data-copy feature, not a boot gate or complete syscall
backport.

The local setup patch keeps the native fast path and existing checks and
metadata handling. It falls back only to a bounded explicit-offset ordinary
read/write loop after the first `ENOSYS` before any bytes have transferred.
It rechecks the existing descriptors for regular, distinct files and the
caller's expected access modes. It never falls back from other errors,
never opens a new path or alters credentials, flags, access admission,
permissions, ownership handling, or restorecon. Short reads/writes and EINTR
are handled; offsets and existing EOF behavior are preserved. An ordinary
buffered copy may allocate holes rather than preserve a sparse layout.

Host tests extract the actual function and use neutral temporary files,
simulated syscall results, and non-operating metadata callbacks. Run:

```sh
TALKMAN_TEST_NATIVE_GIT=/path/to/pinned/frameworks/native \
python3 -m unittest discover -s manifests/tests -p test_installd_copy_fallback.py
```

This does not establish a successful ROM build, an installed `installd`,
a working app migration on the phone, or stock Android 17 compliance.
