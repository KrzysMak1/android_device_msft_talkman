#ifndef TALKMAN_ARC_HAL_LSC_H
#define TALKMAN_ARC_HAL_LSC_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>

#define TALKMAN_ARC_HAL_LSC_PROP "persist.vendor.camera.talkman.re16.archallsc"
#define TALKMAN_DNG_SHADING_PROP "persist.vendor.camera.talkman.re16.dngshading"
#define TALKMAN_DNG_PREVIEW_PROP "persist.vendor.camera.talkman.re16.dngpreview"
#define TALKMAN_DNG_MAP_FD "TALKMAN_DNG_MAP_FD"
enum { TALKMAN_ARC_LSC_WIDTH = 17, TALKMAN_ARC_LSC_HEIGHT = 13,
       TALKMAN_ARC_LSC_FLOATS = TALKMAN_ARC_LSC_WIDTH * TALKMAN_ARC_LSC_HEIGHT * 4 };

struct talkman_arc_hal_lsc {
    uint64_t raw_ns;
    /* Same 17x13 RGGB payload as v7 (R/green-even/green-odd/B). */
    float gains[TALKMAN_ARC_LSC_FLOATS];
    /* Short messages denote legacy rear. Full size with camera=0 certifies
     * the full RGGB active array for DNG. Old receivers reject this size. */
    uint32_t camera, reserved;
};

static inline size_t talkman_arc_lsc_size(uint32_t camera)
{
    return camera ? sizeof(struct talkman_arc_hal_lsc) :
                    offsetof(struct talkman_arc_hal_lsc, camera);
}

static inline int talkman_arc_lsc_geometry(uint32_t camera, uint32_t w, uint32_t h)
{
    return (camera == 0 && w == 5344 && h == 3744) ||
           (camera == 1 && w == 2592 && h == 1944);
}

static inline size_t talkman_arc_lsc_address(struct sockaddr_un *address)
{
    static const char name[] = "talkman_arc_hal_lsc";
    memset(address, 0, sizeof(*address));
    address->sun_family = AF_UNIX;
    memcpy(address->sun_path + 1, name, sizeof(name) - 1);
    return offsetof(struct sockaddr_un, sun_path) + sizeof(name);
}

static inline int talkman_arc_lsc_valid(const struct talkman_arc_hal_lsc *sample)
{
    if (!sample->raw_ns || sample->camera > 1 || sample->reserved)
        return 0;
    for (unsigned i = 0; i < TALKMAN_ARC_LSC_FLOATS; ++i)
        if (!(sample->gains[i] >= 1.0f && sample->gains[i] <= 16.0f))
            return 0;
    return 1;
}

#endif
