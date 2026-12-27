/*
 * talkman_motion.c - Android standard motion, pick-up gesture, stationary/motion
 * detect, and device orientation detectors on the 25 Hz accelerometer stream.
 *
 * Uses talkman_wingest.c (bit-exact Windows DSP sub-algorithm 0x30201) together
 * with Android-contract state machines (clearly marked NOT 1:1 with Windows).
 *
 * Pure C99: zero mutable globals, no I/O, no dynamic memory allocation.
 */

#include "talkman_motion.h"

#include <math.h>
#include <string.h>

#define TM_GRAVITY_MS2   9.80665f
#define TM_GAP_MS        4000
#define TM_WIN_SAMPLES   25       /* 1.0 s at 25 Hz */
#define TM_STA_SAMPLES   125      /* 5.0 s at 25 Hz */
#define TM_RAD_TO_DEG    57.2957795f

static void reset_window(struct talkman_motion_state *st)
{
    st->win_n = 0;
    st->win_sum_dev = 0.0f;
    st->win_max_dev = 0.0f;
    st->win_min_x = st->win_min_y = st->win_min_z = 1e6f;
    st->win_max_x = st->win_max_y = st->win_max_z = -1e6f;
}

static void reset_pickup(struct talkman_motion_state *st)
{
    st->pu_stage = 0;
    st->pu_base_cnt = 0;
    st->pu_base_x = st->pu_base_y = st->pu_base_z = 0.0f;
    st->pu_lift_ms = 0;
    st->pu_peak_dev = 0.0f;
    st->pu_settle_cnt = 0;
}

static void reset_stationary(struct talkman_motion_state *st)
{
    st->sta_samples = 0;
    st->sta_ref_valid = 0;
    st->sta_ref_x = st->sta_ref_y = st->sta_ref_z = 0.0f;
}

void talkman_motion_init(struct talkman_motion_state *st)
{
    if (!st)
        return;
    memset(st, 0, sizeof(*st));
    wg_init(&st->wg, WG_GEST_PICKUP | WG_GEST_SHAKE | WG_GEST_MOTION |
                     WG_GEST_STATIONARY | WG_GEST_TILT60);
    reset_window(st);
    st->orient_reported = -1;
    st->orient_cand = -1;
}

void talkman_motion_break(struct talkman_motion_state *st)
{
    if (!st)
        return;
    st->started = 0;
    st->have_prev = 0;
    reset_window(st);
    st->smd_active_wins = 0;
    st->mot_active_wins = 0;
    reset_stationary(st);
    reset_pickup(st);
    st->orient_cand = -1;
    st->orient_cand_cnt = 0;
    wg_init(&st->wg, WG_GEST_PICKUP | WG_GEST_SHAKE | WG_GEST_MOTION |
                     WG_GEST_STATIONARY | WG_GEST_TILT60);
}

void talkman_motion_set_enabled(struct talkman_motion_state *st,
                                uint32_t bit, int enabled)
{
    if (!st || !(bit & TM_ALL_MASK))
        return;
    if (enabled) {
        st->active_mask |= bit;
        if (bit & TM_SIG_MOTION) {
            st->smd_active_wins = 0;
            reset_window(st);
        }
        if (bit & TM_MOTION) {
            st->mot_active_wins = 0;
            reset_window(st);
        }
        if (bit & TM_STATIONARY)
            reset_stationary(st);
        if (bit & TM_PICK_UP)
            reset_pickup(st);
        if (bit & TM_DEV_ORIENT) {
            st->orient_reported = -1;
            st->orient_cand = -1;
            st->orient_cand_cnt = 0;
        }
        if (st->active_mask == bit) {
            /* First active motion client: start cleanly. */
            talkman_motion_break(st);
        }
    } else {
        st->active_mask &= ~bit;
        if (bit & TM_SIG_MOTION) st->smd_active_wins = 0;
        if (bit & TM_MOTION)     st->mot_active_wins = 0;
        if (bit & TM_STATIONARY) reset_stationary(st);
        if (bit & TM_PICK_UP)    reset_pickup(st);
        if (bit & TM_DEV_ORIENT) {
            st->orient_reported = -1;
            st->orient_cand = -1;
            st->orient_cand_cnt = 0;
        }
    }
}

