/* Exposure-normalised RGB scene comparison for continuous AF (CAF).
 *
 * Switch: persist.camera.talkman.cafexpnorm=1 (off by default).
 *
 * Problem: NIPS CAF receives 8-bit R/G/B scene planes converted directly from
 * raw linear ISP44 Bayer Grid sums (0x493368) with no compensation for exposure
 * changes caused by our own AE. When AE steps or drifts (e.g. pointing at a
 * monitor), raw plane intensity scales proportionally to exposure, pushing
 * NIPS rgbMotion across its retrigger threshold and restarting CAF.
 *
 * Compensation: anchor the exposure baseline (ref_eff_us) and global RGB mean
 * (ref_mean) on the first valid CAF frame after BEGIN/reset, track a short
 * 4-frame window of AE gain-weighted exposure to tolerate the ~2-3 frame
 * sensor/ISP pipeline lag without dipping, clamp the observed mean ratio into
 * the AE-explained exposure band [E_min/E_ref, E_max/E_ref], and scale all
 * three R/G/B planes by 1/r_comp into private output buffers.
 *   - Static scene + AE exposure change -> pixels stay at ref exposure level.
 *   - Real scene motion or lighting change with steady AE -> preserved intact.
 *   - Scale clamped to [0.25, 4.0] (+-2 EV) to prevent clipping/crushing.
 *
 * NOT 1:1 with Windows. */
#ifndef TALKMAN_AF_CAF_EXP_NORM_H
#define TALKMAN_AF_CAF_EXP_NORM_H

#include <stdint.h>
#include <string.h>

#define AF_CAF_EXP_NORM_PROP "persist.camera.talkman.cafexpnorm"
#define AF_CAF_EXP_NORM_CELLS 3072u /* 64x48 ISP44 BG grid */
#define AF_CAF_EXP_NORM_LAG_WINDOW 4u
#define AF_CAF_EXP_NORM_MISSING_HOLD 5u
#define AF_CAF_EXP_NORM_MIN_SCALE 0.25f
#define AF_CAF_EXP_NORM_MAX_SCALE 4.0f

struct af_caf_exp_norm {
    uint64_t ref_eff_us;
    float ref_mean;
    uint64_t hist_eff_us[AF_CAF_EXP_NORM_LAG_WINDOW];
    unsigned hist_len;
    unsigned hist_pos;
    unsigned domain;        /* 0 none, 1 effective(flags&64), 2 et*ag(flags&4) */
    unsigned missing_frames;
    float last_scale;
    unsigned reports;
    uint8_t planes[3][AF_CAF_EXP_NORM_CELLS];
};

struct af_caf_exp_norm_info {
    uint64_t eff_us;
    uint64_t ref_eff_us;
    float scale;
    float raw_mean;
    float norm_mean;
    unsigned applied;
};

static inline int af_caf_exp_norm_prop_enabled(int len, char value)
{
    return len == 1 && value == '1';
}

static inline void af_caf_exp_norm_reset(struct af_caf_exp_norm *st)
{
    if (!st)
        return;
    memset(st, 0, sizeof(*st));
    st->last_scale = 1.0f;
}

/* Extract the gain-weighted exposure product (microseconds * gain) from the
 * existing AF request fields. Prefer flags&64 (full AG*DG effective duration
 * from af_live_bridge.c); fall back to AE exposure_us * analog_gain_q8 / 256. */
static inline uint64_t af_caf_exp_norm_extract(uint32_t flags, uint32_t reserved0,
        uint32_t ae_exposure_us, uint16_t ae_analog_q8, unsigned *out_domain)
{
    if ((flags & 64u) && reserved0 > 0u && reserved0 <= 0x7fffffffu) {
        if (out_domain)
            *out_domain = 1u;
        return (uint64_t)reserved0;
    }
    if ((flags & 4u) && ae_exposure_us > 0u && ae_analog_q8 >= 256u) {
        if (out_domain)
            *out_domain = 2u;
        return ((uint64_t)ae_exposure_us * (uint64_t)ae_analog_q8) / 256u;
    }
    if (out_domain)
        *out_domain = 0u;
    return 0u;
}

static inline float af_caf_exp_norm_planes_mean(const uint8_t *const src[3], unsigned cells)
{
    if (!cells)
        return 0.0f;
    uint64_t sum = 0;
    for (unsigned c = 0; c < 3u; ++c) {
        const uint8_t *p = src[c];
        for (unsigned i = 0; i < cells; ++i)
            sum += p[i];
    }
    return (float)((double)sum / (3.0 * (double)cells));
}

/* Produce exposure-normalised 8-bit R/G/B planes in st->planes[0..2].
 * Returns 1 when st->planes should be fed to NIPS, 0 when input is invalid. */
