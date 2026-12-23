/* Nominal ALS branch for the QPDS-T900 only. The caller serializes access.
 * The only I/O is the existing sensor-bus write callback; the host test injects
 * a fake. PD gain, LED drive, the proximity enable bit and threshold are not
 * adjusted by the ALS gain loop. No calibration file or property is read.
 */
#pragma once
#include "talkman_als_math.h"

enum { TM_ALS_ID = 0x39, TM_ALS_ATIME_CYCLES = 37 };
#define TM_ALS_SETTLE_NS INT64_C(250000000)

struct tm_nominal_als {
    struct als_cal cal;
    struct als_state history;
    unsigned gain, wanted;
    int known, active, pending;
    int64_t ready;
};

typedef int (*tm_als_write)(uint8_t, uint8_t);
typedef int64_t (*tm_als_time)(void);

static inline void tm_als_init(struct tm_nominal_als *s, int measured_id)
{
    memset(s, 0, sizeof(*s));
    als_cal_defaults(&s->cal);    /* beaa225d's no-calibration fallback */
    s->known = measured_id == TM_ALS_ID;
}

static inline int tm_als_try_write(tm_als_write wr, uint8_t reg, uint8_t val)
{
    for (int attempt = 0; attempt < 3; ++attempt)
        if (wr(reg, val) == 0) return 1;
    return 0;
}

static inline void tm_als_restart(struct tm_nominal_als *s, tm_als_write wr, tm_als_time now)
{
    if (!s->known || !s->active) return;
    s->pending = 1;
    /* Control assignments match both normal APDS HALs: PON|PEN while ALS
     * integration is stopped, then PON|AEN|PEN. The 0x20 control base never changes. */
    if (!tm_als_try_write(wr, 0x00, 0x05) ||
        !tm_als_try_write(wr, 0x01, 256 - TM_ALS_ATIME_CYCLES) ||
        !tm_als_try_write(wr, 0x0f, (uint8_t)(0x20 | s->wanted))) return;
    s->gain = s->wanted;
    if (!tm_als_try_write(wr, 0x00, 0x07)) return;
    s->pending = 0;
    s->ready = now() + TM_ALS_SETTLE_NS;
}

static inline void tm_als_activate(struct tm_nominal_als *s, int enabled,
                                   tm_als_write wr, tm_als_time now)
{
    s->active = enabled && s->known;
    s->pending = 0;
    if (s->active) {
        s->wanted = 2;  /* 16x at each activation, as on 19.1. */
        tm_als_restart(s, wr, now);
    }
}

/* Retry before the normal CH0/CH1/PDATA read. A failed transfer must not
 * prevent a pending gain restart. Proximity is serviced even while settling. */
static inline void tm_als_prepare_read(struct tm_nominal_als *s, tm_als_write wr,
                                       tm_als_time now)
{
    if (s->pending && s->active && s->known)
        tm_als_restart(s, wr, now);
}

/* Process the counts using the gain of their completed integration only. */
static inline int tm_als_sample(struct tm_nominal_als *s, unsigned ch0, unsigned ch1,
                                float *out, tm_als_write wr, tm_als_time now)
{
    if (!s->active || !s->known || s->pending) return 0;
    if (now() < s->ready) return 0;
    unsigned next = als_next_gain(ch0, ch1, TM_ALS_ATIME_CYCLES, s->gain);
    int got = !als_skip_sample(ch0, ch1, TM_ALS_ATIME_CYCLES, s->gain) &&
              als_lux(&s->cal, &s->history, ch0, ch1, TM_ALS_ATIME_CYCLES, s->gain, out) == 0;
    if (next != s->gain) {
        s->wanted = next;
        tm_als_restart(s, wr, now);
    }
    return got;
}
