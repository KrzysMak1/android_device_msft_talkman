# Owner-only AEC, AF and AWB review (LineageOS 19.1)

The owner-private review patch contains defensive AEC initialization, AF reset-failure containment and CAF restore liveness, and AWB correspondence after exposure-control transitions. Optional composition includes public camera drafts (#37, #39, #45). This public change is documentation only; no private implementation or derived payload is included.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage19-owner-camera-review`, commit `054cddae643df2e1ec6e11a0925d21ab3f3a9990`, directory `lineage19-owner-review/`. Follow latest `CAMERA_AEC_REVIEW.md` and `camera-private-combined-af-restore-sof.patch` for exact standalone or composed base, separate deltas, patch hashes and expected tree. Do not apply earlier patches again or use a different branch without review.

Verification: 22/22 standalone and 34/34 composed source/contract tests, including neutral host restore-progress/AWB checks and the existing real host socket regression. Actual camera/worker, supervised restart, physical focus and full ROM qualification remain outstanding. No target merge or 24 lock change.
