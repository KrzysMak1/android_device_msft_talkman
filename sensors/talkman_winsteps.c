/*
 * talkman_winsteps.h on top of the Windows pedometer (talkman_winsteps_algo.c).
 *
 * The algorithm is bit-exact with the Windows DSP code for the same samples.
 * NOT 1:1 with Windows: the samples themselves come from the Android HAL
 * (Android calibration, FIFO averaging when other clients raise the rate).
 *
 * Needs -ffp-contract=off (set in Android.mk): the original rounds each
 * operation and uses explicit fused operations only where fmaf() is written.
 */
#include "talkman_winsteps.h"
#include "talkman_winsteps_algo.h"

/* 0x2db7ce20: the DSP divides Q16 m/s^2 by 642688.625 = 9.80665 * 65536. */
#define WS_GRAVITY 9.80665f

struct adapter {
    struct ws ws;
    int64_t last_ms;
    int started;
};
_Static_assert(sizeof(struct adapter) <= TALKMAN_WINSTEPS_STATE_BYTES, "winsteps state");
_Static_assert(_Alignof(struct adapter) <= _Alignof(talkman_winsteps_state), "winsteps alignment");

void talkman_winsteps_init(talkman_winsteps_state *state)
{
    struct adapter *a = (struct adapter *)state;
    if (!a)
        return;
    a->last_ms = 0;
    a->started = 0;
    ws_init(&a->ws);
}

void talkman_winsteps_push(talkman_winsteps_state *state, const int64_t *t_ms,
                           const float *x, const float *y, const float *z, size_t count)
{
    struct adapter *a = (struct adapter *)state;
    size_t i;

    if (!a || !t_ms || !x || !y || !z)
        return;
    for (i = 0; i < count; i++) {
        /* The algorithm keeps 32-bit times and handles its own gaps. Only a jump that
         * would alias in 32 bits has to be reported to it as a break. */
        if (a->started && (t_ms[i] < a->last_ms || t_ms[i] - a->last_ms > INT32_MAX))
            ws_break(&a->ws);
        a->started = 1;
        a->last_ms = t_ms[i];
        ws_push(&a->ws, (uint32_t)t_ms[i], x[i] / WS_GRAVITY, y[i] / WS_GRAVITY, z[i] / WS_GRAVITY);
    }
}

void talkman_winsteps_break(talkman_winsteps_state *state)
{
    if (state)
        ws_break(&((struct adapter *)state)->ws);
}

void talkman_winsteps_get(const talkman_winsteps_state *state, uint64_t *walk, uint64_t *run,
                          uint64_t *walk_ms, uint64_t *run_ms)
{
    uint32_t w = 0, r = 0, wm = 0, rm = 0;

    if (state)
        ws_get(&((const struct adapter *)state)->ws, &w, &r, &wm, &rm);
    if (walk)
        *walk = w;
    if (run)
        *run = r;
    if (walk_ms)
        *walk_ms = wm;
    if (run_ms)
        *run_ms = rm;
}
