# Original Windows single autofocus

Current private protocol is4. The helper and worker must be installed or
rolled back as a matching pair; see the protocol4 section below.

The real owner-calibrated Windows NIPS single autofocus now runs globally for
rear AF_MODE_AUTO with a known unzoomed preview viewport and either default or one ordinary/touch
region. Camera1 and
public Camera2 preview+YUV sessions have been tested on the phone, including
repeated focus and manual-to-auto transitions. The front camera remains
physically fixed-focus and retains its existing original color/LSC calibration.

`libtalkman_windows_af` connects the pinned vendor AF core to `talkman-stock-afd`
through `/data/vendor/camera/windows-af.sock`. Both endpoints authenticate the
camera UID. The separate worker executes the unmodified original AF functions
and owner NVM conversion and has no actuator/device access. Actual motor moves
stay in the existing MCT callback, are bounded by621..1481, and only successful
hardware acknowledgements update exact physical feedback. The native index
cache remains in its own0..999 domain.

The original14x14/default metering window is projected into actual ISP44 ROI
coordinates. Matching SOF/configuration ID, grid and real Bayer sample counts
are required before a frame enters NIPS; pixels_per_region is the true complete
region area. Preserve the native BF-scale channel: the port synchronizes both
channels before it delivers frames. Configuration IDs must use the requesting
SOF; arbitrary nonces interfere with the port's frame scheduling.

Single-region Android controls are read from the pinned native type13 CAMIF
rectangle, before donor BF-window expansion. NIPS receives the normalized
requested rectangle and calculates its own calibrated window; its default
14x14 grid is retained and real new-generation statistics are required after
each window change. Changing/resetting ROI cancels the old lock; repeated
unchanged requests preserve it. Six independent original-PE geometry cases
(center, left, right, top, bottom, edge) match the native consumer exactly.
Real Camera1 left/right/reset and four Camera2 region sessions complete and
hold the actual success/failure outcome. No optical precision claim is made.

Camera2 coordinates now use a real sensor-dimension query. The prior zero
result was a private-control collision: G_CTRL14 returned the kernel session
ID, never the requested metadata. The pinned MCT GET-only comparator and
interface now agree on alias20; SET14 and session queries stay intact. The
backend returns actual4992x3744 rear/2592x1944 front dimensions.

For register-verified unbinned Windows4:3/16:9 readouts, the public HAL maps
the actual centered sensor window rather than stretching it over the full
RAW active array. In4:3, actual public crop is176/0/4992/3744. Four live
Camera2 ROI rectangles map exactly to CAMIF; left/right Windows BF windows
equal independent Camera1 requests. Native mapper tests cover17 geometric
invariants, including16:9 offset368, partial/outside clipping, coordinate
round trips, front identity and legacy proportional mapping. Other/binned
readouts keep proportional mapping; this is not complete video/zoom parity.

The native public HAL omits malformed/unavailable RGB tone curves with fewer
than two or more than512 buffer-capacity points. Previously an empty provider block produced
TonemapCurve/getKeys exceptions in Android applications. Real valid curves
remain unchanged; no replacement curve is synthesized. Complete result-key
reads now pass for both cameras (61 rear/60 front). This is metadata validity,
not a transfer of Windows tone processing.

The bridge maintains Android's current/previous focus-state caches and holds
both terminal success and failure until cancel/new trigger. It does not turn
failed focus into a success. A six-second SOF watchdog detects missing valid
input, independently of a20-second total-search limit. Valid slow exposure/
complete calibrated lens scans refresh the input deadline. Consecutive invalid
frames have their own counter; bootstrap config publication uses total frames.
Invalid inputs, unsupported controls or failed
motor acknowledgements restore native configuration and report failure.
Actual enum values are11=CANCEL,12=BESTSHOT,13=ROI,14=no-op; other public headers
shift these by inserting STOP. Repeated unchanged Camera2 mode/scene controls
must not cancel a running search.

This is **not complete Windows camera parity**. Measured frame-matched global
histogram analysis is connected to live AF, as detailed below. Original global
AWB mean/lux arithmetic is connected when measured exposure/gain inputs are
available. Selected native
AEC fields are connected with their actual types and availability checks; this
does not replace the native exposure solver with the Windows solver. Missing
distance/flash/motion inputs retain explicit original constructor defaults.
Lux also retains its default when required fresh inputs cannot be associated.
BF high-pass coefficients remain native. Continuous AF,
face/multiple ROI, zoom/unknown viewport and other unsupported paths
retain native behavior. A YUV-only Camera2 session that supplies no AF viewport
also retains native AF; the standard preview+YUV Camera2 path is verified.
No controlled optical Windows-versus-Android photo comparison was performed.

