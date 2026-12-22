#ifndef TALKMAN_WINDOWS_BASE_GAMMA_H
#define TALKMAN_WINDOWS_BASE_GAMMA_H

#include <stdint.h>
#include <string.h>
#include "windows_base_gamma_data.h"

static inline int windows_base_gamma_index(const char *value)
{
    unsigned index = 0;
    if (!*value)
        return -1;
    for (; *value; ++value) {
        if (*value < '0' || *value > '9' || index > 100)
            return -1;
        index = index * 10 + (unsigned)(*value - '0');
    }
    return index <= 1000 ? (int)index : -1;
}

static inline void windows_base_gamma_select(unsigned sensor, int index, uint16_t out[768])
{
    const uint16_t (*curve)[768] = windows_base_gamma[sensor];
    if (index <= 118 || (index >= 157 && index <= 354) || index >= 394) {
        unsigned slot = index <= 118 ? 2 : (index >= 394 ? 1 : 0);
        memcpy(out, curve[slot], sizeof(curve[slot]));
        return;
    }
    unsigned lower = index < 157 ? 2 : 0;
    unsigned upper = index < 157 ? 0 : 1;
    float fraction = index < 157 ? (index - 118) / 39.f : (index - 354) / 40.f;
    for (unsigned i = 0; i < 768; ++i) {
        float delta = (curve[upper][i] - curve[lower][i]) * fraction;
        float value = curve[lower][i] + delta;
        out[i] = (uint16_t)(value + 0.5);
    }
}

#endif
