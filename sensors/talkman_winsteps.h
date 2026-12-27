/*
 * Software step counter algorithm interface for Talkman (Lumia 950).
 *
 * Pure C interface: no globals, no heap allocation, no I/O.
 * The Windows algorithm (talkman_winsteps_algo.c) is not in this repository;
 * Android.mk builds it when present and talkman_winsteps_stub.c otherwise.
 *
 * NOT 1:1 with Windows: CPU batches, Android calibration and the location
 * of scalar computation are integration choices. The scalar is unspecified.
 * - Samples arrive at nominal 25 Hz (40 ms period), in m/s^2 along the chip /
 *   Android sensor axes (x, y, z). The algorithm computes any per-sample
 *   derived scalar internally from (x, y, z).
 * - t_ms[i] is the sample timestamp in milliseconds (CLOCK_BOOTTIME).
 * - A forward gap > 4000 ms or time going backwards resets pending/streaming
 *   state (same as calling talkman_winsteps_break()).
 * - Pending unconfirmed steps expire after 8000 ms.
 * - Confirmed totals are split into walking steps, running steps, and their
 *   durations in milliseconds; total steps = walk + run.
 */
#ifndef TALKMAN_WINSTEPS_H
#define TALKMAN_WINSTEPS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TALKMAN_WINSTEPS_SAMPLE_HZ   25u
#define TALKMAN_WINSTEPS_SAMPLE_MS   40u
#define TALKMAN_WINSTEPS_GAP_MS      4000u
#define TALKMAN_WINSTEPS_PENDING_MS  8000u

/*
 * Opaque caller-owned state storage (8-byte aligned).
 * Implementations should _Static_assert that their internal struct fits in
 * TALKMAN_WINSTEPS_STATE_BYTES.
 */
#define TALKMAN_WINSTEPS_STATE_BYTES 16384u

typedef struct talkman_winsteps_state {
    uint64_t opaque[TALKMAN_WINSTEPS_STATE_BYTES / sizeof(uint64_t)];
} talkman_winsteps_state;

/* Reset all algorithm state and totals to zero. */
void talkman_winsteps_init(talkman_winsteps_state *state);

/*
 * Feed `count` accelerometer samples at 25 Hz (40 ms spacing).
 * t_ms: millisecond timestamps (CLOCK_BOOTTIME), length `count`.
 * x, y, z: acceleration in m/s^2, each of length `count`.
 */
void talkman_winsteps_push(talkman_winsteps_state *state,
                           const int64_t *t_ms,
                           const float *x,
                           const float *y,
                           const float *z,
                           size_t count);

/*
 * Notify the algorithm of a stream discontinuity (FIFO overflow, sensor stop,
 * bus error, or chip reset). Discards pending unconfirmed steps and resets
 * stream tracking while preserving confirmed totals.
 */
void talkman_winsteps_break(talkman_winsteps_state *state);

/*
 * Read cumulative confirmed walking/running step counts and durations (ms).
 * Any output pointer may be NULL. Total steps = walk + run.
 */
void talkman_winsteps_get(const talkman_winsteps_state *state,
                          uint64_t *walk,
                          uint64_t *run,
                          uint64_t *walk_ms,
                          uint64_t *run_ms);

#ifdef __cplusplus
}
#endif

#endif /* TALKMAN_WINSTEPS_H */
