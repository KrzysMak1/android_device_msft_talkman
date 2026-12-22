Legacy camera daemon runtime compatibility only. The Clark imglib teardown
can join a thread handle that has already been removed. API26+ bionic aborts
on that path; the historic target25 contract returns ESRCH. Constructor
changes the target compatibility only inside mm-qcamera-daemon, using the
real platform setter. Real pthread_create/join remain unchanged; failures
remain errors. It does not change the target level of Android apps, camera
service, audio or any other process. The isolated real-thread test proves
successful join and ESRCH on a stale handle without pretending success.
The vendor daemon has an extra DT_NEEDED for this source-built library;
algorithms in the original imglib binary are not patched. Reproduction:
work/camera-resume-20261104/compat and daemon-dependency-patch.json.

Native HAL1 is additionally preferred for API1 when actually published by
the provider, with persist.camera.talkman.nativehal1=1. Native HAL3 remains
available for API2/manual/RAW. This policy is global, never app-specific.
See the framework CameraService.cpp patch in the checkpoint. It avoids
translating old clients through the failing legacy Camera2Client pipeline.


The kernel reserves G_CTRL(V4L2_CID_PRIVATE_BASE+14) for G_SESSION_ID.
Clark uses the same ID for parameter GET, causing a successful syscall to
return a session number without reading RAW_DIMENSION. The checked bridge
uses+20 for parameter GET only. libmmcamera_interface sends the alias;
patch_getparm_dispatch.py changes one immediate in the pinned MCT GET
comparator (0622a, original092c3525..., patched74965e9b...). SET14, stream
GET19 and query-capability GET7 are unchanged. Pair these files atomically.
The extraction script reapplies the idempotent patch and rejects unknown
donors. No sensor result is synthesized. Actual native dispatch/copyback
fixtures and both real cameras verify the route; the phone kernel is unchanged.

talkman-camera-coordinate-test is an explicitly built, uninstallable native
test executable. It tests the real coordinate mapper using verified Windows
readout invariants, without accessing camera/device nodes or generating images.
Do not add it to PRODUCT_PACKAGES.
