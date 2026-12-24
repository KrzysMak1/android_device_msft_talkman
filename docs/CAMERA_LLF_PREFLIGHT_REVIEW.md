# LLF preflight review for Talkman 24

A defensive owner-only patch checks for the optional LLF renderer before altering the input or output. The public change is documentation only; no implementation or owner-derived payload is included. The ordinary reference JPEG remains the application's fallback when LLF cannot run.

Owner retrieval: private repository `talkman-private`, branch `experiment/lineage24-owner-llf-preflight`, file `lineage24-owner-build-v2/optional/llf-preflight.patch`; companion `LLF_PREFLIGHT_REVIEW.md` gives the exact base and qualification instructions.

Status: 26 source/regression tests passed. No renderer is bundled or activated; actual LLF, camera and ROM qualification remain outstanding. Standard build lock unchanged.