static inline int af_caf_exp_norm_apply(struct af_caf_exp_norm *st,
        const uint8_t *const src[3], unsigned cells,
        uint64_t eff_us, unsigned domain,
        struct af_caf_exp_norm_info *info)
{
    if (info)
        memset(info, 0, sizeof(*info));
    if (!st || !src || !src[0] || !src[1] || !src[2] ||
        !cells || cells > AF_CAF_EXP_NORM_CELLS)
        return 0;

    const float raw_mean = af_caf_exp_norm_planes_mean(src, cells);
    float scale = 1.0f;

    if (!eff_us || !domain) {
        /* Hold last scale briefly on transient missing AE snapshot to avoid a
         * single-frame brightness jump; reset to unity if missing persists. */
        if (st->ref_eff_us && st->missing_frames < AF_CAF_EXP_NORM_MISSING_HOLD) {
            ++st->missing_frames;
            scale = st->last_scale;
        } else {
            scale = 1.0f;
        }
    } else {
        st->missing_frames = 0u;
        if (!st->ref_eff_us || st->domain != domain) {
            st->ref_eff_us = eff_us;
            st->ref_mean = raw_mean;
            st->domain = domain;
            st->hist_eff_us[0] = eff_us;
            st->hist_len = 1u;
            st->hist_pos = 1u % AF_CAF_EXP_NORM_LAG_WINDOW;
            st->last_scale = 1.0f;
            scale = 1.0f;
        } else {
            st->hist_eff_us[st->hist_pos] = eff_us;
            st->hist_pos = (st->hist_pos + 1u) % AF_CAF_EXP_NORM_LAG_WINDOW;
            if (st->hist_len < AF_CAF_EXP_NORM_LAG_WINDOW)
                ++st->hist_len;

            uint64_t lo_eff = st->hist_eff_us[0];
            uint64_t hi_eff = st->hist_eff_us[0];
            for (unsigned i = 1u; i < st->hist_len; ++i) {
                if (st->hist_eff_us[i] < lo_eff)
                    lo_eff = st->hist_eff_us[i];
                if (st->hist_eff_us[i] > hi_eff)
                    hi_eff = st->hist_eff_us[i];
            }

            const double r_lo = (double)lo_eff / (double)st->ref_eff_us;
            const double r_hi = (double)hi_eff / (double)st->ref_eff_us;
            double r_comp = (double)eff_us / (double)st->ref_eff_us;

            /* During an AE step (lo_eff != hi_eff), sensor/ISP latency delays
             * when the new exposure actually lands in the BG grid. Clamp the
             * observed mean ratio into [r_lo, r_hi] so frames before the new
             * exposure lands are not over-compensated, while frames with steady
             * AE (r_lo == r_hi) still apply exact r_lo == E_t / E_ref. */
            if (st->ref_mean >= 4.0f && raw_mean >= 1.0f) {
                double r_obs = (double)raw_mean / (double)st->ref_mean;
                if (r_obs < r_lo)
                    r_comp = r_lo;
                else if (r_obs > r_hi)
                    r_comp = r_hi;
                else
                    r_comp = r_obs;
            } else {
                if (r_comp < r_lo)
                    r_comp = r_lo;
                else if (r_comp > r_hi)
                    r_comp = r_hi;
            }

            if (r_comp > 0.0)
                scale = (float)(1.0 / r_comp);
            if (scale < AF_CAF_EXP_NORM_MIN_SCALE)
                scale = AF_CAF_EXP_NORM_MIN_SCALE;
            else if (scale > AF_CAF_EXP_NORM_MAX_SCALE)
                scale = AF_CAF_EXP_NORM_MAX_SCALE;
            st->last_scale = scale;
        }
    }

    uint64_t norm_sum = 0;
    for (unsigned c = 0; c < 3u; ++c) {
        const uint8_t *in_p = src[c];
        uint8_t *out_p = st->planes[c];
        if (scale == 1.0f) {
            memcpy(out_p, in_p, cells);
            for (unsigned i = 0; i < cells; ++i)
                norm_sum += out_p[i];
        } else {
            for (unsigned i = 0; i < cells; ++i) {
                float v = (float)in_p[i] * scale + 0.5f;
                uint8_t q = v >= 255.0f ? 255u : (v <= 0.0f ? 0u : (uint8_t)v);
                out_p[i] = q;
                norm_sum += q;
            }
        }
    }

    if (info) {
        info->eff_us = eff_us;
        info->ref_eff_us = st->ref_eff_us;
        info->scale = scale;
        info->raw_mean = raw_mean;
        info->norm_mean = (float)((double)norm_sum / (3.0 * (double)cells));
        info->applied = 1u;
    }
    return 1;
}

#endif
