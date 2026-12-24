# Touch exposure review for Talkman 24

The experimental touch-exposure port derived from the scope of PR #35 is retained as an owner-only review patch, not part of this public change. It is intentionally not included in the normal test aggregate or default owner build.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage24-owner-touch-roi-v3`, file `lineage24-owner-build-v2/optional/touch-roi-v3.patch`; companion `TOUCH_ROI_REVIEW.md` contains the exact base and qualification instructions. This note contains no private implementation or derived payload.

Status: 33 source/regression tests passed, with additional host helper and transport-layout checks. Actual camera/application and full ROM qualification remain outstanding. Do not activate it in a default build until reviewed.
