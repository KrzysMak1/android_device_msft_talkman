#ifndef TALKMAN_WINEIS_RE16_H
#define TALKMAN_WINEIS_RE16_H

#include <stdbool.h>
#include <stdint.h>

#define TALKMAN_RE16_EIS_PROPERTY "persist.vendor.camera.talkman.re16.eis"

/* Windows qccamcore:0x557120 / 0x5578f8 / 0x438304 video EIS parity helpers:
 * - virtual_margin = 0.025 (vs 0.0 legacy)
 * - dynamic FPS from frame period (covers 24/25/30/50/60 fps; 15000..67000 us)
 * - accept held homography on double margin breach (result.held != 0) */
static inline double wineis_re16_virtual_margin(bool re16)
{
    return re16 ? 0.025 : 0.0;
}

static inline bool wineis_re16_period_valid(uint64_t period_us, bool re16)
{
    if (!re16)
        return period_us >= 32000u && period_us <= 35000u;
    return period_us >= 15000u && period_us <= 67000u;
}

static inline uint32_t wineis_re16_fps(uint64_t period_us, bool re16)
{
    if (!re16 || !period_us)
        return 30u;
    uint64_t fps = (1000000ull + period_us / 2u) / period_us;
    if (fps < 15u)
        fps = 15u;
    else if (fps > 65u)
        fps = 65u;
    return (uint32_t)fps;
}

static inline uint64_t wineis_re16_max_sof_gap(uint64_t period_us, bool re16)
{
    if (!re16)
        return 70000u;
    return period_us * 2u + 4000u;
}

static inline bool wineis_re16_accept_result(int frame_rc, int held, bool re16)
{
    if (frame_rc != 0)
        return false;
    return re16 ? true : (held == 0);
}

#endif
