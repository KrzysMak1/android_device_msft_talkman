#ifndef TALKMAN_AF_POSTURE_H
#define TALKMAN_AF_POSTURE_H

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#define AF_POSTURE_PROPERTY "persist.camera.talkman.afposture"
#define AF_POSTURE_KEEP_PROPERTY "persist.camera.talkman.posturekeep"
#define AF_POSTURE_STALE_US 150000u
#define AF_POSTURE_LOST_US 250000u

enum af_posture_mode { AF_POSTURE_OFF, AF_POSTURE_SHADOW, AF_POSTURE_APPLY };

static inline enum af_posture_mode af_posture_mode(const char *value)
{
    if (!strcmp(value, "1"))
        return AF_POSTURE_APPLY;
    if (!strcmp(value, "shadow"))
        return AF_POSTURE_SHADOW;
    return AF_POSTURE_OFF;
}

static inline uint64_t af_posture_now_us(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_BOOTTIME, &time))
        return 0;
    return (uint64_t)time.tv_sec * 1000000u + time.tv_nsec / 1000u;
}

static inline int af_posture_fresh(uint64_t sample_us, uint64_t now_us)
{
    return sample_us && now_us >= sample_us && now_us - sample_us <= AF_POSTURE_STALE_US;
}

static inline int af_posture_lost(enum af_posture_mode mode, uint64_t last_applied_us,
                                  uint64_t now_us)
{
    return last_applied_us && (mode != AF_POSTURE_APPLY || now_us < last_applied_us ||
                               now_us - last_applied_us > AF_POSTURE_LOST_US);
}

static inline int af_posture_convert(const float acceleration[3], float xyz[3])
{
    const float gravity = 9.80665f;
    float x = acceleration[0] / gravity;
    float y = acceleration[1] / gravity;
    float z = acceleration[2] / gravity;
    float magnitude_squared = x * x + y * y + z * z;
    if (!isfinite(magnitude_squared) || magnitude_squared < 0.8f * 0.8f ||
        magnitude_squared > 1.2f * 1.2f)
        return 0;
    /* NIPS (0x4e6348) adds span * clamp(Z) to the anchor DAC and the NVM span
     * (the positive upward posture offset stored in the module NVM) is, by VCM physics, the rear lens
     * pointing UP: gravity pulls the lens toward the sensor, so more current.
     * Windows sensors report gravity, not acceleration: screen-down (rear lens up) is +1 on Z, while Android's
     * accelerometer gives -g there. Negate all axes to the Windows
     * convention (only Z is consumed). */
    xyz[0] = 0.0f - x; /* not -x: keep +0.0 bytes for a level axis */
    xyz[1] = 0.0f - y;
    xyz[2] = 0.0f - z;
    return 1;
}

/* 0x48D610 copies the source into the derived AFSettings at +0xBC.
 * Writing only the derived fields would be overwritten by that call. */
static inline void af_posture_write_settings(uint8_t *settings, int valid, const float xyz[3])
{
    settings[0x358] = !!valid;
    if (valid)
        memcpy(settings + 0x35c, xyz, 3 * sizeof(*xyz));
}

struct af_posture_sample {
    uint64_t time_us;
    float acceleration[3];
};

#ifdef __cplusplus
extern "C" {
#endif
/* Refresh the subscription lease and copy the newest sample without Binder I/O. */
void af_posture_read(struct af_posture_sample *sample);
void af_posture_stop(void);
void af_posture_shutdown(void);
#ifdef __cplusplus
}
#endif

#endif
