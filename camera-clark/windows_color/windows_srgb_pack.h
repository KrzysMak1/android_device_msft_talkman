#ifndef TALKMAN_WINDOWS_SRGB_PACK_H
#define TALKMAN_WINDOWS_SRGB_PACK_H

#include <stdint.h>
#include "windows_srgb_snapshot.h"

/* Exact Windows qccamcore8992.sys + qccamisp8992.sys WB40 + CC40 pipeline:
 *  - qccamcore:0x00527e10 (isp_wb40_caller1): 31.99x cap + overflow handoff
 *  - qccamcore:0x00527d20 + qccamisp:0x00424e54: WB40 Q7 packing to 0x58c/0x590
 *  - qccamcore:0x0046e674 (hw_full_ccm_gen): Q14->float, dynamic q=2/1/0, 15.99x clamp
 *  - qccamcore:0x0052306c (isp_ccm_scale): extra * wb_overflow capped at 2.6x
 *  - qccamcore:0x005234fc + qccamisp:0x00419ce4: GBR swizzle {4,5,3,7,8,6,1,2,0}
 *    and VFE CC40 register packing (0x5d0..0x600).
 * Pure integer/FP32 implementation without libm dependency. */

static inline int32_t windows_srgb_round_s32(float x)
{
    return (int32_t)(x >= 0.0f ? (x + 0.5f) : (x - 0.5f));
}

static inline float windows_srgb_fabsf(float x)
{
    return x < 0.0f ? -x : x;
}

