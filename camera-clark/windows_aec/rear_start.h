#ifndef TALKMAN_REAR_START_H
#define TALKMAN_REAR_START_H
#include <stdint.h>

#define TALKMAN_REAR_START_PROPERTY "persist.vendor.camera.talkman.re16.rearstart"

struct talkman_rear_ae_start {
    uint64_t first_us;
    uint64_t last_us;
    double product;
};

/* Leave the native acquisition ramp alone. After it, compensate changes in
 * exposure product with gain, keeping the native shutter/antibanding choice.
 * Ease out over the final half second. A gap starts with a fresh reference but
 * does not extend the startup window. */
static inline float talkman_rear_start_gain(struct talkman_rear_ae_start *state,
        uint64_t now, uint32_t lines, float gain, float max_gain)
{
    if (!now || !lines || !(gain >= 1.f && gain <= 256.f) || !(max_gain >= 1.f))
        return gain;
    if (!state->first_us)
        state->first_us = now;

    const uint64_t elapsed = now - state->first_us;
    if (elapsed >= 4000000u)
        return gain;

    if (elapsed >= 650000u && now > state->last_us && now - state->last_us <= 250000u) {
        double ratio = 1.06;
        if (elapsed > 3500000u)
            ratio += 0.44 * (elapsed - 3500000u) / 500000.0;
        const double lower = state->product / (lines * ratio);
        const double upper = state->product * ratio / lines;
        if (gain < lower)
            gain = (float)(lower < max_gain ? lower : max_gain);
        else if (gain > upper)
            gain = (float)(upper > 1.0 ? upper : 1.0);
    }
    state->last_us = now;
    state->product = (double)lines * gain;
    return gain;
}
#endif
