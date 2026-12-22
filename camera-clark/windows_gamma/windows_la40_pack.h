#ifndef TALKMAN_WINDOWS_LA40_PACK_H
#define TALKMAN_WINDOWS_LA40_PACK_H

#include <stdint.h>
#include <stddef.h>

#define TALKMAN_RE16_LA40_PROP         "persist.vendor.camera.talkman.re16.la40"
#define TALKMAN_RE16_LA40_LUT_VERSION  1u
#define TALKMAN_VFE44_LA40_DMI_BANK0   0x112u
#define TALKMAN_VFE44_LA40_DMI_BANK1   0x113u
#define TALKMAN_VFE44_LA40_BANK_REG    0x63cu
#define TALKMAN_VFE44_MODCFG_LA_BIT    (1u << 16) /* qccamisp:0x417426..0x424970 */

/* Optional MICOPT ContrastLUTY provider ABI (exported by libtalkman_windows_af.so
 * when wired in windows_aec/, or populated internally from windows_gamma_bridge.c). */
struct talkman_re16_la40_lut {
    uint32_t version;
    uint32_t profile;
    uint32_t session;
    uint32_t frame;
    uint64_t mono_us;
    uint32_t source; /* 1=MICOPT (windows_aec), 2=tone-curve (windows_gamma) */
    int32_t  tone_index;
    uint8_t  lut_y[256];
};

_Static_assert(sizeof(struct talkman_re16_la40_lut) == 288,
               "RE16 LA40 ContrastLUTY snapshot ABI v1");

/* Exact port of qccamcore8992.sys:0x0048f1b8 (nips_contrast_lut_build) for Y channel:
 *  - Input: 256-byte 8-bit ContrastLUTY (bit_depth = 8 -> max_val = 255)
 *  - Output: 256 x uint16_t smoothed 16-bit LUT (equivalent to param_3+0x738)
 *  - Variable-width symmetric box filter with half_width = min(dist_lo, dist_hi, 15)
 *    between last zero index uVar8 and first 255 index uVar9. */
static inline void windows_la40_smooth_48f1b8(const uint8_t lut_in[256],
                                              uint16_t lut_y16_out[256])
{
    const double scale = 65535.0 / 255.0; /* 257.0 */
    for (unsigned i = 0; i < 256u; ++i) {
        double v = (double)lut_in[i] * scale + 0.5;
        if (v < 0.0) v = 0.0;
        if (v > 65535.0) v = 65535.0;
        lut_y16_out[i] = (uint16_t)(uint32_t)v;
    }

    int last_zero = 0;
    int first_max = 255;
    for (int i = 0; i < 256; ++i) {
        int rev = 255 - i;
        if (lut_in[i] == 0u)
            last_zero = i;
        if (lut_in[rev] == 255u)
            first_max = rev;
    }

    int lo = last_zero + 1;
    int hi = first_max - 1;
    if (lo < hi && last_zero < 254 && first_max > 1) {
        for (int idx = lo; idx <= hi; ++idx) {
            int d_lo = idx - last_zero;
            int d_hi = first_max - idx;
            int half = d_lo < d_hi ? d_lo : d_hi;
            if (half > 15) half = 15;

            uint32_t sum = lut_in[idx];
            int count = 1;
            if (half > 1) {
                int left = idx - 1;
                int right = idx + 1;
                for (int k = half - 1; k > 0; --k) {
                    int li = left < 1 ? 0 : left;
                    int ri = right < 255 ? right : 255;
                    sum += (uint32_t)lut_in[li] + (uint32_t)lut_in[ri];
                    count += 2;
                    --left;
                    ++right;
                }
            }
            double val = ((double)(count >> 2) + (double)sum * scale) / (double)count;
            if (val < 0.0) val = 0.0;
            if (val > 65535.0) val = 65535.0;
            lut_y16_out[idx] = (uint16_t)(uint32_t)val;
        }
    }
}

/* Exact port of qccamcore8992.sys:0x00524ccc (isp_la_config, lines 92-128):
 * Converts 256-byte LUT into 64 Q10 gain entries clamped to [0x300, 0xff5].
 * x = 0 uses 1024 (1.0 in Q10); x > 0 uses integer division (lut[x] << 10) / x. */
static inline void windows_la40_curve_524ccc(const uint8_t lut_in[256],
                                             uint32_t q10_out[64])
{
    for (unsigned bin = 0; bin < 64u; ++bin) {
        uint64_t sum = 0;
        for (unsigned k = 0; k < 4u; ++k) {
            unsigned x = bin * 4u + k;
            if (x == 0u) {
                sum += 0x400u; /* 1024 */
            } else {
                sum += ((uint32_t)lut_in[x] << 10) / x;
            }
        }
        uint32_t avg = (uint32_t)(sum >> 2);
        if (avg > 0xff5u) avg = 0xff5u;
        if (avg < 0x300u) avg = 0x300u;
        q10_out[bin] = avg;
    }
}