`persist.camera.talkman.windowsaf=1` enables the guarded path;0 selects native
AF. The init service runs as camera UID1006 and is packaged in the ROM. In the
current build it starts automatically as UID1006 in the camera SELinux
domain after an ordinary reboot. The boot partition stayed unchanged; real
AF/ROI and both public calibration previews pass after boot. New vendor image
and unchanged system image were verified, not flashed. Current paired rollback:
`work/camera-windows-ae-awb-20261107/rollback_pair.py`.

The pinned native direct-DAC acknowledgement correction is retained inside the
relocated original function. `patch_native_af_ack.py` accepts the original
0b6606... core, the e81ac4... ACK-fixed core, and the checked f02935... integrated
core. Vendor extraction must apply the ACK correction before rebuilding the
Windows AF hooks with `work/camera-autofocus-20261106/build_af_live_bridge.py`.
The latter requires the pinned e81ac4... input, preserved by the development
rollback checkpoint. Unknown core hashes are rejected. The generated qcore
f02935... already contains these unchanged hooks. Build/install the helper and
worker from this canonical directory together; the older development script's
helper source uses the old socket ABI and must not replace the current helper.

`original_ae_analysis.h` documents the actual196-byte AE analysis/result block.
It contains35 histogram-analysis floats followed by flags/integer metadata;
it is **not** a49-cell luma grid. Private AF protocol version3 rejects old
formats and preserves actual original constructor defaults for unavailable
inputs. Control-only/reset packets clear Bayer channel availability: the
original statistics normalizer checks channel pointers/counts rather than
the top-level valid flag, so it must not consume a previous receive buffer.

`original_histogram_engine.h` executes actual original global histogram
normalization, WB-dependent histogram projection and AE histogram analysis for
both owner-calibrated modules.64 cases from32 measured ISP44 histograms,
six software edge cases and eight invalid-input cases pass native ARM versus
independent original PE execution. Six histogram percentiles and the mean
also pass independent scalar checks. These are explicit whole-frame histogram
and WB fixtures; spatial/face metering and frame-matched WB are not proven.
The AF+analysis transport matches61 complete original frame calls byte for
byte; its contrast surface and lens feedback are software fixtures. Both
constructor-default, measured-analysis and explicit bright-analysis software
fixture cases pass60 AF frames,14 invalid packets each and rejection of stale
BF input. None drives hardware. The bright fixture deliberately uses front
histogram analysis as a software input to rear AF, not as a matched rear frame.

Version3 appends a copied4104-byte measured histogram request. The exact pinned
native AF-port event callback is observed through its checked callback slot,
without changing events or reading raw driver/ION mappings. Native move callbacks
are identified before interpreting their opaque object ID as a real MCT port;
software fixture callbacks and unknown consumers are never dereferenced as ports.
The observer copies completed ISP44 BHIST R/B/Gr/Gb256-bin heap data before the
native handler returns/ACKs it. All data is scoped to that AF object and MCT
session and cleared on stream transitions/destruction. The original event
callback is restored at destruction. No process-wide last-camera cache exists.

BF and BHIST arrive as separate same-frame events. An AF-thread wait of at most
20ms releases the mutex so the ISP thread can publish the histogram; only the
exact frame/session pair is accepted, within200ms. WB comes from the latest
actual native AWB update in that session, at most500ms old at histogram receipt;
it is frozen with the histogram. This is not proof of the sensor-applied WB for
that exact exposure or of a Windows AWB solver. Original math derives the196-byte
analysis and feeds it directly into original AF. No corresponding histogram
means the original constructor defaults remain explicitly marked unavailable.
Unavailable AE20 fields/motion defaults and native spatial/face metering are
not relabelled measured.

Independent original-PE execution matches61 full native IPC AF replies, including
60 original histogram analyses and their checksums,6344 bytes total. The closed
loop's BF/lens/WB are isolated software fixtures; its16 histograms are recorded
real ISP44 measurements. Nine malformed requests are rejected.1064 host checks
cover cache channels, session/frame/freshness separation, WB and count bounds.
Actual library tests confirm failed motor ACK rollback and missing-statistics
watchdog, using a private worker/socket with no HAL or hardware access.

The first measured-path trial had one user-confirmed spontaneous full-phone
reboot; no pstore/last-kmsg or new camera tombstone survived, so its cause is
unproven. The final observer uses an independent measurement mutex/registry:
it never takes the AF controller mutex, invokes native callbacks only after
unlocking, and keeps its own port lifetime/stream epoch. The AF object remains
owned while a20ms wait releases only the measurement mutex. A host test includes
the actual production observer and proves an event completes with the AF mutex
held, same-frame wait delivery, stream-epoch invalidation, unlocked native
forwarding, and callback restoration before AF storage is cleared. This fixes
a lock-order hazard; it is not evidence that the missing reboot trace had
identified that hazard as the root cause.

