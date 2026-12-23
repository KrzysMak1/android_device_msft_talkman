/* W13b re16.diagpack: the full BG grid (8 planes: channel sums and counts) of
 * every Nth statistics frame (re16.diagstats=N, 0 = none) and of every frame
 * around a still request, including the last frames before it (ZSL). The
 * 16x12 block means in TKD_AE_SUBMIT stay as they were. Caller serialises. */
#ifndef TALKMAN_AEC_DIAGSTATS_H
#define TALKMAN_AEC_DIAGSTATS_H
#include <stdlib.h>
#include <string.h>
#include "../talkman_diagpack.h"

#define TKD_STATS_PROP "persist.vendor.camera.talkman.re16.diagstats"
#define TKD_STATS_PRE 4u            /* frames kept from before the still request */
#define TKD_STATS_STILL_MS 1500u

struct tkd_stats_slot {
    struct tkd_ae_full head;
    uint32_t frame, written, cells;
    uint32_t *data; /* 8 * cells */
};

#define TKD_AEC_FIRST 150u /* consecutive requests from engine start: replayable */

/* Every reply; the request (the exact input of the original solver) for the first
 * exchanges of an engine session, every Nth later, and every still computation. */
static void tkd_aec_exchange(struct tkd_writer *w, unsigned profile, uint64_t epoch, uint32_t frame,
                             const void *request, uint32_t request_bytes,
                             const void *reply, uint32_t reply_bytes, int error, int still)
{
    static uint64_t epochs[4];
    static uint32_t counts[4];
    const unsigned slot = (profile & 1u) + (still ? 2u : 0u);
    if (epochs[slot] != epoch) {
        epochs[slot] = epoch;
        counts[slot] = 0;
    }
    const struct tkd_aec_exchange head = {profile, (uint32_t)error, (uint32_t)still, counts[slot]++};
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(TKD_STATS_PROP, value);
    const uint32_t every = (uint32_t)strtoul(value, NULL, 10);
    if (still || head.index < TKD_AEC_FIRST || (every && head.index % every == 0))
        tkd_write(w, TKD_AEC_REQUEST, frame, &head, sizeof(head), request, request_bytes);
    tkd_write(w, TKD_AEC_REPLY, frame, &head, sizeof(head), reply, reply_bytes);
}

static void tkd_ae_full_grid(struct tkd_writer *w, unsigned profile, uint32_t session, uint32_t frame,
                             const void *bg, uint32_t regions)
{
    static struct tkd_stats_slot ring[TKD_STATS_PRE];
    static uint32_t next, seen;
    static int was_still;
    uint32_t cols, rows;
    memcpy(&cols, bg, 4);
    memcpy(&rows, (const uint8_t *)bg + 4, 4);
    if (!cols || !rows || (uint64_t)cols * rows > regions)
        return;
    const uint32_t cells = cols * rows;
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(TKD_STATS_PROP, value);
    const uint32_t every = (uint32_t)strtoul(value, NULL, 10);
    const int still = tkd_still_recent(TKD_STATS_STILL_MS);
    struct tkd_stats_slot *s = &ring[next++ % TKD_STATS_PRE];
    if (s->cells != cells) {
        free(s->data);
        s->data = (uint32_t *)malloc(8u * cells * 4u);
        s->cells = s->data ? cells : 0u;
    }
    if (!s->data)
        return;
    s->head = (struct tkd_ae_full){profile, session, cols, rows, 0, 0};
    s->frame = frame;
    s->written = 0;
    for (unsigned c = 0; c < 8; c++)
        memcpy(s->data + c * cells, (const uint8_t *)bg + 36 + 4u * c * regions, 4u * cells);
    if (still && !was_still) { /* oldest first */
        for (uint32_t i = 0; i < TKD_STATS_PRE; i++) {
            struct tkd_stats_slot *old = &ring[(next + i) % TKD_STATS_PRE];
            if (old == s || !old->data || old->written || old->head.session != session ||
                !old->head.cols)
                continue;
            old->head.still_window = 1;
            old->written = 1;
            tkd_write(w, TKD_AE_FULL, old->frame, &old->head, sizeof(old->head), old->data,
                      8u * old->cells * 4u);
        }
    }
    was_still = still;
    if (still || (every && seen++ % every == 0)) {
        s->head.still_window = (uint32_t)still;
        s->written = 1;
        tkd_write(w, TKD_AE_FULL, frame, &s->head, sizeof(s->head), s->data, 8u * cells * 4u);
    }
}
#endif
