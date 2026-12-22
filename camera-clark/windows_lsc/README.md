# Original owner-calibrated LSC, linearization and color math

The established native_lsc_worker.c is also embedded by the AF and AWB math
executables. Keep this common runtime stable. The init-managed LSC services
now build full_wb_worker.c, which adds supported full original AWB consumers
without changing those embedded executables' runtime code.

The original AWB bridge exposes a read-only snapshot only after its real RGB
and CCT were forwarded to the native pipeline. Consumers must match actual
sensor, optional session identity, exact current RGB and CCT, active stream,
no flash, mapped WB mode and a250ms freshness bound. Computed-only results,
stopped/changed sessions, mismatched gains and ambiguous matches are rejected.
This is current-update correspondence, not exact sensor applied-frame proof.

For LSC, new20-byte magics LSC_ORIGINAL_CCT_MAGIC/META carry original AWB CCT
in red_q8 and zero in blue_q8, with the existing measured total sensor gain.
They skip the former CCT reconstruction from inverse quantized final gains.
The same unmodified original4d5420 generator,17x13 planes, physical reference,
front four-pixel border, real ISP44 scaler/packer and full RAW metadata remain.
The original gain-based fallback is retained; physical lux and full original
LSCA/ambient inputs are not claimed to be integrated. Unmatched native AWB
uses the existing response-based request.

The full color request is128 bytes: magic, sequence, actual sensor AG/DG and
the112-byte original AWB output. COLOR_ORIGINAL_VIEW/STILL_MAGIC select the
same original48fef8 color computation. original_color_math.h reconstructs
its92-byte WB argument from the actual original CResults48efa4 mapping and
48ea2c defaults. Original frame452442 stores current AWB CCT at CResults1974;
452464 passes the block starting there to48fef8. Full gains, secondary gains,
original lux, indices and all four curve weights are carried. No missing
source+70 flag is invented: it becomes WB+0x44 state metadata and is never
read by48fef8. This one unbound state byte retains its constructor default. The old approximate WB layout remains only fallback.

Independent original PE/native tests compare all92 block bytes and the9Q14 coefficients/desaturation for16 initial
fixtures. Additional1x/8x/16x/32x gain tests compare all color outputs and
all consumed WB fields; an AWB state word at WB+0x44 is not consumed by
48fef8 and retains the original constructor default. Its observed0/1
differences are explicitly recorded, not reported as calibrated input.
Both sensors also have52 complete LSC results,
including full RAW/cropped front metadata and unchanged legacy requests.
A private camera-UID worker verifies mixed20/128-byte transport and rejects
malformed packet lengths. Fixtures never enter production camera sockets.

Manual color transforms, flash, unbound native WB modes and invalid/stale
inputs retain their existing paths. This does not establish complete optical,
AEC, CAF, flash, spatial processing or original temporal/control equivalence.
