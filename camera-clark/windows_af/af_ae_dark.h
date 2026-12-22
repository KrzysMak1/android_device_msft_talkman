#ifndef TALKMAN_AF_AE_DARK_H
#define TALKMAN_AF_AE_DARK_H
#include <stdint.h>

#define AF_DARK_PROP "persist.vendor.camera.talkman.re16.afaedark"
/* Only on a regular preview CAF BEGIN. Both ends must understand this bit. */
#define AF_DARK_NO_SWEEP 256u
#define AF_DARK_WAIT_DISTANCE 19

static inline int af_dark_preview(int enabled,int caf,unsigned runmode,int roi,int locked)
{
    return enabled && caf && runmode==1 && !roi && !locked;
}

/* 48eea0 LDRSB from AE+40, then STRH to CResults+48. */
static inline int16_t af_dark_distance(uint8_t v)
{
    return v < 128 ? v : (int)v-256;
}

struct af_dark_gate {
    uint64_t since, sample, reference;
    unsigned count;
    int expired;
};

/* Native metering has no Windows distance. During a dark ramp only, use
 * the closed side of the original 4e583c comparison. Keep feeding NIPS
 * real BF/RGB and motor feedback. Never report a fabricated AE success. */
static inline int af_dark_wait(struct af_dark_gate *g,uint64_t sample,
                               uint32_t us,uint32_t gain_q8,int settled)
{
    uint64_t product=(uint64_t)us*gain_q8;
    if (!sample || settled || product<50000u*256u) {
        *g=(struct af_dark_gate){0};
        return 0;
    }
    if (sample<g->sample) *g=(struct af_dark_gate){0};
    if (g->expired) return 0;
    if (sample==g->sample) return g->count<6;
    g->sample=sample;
    if (!g->since) g->since=sample;
    if (sample-g->since>=1000000u) {
        g->expired=1;
        return 0;
    }
    uint64_t delta=product>g->reference ? product-g->reference : g->reference-product;
    if (!g->count || delta>g->reference/20) {
        g->reference=product;
        g->count=1;
    } else if (g->count<6) {
        ++g->count;
    }
    if (g->count==6) g->since=0;
    return g->count<6;
}
#endif
