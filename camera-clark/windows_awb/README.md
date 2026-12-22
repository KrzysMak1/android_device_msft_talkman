# Original Windows automatic and preset white balance

This module executes the original Lumia950 Windows AWB adapter with the actual
owner calibration and the original rear/front DCC. It replaces supported AUTO and daylight/cloudy/incandescent/fluorescent
RGB gains and CCT globally, before the native ISP consumers. Camera1, Camera2
and ordinary third-party camera apps therefore share the same computation.
It is not a complete Windows camera port or proof of optical1:1.

The original497048 constructor receives64x48 geometry. Original493368 converts
the real ISP44 separate Bayer sums/counts;493a2c builds original histograms;
4942ac builds the actual AWB input;4977b8 executes the full AUTO chromatic
solver. The112-byte original output contains limited gains, CCT, chromatic
responses, full gains, lux and curve weights. FullRGB Q8 gains at44/48/52 and
CCT at24 are applied. Original default maximum sensor gain is1.0 (Q8=256);
full gains belong to the ISP path, not the clipped sensor-gain fields.

The completed MCT AWB callback supplies same-frame BG/BHIST. ISP44 BG is248872
bytes with36-byte header and3888-element arrays, with saturation extension
flag zero. The worker accepts only64x48, eight-bit normal sums/counts; native
BG arrays are R/B/Gr/Gb. Original descriptor sum/count strides are1/2, not
sample-type enums. No data is invented/resampled for unsupported grids.
AEC exposure and the sensor's actual quantized register PROGRAM gain/lines
are matched using the latest native update. This is not proof of the sensor's
applied-frame association or an I2C acknowledgement. Ordinary preview control1
and the original default gain cap256 are used; other Windows control inputs
are not fully reconstructed.

One asynchronous thread copies/queues the latest real frame per MCT port and
owns authenticated camera-UID math sockets. Neither socket receive nor original
math blocks the native MCT delivery thread or runs under the port registry
mutex. Session epochs discard replies after stream stop, manual mode or port
reuse. Overload can drop queued frames; original math is exact for the supplied
sequence, but Windows frame cadence/temporal equivalence is not established.
The original adapter is reset at each accepted connection; repeated reset/replay
tests verify identical first results and stable original allocation counts.

Native AWB mode/lock controls are actual Q3A/AWB operations2/4. Header+12
is0 for Camera1 live updates and1 for cached/Camera2 controls; both are accepted. A lock retains
the last really applied original gains and CCT. Unmapped manual modes, flash/LED by default,
unsupported sensors/grids, stale/invalid inputs and unavailable workers retain
the native path. Existing original color, lens shading, rear AF and sensor
register settings remain unchanged. The front library only adds a read-only
snapshot of its unchanged eight-register program.

persist.camera.talkman.windowsawb:0=disabled,1=apply,2=shadow. Set before opening
the camera. Init starts two camera-UID math services automatically for1/2.
Services access original calibration/image files, never sensor devices.
patch_stats_awb.py accepts only the pinned donor or exact patched hash. It adds
332 bytes in existing zero RX padding and redirects only AWB init/deinit;
existing AF, PLT/GOT, note and unwind addresses remain unchanged. Re-extraction
is idempotent. It uses Python stdlib and the checked-in Android clang.

Independent original-PE/native tests compare80 full replies/10560 bytes from
recorded real BG/BHIST with explicitly labeled exposure/control software
fixtures. Actual vendor init/deinit, snapshot/register preservation, guards and
an isolated paused-private-worker concurrency test are also checked. Real
Camera1/Camera2 tests check application, lock/manual transitions and coexistence
with AF, original CCM/LSC and manual exposure. They do not substitute for
controlled Windows-vs-Android photographs.

Camera2 AWB lock metadata follows the actual forwarded original hold. The
pinned module54 bus57/58 lock/state fields are corrected only after a real
held output in the current session. Rear/front public AUTO/LOCK/UNLOCK tests
check both frozen gains and true/LOCKED metadata. Full Windows AEC, flash WB, continuous AF,
exact applied-frame inputs and spatial/tone/noise/sharpening processing remain
incomplete.

Protocol2 retains the128596-byte request and132-byte reply. The former first
reserved word selects original Windows mode0..5; Kelvin/last reserved words
must remain zero. Native AUTO0 maps to original0; DAYLIGHT5 to1, CLOUDY6 to2,
INCANDESCENT2 to3, FLUORESCENT3 to4. These preset identifications follow the
original factory-response branches and module-dependent computed CCTs; they
are not a claimed recovered Windows enum declaration. Full112-byte original
outputs are checked bit-for-bit against independent PE execution for448 held-mode
frames, plus80 unchanged prior AUTO cases.

Mode changes invalidate old replies; worker results are accepted only in the
current request/session epoch. The word at native update+24 belongs to
additional AWB data, not a proven mode enum, and is never used as a mode gate. Candle5 is math-test-only.
Protocol3 enables original mode6 Kelvin2000..10000 with genuine current-session
BG/BHIST. Independent original PE/native tests compare all110 defined WB bytes
and the normalized grid hash. Original496768 leaves local5a/5b padding
uninitialized;499524 copies it into reply94/95. A two-pattern poison proof
identifies precisely those two padding bytes; protocol3 exports them aszero.
Original4ba204/4a8504/4ba768 also supply the missing native CCT-to-RGB callback
from each module's owner NVM. Its authenticated16-byte request/28-byte reply
is distinct from the frame protocol. The control callback uses a bounded
math socket outside the port mutex; per-frame solving remains asynchronous.
Full manual WB is recorded only after actual native bus58 RGB/CCT publication
matches it. Both native manual9 and Camera2 OFF10 use the same original math.
The native manual path retains3 RGB channels; Camera2 R/Gr/Gb/B requests are
translated through typed manual RGB with mean green and the actual blue.

