#ifndef TALKMAN_AF_REGIONS_H
#define TALKMAN_AF_REGIONS_H

#include <stdint.h>

struct af_region {
    uint16_t x, y, width, height;
};

static inline unsigned af_region_end(unsigned origin, unsigned size)
{
    return origin + size;
}

static inline int af_region_inside(struct af_region region, unsigned width, unsigned height)
{
    return region.width && region.height &&
        af_region_end(region.x, region.width) <= width &&
        af_region_end(region.y, region.height) <= height;
}

static inline unsigned af_region_min(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static inline unsigned af_region_max(unsigned a, unsigned b)
{
    return a > b ? a : b;
}

static inline struct af_region af_region_clip(struct af_region region, struct af_region view)
{
    unsigned left = af_region_max(region.x, view.x);
    unsigned top = af_region_max(region.y, view.y);
    unsigned right = af_region_min(af_region_end(region.x, region.width),
                                   af_region_end(view.x, view.width));
    unsigned bottom = af_region_min(af_region_end(region.y, region.height),
                                    af_region_end(view.y, view.height));
    if (right <= left || bottom <= top)
        return (struct af_region){0};
    return (struct af_region){left, top, right - left, bottom - top};
}

static inline struct af_region af_region_choose(const struct af_region *regions,
                                                unsigned count, struct af_region view,
                                                struct af_region sensor)
{
    struct af_region best = {0};
    unsigned area = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!af_region_inside(regions[i], sensor.width, sensor.height))
            continue;
        struct af_region r = af_region_clip(regions[i], view);
        unsigned candidate = (unsigned)r.width * r.height;
        if (candidate > area) {
            best = r;
            area = candidate;
        }
    }
    return best;
}

static inline void af_region_normalize(float out[4], struct af_region r,
                                       struct af_region reference)
{
    out[0] = (float)(r.x - reference.x) / reference.width;
    out[1] = (float)(r.y - reference.y) / reference.height;
    out[2] = (float)r.width / reference.width;
    out[3] = (float)r.height / reference.height;
}

static inline int af_region_close(struct af_region a, struct af_region b, struct af_region view)
{
    int dx = (int)a.x * 2 + a.width - ((int)b.x * 2 + b.width);
    int dy = (int)a.y * 2 + a.height - ((int)b.y * 2 + b.height);
    return dx >= -(int)view.width / 25 && dx <= view.width / 25 &&
           dy >= -(int)view.height / 25 && dy <= view.height / 25;
}
#endif
