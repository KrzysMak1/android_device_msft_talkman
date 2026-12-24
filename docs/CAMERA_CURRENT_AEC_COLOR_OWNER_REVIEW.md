# Optional owner-only current AEC and front gain coherence review

Private repository `talkman-private`, branch `experiment/camera-parallel-current-review`, commit `233a0499d3fbc552dea77bec0f6bcb2e97f71a29`, directory `camera-parallel-review/` and `README.md`. Separate AEC context lifetime and front gain coherence patches for 19.1/current24 with exact base and expected tree instructions. No implementation or derived payload included in this public note.

AEC host/source tests 5/5 for each current baseline; front gain tests 3/3 including 132098 neutral scalar/interleaving cases and ARM32 compile-only proof. The narrow corrections preserve existing native behavior, numeric gain values, tuning and defaults. No actual renderer, full ROM or handset/optical parity test. Current 24 requires genuine owner-generated CPP inputs and separate build qualification. Do not reapply historical merged patches to the current 19.1 branch.
