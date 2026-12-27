#ifndef TALKMAN_REAR_STILL_H
#define TALKMAN_REAR_STILL_H

#include "front_still.h"
#include "../talkman_frameboard.h"

#define TALKMAN_REAR_STILL_PROPERTY "persist.vendor.camera.talkman.re16.arcstill"
#define TALKMAN_REAR_STILL_PATH "/data/vendor/camera/re16-rear-still.bin"
#define TALKMAN_REAR_STILL_MAGIC 0x31535257u

/* NOT 1:1 with Windows. A zero-magic publication replaces unlink. */
static inline int talkman_still_read(unsigned front, struct talkman_front_still *sample)
{
    int result = fb_read(front, FB_STILL, FB_LATEST, 0, 0, sample, sizeof(*sample));
    if (result >= 0) return result && sample->magic;
    int fd = open(front ? TALKMAN_FRONT_STILL_PATH : TALKMAN_REAR_STILL_PATH,
                  O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    int ready = read(fd, sample, sizeof(*sample)) == sizeof(*sample);
    close(fd);
    return ready && fb_legacy_current(front, sample->source_us);
}
/* Auto still duration in rear 0006/05: settings+0x2b8, qccamcore 0x48cc5c. */
#define TALKMAN_REAR_STILL_US 66000u

static inline uint32_t talkman_rear_still_limit(const char *value)
{
    return value[0] == '1' && !value[1] ? TALKMAN_REAR_STILL_US : 0u;
}

#endif
