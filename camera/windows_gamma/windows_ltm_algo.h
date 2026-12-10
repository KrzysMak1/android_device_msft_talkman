#ifndef TALKMAN_LTM_ALGO_H
#define TALKMAN_LTM_ALGO_H

#include <stdint.h>

static inline float windows_ltm_strength(float gain, int index, int previous_index,
                                         unsigned frames, int settled,
                                         float previous_strength, unsigned gts_q8)
{
    float gain_factor = (16.f - gain) / (16.f - 461.f / 256.f);
    if (gain_factor < 0)
        gain_factor = 0;

    float exposure_factor = 1.f;
    if (previous_index > 0) {
        int delta = index - previous_index;
        if (delta < 0)
            delta = -delta;
        if (delta > 20)
            delta = 20;
        if (delta > 5)
            exposure_factor = (20 - delta) / 15.f;
    }
    float factor = gain_factor < exposure_factor ? gain_factor : exposure_factor;
    float strength = gts_q8 * factor / 256.f;
    if (frames >= 20 && !settled)
        strength = strength * .1f + previous_strength * .9f;
    return strength;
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
