#ifndef TALKMAN_AF_ZOOM_H
#define TALKMAN_AF_ZOOM_H

#include "af_regions.h"
#define AF_ZOOM_PROP "persist.vendor.camera.talkman.re16.afzoom"

/* Clark op21 maps the whole output onto the VFE rectangle in CAMIF.
 * PP is a subrectangle in output pixels. Round both endpoints independently
 * so that a shared edge maps to exactly one pixel in the sensor domain. */
static inline unsigned af_zoom_edge(uint32_t pos, unsigned span, uint32_t output)
{
    return ((uint64_t)pos * span + output / 2) / output;
}

static inline int af_zoom_compose(struct af_region *view, struct af_region sensor,
        struct af_region vfe, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
        uint32_t out_w, uint32_t out_h)
{
    if (!af_region_inside(vfe, sensor.width, sensor.height) ||
        x >= out_w || y >= out_h || !w || !h || w > out_w - x || h > out_h - y)
        return 0;
    unsigned left = af_zoom_edge(x, vfe.width, out_w);
    unsigned top = af_zoom_edge(y, vfe.height, out_h);
    unsigned width = af_zoom_edge(x + w, vfe.width, out_w) - left;
    unsigned height = af_zoom_edge(y + h, vfe.height, out_h) - top;
    /* Same limits as the bridge and the v4/v5 worker zoom field. */
    if (width < 64 || height < 64 ||
        (width * 16 < sensor.width && height * 16 < sensor.height))
        return 0;
    *view = (struct af_region){vfe.x + left, vfe.y + top, width, height};
    return 1;
}
#endif
