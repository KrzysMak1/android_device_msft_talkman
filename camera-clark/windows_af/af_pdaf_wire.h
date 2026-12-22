#ifndef TALKMAN_AF_PDAF_WIRE_H
#define TALKMAN_AF_PDAF_WIRE_H

#include "af_pdaf.h"
#include <sys/system_properties.h>
#include <time.h>

#define AF_PD_WIRE_MAGIC 0x31444650u
#define AF_PD_MAX_AGE_US 200000u

struct af_pd_sample {
    uint32_t magic, frame, identity, motor;
    uint64_t received_us;
    uint8_t data[AF_PD_COMPACT_BYTES];
    /* Former reserved word. Old readers safely reject the new layouts. */
    uint32_t layout;
};

_Static_assert(sizeof(struct af_pd_sample) == 800, "PDAF wire extension");

static inline int af_pd_property(const char *name)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(name, value);
    return value[0] == '1' && !value[1];
}

static inline int af_pd_enabled(void)
{
    return af_pd_property("persist.camera.talkman.pdaf");
}

static inline int af_pd_rdi_enabled(void)
{
    return af_pd_property("persist.camera.talkman.pdafrdi");
}

static inline int af_pd_motor_enabled(void)
{
    return af_pd_enabled() && af_pd_property("persist.camera.talkman.pdafmotor") &&
        af_pd_property("persist.camera.talkman.afframe") &&
        (af_pd_rdi_enabled() ||
         (!af_pd_property("persist.camera.talkman.pdafall") &&
          af_pd_property("persist.camera.talkman.pdafprobe")));
}

static inline int af_pd_win_enabled(void)
{
    return af_pd_property("persist.camera.talkman.pdafwin");
}

static inline unsigned af_pd_min_confidence(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("persist.camera.talkman.pdafconf", value);
    return af_pd_parse_min_confidence(value);
}

static inline int af_pd_orient_mode(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("persist.camera.talkman.pdaforient", value);
    if (value[1] != '\0')
        return AF_PD_ORIENT_DEFAULT;
    if (value[0] == '1')
        return AF_PD_ORIENT_HW_0101;
    if (value[0] == '2')
        return AF_PD_ORIENT_SW_FLIP180;
    return AF_PD_ORIENT_DEFAULT;
}

static inline uint64_t af_pd_now(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now))
        return 0;
    return (uint64_t)now.tv_sec * 1000000u + now.tv_nsec / 1000u;
}

static inline int af_pd_sample_valid(const struct af_pd_sample *sample, uint32_t frame,
                                    uint32_t identity, uint64_t now)
{
    return sample->magic == AF_PD_WIRE_MAGIC && frame && frame == sample->frame &&
        (sample->identity & 0xffff0000u) &&
        (!identity || (sample->identity >> 16) == (identity >> 16)) &&
        sample->motor <= 1 && sample->layout <= AF_PD_LAYOUT_MAX && sample->received_us &&
        now >= sample->received_us && now - sample->received_us <= AF_PD_MAX_AGE_US;
}

#endif