/*
 * NOT 1:1 with Windows.
 * Android TYPE_DEVICE_ORIENTATION quadrant with 15-degree hysteresis:
 *   0 = portrait upright (+Y), 1 = landscape left (+X),
 *   2 = reverse portrait (-Y), 3 = landscape right (-X).
 * Returns -1 when flat (|z| > 0.82 g) or inside the hysteresis deadband.
 */
static int classify_orientation(float xg, float yg, float zg, float norm,
                                int current)
{
    float ang, dist;
    int cand;

    if (fabsf(norm - 1.0f) > 0.35f)
        return -1;
    if (fabsf(zg) > 0.82f)
        return -1;
    /* atan2(x, y): 0 deg = +Y (portrait), 90 deg = +X (landscape left),
     * 180 deg = -Y (upside down), 270 deg = -X (landscape right). */
    ang = atan2f(xg, yg) * TM_RAD_TO_DEG;
    if (ang < 0.0f)
        ang += 360.0f;

    if (ang >= 315.0f || ang < 45.0f) {
        cand = 0;
        dist = (ang >= 315.0f) ? (360.0f - ang) : ang;
    } else if (ang < 135.0f) {
        cand = 1;
        dist = fabsf(ang - 90.0f);
    } else if (ang < 225.0f) {
        cand = 2;
        dist = fabsf(ang - 180.0f);
    } else {
        cand = 3;
        dist = fabsf(ang - 270.0f);
    }

    /* Require being within +/-30 deg of a new quadrant center (15 deg hysteresis
     * on each side of the 45 deg boundary) to avoid boundary chatter. */
    if (current >= 0 && cand != current && dist > 30.0f)
        return -1;
    return cand;
}

static float vec_angle_deg(float ax, float ay, float az,
                           float bx, float by, float bz)
{
    float ma = sqrtf(ax * ax + ay * ay + az * az);
    float mb = sqrtf(bx * bx + by * by + bz * bz);
    float c;

    if (ma < 0.2f || mb < 0.2f)
        return 0.0f;
    c = (ax * bx + ay * by + az * bz) / (ma * mb);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    return acosf(c) * TM_RAD_TO_DEG;
}

static void record_fire(struct talkman_motion_state *st,
                        struct talkman_motion_events *out,
                        uint32_t bit, int slot, int64_t t_ms, int one_shot)
{
    out->fired |= bit;
    out->ts_ns[slot] = t_ms * 1000000LL;
    if (one_shot)
        st->active_mask &= ~bit;
}

void talkman_motion_push(struct talkman_motion_state *st,
                         const int64_t *t_ms,
                         const float *x_ms2,
                         const float *y_ms2,
                         const float *z_ms2,
                         size_t count,
                         struct talkman_motion_events *out)
{
    size_t i;

    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->orientation = -1;
    if (!st || !st->active_mask || !t_ms || !x_ms2 || !y_ms2 || !z_ms2)
        return;

