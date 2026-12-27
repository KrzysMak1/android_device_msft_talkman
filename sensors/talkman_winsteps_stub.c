/*
 * Stub implementation of talkman_winsteps.h.
 *
 * NOT 1:1 with Windows: this placeholder counts nothing (always reports 0 walk
 * steps, 0 run steps, 0 walk_ms, 0 run_ms). Android.mk compiles the real
 * talkman_winsteps.c when talkman_winsteps_algo.c is present in device/sensors/.
 *
 * Pure C: no globals, no heap, no I/O.
 */
#include "talkman_winsteps.h"

#include <string.h>

void talkman_winsteps_init(talkman_winsteps_state *state)
{
    if (!state)
        return;
    memset(state, 0, sizeof(*state));
}

void talkman_winsteps_push(talkman_winsteps_state *state,
                           const int64_t *t_ms,
                           const float *x,
                           const float *y,
                           const float *z,
                           size_t count)
{
    /* Stub: counts nothing. */
    (void)state;
    (void)t_ms;
    (void)x;
    (void)y;
    (void)z;
    (void)count;
}

void talkman_winsteps_break(talkman_winsteps_state *state)
{
    /* Stub: counts nothing. */
    (void)state;
}

void talkman_winsteps_get(const talkman_winsteps_state *state,
                          uint64_t *walk,
                          uint64_t *run,
                          uint64_t *walk_ms,
                          uint64_t *run_ms)
{
    /* Stub: counts nothing; always report zeros. */
    (void)state;
    if (walk)
        *walk = 0;
    if (run)
        *run = 0;
    if (walk_ms)
        *walk_ms = 0;
    if (run_ms)
        *run_ms = 0;
}
