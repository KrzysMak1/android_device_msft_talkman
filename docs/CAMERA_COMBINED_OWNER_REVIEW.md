# Combined owner-only camera review for Talkman 24

The owner-only review bundle combines the optional touch-exposure experiment with ARC output-buffer safety fixes, LLF preflight, DNG and hardware-JPEG error handling, fail-closed AEC initialization, AF reset-failure containment, selected worker-build source routing and AWB correspondence after exposure-control transitions. The public change is documentation only, with no private implementation or derived payload.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage24-owner-camera-review`, commit `b4c220c86e9d595c7623a2938d2ab7ee3ce58f11`, directory `lineage24-owner-build-v2/optional/`. Follow `CAMERA_COMBINED_REVIEW.md` and the latest complete `camera-private-combined-awb-generation.patch`, or the delta only on its exact preceding tree. Do not apply earlier patches again. Standard build lock unchanged.

Verification: 66/66 source/contract tests on the exact combined checkout, including neutral host checks for the updated selector and prior transport/build-path tests. Actual owner worker/renderer, full ROM and physical camera checks remain outstanding. No default activation.
