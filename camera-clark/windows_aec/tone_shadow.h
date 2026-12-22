#ifndef TALKMAN_TONE_SHADOW_H
#define TALKMAN_TONE_SHADOW_H

#include <string.h>
#include "aec_protocol.h"

enum {
    TONE_HISTORY_START = 0x18,
    TONE_HISTORY_HEAD = 0xb8,
    TONE_HISTORY_DELAY = 0xbc,
    TONE_ROW = 0x7a4,
    TONE_PREVIOUS_ROW = 0x80bc,
    TONE_LUMA = 0x8144,
    TONE_CLIPPED = 0x8544,
    TONE_FRAME = 0x8998,
    TONE_REGIONS = 0x8e48,
    TONE_TARGET = 0x745,
    TONE_N = 256,
    TONE_DELAY = 3,
};

struct tone_row {
    uint32_t gain_q8, lines;
};

struct tone_row_match {
    uint32_t index, exact_pairs, product_ties;
    uint64_t error;
};

/* Diagnostic projection onto the donor table in line units. The live
 * WinCore FPS policy and the stats-to-applied-program mapping are unknown. */
static inline struct tone_row_match tone_match_row(const struct tone_row *rows,
    uint32_t count, uint32_t gain, uint32_t lines)
{
    struct tone_row_match match = {.error = UINT64_MAX};
    const uint64_t product = (uint64_t)gain * lines;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t candidate = (uint64_t)rows[i].gain_q8 * rows[i].lines;
        const uint64_t error = candidate > product ? candidate - product : product - candidate;
        const int exact = rows[i].gain_q8 == gain && rows[i].lines == lines;
        if (error < match.error) {
            match.error = error;
            match.index = i;
            match.product_ties = 0;
        }
        if (error == match.error)
            ++match.product_ties;
        if (exact && match.exact_pairs++ == 0)
            match.index = i;
    }
    return match;
}

static inline uint32_t tone_combined_gain(uint32_t analog, uint32_t digital)
{
    return (uint32_t)((uint64_t)analog * digital >> 8);
}

struct tone_shadow {
    _Alignas(8) uint32_t qc[0x9000 / 4];
    uint64_t epoch;
    uint32_t generation, session, frame;
};

static inline uint32_t tone_get(const struct tone_shadow *s, unsigned offset)
{
    return s->qc[offset / 4];
}

static inline void tone_put(struct tone_shadow *s, unsigned offset, uint32_t value)
{
    s->qc[offset / 4] = value;
}

static inline void tone_shadow_begin(struct tone_shadow *s, const struct talkman_aec_request *q)
{
    const uint32_t frame = q->statistics.frame;
    if (s->epoch != q->epoch || s->generation != q->generation || s->session != q->session ||
        !s->frame || frame <= s->frame || frame - s->frame != 1) {
        tone_put(s, TONE_HISTORY_HEAD, 0);
        tone_put(s, TONE_ROW, 0);
    }
    s->epoch = q->epoch;
    s->generation = q->generation;
    s->session = q->session;
    s->frame = frame;
}

static inline uint32_t tone_shadow_lookup(const struct tone_shadow *s, uint32_t frame,
    uint32_t *base)
{
    const uint32_t header = tone_get(s, TONE_HISTORY_HEAD);
    unsigned slot = header & 0xffu;
    for (unsigned i = 0; i < header >> 16; ++i) {
        slot = (slot + 9) % 10;
        const unsigned offset = TONE_HISTORY_START + 16 * slot;
        const uint32_t stamp = tone_get(s, offset);
        if (stamp <= frame - TONE_DELAY) {
            *base = tone_get(s, offset + 4);
            return stamp;
        }
    }
    return 0;
}
#endif
