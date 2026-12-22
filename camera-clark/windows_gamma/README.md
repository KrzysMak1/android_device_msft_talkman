# Original Windows temporal gamma

Global 32-bit camera path for both RM-1104 owner-calibrated sensors. Original
482848 owner-DCC/NVM conversion, 48bab8/48bba8 temporal adapter, 48f41c public16
and SoC251 4810f0 VFE12 generator execute in the authenticated math worker.
Neither a byte-left-shift approximation nor Android pow is used for this math.

The AWB bridge owns an independent gamma socket/state. Real BG/BHIST statistics
are normalized by the original normalizer without advancing or unlocking AWB.
The native ISP44 hook uses the original hardware packer and real DMI queue.
Math/socket/file diagnostics never execute on MCT. Source age, session, current
AG/DG, original AE generation, ordinary controls and native ABI are guarded.
Unsupported, stale, manual, flash or EV-nonzero paths keep native processing.

The old native AEC gamma latch performs three writes, then skips metadata. The
bridge fills an empty public curve only from a successfully queued native DMI,
with native channel ordering and exact float32 divisors255/4095. A changed,
unqueued payload or failed trigger cannot become a reported result. A pinned
native branch also preserves the app's CONTRAST_CURVE after its manual update.
The metadata describes submitted DMI; physical applied-frame latency is OPEN.

Controls: persist.camera.talkman.wingamma=1 enables the guarded original path;
0 restores native processing. gammadiag=1 enables bounded context diagnostics
and queue logs. gammacap=<ASCII token,1..16 chars> opts into at most160 real
solver replies/profile/process/token under /data/vendor/camera, on the math
thread only. gammacap=0 disables capture. Default diagnostics/capture are0.

Reproducible pinned ELF generator and full tests are in
work/camera-parity-20261113/gamma/build_gamma_hooks.py. After replacing the
canonical vendor blob, use --original with the preserved pre-gamma blob, SHA256
e445605c466c0a5484d650ef86d486b3a2ea019831e8eaa21684a8781df2486e.
It verifies final ELF addresses, five control-flow sites, unchanged packer and
separate W/X segments. Unknown original binaries are rejected.

Evidence14Nov: all187 real solver replies (335104 curve bytes) match independent
original PE execution. Public results match original DMI87/90 rear and81/90
front; remaining frames are verified native fallback, including front frame23
after warmup. Full R01 tone/scene/optical parity is therefore still OPEN.
Manual linear, WB lock, EV fallback/restoration, Camera1 RAM JPEG, Camera2
Kelvin and WB regression checks pass on both cameras without a phone reboot.
