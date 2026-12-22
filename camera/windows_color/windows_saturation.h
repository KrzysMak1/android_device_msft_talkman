#ifndef TALKMAN_WINDOWS_SATURATION_H
#define TALKMAN_WINDOWS_SATURATION_H

#include <stdint.h>

/* DCC 0006/0f YBoost saturation tables (rear 0x2ea92, front 0x0bd06).
 * Dark, mid and bright rows coincide for each of these modules. */
static inline float windows_sat_gain(unsigned sensor, unsigned total_q8)
{
    static const unsigned rear_x[] = {256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
    static const unsigned rear_y[] = {128, 128, 128, 128, 128, 128, 108, 88};
    static const unsigned front_x[] = {256, 512, 1024, 2048, 3072, 4096};
    static const unsigned front_y[] = {128, 128, 128, 128, 118, 108};
    const unsigned *x = sensor ? front_x : rear_x;
    const unsigned *y = sensor ? front_y : rear_y;
    unsigned n = sensor ? 6 : 8;
    if (total_q8 <= x[0])
        return 1;
    for (unsigned i = 1; i < n; ++i) {
        if (total_q8 <= x[i]) {
            float t = (float)(total_q8 - x[i - 1]) / (x[i] - x[i - 1]);
            return ((1 - t) * y[i - 1] + t * y[i]) / 128.f;
        }
    }
    return y[n - 1] / 128.f;
}

/* Icaros.dll:0x100cf1e8 truncating gain product: (ag_q8 * dg_q8) >> 8. */
static inline uint32_t windows_vibrance_total_gain_q8(uint32_t ag_q8, uint32_t dg_q8)
{
    return (uint32_t)(((uint64_t)ag_q8 * (uint64_t)dg_q8) >> 8);
}

/* Exact Windows DCC 0006/0f iColorVibranceGainStep / Strength / SkinVibranceStrength
 * (verified byte-for-byte identical in windows-rear.dcc @ 0x2ea92+712 and
 * windows-front.dcc @ 0x0bd06+712), scaled by /100.0f per Icaros.dll:0x10124280. */
static inline float windows_vibrance_interp_u16(const uint16_t *xs, const uint16_t *ys,
                                                unsigned n, uint32_t total_q8)
{
    if (total_q8 <= xs[0])
        return (float)ys[0] / 100.0f;
    for (unsigned i = 1; i < n; ++i) {
        if (total_q8 <= xs[i]) {
            float t = (float)(total_q8 - xs[i - 1]) / (float)(xs[i] - xs[i - 1]);
            float v = (1.0f - t) * (float)ys[i - 1] + t * (float)ys[i];
            return v / 100.0f;
        }
    }
    return (float)ys[n - 1] / 100.0f;
}

static inline void windows_vibrance_dcc_select(int win, unsigned sensor, uint32_t ag_q8,
                                               uint32_t dg_q8, uint32_t *out_total_q8,
                                               float *out_vib_strength,
                                               float *out_skin_strength,
                                               float *out_yboost_sat)
{
    static const uint16_t gain_steps[8] = {
        256, 512, 1024, 2048, 4096, 8192, 16384, 32768
    };
    static const uint16_t vib_strength[8] = {
        35, 35, 35, 35, 40, 30, 20, 10
    };
    static const uint16_t skin_strength[8] = {
        15, 15, 15, 15, 15, 10, 10, 10
    };
    uint32_t total_q8 = windows_vibrance_total_gain_q8(ag_q8, dg_q8);
    if (out_total_q8)
        *out_total_q8 = total_q8;
    if (win) {
        /* Icaros 0x100cf2c4 -> 0x100ce082..a8: first unsigned knot
         * >= the truncated gain product, or the last entry on overflow. */
        unsigned i = 0;
        while (i < 7 && total_q8 > gain_steps[i]) ++i;
        if (out_vib_strength) *out_vib_strength = vib_strength[i] / 100.f;
        if (out_skin_strength) *out_skin_strength = skin_strength[i] / 100.f;
    } else {
        if (out_vib_strength)
            *out_vib_strength = windows_vibrance_interp_u16(gain_steps, vib_strength, 8u, total_q8);
        if (out_skin_strength)
            *out_skin_strength = windows_vibrance_interp_u16(gain_steps, skin_strength, 8u, total_q8);
    }
    if (out_yboost_sat)
        *out_yboost_sat = windows_sat_gain(sensor, total_q8);
}

static inline void windows_vibrance_dcc_params(unsigned sensor, uint32_t ag_q8,
        uint32_t dg_q8, uint32_t *total, float *vib, float *skin, float *sat)
{
    windows_vibrance_dcc_select(0, sensor, ag_q8, dg_q8, total, vib, skin, sat);
}

/* Legacy winsat=1 helper (kept strictly for re16.vibrance=0 backwards compatibility).
 * Post-multiply each output pixel by Y + scale * (RGB - Y). */
static inline void windows_sat_matrix(float rgb[9], float scale)
{
    for (unsigned c = 0; c < 3; ++c) {
        float luma = .299f * rgb[c] + .587f * rgb[3 + c] + .114f * rgb[6 + c];
        for (unsigned row = 0; row < 3; ++row)
            rgb[3 * row + c] = luma + scale * (rgb[3 * row + c] - luma);
    }
}
#endif
