#ifndef TALKMAN_WINDOWS_TONE_INDEX_H
#define TALKMAN_WINDOWS_TONE_INDEX_H

#include "tone_aec.h"

#define TALKMAN_TONE_INDEX_PROPERTY "persist.camera.talkman.wintoneidx"

/* Optional talkman_windows_aec_tone_sample_v1 export in the AEC bridge.
 * Returns 0 with the published WinCore property (+0x9c), with gain (+0x3c,
 * Q8) and convergence/count (+0), or nonzero if unavailable.
 * A provider must match the exact Android AEC event, reject manual/LED and
 * invalidated sessions, and return a coherent sample without IPC or waiting
 * for a new worker result. AE20 lux and NIPS LuxLevelFloat use other axes.
 * Frames use the same Android counter domain. time_us is the stats time
 * (CLOCK_MONOTONIC), epoch uniquely identifies a stream/solver generation.
 * Existing consumers can call under an ISP context lock. The provider may
 * only read its own cache and must never acquire an ISP lock. */
struct windows_tone_sample {
    uint64_t epoch, time_us;
    uint32_t session, profile, aec_frame, source_frame;
    int32_t index;
    uint32_t gain_q8, count, settled;
};
_Static_assert(sizeof(struct windows_tone_sample) == 48, "Windows tone sample v1");

typedef int (*windows_tone_sample_fn)(unsigned, uint32_t, uint32_t,
                                      struct windows_tone_sample *);

static inline int tone_index_valid(const struct windows_tone_sample *s, unsigned profile,
                                  uint32_t session, const struct tone_aec *aec, uint64_t now)
{
    return s->epoch && s->time_us && s->time_us <= now && now - s->time_us <= 250000u &&
        s->profile == profile && session && s->session == session &&
        aec->frame && s->aec_frame == aec->frame && s->source_frame &&
        (int32_t)(aec->frame - s->source_frame) >= 0 &&
        s->index >= 0 && s->gain_q8 >= 256 && s->gain_q8 <= 65536 && s->settled <= 1;
}

static inline int tone_same_result(const struct windows_tone_sample *a,
                                  const struct windows_tone_sample *b)
{
    return a->epoch == b->epoch && a->source_frame == b->source_frame &&
        a->time_us == b->time_us && a->index == b->index && a->gain_q8 == b->gain_q8 &&
        a->count == b->count && a->settled == b->settled;
}

uint64_t talkman_tone_components(unsigned profile);
int talkman_tone_sample(unsigned profile, uint32_t session, const struct tone_aec *aec,
                        uint64_t now, struct windows_tone_sample *out);

#endif
