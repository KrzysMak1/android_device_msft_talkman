#ifndef TALKMAN_LTM_ALGO_H
#define TALKMAN_LTM_ALGO_H

#include <stdint.h>

static inline float windows_ltm_strength_params(float gain, int index, int previous_index,
                                                unsigned frames, int settled,
                                                float previous_strength, unsigned gts_q8,
                                                unsigned gain_start_q8, unsigned gain_end_q8,
                                                int dlux_start, int dlux_end)
{
    float gain_start = (float)gain_start_q8 / 256.f;
    float gain_end = (float)gain_end_q8 / 256.f;
    float gain_factor = 0.f;
    if (gain_end > gain_start) {
        gain_factor = (gain_end - gain) / (gain_end - gain_start);
        if (gain_factor < 0.f)
            gain_factor = 0.f;
    }

    float exposure_factor = 1.f;
    if (previous_index > 0 && dlux_end > dlux_start) {
        int delta = index - previous_index;
        if (delta < 0)
            delta = -delta;
        if (delta > dlux_end)
            delta = dlux_end;
        if (delta > dlux_start)
            exposure_factor = (float)(dlux_end - delta) / (float)(dlux_end - dlux_start);
    }
    float factor = gain_factor < exposure_factor ? gain_factor : exposure_factor;
    float strength = gts_q8 * factor / 256.f;
    if (frames >= 20 && !settled)
        strength = strength * .1f + previous_strength * .9f;
    return strength;
}

static inline float windows_ltm_strength(float gain, int index, int previous_index,
                                         unsigned frames, int settled,
                                         float previous_strength, unsigned gts_q8)
{
    return windows_ltm_strength_params(gain, index, previous_index, frames, settled,
                                       previous_strength, gts_q8, 461u, 4096u, 5, 20);
}

static inline void windows_ltm_pack(uint32_t packed[64], const uint32_t samples[65],
                                    float strength)
{
    uint32_t previous = (uint32_t)(samples[0] * strength + .5f);
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t next = (uint32_t)(samples[i + 1] * strength + .5f);
        packed[i] = ((previous & 0xfffu) | ((next - previous) << 12)) & 0x7fffffu;
        previous = next;
    }
}
#endif
