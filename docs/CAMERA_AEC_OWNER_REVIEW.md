# Owner-only AEC and AF review (LineageOS 19.1)

The owner-private review patch contains defensive AEC initialization and AF reset-failure containment, with optional test composition including the existing public camera drafts (#37, #39, #45). This public change is documentation only; no private implementation or derived payload is included.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage19-owner-camera-review`, directory `lineage19-owner-review/`. Follow the latest `CAMERA_AEC_REVIEW.md` for exact standalone or composed review base, patch hashes and expected tree. Updated complete patch supersedes the earlier AEC-only patch. Do not apply to a different branch without review.

Verification: 13/13 standalone and 25/25 composed source/contract tests, including the existing real host socket regression. Actual camera/worker, supervised restart and full ROM qualification remain outstanding. No target merge or 24 lock change.
