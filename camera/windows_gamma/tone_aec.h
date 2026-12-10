#ifndef TALKMAN_TONE_AEC_H
#define TALKMAN_TONE_AEC_H

#include <stdint.h>
#include <string.h>

struct tone_aec {
    uint32_t frame, settled;
    int32_t index;
    float gain;
};

static inline uint32_t tone_word(const void *p, unsigned offset)
{
    uint32_t value;
    memcpy(&value, (const uint8_t *)p + offset, sizeof(value));
    return value;
}

/* Clark stats_update_t. The AEC port's log at 0x25120–0x25142
 * identifies SOF, real_gain and exp_idx. Keep LED sequences native. */
static inline int tone_aec_decode(const void *payload, struct tone_aec *out)
{
    if (!payload)
        return 0;
    struct tone_aec s = {
        .frame = tone_word(payload, 0xa0),
        .index = (int32_t)tone_word(payload, 0x34),
        .settled = tone_word(payload, 0),
    };
    memcpy(&s.gain, (const uint8_t *)payload + 4, sizeof(s.gain));
    if (!s.frame || s.index < 0 || s.index > 1000 || s.settled > 1 ||
        !(s.gain >= 1 && s.gain <= 256) ||
        tone_word(payload, 0x60) || tone_word(payload, 0x68) || tone_word(payload, 0x90))
        return 0;
    *out = s;
    return 1;
}

/* The frame event and sensor PROGRAM are distinct deliveries. Reject
 * clearly inconsistent gain pairs; equality cannot prove frame alignment. */
static inline int tone_gain_matches(uint32_t ag, uint32_t dg, float native_gain)
{
    if (ag < 256 || ag > 4096 || dg < 256 || dg > 65535)
        return 0;
    float product = ((float)ag * (float)dg) / 65536.f;
    return product >= native_gain * .9375f && product <= native_gain * 1.0625f;
}
#endif
