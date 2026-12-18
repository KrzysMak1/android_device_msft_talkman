#ifndef TALKMAN_FRONT_STILL_H
#define TALKMAN_FRONT_STILL_H
#include <stdint.h>

#define TALKMAN_FRONT_STILL_PROPERTY "persist.vendor.camera.talkman.re16.frontstill"
#define TALKMAN_FRONT_STILL_PATH "/data/vendor/camera/re16-front-still.bin"
#define TALKMAN_FRONT_STILL_MAGIC 0x31534657u
#define TALKMAN_FRONT_STILL_BASE_US 133000u
#define TALKMAN_FRONT_STILL_FE9B_US 200000u

struct talkman_front_still {
 uint32_t magic,version,frame,limit_us,exposure_us,iso,margin_us;
 int32_t ev_sixths;
 uint64_t start_us,source_us;
};

static inline uint32_t talkman_front_still_limit(const char *value)
{
 return value[1]?0u:value[0]=='1'?TALKMAN_FRONT_STILL_BASE_US:
        value[0]=='2'?TALKMAN_FRONT_STILL_FE9B_US:0u;
}

/* Both profiles share the sample wire layout and freshness checks. */
static inline int talkman_still_sample_valid(const struct talkman_front_still *s,
 uint32_t magic,uint32_t min_us,uint32_t limit,uint64_t stream_floor,uint64_t now,int32_t ev)
{
 return limit&&stream_floor&&s->magic==magic&&s->version==1&&
        s->frame&&s->limit_us==limit&&s->exposure_us>min_us&&s->exposure_us<=limit&&
        s->iso&&s->margin_us&&s->margin_us<=1000u&&s->ev_sixths==ev&&
        s->start_us>=stream_floor&&s->source_us>=s->start_us&&
        now>=s->source_us&&now-s->source_us<=250000u;
}

static inline int talkman_front_still_valid(const struct talkman_front_still *s,
 uint32_t limit,uint64_t stream_floor,uint64_t now,int32_t ev)
{
 return talkman_still_sample_valid(s,TALKMAN_FRONT_STILL_MAGIC,66000,
                                  limit,stream_floor,now,ev);
}
#endif
