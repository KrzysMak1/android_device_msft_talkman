# Owner-only AEC, AF and AWB review (LineageOS 19.1)

The owner-private review patch contains defensive AEC initialization, AF reset-failure containment and AWB correspondence after exposure-control transitions, with optional test composition including the existing public camera drafts (#37, #39, #45). This public change is documentation only; no private implementation or derived payload is included.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage19-owner-camera-review`, commit `d84177c9bbabeea0b65d4a62d2fbc40cfcc17fe4`, directory `lineage19-owner-review/`. Follow latest `CAMERA_AEC_REVIEW.md` and `aec-af-awb-private-combined.patch` for exact standalone or composed review base, patch hashes and expected tree. Do not apply the earlier patches again or use a different branch without review.

Verification: 17/17 standalone and 29/29 composed source/contract tests, including the neutral host selector checks and existing real host socket regression. Actual camera/worker, supervised restart and full ROM qualification remain outstanding. No target merge or 24 lock change.
