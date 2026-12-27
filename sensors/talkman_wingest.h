/*
 * talkman_wingest.h - Pure C99 re-implementation of the Lumia 950 (talkman)
 * Windows ADSP gesture recognition sub-algorithm 0x30201 from qcadsp8992.mbn
 * (VA 0x2db7fbe4..0x2db809bc).
 *
 * Input units:
 *   - 25 Hz 3-axis accelerometer samples (nominal dt = 40 ms).
 *   - t_ms: 32-bit unsigned millisecond timestamp.
 *   - x, y, z: acceleration in standard gravities (g, 1 g = 9.80665 m/s^2).
 *
 * Pure C99: zero mutable globals, no I/O, no dynamic allocation.
 * Build with -ffp-contract=off to match Hexagon IEEE-754 rounding.
 */

#ifndef TALKMAN_WINGEST_H
#define TALKMAN_WINGEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Gesture bitmask flags (sub-algorithm 0x30201, VA 0x2db7ff54..0x2db7fffc). */
enum {
    WG_GEST_HEARTBEAT   = 0x01u, /* 10 s internal counter (blocked by Windows bridge) */
    WG_GEST_PICKUP      = 0x02u, /* Lift to upright portrait after >0.8 g X-swing */
    WG_GEST_SHAKE       = 0x04u, /* 3 peaks (hysteresis 470) within 600 ms */
    WG_GEST_FLIP_UP     = 0x08u, /* Flip from non-face-up to flat face-up */
    WG_GEST_FLIP_DOWN   = 0x10u, /* Flip from non-face-down to flat face-down */
    WG_GEST_MOTION      = 0x20u, /* 1 s axis-range sum >= 1.2 g after rest */
    WG_GEST_STATIONARY  = 0x40u, /* 1 s batch within +/-0.1 g of 1 g after motion */
    WG_GEST_TILT60      = 0x80u, /* Orientation vector change > 60 deg in 1 s batch */
    WG_GEST_ALL_BRIDGE  = 0xfeu  /* All bits accepted by SscAlgorithmBridge8994 */
};

/* Flat posture codes stored in wg_state.flat_state (+0x20). */
enum {
    WG_FLAT_NONE = 0,
    WG_FLAT_DOWN = 1,
    WG_FLAT_UP   = 2
};

struct wg_batch_sample {
    float x;
    float y;
    float z;
    float norm;
    uint32_t ts;
};

struct wg_state {
    uint32_t mask;          /* +0x00: enabled gesture bitmask */
    uint32_t test_val;      /* +0x04 */

    /* Current/pending edge-trigger bytes (+0x08..+0x17) */
    uint8_t cur_hb, pend_hb;
    uint8_t cur_fdn, pend_fdn;
    uint8_t cur_fup, pend_fup;
    uint8_t cur_shk, pend_shk;
    uint8_t cur_pu, pend_pu;
    uint8_t cur_mot, pend_mot;
    uint8_t cur_tlt, pend_tlt;
    uint8_t cur_sta, pend_sta;

    /* Orientation angles & flat state (+0x18..+0x20) */
    float pitch_deg;        /* +0x18 */
    float roll_deg;         /* +0x1c */
    uint32_t flat_state;    /* +0x20: 0=none, 1=face-down, 2=face-up */

    /* Flip detector state (+0x24..+0x40) */
    float prev_ax;          /* +0x24 (m/s^2) */
    float prev_ay;          /* +0x28 */
    float prev_az;          /* +0x2c */
    uint32_t is_still;      /* +0x30 */
    uint32_t fup_state;     /* +0x34 */
    uint32_t fup_ts;        /* +0x38 */
    uint32_t fdn_state;     /* +0x3c */
    uint32_t fdn_ts;        /* +0x40 */

    /* Heartbeat counter (+0x44) */
    uint32_t hb_ms;         /* +0x44 */

    /* Shake detector state (+0x48..+0x74) */
    int32_t shk_max;        /* +0x48 */
    int32_t shk_min;        /* +0x4c */
    uint32_t shk_peak_ts;   /* +0x50 */
    uint32_t shk_ts[4];     /* +0x54..+0x60 */
    uint32_t shk_look_peak; /* +0x64 */
    int32_t shk_fir[4];     /* +0x68..+0x74 */

    /* Pick-up detector state (+0x78..+0x148) */
    int32_t pu_prev_norm;   /* +0x78 */
    int32_t pu_norm[25];    /* +0x7c..+0xdc */
    int32_t pu_x[25];       /* +0xe0..+0x140 */
    uint8_t pu_idx;         /* +0x144 */
    uint8_t batch_ready;    /* +0x145 */
    uint32_t pu_last_ts;    /* +0x148 */

    /* Shared 25-sample batch buffer (DSP static globals 0x2dc83174..0x2dc83370,
     * 0x2dbbc388, 0x2dbbc38a moved into instance state for zero globals). */
    uint8_t b_cnt;
    struct wg_batch_sample b_buf[25];
    uint32_t b_mot_ts;      /* 0x2dc8336c */
    uint32_t b_tlt_ts;      /* 0x2dc83370 */
    uint8_t b_substate;     /* 0x2dbbc388: init 3 */
    uint16_t b_mode;        /* 0x2dbbc38a: init 0x1001 */
};

/* Initialize gesture state identically to VA 0x2db7fbe4 + enable mask. */
void wg_init(struct wg_state *g, uint32_t mask);

/* Push one 25 Hz accelerometer sample (t_ms in ms; x, y, z in g).
 * Returns the gesture event bit emitted on this sample (0 if none),
 * matching the DSP output word at VA 0x2db7ff54..0x2db7fffc. */
uint32_t wg_push(struct wg_state *g, uint32_t t_ms, float x, float y, float z);

#ifdef __cplusplus
}
#endif

#endif /* TALKMAN_WINGEST_H */
