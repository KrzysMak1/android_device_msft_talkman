/*
 * QPDS-T900 (APDS-9930) lux conversion as done by the Windows 10 Mobile driver
 * AlsPrxAlphamon.dll on the Lumia 950.
 *
 * The coefficients and the per-handset factory calibration live in the DPP
 * partition (\MMO\Sensors\ALS_AVAGO_QPDST900.bin). init.talkman.rc copies that
 * file at boot; nothing specific to one handset is built into the ROM.
 *
 * Pure functions only, so the same code is tested on the build host
 * (checked on the host).
 */
#ifndef TALKMAN_ALS_H
#define TALKMAN_ALS_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ALS_DPP_SIZE 424
#define ALS_CORR_MAX 8
#define ALS_HIST_LEN 5
#define ALS_LUX_SATURATED 1000000.0f

struct als_cal {
    float cal;          /* per handset: factory irradiance calibration */
    float vis_cc;
    float ir_cc;
    int vis_dark;
    int ir_dark;
    float ga;           /* cover glass attenuation */
    float b;
    float c;
    float d;
    unsigned n_corr;
    float corr_lux[ALS_CORR_MAX];
    float corr_fac[ALS_CORR_MAX];
    int dyn_range_ext;
    float ch_ratio_min;
    float ch_ratio_max;
    float ch_ratio_def;
};

/*
 * What the Windows driver keeps between samples: the last valid CH1/CH0 ratios
 * (value * 1e7) and the last reading. It survives sensor stop and start.
 */
struct als_state {
    uint32_t ratio[ALS_HIST_LEN];
    unsigned n;
    unsigned pos;
    float last;
    int have_last;
};

/* Built-in values of the Windows driver, used when it has no DPP file. */
static inline void als_cal_defaults(struct als_cal *cal)
{
    memset(cal, 0, sizeof(*cal));
    cal->cal = 1.0f;
    cal->vis_cc = 1.0f;
    cal->ir_cc = 1.0f;
    cal->ga = 11.594f;
    cal->b = 1.891f;
    cal->c = 0.497f;
    cal->d = 0.921f;
    cal->ch_ratio_min = 0.40f;
    cal->ch_ratio_max = 0.50f;
    cal->ch_ratio_def = 0.45f;
}