`original_af_ae.h` preserves the exact20-byte CResults+1930 ABI: uint32 lux,
uint32 exposure microseconds, uint16 analog Q8, byte converged, int16 target
distance, an unknown auxiliary byte, uint32 flash state, and explicit padding.
The first word is rounded original AWB LuxLevelFloat (original48efa4), not FPS
or Qualcomm lux_idx. Original447420 names the AEC fields;4526a8..4526e6 copies
the typed fields into this AF input. Native parameter17 supplies real latest
AEC settled, exposure seconds and requested total gain. Exposure/converged
are accepted for200ms. Analog comes only from an equally fresh versioned
sensor register-program snapshot with the exact same requested Q8 gain. The
sensor wrapper retains both the request and unmodified calculator components,
matched to analog/digital register pair and exposure lines. Multiplying rounded
components cannot reconstruct the requested gain:232/256 isolated real-library
cases demonstrate this. Existing color/LSC gain exports retain their behavior.
This is a latest requested AEC/program association, not an I2C acknowledgement
or verified sensor-applied frame association. Unavailable fields keep original
constructor values; no physical lux is inferred from native lux_idx.

370 software cases compare every typed byte against the original Windows field
transfer instructions.61 full original AF replies/60 histogram analyses also
match independent PE execution with these AE blocks.256 real sensor-library
calculations/register programs remain unchanged, including28672 register bytes;
an unmatched new program clears snapshot availability. None of these isolated
tests operates the camera hardware.

The terminal single-AF state is cached until cancel/new trigger, but its done
notification is emitted once. The donor focus-status utility forces done for
terminal states even with force=0; calling it every BF frame previously let a
second Camera1 request receive the first search's result before its own search
began. Real repeated-AF tests now require each callback to follow its own new
original terminal decision; Camera2 locked-state tests cover subsequent frames.

`original_scene_lux.h` runs the original AWB global-luminance subpath: round
each original normalized channel-CDF mean to integer as4ba9ac..4baa8e does,
average the three in float32, call original4be27c with its fixed aperture LUT,
then round as the original CResults setter does. Original owner/DCC conversion
supplies rear190/front240 hundredths of an f-stop. Neither native lux_idx nor
an arbitrary lux calibration is used. This does not reproduce full AWB region
selection, chromatic estimates or AEC control.152 independent original-PE vs
native cases cover both sensors, recorded histograms and explicit exposure
fixtures, including black and saturated software cases.

Protocol4 retains20592-byte request/BF offset344, adds flag64 for original lux
and gives reserved[0] the gain-weighted exposure duration in microseconds when
that flag is set. It requires flags4+32, nonzero duration <=INT32_MAX, and a BF
frame. All other reserved words remain zero. The reply grows104->112 bytes,
appending lux_valid/lux_level. Install helper and worker as a matching pair;
version3 is rejected.61 complete independent original calls,60 histogram/lux
analyses and6832 reply bytes match exactly;13 invalid packets are rejected.

Live integration requires fresh AEC and sensor snapshot with the same exact
requested Q8 gain. Gain-weighted exposure is calculated from AEC exposure_us
and real sensor analog/digital components, using the original fixed-point
domain. Accepted lux replaces only AE20's first word. Missing association keeps
the explicit constructor value300, never native lux_idx. The BF/histogram pair
is frame-exact; exposure remains latest AEC/register-program association, not
proof of sensor-applied frame alignment or physical illuminance accuracy.


## Original continuous AF (18 Nov 2026)

Native q3a parameter stream measured on this core (persist.camera.talkman.afdiag=1,
diagnostic only): type9 mode AUTO=2, CAF=3 (Camera2 CONTINUOUS_PICTURE and
CONTINUOUS_VIDEO, Camera1 continuous-video); type22 run mode preview=1, video
recording=2; AUTO trigger is type6, CAF trigger/lock is type15 value1 (unlock 0).

With native mode3, owned rear actuator, full viewport and a supported ROI, the
bridge now starts the original NIPS in mode1 passively (no trigger), with
controls0 (preview) or4 (VideoCapture) from the native run mode, the same-frame
ISP44 BG scene grid (required each CAF frame), BF/histogram/AEC inputs as for
single AF, and real motor ACK. The original keeps running across terminal
states; monitor state6 reports the last terminal decision (not a new success).
A Camera2 trigger (type15) or Camera1 autoFocus() in CAF locks after the
current original decision; unlock resumes the same state machine; cancel,
mode/ROI/viewport change or failures restore native AF with a 2 s hold-off.
No 20 s whole-search limit in CAF; the 6 s missing-input watchdog remains.
The full-viewport test accepts up to 8 px border trim (16:9 ISP viewport is
5344x3006 of a 3008-line readout); before this, original AF never ran in 16:9.
persist.camera.talkman.windowscaf=0 keeps native CAF (A/B), single AF stays
original. Motion (gyro/accel) inputs remain original-unavailable defaults.
Live: Camera2 picture/video lock, Camera1 continuous-video recordings 4/4,
AUTO regression PASS. In a dark featureless scene the original CAF dithers
about +-30 DAC every ~6 frames without deciding; optical behaviour versus
Windows on real scenes is NOT verified.
