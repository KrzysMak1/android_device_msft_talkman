/* SPDX-License-Identifier: Apache-2.0
 * Talkman E7 (LUKA 29): pure helper logic of the Hill flash HAL part.  Header-only.  Everything here is
 * used only when persist.vendor.camera.talkman.re16.<prop> is set (default 0 = unchanged behaviour).
 *
 * Provenance / status of each formula (see changes.md, "Hill flash"):
 *  - preflash_frame_limit: 1:1 with Windows (qccamcore 0x64469c, E6c: timeout when the frame
 *    counter exceeds 1.5*preview_fps + 3).
 *  - auto_dark: Windows AUTO rule (0x63ceb4, E6c): LED lamp when lux_idx >= threshold.
 *    HYPOTHESIS (not proven): threshold = iFlashUseThreshold = 250.
 *  - lux_idx_est: NOT 1:1. The HAL has no lux_idx; it is estimated from the AEC exposure
 *    (E = exp_time * iso/50) with the 1.03 step per index of the Qualcomm exposure table
 *    (E6c: bias table luma/1.03^dIdx), anchored so that the previous HAL heuristic
 *    (exp 30 ms at ISO 400) equals index 250.  Heuristic.
 *  - target (RG,BG) from AWB gains: R/G of the illuminant = g_gain/r_gain (x256), same units as the
 *    solver 0x42dcfc inputs (E6c).  cct_to_target: 13 points of the Planckian locus as seen
 *    by the sensor curves of the Windows driver (values of calib/hill-b-*.md), interpolated.
 */
#ifndef TALKMAN_FLASH_LOGIC_H
#define TALKMAN_FLASH_LOGIC_H

#include <math.h>

namespace talkman_flash {

static inline float lux_idx_est(float exp_time_s, int iso)
{
    if (!(exp_time_s > 0.0f) || iso <= 0) return 0.0f;
    const float e = exp_time_s * (float)iso / 50.0f;
    const float e_anchor = 0.030f * 400.0f / 50.0f;       /* 0.24 */
    return 250.0f + logf(e / e_anchor) / logf(1.03f);
}

static inline bool auto_dark(float lux_idx, float thr) { return lux_idx >= thr; }

/* Windows: preflash times out when frames > 1.5*fps+3  ->  first failing frame count */
static inline int preflash_frame_limit(float fps)
{
    if (!(fps > 1.0f)) fps = 30.0f;
    return (int)floorf(1.5f * fps + 3.0f) + 1;
}

static inline bool target_from_gains(float r_gain, float g_gain, float b_gain, int *rg, int *bg)
{
    if (!(r_gain > 0.01f) || !(g_gain > 0.01f) || !(b_gain > 0.01f)) return false;
    float a = 256.0f * g_gain / r_gain, b = 256.0f * g_gain / b_gain;
    if (a < 40.0f || a > 400.0f || b < 40.0f || b > 400.0f) return false;
    *rg = (int)(a + 0.5f);
    *bg = (int)(b + 0.5f);
    return true;
}

static inline bool target_from_cct(int cct, int *rg, int *bg)
{
    static const int T[13]  = {2300, 2500, 2700, 3000, 3500, 4000, 4500, 5000, 5500, 6000, 6500, 7000, 8000};
    static const int R[13]  = { 270,  248,  230,  208,  183,  166,  155,  146,  139,  134,  130,  126,  121};
    static const int B[13]  = {  88,   95,  102,  112,  129,  145,  160,  173,  185,  195,  205,  213,  228};
    if (cct < 1500 || cct > 12000) return false;
    if (cct <= T[0]) { *rg = R[0]; *bg = B[0]; return true; }
    for (int i = 1; i < 13; i++) {
        if (cct <= T[i]) {
            const float f = (float)(cct - T[i - 1]) / (float)(T[i] - T[i - 1]);
            *rg = (int)(R[i - 1] + f * (R[i] - R[i - 1]) + 0.5f);
            *bg = (int)(B[i - 1] + f * (B[i] - B[i - 1]) + 0.5f);
            return true;
        }
    }
    *rg = R[12]; *bg = B[12];
    return true;
}

/* inverse of hill.c hill_level_from_brightness(): level = 1 + (b-1)*6/254 */
static inline int torch_brightness_for_level(int level)
{
    if (level < 1) level = 1;
    if (level > 7) level = 7;
    for (int b = 1; b <= 255; b++)
        if (1 + (b - 1) * 6 / 254 >= level) return b;
    return 255;
}

}  // namespace talkman_flash

#endif