static inline uint32_t als_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline float als_lef(const uint8_t *p)
{
    uint32_t u = als_le32(p);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static inline int als_in(float v, float lo, float hi)
{
    return isfinite(v) && v >= lo && v <= hi;
}

/* A CH1/CH0 ratio is usable (pushed to the history) only below this value. */
static inline float als_ratio_limit(const struct als_cal *cal)
{
    float limit = fmaxf(cal->c / cal->d, 1.0f / cal->b);
    return limit < 1.0f ? limit : 1.0f;
}

/* max(v - B*i, C*v - D*i) scaled to lux, before the correction table. */
static inline float als_raw_lux(const struct als_cal *cal, float vis, float ir,
                                float t_ms, int gain)
{
    float iac1 = vis - cal->b * ir;
    float iac2 = cal->c * vis - cal->d * ir;
    float iac = iac1 > iac2 ? iac1 : iac2;
    if (!(iac > 0.0f))
        return 0.0f;
    return cal->ga * 52.0f * cal->cal / (t_ms * (float)gain) * iac;
}

/* Returns 0 and fills cal, or -1 and leaves cal untouched. */
static inline int als_cal_parse(struct als_cal *cal, const uint8_t *buf, size_t len)
{
    struct als_cal c;
    unsigned i;
    if (len < ALS_DPP_SIZE || als_le32(buf) != ALS_DPP_SIZE ||
        memcmp(buf + 4, "AVAGO", 6) != 0 || memcmp(buf + 0x14, "QPDS-T900", 10) != 0)
        return -1;
    als_cal_defaults(&c);
    c.cal = als_lef(buf + 0x24);
    c.vis_cc = als_lef(buf + 0x28);
    c.vis_dark = (int16_t)(buf[0x2c] | (buf[0x2d] << 8));
    c.ir_cc = als_lef(buf + 0x30);
    c.ir_dark = (int16_t)(buf[0x34] | (buf[0x35] << 8));
    c.ga = als_lef(buf + 0x38);
    c.b = als_lef(buf + 0x3c);
    c.c = als_lef(buf + 0x40);
    c.d = als_lef(buf + 0x44);
    c.n_corr = als_le32(buf + 0x154);
    if (!als_in(c.cal, 0.25f, 4.0f) || !als_in(c.vis_cc, 0.25f, 4.0f) ||
        !als_in(c.ir_cc, 0.25f, 4.0f) || !als_in(c.ga, 0.5f, 50.0f) ||
        !als_in(c.b, 0.0f, 5.0f) || !als_in(c.c, 0.0f, 5.0f) || !als_in(c.d, 0.0f, 5.0f) ||
        c.vis_dark < -100 || c.vis_dark > 100 || c.ir_dark < -100 || c.ir_dark > 100 ||
        c.n_corr > ALS_CORR_MAX)
        return -1;
    for (i = 0; i < c.n_corr; i++) {
        c.corr_lux[i] = (float)als_le32(buf + 0x158 + 8 * i);
        c.corr_fac[i] = als_lef(buf + 0x15c + 8 * i);
        if (!als_in(c.corr_fac[i], 0.25f, 4.0f))
            return -1;
    }
    c.dyn_range_ext = als_le32(buf + 0x198) != 0;
    c.ch_ratio_min = als_lef(buf + 0x19c);
    c.ch_ratio_max = als_lef(buf + 0x1a0);
    c.ch_ratio_def = als_lef(buf + 0x1a4);
    if (!als_in(c.ch_ratio_min, 0.0f, 1.0f) || !als_in(c.ch_ratio_max, 0.0f, 1.0f) ||
        !als_in(c.ch_ratio_def, 0.05f, 1.0f)) {
        c.ch_ratio_min = 0.40f;
        c.ch_ratio_max = 0.50f;
        c.ch_ratio_def = 0.45f;
    }
    /*
     * NOT 1:1 with Windows: reject coefficients that would read a constant 0
     * for ordinary light (CH1/CH0 below 0.3 must give lux above 0).
     */
    if (!(als_ratio_limit(&c) >= 0.3f) ||
        !(als_raw_lux(&c, (float)(1000 - c.vis_dark) * c.vis_cc,
                      (float)(200 - c.ir_dark) * c.ir_cc, 101.0f, 1) > 0.0f))
        return -1;
    *cal = c;
    return 0;
}

/* Same walk as the driver; the table is used in file order, not sorted. */
static inline float als_corr(const struct als_cal *cal, float lux)
{
    unsigned i;
    if (cal->n_corr == 0)
        return 1.0f;
    if (!(cal->corr_lux[0] < lux))
        return cal->corr_fac[0];
    for (i = 0; i + 1 < cal->n_corr; i++) {
        if (lux <= cal->corr_lux[i + 1]) {
            float span = cal->corr_lux[i + 1] - cal->corr_lux[i];
            if (span == 0.0f)
                return cal->corr_fac[i];
            return (lux - cal->corr_lux[i]) * (cal->corr_fac[i + 1] - cal->corr_fac[i]) /
                   span + cal->corr_fac[i];
        }
    }
    return cal->corr_fac[cal->n_corr - 1];
}

static const int k_als_gain[4] = { 1, 8, 16, 120 };

/* APDS-9930 maximum count for a given integration time (1024 per cycle - 1). */
static inline unsigned als_full_scale(int atime_cycles)
{
    unsigned fs = (unsigned)atime_cycles * 1024u - 1u;
    return fs > 65535u ? 65535u : fs;
}

static inline float als_ratio_mean(const struct als_state *st)
{
    uint64_t sum = 0;
    unsigned i;
    for (i = 0; i < st->n; i++)
        sum += st->ratio[i];
    return (float)(uint32_t)(sum / st->n) / 1e7f;
}

/*
 * History update of the driver: a jump of 10% or more from the mean empties the
 * history; a ratio at or above the limit (mostly infrared) is never stored.
 */
static inline void als_ratio_push(const struct als_cal *cal, struct als_state *st, float r)
{
    if (st->n) {
        float mean = als_ratio_mean(st);
        if (fabsf(r - mean) >= mean * 10.0f / 100.0f)
            st->n = st->pos = 0;
    }
    if (r < als_ratio_limit(cal)) {
        st->ratio[st->pos] = r > 0.0f ? (uint32_t)(r * 1e7f + 0.5f) : 0u;
        st->pos = (st->pos + 1) % ALS_HIST_LEN;
        if (st->n < ALS_HIST_LEN)
            st->n++;
    }
}

static inline float als_finish(const struct als_cal *cal, float lux)
{
    lux *= als_corr(cal, lux);
    return lux < ALS_LUX_SATURATED ? lux : ALS_LUX_SATURATED;
}

/*
 * One sample, as AlsPrxAlphamon.dll FUN_1000f6f4 and its caller handle it.
 * Returns 0 and writes *out, or -1 when there is no reading yet (no usable
 * ratio and no earlier value). The IR part is not taken from the sample but
 * from the mean ratio of the history, so a high-IR sample cannot read as 0;
 * without a history the previous reading is repeated.
 */
static inline int als_lux(const struct als_cal *cal, struct als_state *st,
                          unsigned ch0, unsigned ch1, int atime_cycles,
                          unsigned gain_idx, float *out)
{
    unsigned fs = als_full_scale(atime_cycles);
    float t_ms = ceilf((float)atime_cycles * 2.72f);
    int gain = k_als_gain[gain_idx & 3];
    float vis = (float)((int)ch0 - cal->vis_dark) * cal->vis_cc;
    float ir = (float)((int)ch1 - cal->ir_dark) * cal->ir_cc;
    /* NOT 1:1 with Windows: it compares with fs + 1, which the chip never reaches. */
    int sat0 = ch0 >= fs, sat1 = ch1 >= fs;
    float lux;

    if (vis < 0.01f) {
        lux = 0.0f;
    } else {
        if (!sat0 && !sat1)
            als_ratio_push(cal, st, ir / vis);
        if (sat0 && !sat1 && cal->dyn_range_ext) {
            float mean = st->n ? als_ratio_mean(st) : cal->ch_ratio_def;
            float ratio = mean >= cal->ch_ratio_min && mean <= cal->ch_ratio_max ?
                          mean : cal->ch_ratio_def;
            float full = (float)((int)fs - cal->vis_dark) * cal->vis_cc;
            float bound;
            lux = als_finish(cal, als_raw_lux(cal, ir / ratio, ir, t_ms, gain));
            /*
             * NOT 1:1 with Windows: not below what a full CH0 with the last
             * ratio means, nor below the previous reading.
             */
            bound = als_finish(cal, als_raw_lux(cal, full, full * mean, t_ms, gain));
            if (bound > lux)
                lux = bound;
            if (st->have_last && st->last > lux)
                lux = st->last;
        } else if (sat0 || (sat1 && !st->n)) {
            lux = ALS_LUX_SATURATED;
        } else if (st->n) {
            lux = als_finish(cal, als_raw_lux(cal, vis, als_ratio_mean(st) * vis,
                                              t_ms, gain));
        } else if (st->have_last) {
            lux = st->last;
        } else {
            return -1;
        }
    }
    st->last = lux;
    st->have_last = 1;
    *out = lux;
    return 0;
}

/*
 * Gain for the next integration. The thresholds are the Windows ones (decrease
 * at 3/4 of full scale, increase below 1/100), one step at a time; a clipped
 * sample goes straight to 1x.
 */
static inline unsigned als_next_gain(unsigned ch0, unsigned ch1, int atime_cycles,
                                     unsigned gain_idx)
{
    unsigned fs = als_full_scale(atime_cycles);
    unsigned peak = ch0 > ch1 ? ch0 : ch1;
    if (peak >= fs)
        return 0;
    if (peak >= fs / 4 * 3 && gain_idx > 0)
        return gain_idx - 1;
    if (peak <= fs / 100 && gain_idx < 3)
        return gain_idx + 1;
    return gain_idx;
}

/*
 * A sample that only serves to pick the gain: clipped above 1x, or (as in
 * Windows) nearly empty while a higher gain is still available.
 */
static inline int als_skip_sample(unsigned ch0, unsigned ch1, int atime_cycles,
                                  unsigned gain_idx)
{
    unsigned fs = als_full_scale(atime_cycles);
    unsigned next = als_next_gain(ch0, ch1, atime_cycles, gain_idx);
    if ((ch0 >= fs || ch1 >= fs) && next != gain_idx)
        return 1;
    return next > gain_idx && ch0 <= (unsigned)atime_cycles;
}

/*
 * Exact Windows 10 Mobile AlsPrxAlphamon.dll auto-gain thresholds and step rules
 * (FUN_1000837c + FUN_10002850, verified against ARM binary in Unicorn for 18 cycles):
 *   decr2 = cycles * 1024           (18432 for 18 cycles) -> gain -= 2
 *   decr1 = (cycles * 768000)/1000  (13824 for 18 cycles, 75%) -> gain -= 1
 *   incr1 = (cycles * 10240)/1000   (184   for 18 cycles, 1.0%) -> gain += 1
 *   incr2 = (cycles * 1024)/1000    (18    for 18 cycles, 0.1%) -> gain += 2
 *
 * Returns the next gain index [0..3], and sets *skip_out = 1 when FUN_10002850
 * returns 0xc00000a3 (skip sample because gain decreased at >= decr1, or gain
 * increased at <= incr2). Note: a 1-step increase (incr2 < ch0 <= incr1) keeps
 * the current sample while stepping gain up for the next integration.
 */
static inline unsigned als_win_gain_step(unsigned ch0, int atime_cycles,
                                         unsigned gain_idx, int *skip_out)
{
    int decr2 = atime_cycles * 1024;
    int decr1 = (int)(((int64_t)atime_cycles * 768000LL) / 1000LL);
    int incr1 = (int)(((int64_t)atime_cycles * 10240LL) / 1000LL);
    int incr2 = (atime_cycles * 1024) / 1000;
    int g = (int)gain_idx;
    int c = (int)ch0;
    int skip = 0;

    if (c < decr2) {
        if (c < decr1) {
            if (c <= incr2)
                g += 2;
            else if (c <= incr1)
                g += 1;
        } else {
            g -= 1;
        }
    } else {
        g -= 2;
    }

    if (g < 0)
        g = 0;
    else if (g > 3)
        g = 3;

    if (((unsigned)g < gain_idx && c >= decr1) ||
        ((unsigned)g > gain_idx && c <= incr2))
        skip = 1;

    if (skip_out)
        *skip_out = skip;
    return (unsigned)g;
}

/*
 * Windows AlsPrxAlphamon.dll FUN_10002a70 change-sensitivity check (0x848 = 5.0%):
 * first valid sample always reports; subsequent samples report when last == 0 and
 * lux != 0, or |lux - last| * 100 / last >= 5.0%.
 */
static inline int als_win_should_report(int have_last, float last_lux, float lux)
{
    if (!have_last)
        return 1;
    if (last_lux == 0.0f)
        return lux != 0.0f;
    return fabsf(((lux - last_lux) * 100.0f) / last_lux) >= 5.0f;
}

#endif
