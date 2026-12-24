# Owner-only AEC initialization review (LineageOS 19.1)

The owner-private review patch contains a defensive AEC initialization guard and optional test composition with the three existing public camera drafts (#37, #39, #45). This public change is documentation only; no private implementation or derived payload is included.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage19-owner-camera-review`, directory `lineage19-owner-review/`. Follow `CAMERA_AEC_REVIEW.md` for exact standalone or composed review base, patch hashes and expected tree. Do not apply to a different branch without review.

Verification: 8/8 standalone and 20/20 composed source/contract tests, including the existing real host socket regression. Actual camera/worker and full ROM qualification remain outstanding. No target merge or 24 lock change.
