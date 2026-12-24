# Owner-only ARC/HWJPEG buffer separation review

A reviewed source candidate and regression test are available in the owner's private camera review branch at `camera-parallel-review/round12-arcfd/README-short24.md` (commit `ba2d09fae9388de6d7170dd501ecd745c2502177`). This PR is documentation only, not the implementation or test.

The review covers independent input/output descriptor identity and error cleanup, preserving existing image-processing routes and prior rejection behavior. The actual extracted source branch was tested with neutral file descriptors and a test-only renderer stand-in, including a regression for loss of input data. 102 and 105 selected source/host checks (two alternative short projections) passed. These checks do not prove actual hardware JPEG, native rendering, a full ROM build, or physical image quality. Apply only the exact corresponding owner-only source delta.
