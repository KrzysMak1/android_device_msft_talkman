# Combined owner-only camera review for Talkman 24

The owner-only review bundle includes optional touch exposure, ARC output safety, LLF, DNG and hardware-JPEG preflight, AEC initialization, AF reset failure containment, worker source routing, AWB correspondence and CAF restore liveness. This public change is documentation only, with no private implementation or derived payload.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage24-owner-camera-review`, commit `ca3ec3cbd9b8b42cdd0b2c58c90d06783ad17462`, directory `lineage24-owner-build-v2/optional/`. Follow `CAMERA_COMBINED_REVIEW.md` and the latest complete `camera-private-combined-af-restore-sof.patch` (or its delta only on the exact preceding tree). Previous complete patches are superseded; standard build lock unchanged.

Verification: 71/71 exact source/contract tests, including the neutral host restore-progress and existing AWB checks. Actual worker/renderer, full ROM and physical focus/image-quality testing remain outstanding. No default activation or native algorithm change.
