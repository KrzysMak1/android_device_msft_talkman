/*
 * talkman_motion.h - Android standard motion, gesture and device-orientation
 * detectors on top of the 25 Hz ICM-20648 accelerometer stream and the
 * Windows Lumia gesture algorithm (talkman_wingest.c, sub-algorithm 0x30201).
 *
 * NOT 1:1 with Windows: Windows ran sub-algorithms 0x10301 (activity) and
 * 0x30201 (gestures) on the ADSP and exposed Lumia-specific IOCTLs. Android
 * defines standard one-shot/on-change sensor types (SIGNIFICANT_MOTION,
 * PICK_UP_GESTURE, STATIONARY_DETECT, MOTION_DETECT, DEVICE_ORIENTATION) with
 * Android-specific axes, thresholds, and one-shot auto-disable semantics.
 *
 * Pure C99: zero mutable globals, no I/O, no dynamic memory allocation.
 */

#ifndef TALKMAN_MOTION_H
#define TALKMAN_MOTION_H

#include <stddef.h>
#include <stdint.h>

#include "talkman_wingest.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmask of motion sensors tracked by talkman_motion_state. */
enum {
    TM_SIG_MOTION = (1u << 0), /* SENSOR_TYPE_SIGNIFICANT_MOTION (one-shot, wake-up) */
    TM_PICK_UP    = (1u << 1), /* SENSOR_TYPE_PICK_UP_GESTURE    (one-shot, wake-up) */
    TM_STATIONARY = (1u << 2), /* SENSOR_TYPE_STATIONARY_DETECT  (one-shot, wake-up) */
    TM_MOTION     = (1u << 3), /* SENSOR_TYPE_MOTION_DETECT      (one-shot, wake-up) */
    TM_DEV_ORIENT = (1u << 4), /* SENSOR_TYPE_DEVICE_ORIENTATION (on-change) */
    TM_ALL_MASK   = 0x1fu
};

/* Events emitted from one talkman_motion_push() call. */
struct talkman_motion_events {
    uint32_t fired;       /* bitmask of TM_* that triggered */
    int64_t ts_ns[5];     /* CLOCK_BOOTTIME timestamp (ns) for each bit 0..4 */
    int orientation;      /* valid when (fired & TM_DEV_ORIENT): 0..3 */
};

struct talkman_motion_state {
    uint32_t active_mask;
    struct wg_state wg;   /* Bit-exact Windows 0x30201 gesture engine */

    int started;
    int64_t last_ms;

    /* Previous sample in g (for delta / jerk checks) */
    int have_prev;
    float prev_x, prev_y, prev_z;

    /* 1-second (25-sample) dynamic-motion window for SMD & MOTION_DETECT
     * (NOT 1:1 with Windows). */
    int win_n;
    float win_sum_dev;
    float win_max_dev;
    float win_min_x, win_max_x;
    float win_min_y, win_max_y;
    float win_min_z, win_max_z;
    int smd_active_wins;
    int mot_active_wins;

    /* Stationary detector state (>= 5000 ms still, NOT 1:1 with Windows). */
    int sta_samples;
    int sta_ref_valid;
    float sta_ref_x, sta_ref_y, sta_ref_z;

    /* Pick-up gesture state (NOT 1:1 with Windows).
     * Stages: 0 = waiting for resting flat/lowered baseline,
     *         1 = baseline established, watching for lift,
     *         2 = lift observed, waiting for settled viewing posture. */
    int pu_stage;
    int pu_base_cnt;
    float pu_base_x, pu_base_y, pu_base_z;
    int64_t pu_lift_ms;
    float pu_peak_dev;
    int pu_settle_cnt;

    /* Device orientation state (on-change 0..3, NOT 1:1 with Windows). */
    int orient_reported;  /* -1 = none reported yet, else 0..3 */
    int orient_cand;      /* -1 = none */
    int orient_cand_cnt;
};

/* Initialize all state to idle/disabled. */
void talkman_motion_init(struct talkman_motion_state *st);

/* Enable or disable one sensor bit (one of TM_*).
 * Enabling resets that detector's transient state so it cannot fire on stale
 * pre-activation history; disabling clears its armed bit immediately. */
void talkman_motion_set_enabled(struct talkman_motion_state *st,
                                uint32_t bit, int enabled);

/* Notify a stream discontinuity (FIFO overflow, suspend gap > 4 s, clock jump).
 * Resets transient accumulators without firing any one-shot sensor; keeps
 * armed masks and last reported device orientation. */
void talkman_motion_break(struct talkman_motion_state *st);

/* Feed `count` 25 Hz calibrated accelerometer samples (m/s^2, CLOCK_BOOTTIME ms).
 * Any triggered one-shot bit in `out->fired` is automatically disarmed inside
 * `st->active_mask`. */
void talkman_motion_push(struct talkman_motion_state *st,
                         const int64_t *t_ms,
                         const float *x_ms2,
                         const float *y_ms2,
                         const float *z_ms2,
                         size_t count,
                         struct talkman_motion_events *out);

#ifdef __cplusplus
}
#endif

#endif /* TALKMAN_MOTION_H */
