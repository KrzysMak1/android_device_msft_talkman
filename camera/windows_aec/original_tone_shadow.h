#ifndef TALKMAN_ORIGINAL_TONE_SHADOW_H
#define TALKMAN_ORIGINAL_TONE_SHADOW_H

#include <android/log.h>
#include "tone_diag_gate.h"
#include "tone_shadow.h"
#include "tone_axis.h"

#define TONE_LOG(...) __android_log_print(ANDROID_LOG_INFO, "TalkmanWinTone", __VA_ARGS__)

struct tone_bg_channel {
    const uint32_t *sum, *count;
    uint32_t reserved[2];
};
struct tone_bg_descriptor {
    uint32_t cols, rows, width, height;
    uint32_t reserved[5];
    struct tone_bg_channel channel[4];
};
_Static_assert(__builtin_offsetof(struct tone_bg_descriptor, channel[3].count) == 0x58,
    "WinCore BG descriptor ARM32");

typedef float (__attribute__((pcs("aapcs-vfp"))) *tone_lux_fn)(void *);
typedef int (*tone_bg_fn)(uint32_t *, uint32_t *, const struct tone_bg_descriptor *, unsigned);

static void original_tone_shadow_frame(struct tone_shadow **slot,
    const struct talkman_aec_request *q, struct talkman_aec_reply *reply)
{
    struct tone_shadow *s = *slot;
    const int live = q->profile < (unsigned)tone_re16_mode();
    const int diag = tone_diag_enabled();
    const int version_ok = q->version == TALKMAN_AEC_VERSION ||
        (live && q->version == TALKMAN_AEC_FACE_VERSION);
    if ((!live && !diag) || q->locked || q->ev_sixths || reply->status ||
        !version_ok || !q->session ||
        q->program.version != 2 || !q->program.coarse_lines || q->program.integration_shift ||
        q->statistics.grid.h != 64 || q->statistics.grid.v != 48) {
        if (s)
            s->frame = 0;
        return;
    }
    if (!s) {
        s = calloc(1, sizeof(*s));
        if (!s)
            return;
        *slot = s;
    }

    /* original_awb_statistics has already validated the channel arrays and
     * dimensions. Clark stores R/B/Gr/Gb. Windows slots are R/Gr/B/Gb. */
    const struct talkman_awb_grid *g = &q->statistics.grid;
    const struct tone_bg_descriptor bg = {
        .cols = g->h, .rows = g->v, .width = g->region_w, .height = g->region_h,
        .channel = {{g->sum[0], g->count[0], {0}}, {g->sum[2], g->count[2], {0}},
                    {g->sum[1], g->count[1], {0}}, {g->sum[3], g->count[3], {0}}},
    };
    if (!FN(tone_bg_fn, 0x63c9e8)(s->qc + TONE_LUMA / 4, s->qc + TONE_CLIPPED / 4, &bg, TONE_N)) {
        s->frame = 0;
        return;
    }

    const uint32_t frame = q->statistics.frame;
    const uint32_t gain = tone_combined_gain(q->statistics.analog_q8, q->statistics.digital_q8);
    const struct tone_row_match match = tone_match_row(tone_axis,
        sizeof(tone_axis) / sizeof(tone_axis[0]), gain, q->program.coarse_lines);
    tone_shadow_begin(s, q);
    const uint32_t previous = tone_get(s, TONE_ROW);
    /* NOT 1:1 with Windows. Keep the existing diagnostic target for front.
     * Only rear chromatix +0xc07c has been independently verified (0x648778). */
    ((uint8_t *)s->qc)[TONE_TARGET] = 50;
    tone_put(s, TONE_FRAME, frame);
    tone_put(s, TONE_REGIONS, TONE_N);
    tone_put(s, TONE_ROW, match.index);
    tone_put(s, TONE_PREVIOUS_ROW, previous);
    const uint32_t history = tone_get(s, TONE_HISTORY_HEAD);
    tone_put(s, TONE_HISTORY_HEAD, 0);
    const float now = FN(tone_lux_fn, 0x64054c)(s->qc);
    tone_put(s, TONE_HISTORY_HEAD, history);
    /* Observed PROGRAMs are recorded against stats events for comparison.
     * These timestamps are hypotheses about the WinCore writer domain. */
    tone_put(s, TONE_HISTORY_DELAY, TONE_DELAY);
    uint32_t base = match.index;
    const uint32_t stamp = tone_shadow_lookup(s, frame, &base);
    const float delayed = FN(tone_lux_fn, 0x64054c)(s->qc);
    FN(f1, 0x6447f4)((uintptr_t)s->qc);
    if (live)
        reply->reserved = talkman_aec_tone_pack(delayed);
    if (!diag)
        return;
    TONE_LOG("WIN_TONE_SHADOW profile=%u session=%08x epoch=%llu generation=%u statsFrame=%u statsUs=%llu"
             " programUs=%llu clock=%u/%u/%u exposureUs=%u lines=%u FLL=%u gainQ8=%u AG=%u sensorDG=%u statsDG=%u"
             " row=%u donorGain=%u donorLines=%u exactPairs=%u productTies=%u productError=%llu"
             " delayFrame=%u delayRow=%u mean=%u yFNV=%08x indexNow=%d indexLag3=%d physical_frame_bound=false",
        q->profile, q->session, (unsigned long long)q->epoch, q->generation, frame,
        (unsigned long long)q->queued_us, (unsigned long long)q->program.gain.monotonic_us,
        q->limits.line_length, q->limits.vt_clock, q->limits.nominal_fll,
        q->statistics.exposure_us, q->program.coarse_lines, q->program.frame_length, gain,
        q->statistics.analog_q8, q->program.gain.digital_q8, q->statistics.digital_q8,
        match.index, tone_axis[match.index].gain_q8, tone_axis[match.index].lines,
        match.exact_pairs, match.product_ties, (unsigned long long)match.error, stamp, base,
        tone_get(s, 0x10), fnv(s->qc + TONE_LUMA / 4, TONE_N * 4), (int)now, (int)delayed);
}
#endif