/* Exact port of qccamcore8992.sys:0x00524f58 (isp_la_pack):
 * Packs 64 Q10 gain values into VFE40/44 24-bit split DMI words:
 *   word[i] = ((y & 0xfff) >> 4) | (((d & 0xff0) | (((y & 0xf) | ((d & 0xf) << 4)) << 12)) << 4)
 * For i=0..62: d = clamp_s12(q10[i+1] - q10[i]).
 * For i=63:    d = clamp_s12((effect5 ? 0 : 0x400) - q10[63]). */
static inline void windows_la40_pack_524f58(const uint32_t q10_in[64],
                                            int effect_mode_5,
                                            uint32_t dmi_out[64])
{
    for (unsigned i = 0; i < 64u; ++i) {
        uint32_t y = q10_in[i];
        int32_t d;
        if (i < 63u) {
            d = (int32_t)q10_in[i + 1u] - (int32_t)y;
        } else {
            d = (effect_mode_5 ? 0 : 0x400) - (int32_t)y;
        }
        if (d > 0x7ff) d = 0x7ff;
        if (d < -0x800) d = -0x800;
        uint32_t ud = (uint32_t)d;
        dmi_out[i] = ((y & 0xfffu) >> 4) |
                     (((ud & 0xff0u) |
                       (((y & 0xfu) | ((ud & 0xfu) << 4)) << 12)) << 4);
    }
}

/* Full end-to-end LA40 LUT pipeline:
 * 8-bit ContrastLUTY -> 0x48f1b8 box smooth -> back to 8-bit -> 0x524ccc -> 0x524f58.
 * Note: when raw_direct != 0, skips 0x48f1b8 (matches 0x524ccc directly on an
 * already-smoothed 8-bit curve). */
static inline void windows_la40_build_dmi(const uint8_t lut_y[256],
                                          int apply_smooth,
                                          uint32_t dmi_out[64])
{
    uint8_t work[256];
    if (apply_smooth) {
        uint16_t y16[256];
        windows_la40_smooth_48f1b8(lut_y, y16);
        for (unsigned i = 0; i < 256u; ++i)
            work[i] = (uint8_t)((y16[i] + 128u) / 257u);
    } else {
        for (unsigned i = 0; i < 256u; ++i)
            work[i] = lut_y[i];
    }
    uint32_t q10[64];
    windows_la40_curve_524ccc(work, q10);
    windows_la40_pack_524f58(q10, 0, dmi_out);
}

/* Synthesize a bounded, monotonic 256-byte ContrastLUTY when the MICOPT export
 * from windows_aec/ is not yet present. Driven by the live tone/exposure index
 * and sensor gain: neutral identity in low light (high gain / dark index),
 * subtle shadow-lift + S-contrast in bright/HDR scenes (matching MICOPT range). */
static inline void windows_la40_synth_tone_lut(int32_t tone_index,
                                               uint32_t total_gain_q8,
                                               uint8_t lut_out[256])
{
    /* Taper contrast strength to 0 at high ISO (>= 4x gain -> Q8 >= 1024) or
     * dark scenes (tone_index >= 354), peaking gently in bright/outdoor scenes. */
    float gain_w = 1.0f;
    if (total_gain_q8 >= 1024u)
        gain_w = 0.0f;
    else if (total_gain_q8 > 512u)
        gain_w = (float)(1024u - total_gain_q8) / 512.0f;

    float tone_w = 1.0f;
    if (tone_index >= 354)
        tone_w = 0.0f;
    else if (tone_index > 180)
        tone_w = (float)(354 - tone_index) / 174.0f;

    float amt = 0.14f * gain_w * tone_w; /* mild S-curve (+/- ~9 levels max) */
    for (unsigned i = 0; i < 256u; ++i) {
        if (i == 0u) {
            lut_out[0] = 0u;
            continue;
        }
        if (i == 255u) {
            lut_out[255] = 255u;
            continue;
        }
        float x = (float)i / 255.0f;
        /* Smooth cubic S-delta: zero at 0, 0.5, 1; slight shadow crush / mid-hi lift */
        float s = x * (1.0f - x) * (2.0f * x - 1.0f);
        float y = x + amt * 2.5f * s;
        if (y < 0.0f) y = 0.0f;
        if (y > 1.0f) y = 1.0f;
        int32_t v = (int32_t)(y * 255.0f + 0.5f);
        if (v < (int32_t)lut_out[i - 1u]) v = (int32_t)lut_out[i - 1u];
        if (v > 255) v = 255;
        lut_out[i] = (uint8_t)v;
    }
}

#endif