    for (i = 0; i < count; i++) {
        int64_t t = t_ms[i];
        float xg = x_ms2[i] / TM_GRAVITY_MS2;
        float yg = y_ms2[i] / TM_GRAVITY_MS2;
        float zg = z_ms2[i] / TM_GRAVITY_MS2;
        float norm = sqrtf(xg * xg + yg * yg + zg * zg);
        float dev = fabsf(norm - 1.0f);
        float dstep = 0.0f;
        uint32_t wg_ev = 0u;

        if (!st->active_mask)
            break;

        if (st->started && (t < st->last_ms || t - st->last_ms > TM_GAP_MS))
            talkman_motion_break(st);
        st->started = 1;
        st->last_ms = t;

        if (st->have_prev) {
            float dx = xg - st->prev_x;
            float dy = yg - st->prev_y;
            float dz = zg - st->prev_z;
            dstep = sqrtf(dx * dx + dy * dy + dz * dz);
        }
        st->prev_x = xg;
        st->prev_y = yg;
        st->prev_z = zg;
        st->have_prev = 1;

        /* Run bit-exact Windows 0x30201 gesture engine (with Windows axis
         * remap: dsp_x = -y, dsp_y = -x, dsp_z = +z is kept for shake/motion/
         * tilt which are norm/sum-based; Android pickup logic also runs below). */
        wg_ev = wg_push(&st->wg, (uint32_t)t, xg, yg, zg);

        /* ---- 1 & 4: SIGNIFICANT_MOTION and MOTION_DETECT (NOT 1:1 with Windows) ---- */
        if (st->active_mask & (TM_SIG_MOTION | TM_MOTION)) {
            if (xg < st->win_min_x) st->win_min_x = xg;
            if (xg > st->win_max_x) st->win_max_x = xg;
            if (yg < st->win_min_y) st->win_min_y = yg;
            if (yg > st->win_max_y) st->win_max_y = yg;
            if (zg < st->win_min_z) st->win_min_z = zg;
            if (zg > st->win_max_z) st->win_max_z = zg;
            st->win_sum_dev += dev;
            if (dev > st->win_max_dev)
                st->win_max_dev = dev;
            st->win_n++;

            /* Vigorous Windows 0x04 shake confirms immediate significant motion. */
            if ((st->active_mask & TM_SIG_MOTION) && (wg_ev & WG_GEST_SHAKE)) {
                st->smd_active_wins = 0;
                record_fire(st, out, TM_SIG_MOTION, 0, t, 1);
            }

            if (st->win_n >= TM_WIN_SAMPLES) {
                float mean_dev = st->win_sum_dev / (float)st->win_n;
                float rsum = (st->win_max_x - st->win_min_x) +
                             (st->win_max_y - st->win_min_y) +
                             (st->win_max_z - st->win_min_z);
                /* Reject table vibration (low dev <= 0.15 g) and pure slow
                 * rotation (|a| ~ 1 g, mean_dev ~ 0). Require genuine dynamic
                 * acceleration. */
                int active = (st->win_max_dev >= 0.22f && mean_dev >= 0.08f) ||
                             (st->win_max_dev >= 0.18f && rsum >= 0.60f && mean_dev >= 0.06f);
                reset_window(st);

                if (st->active_mask & TM_SIG_MOTION) {
                    if (active) {
                        st->smd_active_wins++;
                        if (st->smd_active_wins >= 2) {
                            st->smd_active_wins = 0;
                            record_fire(st, out, TM_SIG_MOTION, 0, t, 1);
                        }
                    } else {
                        st->smd_active_wins = 0;
                    }
                }
                if (st->active_mask & TM_MOTION) {
                    if (active) {
                        st->mot_active_wins++;
                        if (st->mot_active_wins >= 5) {
                            st->mot_active_wins = 0;
                            record_fire(st, out, TM_MOTION, 3, t, 1);
                        }
                    } else {
                        st->mot_active_wins = 0;
                    }
                }
            }
        }

        /* ---- 2: PICK_UP_GESTURE (one-shot, wake-up; NOT 1:1 with Windows) ---- */
        if (st->active_mask & TM_PICK_UP) {
            /* Resting lowered/flat posture (table face-up/down or pocket upside-down). */
            int is_rest_pose = (zg > 0.78f || zg < -0.78f || yg < -0.55f) &&
                               dev < 0.15f && dstep < 0.12f;
            /* Settled upright/tilted portrait viewing posture (screen toward user). */
            int is_view_pose = (yg >= 0.42f && fabsf(xg) <= 0.55f &&
                                zg >= -0.25f && zg <= 0.90f &&
                                dev < 0.15f && dstep < 0.12f);

            if (st->pu_stage == 0) {
                if (is_rest_pose) {
                    st->pu_base_x += xg;
                    st->pu_base_y += yg;
                    st->pu_base_z += zg;
                    st->pu_base_cnt++;
                    if (st->pu_base_cnt >= 12) { /* 480 ms resting baseline */
                        st->pu_base_x /= (float)st->pu_base_cnt;
                        st->pu_base_y /= (float)st->pu_base_cnt;
                        st->pu_base_z /= (float)st->pu_base_cnt;
                        st->pu_stage = 1;
                    }
                } else {
                    st->pu_base_cnt = 0;
                    st->pu_base_x = st->pu_base_y = st->pu_base_z = 0.0f;
                }
            } else if (st->pu_stage == 1) {
                if (is_rest_pose) {
                    /* Slowly track resting baseline while flat. */
                    st->pu_base_x = st->pu_base_x * 0.9f + xg * 0.1f;
                    st->pu_base_y = st->pu_base_y * 0.9f + yg * 0.1f;
                    st->pu_base_z = st->pu_base_z * 0.9f + zg * 0.1f;
                } else {
                    float ang = vec_angle_deg(xg, yg, zg,
                                              st->pu_base_x, st->pu_base_y, st->pu_base_z);
                    /* Transition to lifting stage once tilt >= 15 deg or real lift accel. */
                    if (ang >= 15.0f || dev >= 0.15f) {
                        st->pu_stage = 2;
                        st->pu_lift_ms = t;
                        st->pu_peak_dev = dev;
                        st->pu_settle_cnt = 0;
                    }
                }
            } else if (st->pu_stage == 2) {
                if (dev > st->pu_peak_dev)
                    st->pu_peak_dev = dev;
                if (t - st->pu_lift_ms > 2800) {
                    /* Too slow (e.g. gradual tilt) or abandoned: reset. */
                    reset_pickup(st);
                } else if (is_view_pose) {
                    float ang = vec_angle_deg(xg, yg, zg,
                                              st->pu_base_x, st->pu_base_y, st->pu_base_z);
                    /* Require >= 35 deg posture change AND real lift impulse
                     * (rejects pure slow rotation without translational lift). */
                    if (ang >= 35.0f && st->pu_peak_dev >= 0.12f) {
                        st->pu_settle_cnt++;
                        if (st->pu_settle_cnt >= 4) { /* 160 ms settled */
                            reset_pickup(st);
                            record_fire(st, out, TM_PICK_UP, 1, t, 1);
                        }
                    } else {
                        st->pu_settle_cnt = 0;
                    }
                } else {
                    st->pu_settle_cnt = 0;
                }
            }
        }

        /* ---- 3: STATIONARY_DETECT (one-shot, wake-up; NOT 1:1 with Windows) ---- */
        if (st->active_mask & TM_STATIONARY) {
            if (!st->sta_ref_valid) {
                st->sta_ref_x = xg;
                st->sta_ref_y = yg;
                st->sta_ref_z = zg;
                st->sta_ref_valid = 1;
                st->sta_samples = 0;
            }
            float drift = sqrtf((xg - st->sta_ref_x) * (xg - st->sta_ref_x) +
                                (yg - st->sta_ref_y) * (yg - st->sta_ref_y) +
                                (zg - st->sta_ref_z) * (zg - st->sta_ref_z));
            if (dev <= 0.08f && dstep <= 0.06f && drift <= 0.12f) {
                st->sta_samples++;
                if (st->sta_samples >= TM_STA_SAMPLES) {
                    reset_stationary(st);
                    record_fire(st, out, TM_STATIONARY, 2, t, 1);
                }
            } else {
                st->sta_ref_x = xg;
                st->sta_ref_y = yg;
                st->sta_ref_z = zg;
                st->sta_samples = 0;
            }
        }

        /* ---- 5: DEVICE_ORIENTATION (on-change; NOT 1:1 with Windows) ---- */
        if (st->active_mask & TM_DEV_ORIENT) {
            int q = classify_orientation(xg, yg, zg, norm, st->orient_reported);
            if (q >= 0 && q != st->orient_reported) {
                if (q == st->orient_cand) {
                    st->orient_cand_cnt++;
                    if (st->orient_cand_cnt >= 5) { /* 200 ms debounce */
                        st->orient_reported = q;
                        st->orient_cand = -1;
                        st->orient_cand_cnt = 0;
                        out->orientation = q;
                        record_fire(st, out, TM_DEV_ORIENT, 4, t, 0);
                    }
                } else {
                    st->orient_cand = q;
                    st->orient_cand_cnt = 1;
                }
            } else if (q == st->orient_reported) {
                st->orient_cand = -1;
                st->orient_cand_cnt = 0;
            }
        }
    }
}
