#ifndef TALKMAN_TNR_POLICY_H
#define TALKMAN_TNR_POLICY_H

#include <stdbool.h>
#include <stdint.h>

/* W3: CPP TNR (CAM_QCOM_FEATURE_CPP_TNR = 0x20000) vs ISP/AXI CDS conflict.
 *
 * In Clark libmmcamera2_cpp_module.so:
 *   - cpp_module_notify_add_stream (0x7d62..0x7d96): sets [hw_params+0x31f8]=0
 *     whenever CAM_QCOM_FEATURE_CPP_TNR is present (1 when TNR is off).
 *   - cpp_params_create_frame_info (0x18bfe..0x18c50): skips the 2x2 UV
 *     upsampling block (0x18c0a..0x18c4e) whenever [hw_params+0x31f8]==0.
 *
 * Consequently, if VFE/AXI enables CDS (CAM_CDS_MODE_AUTO -> lowlight gain>=8
 * writes plane[1] UV at 1/2 x 1/2 = 720x270 inside a 1440x540 buffer) while
 * CPP TNR is active, CPP reads the 1/4-populated UV plane at 1:1 scale and
 * blends stale/unwritten rows into the TNR scratch ping-pong reference buffers,
 * causing half-frame chroma blocks and severe ghosting.
 *
 * Mirroring HAL1 QCameraParameters::setTemporalDenoise (QCameraParameters.cpp
 * L4038/L4087), HAL3 must force CAM_CDS_MODE_OFF (0) whenever CPP TNR is
 * active. When TNR is inactive (re16.tnrwin=0 and no TNR bit in mask), this
 * policy is a strict no-op.
 */

#define TALKMAN_RE16_TNRWIN_PROP  "persist.vendor.camera.talkman.re16.tnrwin"
#define TALKMAN_RE16_TNRDIAG_PROP "persist.vendor.camera.talkman.re16.tnrdiag"

#define TALKMAN_CAM_CDS_MODE_OFF  0

static inline int32_t talkman_tnr_default_cds_mode(bool tnr_win_enabled,
        int32_t configured_cds_mode)
{
    if (tnr_win_enabled)
        return TALKMAN_CAM_CDS_MODE_OFF;
    return configured_cds_mode;
}

/* Returns true if HAL3 should emit CAM_INTF_PARM_CDS_MODE with *out_cds. */
static inline bool talkman_tnr_effective_cds_mode(bool tnr_active,
        bool has_req_cds, int32_t req_cds, int32_t *out_cds)
{
    if (!out_cds)
        return false;
    if (tnr_active) {
        *out_cds = TALKMAN_CAM_CDS_MODE_OFF;
        return true;
    }
    if (has_req_cds) {
        *out_cds = req_cds;
        return true;
    }
    return false;
}

#endif /* TALKMAN_TNR_POLICY_H */
