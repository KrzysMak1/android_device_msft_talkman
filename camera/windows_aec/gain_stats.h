#ifndef TALKMAN_GAIN_STATS_H
#define TALKMAN_GAIN_STATS_H

#include <stdint.h>
#include <string.h>
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#include "../windows_gamma/isp_program_snapshot.h"

struct talkman_gain_stats_history {
    uint64_t submit_us;
    uint32_t generation, frame, effective_bits, analog_q8, sensor_dg_q8;
    unsigned consecutive;
};

/* WinCore 0x53906a/74 passes (sensor DG * pre-stats ISP DG) >> 8 to
 * NIPS. Keep the submitted grid and histogram in their measured domain.
 * The Clark observer is queue-only. Three consecutive statistics events
 * with the same PROGRAM are a lab settling filter, not an applied-frame tag. */
static inline uint32_t talkman_gain_stats_total_q8(uint32_t sensor_dg_q8, float isp_gain)
{
    const uint32_t isp_q8 = (uint32_t)(isp_gain * 256.f + .5f);
    const uint32_t total = sensor_dg_q8 * isp_q8 >> 8;
    return total <= 65535u ? total : 0;
}

static inline uint32_t talkman_gain_stats_update_domain(struct talkman_gain_stats_history *history,
    uint32_t frame, const struct talkman_gain_snapshot *gain,
    const struct talkman_isp_program_snapshot *isp, int split_domain)
{
    if (!isp || !isp->generation || !isp->last_submit_us || !frame ||
        gain->version != 1 || gain->analog_q8 < 256 || gain->analog_q8 > 2048 ||
        (split_domain ? gain->digital_q8 < 256 || gain->digital_q8 > 65535 : gain->digital_q8 != 256) ||
        isp->residual_bits != 0x3f800000u ||
        isp->requested_bits != isp->effective_bits) {
        *history = (struct talkman_gain_stats_history){0};
        return 0;
    }
    float isp_gain;
    memcpy(&isp_gain, &isp->effective_bits, sizeof(isp_gain));
    const double sensor_gain = (double)gain->analog_q8 * gain->digital_q8 / 256.0;
    if (!(isp_gain >= 1.f && isp_gain <= 16.f) ||
        sensor_gain * isp_gain < (double)gain->requested_q8 - 1.5 ||
        sensor_gain * isp_gain > (double)gain->requested_q8 + 1.5) {
        *history = (struct talkman_gain_stats_history){0};
        return 0;
    }
    const int continuous = frame - history->frame == 1u &&
        history->generation == isp->generation && history->submit_us == isp->last_submit_us &&
        history->effective_bits == isp->effective_bits && history->analog_q8 == gain->analog_q8 &&
        history->sensor_dg_q8 == gain->digital_q8;
    const unsigned consecutive = continuous ? history->consecutive : 0;
    *history = (struct talkman_gain_stats_history){
        .submit_us=isp->last_submit_us, .generation=isp->generation, .frame=frame,
        .effective_bits=isp->effective_bits, .analog_q8=gain->analog_q8,
        .sensor_dg_q8=gain->digital_q8, .consecutive=consecutive < 3 ? consecutive+1 : 3
    };
    return history->consecutive == 3 ? talkman_gain_stats_total_q8(gain->digital_q8, isp_gain) : 0;
}

static inline uint32_t talkman_gain_stats_update(struct talkman_gain_stats_history *history,
    uint32_t frame, const struct talkman_gain_snapshot *gain,
    const struct talkman_isp_program_snapshot *isp)
{
    return talkman_gain_stats_update_domain(history, frame, gain, isp, 0);
}

/* Windows ConvertExposureStatsToNokiaStats (qccamcore 0x539028) forces
 * LastExposurePending to FALSE once m_framePendingCounter exceeds 10 (log
 * "NokiaElfsPlugIn: m_framePendingCounter > 10"), so NIPS is never starved by
 * a permanently pending frame. Android has no per-frame embedded exposure to
 * compare, only the PROGRAM filter above; on the phone that filter stayed
 * "unsettled" in steady state (the ISP program is re-queued every frame), so
 * the original AEC got almost no statistics. This opt-in watchdog
 * (persist.camera.talkman.wingainstatswd=1, default off) mirrors the Windows
 * counter: after TALKMAN_GAIN_STATS_PENDING_MAX consecutive rejected frames the
 * next frame is accepted in the ISP-effective domain (sensor DG 1x, ISP
 * residual 1.0, finite effective gain), exactly the domain the filter would
 * have returned. Returns the Q8 digital gain, or 0 to keep skipping the frame.
 * `digital_q8` is the result of talkman_gain_stats_update(). */
#define TALKMAN_GAIN_STATS_PENDING_MAX 10u
static inline uint32_t talkman_gain_stats_watchdog_domain(unsigned *pending, uint32_t digital_q8,
    const struct talkman_gain_snapshot *gain, const struct talkman_isp_program_snapshot *isp,
    int split_domain)
{
    if (!pending)
        return digital_q8;
    if (digital_q8 || !isp) {
        *pending = 0;
        return digital_q8;
    }
    if (++*pending <= TALKMAN_GAIN_STATS_PENDING_MAX)
        return 0;
    *pending = 0; /* Windows: m_framePendingCounter = 0 together with the forced FALSE */
    if (!isp->generation || !isp->last_submit_us || gain->version != 1 ||
        gain->analog_q8 < 256 || gain->analog_q8 > 2048 ||
        (split_domain ? gain->digital_q8 < 256 || gain->digital_q8 > 65535 : gain->digital_q8 != 256) ||
        isp->residual_bits != 0x3f800000u)
        return 0;
    float isp_gain;
    memcpy(&isp_gain, &isp->effective_bits, sizeof(isp_gain));
    if (!(isp_gain >= 1.f && isp_gain <= 16.f))
        return 0;
    return talkman_gain_stats_total_q8(gain->digital_q8, isp_gain);
}

static inline uint32_t talkman_gain_stats_watchdog(unsigned *pending, uint32_t digital_q8,
    const struct talkman_gain_snapshot *gain, const struct talkman_isp_program_snapshot *isp)
{
    return talkman_gain_stats_watchdog_domain(pending, digital_q8, gain, isp, 0);
}

#endif
