# Combined owner-only camera review for Talkman 24

The owner-only review bundle combines the optional touch-exposure experiment with ARC output-buffer safety fixes, including LLF preflight, DNG and hardware-JPEG error handling. The public change is documentation only, with no private implementation or derived payload.

Owner retrieval: repository `talkman-private`, branch `experiment/lineage24-owner-camera-review`, directory `lineage24-owner-build-v2/optional/`. Follow `CAMERA_COMBINED_REVIEW.md` to apply the two review patches together at the exact base. The combined ARC patch already includes the standalone LLF preflight from #46; do not apply that separately. The standard owner build lock is unchanged.

Verification: 45/45 source/contract tests on the combined checkout, plus host helper checks with real local file descriptors. Full ROM, renderer and physical camera checks remain outstanding. No default activation.