Camera1 exposes color-temperature/manual-wb-type0, manual-wb-value2000..10000.
Camera2 exposes org.lineageos.lumia.camera.kelvin (int32[1]):0 uses normal WB
controls;2000..10000 requires CONTROL_AWB_MODE_OFF and applies the original
conversion globally. kelvinRange is a static int32[2]. Public SDK code uses
CaptureRequest.Key<int[]> and new int[]{temperature}. Actual RGB/state remain
available through standard results. No requested-only applied CCT is fabricated.
Full manual CCM preserves original -1/-1, zero-weight projection sentinels;
original4b767c selects its real CCT fallback branch. Original WB->CResults->CCM
matches32 independent PE/native144-byte replies. Both camera APIs and actual
884-float public LSC maps at4500K were checked against the original code.
Custom RGB/OFF, warm fluorescent, twilight/shade and flash retain native
handling. OFF and warm-fluorescent are not advertised by the current Camera2
HAL; no claim of real public-API coverage is made for those modes.


Read-only consumer snapshots retain32 actually forwarded results per port.
Native ISP delivery can lag newer AWB updates. Lookup selects the newest
matching sensor/session/RGB/CCT entry within250ms; control/session epochs
clear the history. Queued-only values, ambiguous ports, stale values, flash
and unmapped manual modes are rejected. Same visible RGB/CCT may conceal
different temporal fields, so latest-match history is not exact sensor-frame
association. This fixes observed reconstruction fallback when ISP delivered
an older genuine original result. Both real public884-float LSC maps were
compared byte-for-byte to independent original Windows computation afterwards.


## Complete compact result query (15Nov2026)

Legacy132-byte WB replies remain unchanged. completed_awb.h adds a16-byte
query and148-byte reply on the SAME authenticated math connection. It matches
the latest successful original mathematical result by sequence and statistics
frame. It returns all113defined compact bytes: existing112public bytes plus
actual original adapter+78 skip flag; no invented zero. Existing Kelvin's two
undefined padding bytes keep the same explicit canonicalization as before.

Failed new computations, closed/reopened clients, wrong sequence/frame/version
and cross-client requests expose no completed data. The query itself neither
runs a new algorithm nor changes original temporal/calibration state. This
result alone does not prove ISP forwarding or an applied sensor image frame.

Opt-in persist.camera.talkman.fullwbcap=TOKEN (ASCII1..16letters/digits/_/-)
captures at most4records per sensor/token on the math thread after publication,
outside the MCT mutex. Default unset performs no additional query/file I/O.
Records include actual request/legacy reply/full reply, connection serial,
query index, stream epoch and original monotonic times. queryIndex1..4 proves
capture from the connection's first successful computations. No media/DCIM
writes. Source/evidence: full-plan/full-awb in the camera parity workspace.

19state checks +58real transport checks per sensor pass. Eight actual running
Android results (904compact bytes) exactly match independent original ARM
execution, including actual temporal query ordering. Original kernel48efa4
mapping plus Icaros101df5f0 writer also match22272full-struct and34896encoded
bytes. Other full-WB fields still use explicit constructor defaults in that
PRIVATE conversion test; no complete live CCM/gamma/3A or pixel1:1 claim.


## Complete result available to native downstream consumers (15Nov, latest)

Normal math-thread requests now use distinct WBF1 full-request magic with the
same original mathematical inputs and a single148-byte reply. Legacy clients
retain132-byte replies; Kelvin's synchronous callback retains its old path.
No additional round trip or new algorithm run is needed for complete data.
The optional fullwbcap file capture simply records that already received data.

applied_wb.h adds a176-byte read-only full snapshot and NOLOAD lookup, preserving
its old128-byte ABI. Matching requires explicit source statistics frame/session,
actual downstream RGB/CCT, complete original companion, current stream epoch
and AE-generation,250ms forwarded-update freshness, valid time ordering and a
unique matching port. Computed-only, stale, cross-session/epoch/generation,
wrong visible colour values and incomplete results are rejected/zeroed. Hidden
lock/Kelvin full-state provenance remains unproved and is conservatively
rejected by this NEW API; existing user controls/calibration paths remain.
No physical applied-image-frame correspondence is asserted.

26software publication checks +15legacy control/forwarding checks pass,62real
direct transport checks per sensor; complete replies2240bytes identical to the
original-query path. Eight newly captured actual production results904bytes
again exactly match independent original ARM. Actual existing native downstream
consumers successfully use the full lookup with their real RGB/CCT/source frame.
These are bounded repeated lookup logs, not distinct frames/optical comparisons.

An old standalone guard fixture interpreted dormant callback metadata mode5 as
a new WB control despite actualAUTO0. It failed identically on the prior
checkpoint bridge. The retained corrected fixture instead uses the actual
unbound warm-fluorescent CONTROL mode4 from cam_types.h; production code was
not weakened to satisfy the obsolete fixture. All public Camera1/2, WB/gamma/
Kelvin regressions pass after the install. Evidence: full-plan/full-awb/full-applied.

F6 (opt-in): persist.vendor.camera.talkman.re16.flashawb=1 with hillflash=1
uses a single fresh E7 main pulse (stage 2, mode 2) during rear AUTO LED
estimation. The bridge reads status/mix/status on its math thread. Protocol
v5 carries Q8 RG/BG and the previous ambient frame ID. The worker pairs
normalized statistics from that connection, bypasses spectrum reconstruction
and feeds the original NIPS flash-impact solver. Only a positive impact,
matching echo and non-skipped result qualify. After flash the adapter resets.
The row is nominal, before current limiting. Timing is approximate and no
physical image or ARC correspondence is claimed. Other cases stay native.