static inline int32_t windows_srgb_clamp_s32(int32_t v, int32_t lo, int32_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* qccamcore:0x00527e10 + 0x00527d20 + qccamisp:0x00424e54
 * Input: wb_rgb[3] = {R, G, B} linear gains (>= 0).
 * Output: wb40_words[0] (0x58c: G | (B<<16)), wb40_words[1] (0x590: R),
 *         wb_overflow_out (>= 1.0f if max gain exceeded 31.99f),
 *         capped_rgb_out[3] (post-31.99x-cap gains). */
static inline void windows_wb40_pack_v1(const float wb_rgb[3],
                                        uint32_t wb40_words[2],
                                        float *wb_overflow_out,
                                        float capped_rgb_out[3])
{
    const float WB_MAX = 31.99f; /* 0x41ffeb85 in 0x00527e10:104 */
    float r = wb_rgb[0] > 0.0f ? wb_rgb[0] : 1.0f;
    float g = wb_rgb[1] > 0.0f ? wb_rgb[1] : 1.0f;
    float b = wb_rgb[2] > 0.0f ? wb_rgb[2] : 1.0f;

    float max_g = r;
    if (g > max_g) max_g = g;
    if (b > max_g) max_g = b;

    float overflow = 1.0f;
    if (max_g > WB_MAX) {
        overflow = max_g / WB_MAX;
        float inv = 1.0f / overflow;
        r *= inv;
        g *= inv;
        b *= inv;
    }

    int32_t rq7 = windows_srgb_clamp_s32(windows_srgb_round_s32(r * 128.0f), 0, 0xfff);
    int32_t gq7 = windows_srgb_clamp_s32(windows_srgb_round_s32(g * 128.0f), 0, 0xfff);
    int32_t bq7 = windows_srgb_clamp_s32(windows_srgb_round_s32(b * 128.0f), 0, 0xfff);

    /* qccamisp:0x00424e54 lines 15-17 */
    wb40_words[0] = ((uint32_t)gq7 & 0xfffu) | (((uint32_t)bq7 & 0xfffu) << 16);
    wb40_words[1] = ((uint32_t)rq7 & 0xfffu);

    if (wb_overflow_out) *wb_overflow_out = overflow;
    if (capped_rgb_out) {
        capped_rgb_out[0] = r;
        capped_rgb_out[1] = g;
        capped_rgb_out[2] = b;
    }
}

/* qccamcore:0x0046e674 + 0x0052306c + 0x005234fc + qccamisp:0x00419ce4
 * Input: srgb_q14[9] in RGB row-major order, off_rgb[3] (pre-negation),
 *        extra_gain (typically 1.0f), wb_overflow (>= 1.0f from WB40).
 * Output: cc40_words[13] (0x5d0..0x600), q_code_out (2=Q9, 1=Q8, 0=Q7),
 *         extra_applied_out. */
static inline void windows_cc40_gen_scale_pack_v1(const int32_t srgb_q14[9],
                                                  const int16_t off_rgb[3],
                                                  float extra_gain,
                                                  float wb_overflow,
                                                  uint32_t cc40_words[13],
                                                  uint32_t *q_code_out,
                                                  float *extra_applied_out)
{
    /* Step 1: qccamcore:0x0046e674 (hw_full_ccm_gen) */
    float m[9];
    float max_abs = 0.0f;
    for (unsigned i = 0; i < 9u; ++i) {
        m[i] = (float)srgb_q14[i] * 6.103515625e-05f; /* 1 / 16384.0f */
        float a = windows_srgb_fabsf(m[i]);
        if (a > max_abs) max_abs = a;
    }

    uint32_t q_code = 2u; /* Q9 */
    if (max_abs > 15.99f) {
        float s = 15.99f / max_abs;
        for (unsigned i = 0; i < 9u; ++i) m[i] *= s;
        q_code = 0u; /* Q7 */
    } else if (max_abs > 7.99f) {
        q_code = 0u; /* Q7 */
    } else if (max_abs > 3.99f) {
        q_code = 1u; /* Q8 */
    }

    int16_t off_neg[3] = {
        (int16_t)(-off_rgb[0]),
        (int16_t)(-off_rgb[1]),
        (int16_t)(-off_rgb[2]),
    };

    /* Step 2: qccamcore:0x0052306c (isp_ccm_scale) */
    float scale = extra_gain * wb_overflow;
    if (scale > 2.6f) scale = 2.6f;
    if (scale <= 0.0f) scale = 1.0f;
    if (scale != 1.0f) {
        for (unsigned i = 0; i < 9u; ++i) m[i] *= scale;
        /* Prevent 12-bit signed wrap if overflow scale pushed max_abs over the
         * current q_code headroom (4.0 for Q9, 8.0 for Q8, 16.0 for Q7). */
        float scaled_max = 0.0f;
        for (unsigned i = 0; i < 9u; ++i) {
            float a = windows_srgb_fabsf(m[i]);
            if (a > scaled_max) scaled_max = a;
        }
        if (scaled_max > 15.99f) {
            float s = 15.99f / scaled_max;
            for (unsigned i = 0; i < 9u; ++i) m[i] *= s;
            q_code = 0u;
        } else if (scaled_max > 7.99f && q_code > 0u) {
            q_code = 0u;
        } else if (scaled_max > 3.99f && q_code > 1u) {
            q_code = 1u;
        }
    }

    /* Step 3: qccamcore:0x005234fc (isp_ccm_pack) + qccamisp:0x00419ce4 */
    static const uint8_t perm[9] = { 4, 5, 3, 7, 8, 6, 1, 2, 0 }; /* RGB -> GBR */
    float q_scale = (float)(1u << (q_code + 7u));
    for (unsigned i = 0; i < 9u; ++i) {
        int32_t v = windows_srgb_round_s32(m[perm[i]] * q_scale);
        v = windows_srgb_clamp_s32(v, -2048, 2047);
        cc40_words[i] = (uint32_t)v & 0xfffu;
    }
    /* Offsets swizzled RGB -> GBR, 11-bit two's complement (& 0x7ff) */
    cc40_words[9]  = (uint32_t)windows_srgb_clamp_s32(off_neg[1], -1024, 1023) & 0x7ffu; /* G */
    cc40_words[10] = (uint32_t)windows_srgb_clamp_s32(off_neg[2], -1024, 1023) & 0x7ffu; /* B */
    cc40_words[11] = (uint32_t)windows_srgb_clamp_s32(off_neg[0], -1024, 1023) & 0x7ffu; /* R */
    cc40_words[12] = q_code & 3u; /* 0x600: q_factor */

    if (q_code_out) *q_code_out = q_code;
    if (extra_applied_out) *extra_applied_out = scale;
}

/* Check whether full SRGBMatrix from 0x4b8744 is coherent with WB40 gains.
 * When windows_awb runs with gain_cap_q8=256 (current tree), raw+0/4/8 are
 * forced to [256,256,256] while awbQ8 (raw+44/48/52) are e.g. [542,256,379];
 * 0x4b8744 then hits near-zero R in plain@(wb40/awb) and saturates rows to 6.0x.
 * Once windows_awb passes a real sensor gain_cap_q8 (e.g. 4096), raw+0/4/8 match
 * the WB40 gains and extended.full is physically coherent with WB40=raw+0/4/8. */
static inline int windows_srgb_full_is_coherent(const uint8_t original_awb[112],
                                                const int32_t full_q14[9])
{
    uint32_t wb40[3], awb[3];
    for (unsigned c = 0; c < 3u; ++c) {
        wb40[c] = (uint32_t)original_awb[c * 4u] |
                  ((uint32_t)original_awb[c * 4u + 1u] << 8) |
                  ((uint32_t)original_awb[c * 4u + 2u] << 16) |
                  ((uint32_t)original_awb[c * 4u + 3u] << 24);
        awb[c]  = (uint32_t)original_awb[44u + c * 4u] |
                  ((uint32_t)original_awb[44u + c * 4u + 1u] << 8) |
                  ((uint32_t)original_awb[44u + c * 4u + 2u] << 16) |
                  ((uint32_t)original_awb[44u + c * 4u + 3u] << 24);
        if (wb40[c] < 128u || wb40[c] > 65535u || awb[c] < 128u || awb[c] > 65535u)
            return 0;
    }
    /* Reject gain_cap=256 degenerate case: all wb40==256 while awb != 256. */
    if (wb40[0] == 256u && wb40[1] == 256u && wb40[2] == 256u &&
        (awb[0] != 256u || awb[1] != 256u || awb[2] != 256u))
        return 0;

    /* Sanity check: every row sum of full_q14 must be positive and below 5.9x
     * (i.e. not clamped at 0x4b9308 = 6.0x overflow). */
    for (unsigned r = 0; r < 3u; ++r) {
        int64_t sum = (int64_t)full_q14[r * 3u] +
                      (int64_t)full_q14[r * 3u + 1u] +
                      (int64_t)full_q14[r * 3u + 2u];
        if (sum < 4096 || sum > 96665) /* [0.25x .. 5.90x] in Q14 */
            return 0;
    }
    return 1;
}

#endif
