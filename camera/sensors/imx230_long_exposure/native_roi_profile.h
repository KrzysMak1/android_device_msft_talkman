#ifndef TALKMAN_NATIVE_ROI_PROFILE_H
#define TALKMAN_NATIVE_ROI_PROFILE_H

#include <stdint.h>
#include <time.h>
#include "native_ready.h"

#define TALKMAN_ROI_MAP_PROP "persist.camera.talkman.afroimap"
#define TALKMAN_ROI_PROFILE_PATH "/data/vendor/camera/talkman-roimap-v1"

struct talkman_roi_profile {
    uint64_t generation; /* CLOCK_MONOTONIC ns at successful rear sensor stream-on */
    int32_t daemon_pid;
    uint32_t slot;
};

static inline uint64_t talkman_roi_now(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time))
        return 0;
    return (uint64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

/* The synchronous STREAMON transaction for the exclusive rear HAL session
 * brackets the generation. The readiness lease identifies its live daemon. */
static inline const struct talkman_native_mode *talkman_roi_mode(
        const struct talkman_roi_profile *profile, pid_t daemon,
        uint64_t start, uint64_t end)
{
    if (daemon <= 0 || profile->daemon_pid != daemon ||
            !start || profile->generation <= start || profile->generation > end)
        return NULL;
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i) {
        const struct talkman_native_mode *mode = &talkman_native_modes[i];
        if (mode->slot == profile->slot && mode->binning == 2)
            return mode;
    }
    for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i) {
        const struct talkman_native_mode *mode = &talkman_native_ext_modes[i];
        if (mode->slot == profile->slot &&
            (mode->dcc == 15 || mode->dcc == 16 || mode->dcc == 17))
            return mode;
    }
    return NULL;
}

static inline const struct talkman_native_mode *talkman_roi_read(
        uint64_t start, struct talkman_roi_profile *profile)
{
    const uint64_t end = talkman_roi_now();
    const int fd = open(TALKMAN_ROI_PROFILE_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return NULL;
    const ssize_t size = read(fd, profile, sizeof(*profile));
    close(fd);
    if (size != sizeof(*profile))
        return NULL;
    return talkman_roi_mode(profile, talkman_native_ready_pid(TALKMAN_NATIVE_READY_FILE),
            start, end);
}

/* In-process registration from the native table installer to sensor_ack.
 * translate_sensor_reg_setting preserves the register-array pointer. */
struct talkman_roi_tables {
    const void *wide;
    const void *full;
    const void *start;
    const void *stop;
};
typedef void (*talkman_roi_register_fn)(const struct talkman_roi_tables *);

/* Optional N2 extension for 2x/1.5x center-crop slots (1, 3, 6). */
struct talkman_roi_tables_ext {
    const void *crop16;
    const void *crop17;
    const void *crop15;
};
typedef void (*talkman_roi_register_ext_fn)(const struct talkman_roi_tables_ext *);

#endif
