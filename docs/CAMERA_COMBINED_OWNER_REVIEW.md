# Combined owner-only camera review for Talkman 24

The owner-only review bundle combines the optional touch-exposure experiment with ARC output-buffer safety fixes, including LLF preflight, DNG and hardware-JPEG error handling, fail-closed AEC initialization and AF reset-failure containment. The public change is documentation only, with no private implementation or derived payload.

Owner retrieval: repository `talkman-private`, branch `experiment/lineage24-owner-camera-review`, directory `lineage24-owner-build-v2/optional/`. Follow the latest `CAMERA_COMBINED_REVIEW.md` to apply the complete review patch at the exact base. The updated combined patch supersedes previous separate patches; do not apply them again. The standard owner build lock is unchanged.

Verification: 58/58 source/contract tests on the combined checkout, plus host helper and transport-layout checks. Full ROM, renderer, actual restart and physical camera checks remain outstanding. No default activation.
