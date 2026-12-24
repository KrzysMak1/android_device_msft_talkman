# Owner-only front tone shadow diagnostic review

A separate source-only diagnostic review is available in the owner's private camera review branch at `camera-parallel-review/experimental-front-tone-diag/README.md` (commit `f058b7292c822553fb9d64d7b0d834ba11a20e81`). This PR is documentation only, not implementation or tests.

The review covers admission of an existing kind of valid front camera request to an explicitly enabled shadow diagnostic, with the live path disabled. It leaves the live publication and existing image processing unchanged. Actual extracted source gate tests covered 24,576 neutral states, and the selected source/host suite passed 160 checks. No actual original table/math, native worker, ROM, camera behavior or physical parity is claimed. The option remains separate and off by default.
