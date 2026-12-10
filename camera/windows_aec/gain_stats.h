#ifndef TALKMAN_GAIN_STATS_H
#define TALKMAN_GAIN_STATS_H

#include <stdint.h>
#include <string.h>
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#include "../windows_gamma/isp_program_snapshot.h"

struct talkman_gain_stats_history {
    uint64_t submit_us;
    uint32_t generation, frame, effective_bits, analog_q8;
    unsigned consecutive;
};

/* WinCore 0x53906a/74 passes (sensor DG * pre-stats ISP DG) >> 8 to
 * NIPS. Keep the submitted grid and histogram in their measured domain.
 * The Clark observer is queue-only. Three consecutive statistics events
 * with the same PROGRAM are a lab settling filter, not an applied-frame tag. */
static inline uint32_t talkman_gain_stats_update(struct talkman_gain_stats_history *history,
    uint32_t frame, const struct talkman_gain_snapshot *gain,
    const struct talkman_isp_program_snapshot *isp)
{
    if (!isp || !isp->generation || !isp->last_submit_us || !frame ||
        gain->version != 1 || gain->analog_q8 < 256 || gain->analog_q8 > 2048 ||
        gain->digital_q8 != 256 || isp->residual_bits != 0x3f800000u ||
        isp->requested_bits != isp->effective_bits) {
        *history = (struct talkman_gain_stats_history){0};
        return 0;
    }
    float isp_gain;
    memcpy(&isp_gain, &isp->effective_bits, sizeof(isp_gain));
    if (!(isp_gain >= 1.f && isp_gain <= 16.f) ||
        (double)gain->analog_q8 * isp_gain < (double)gain->requested_q8 - 1.5 ||
        (double)gain->analog_q8 * isp_gain > (double)gain->requested_q8 + 1.5) {
        *history = (struct talkman_gain_stats_history){0};
        return 0;
    }
    const int continuous = frame - history->frame == 1u &&
        history->generation == isp->generation && history->submit_us == isp->last_submit_us &&
        history->effective_bits == isp->effective_bits && history->analog_q8 == gain->analog_q8;
    const unsigned consecutive = continuous ? history->consecutive : 0;
    *history = (struct talkman_gain_stats_history){
        .submit_us=isp->last_submit_us, .generation=isp->generation, .frame=frame,
        .effective_bits=isp->effective_bits, .analog_q8=gain->analog_q8,
        .consecutive=consecutive < 3 ? consecutive+1 : 3
    };
    return history->consecutive == 3 ? (uint32_t)(isp_gain * 256.f + .5f) : 0;
}

#endif
