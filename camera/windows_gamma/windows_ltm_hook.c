#include <android/log.h>
#include <pthread.h>
#include <sys/system_properties.h>
#include <time.h>

#ifdef __clang__
#pragma clang fp contract(off)
#endif

#include "windows_tone_index.h"
#include "../windows_aec/tone_diag_gate.h"
#include "windows_ltm_algo.h"
#include "windows_ltm_luts.h"

#define EXPORT __attribute__((visibility("default")))
#define LOG(...) __android_log_print(4, "TalkmanWindowsLTM", __VA_ARGS__)

typedef int (*event_fn)(void *, void *, void *);
typedef int (*writer_fn)(void *, void *);

struct ltm_frame {
    void *context;
    const void *chromatix;
    uint32_t session, profile, ag, dg, frames;
    struct tone_aec aec;
    struct windows_tone_sample tone;
    float strength, tone_strength;
    uint64_t time_us;
    unsigned reports;
    int restore, re16;
};

static struct ltm_frame slots[8];
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static unsigned ltm_is_split_latest;

EXPORT int talkman_re16_ltm_is_split_v1(void)
{
    return (int)__atomic_load_n(&ltm_is_split_latest, __ATOMIC_RELAXED);
}

static int enabled(const char *key)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(key, value);
    return value[0] == '1' && !value[1];
}

#define RE16_LTM_PROPERTY "persist.vendor.camera.talkman.re16.ltm"

static int32_t ltm_blend_i32(const void *chroma, unsigned off_a, unsigned off_b, float weight)
{
    float fb = 1.f - weight;
    float fa = 1.f - fb;
    int32_t a = (int32_t)tone_word(chroma, off_a);
    int32_t b = (int32_t)tone_word(chroma, off_b);
    return (int32_t)((float)a * fa + (float)b * fb + .5f);
}

static uint64_t now_us(void)
{
    struct timespec stamp;
    clock_gettime(CLOCK_MONOTONIC, &stamp);
    return (uint64_t)stamp.tv_sec * 1000000u + stamp.tv_nsec / 1000u;
}

static void *ptr_at(const void *p, unsigned offset)
{
    return (void *)(uintptr_t)tone_word(p, offset);
}

/* NOT 1:1 with Windows. Accept front video only in matched mode. Its
 * existing donor enables the same pair. Never enable front snapshot LTM. */
static const void *ltm_profile(const void *ctx, const void *state, int matched, unsigned *profile)
{
    const uint8_t *chroma = ptr_at(ctx, 0x1c);
    if (!chroma || !state || tone_word(state, 0x32f8) ||
        tone_word(chroma, 0xe49c) != 1 || tone_word(chroma, 0xe7b0) != 256 ||
        tone_word(chroma, 0xe4d4) != 320)
        return NULL;
    uint32_t hash = 2166136261u;
    for (unsigned i = 0x4080; i < 0x4184; ++i)
        hash = (hash ^ chroma[i]) * 16777619u;
    if (hash == 0x352a339e || hash == 0x519d04c0)
        *profile = 0;
    else if (matched && hash == 0xa0973fbe && tone_word(chroma, 0xe7ac) == 1)
        *profile = 1;
    else
        return NULL;
    return chroma;
}

static struct ltm_frame *find_slot(void *context, int allocate)
{
    struct ltm_frame *free_slot = NULL;
    for (unsigned i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i) {
        if (slots[i].context == context)
            return slots + i;
        if (!slots[i].context && !free_slot)
            free_slot = slots + i;
    }
    return allocate ? free_slot : NULL;
}

static void forget(void *ctx)
{
    if (!ctx)
        return;
    pthread_mutex_lock(&guard);
    struct ltm_frame *slot = find_slot(ctx, 0);
    if (slot)
        memset(slot, 0, sizeof(*slot));
    pthread_mutex_unlock(&guard);
}

EXPORT int talkman_ltm_aec(void *module, void *ctx, void *event, event_fn original)
{
    int status = original(module, ctx, event);
    if (!ctx || !event)
        return status;
    int opted_in = enabled(RE16_LTM_PROPERTY) &&
        enabled("persist.camera.talkman.winltmalgo") &&
        enabled("persist.camera.talkman.winltm");
    if (!opted_in) {
        pthread_mutex_lock(&guard);
        int known = find_slot(ctx, 0) != NULL;
        pthread_mutex_unlock(&guard);
        if (!known)
            return status;
    }

    struct tone_aec aec;
    uint32_t session = tone_word(event, 4) & 0xffff0000u;
    int valid = opted_in && status && session && tone_aec_decode(ptr_at(event, 0x14), &aec);
    int matched = valid && tone_re16_mode() == 2;
    uint64_t gain = valid && !matched ? talkman_tone_components(0) : 0;
    unsigned profile = 0;
    pthread_mutex_t *lock = (void *)((uint8_t *)ctx + 0x10);
    pthread_mutex_lock(lock);
    const void *chroma = valid && tone_word(ctx, 0x50) && tone_word(ctx, 0x5c) &&
        (matched || tone_gain_matches(gain >> 32, (uint32_t)gain, aec.gain)) ?
        ltm_profile(ctx, ptr_at(ctx, 0x312c), matched, &profile) : NULL;
    if (matched && chroma)
        gain = talkman_tone_components(profile);
    unsigned ag = gain >> 32, dg = (uint32_t)gain;
    if (matched && chroma && !tone_gain_matches(ag, dg, aec.gain))
        chroma = NULL;
    uint64_t now = now_us();
    struct windows_tone_sample tone = {0};
    if (chroma)
        talkman_tone_sample(profile, session, &aec, now, &tone);
    pthread_mutex_lock(&guard);
    struct ltm_frame *slot = find_slot(ctx, chroma != NULL);
    if (slot && !chroma) {
        slot->time_us = 0;
        if (slot->restore) {
            uint32_t dirty = 1;
            memcpy((uint8_t *)ctx + 0x48, &dirty, sizeof(dirty));
        } else {
            memset(slot, 0, sizeof(*slot));
        }
    }
    if (slot && chroma) {
        int re16 = enabled(RE16_LTM_PROPERTY);
        if (slot->chromatix != chroma || slot->session != session || slot->profile != profile ||
            slot->re16 != re16 || now - slot->time_us > 250000u)
            *slot = (struct ltm_frame){.context = ctx, .chromatix = chroma,
                                      .session = session, .profile = profile, .restore = slot->restore,
                                      .re16 = re16};
        if (!slot->frames || (int32_t)(aec.frame - slot->aec.frame) > 0) {
            if (slot->frames < 20)
                ++slot->frames;
            float weight;
            memcpy(&weight, (const uint8_t *)chroma + 0xe4c8, sizeof(weight));
            if (weight >= 0 && weight <= 1) {
                unsigned gts, gain_start, gain_end;
                int dlux_start, dlux_end;
                if (re16) {
                    int32_t bgts = ltm_blend_i32(chroma, 0xe7b0, 0xe4d4, weight);
                    int32_t bgs = ltm_blend_i32(chroma, 0xe7b4, 0xe4d8, weight);
                    int32_t bge = ltm_blend_i32(chroma, 0xe7b8, 0xe4dc, weight);
                    gts = bgts > 0 ? (unsigned)bgts : 0u;
                    gain_start = bgs > 0 ? (unsigned)bgs : 0u;
                    gain_end = bge > 0 ? (unsigned)bge : 0u;
                    dlux_start = ltm_blend_i32(chroma, 0xe7bc, 0xe4e0, weight);
                    dlux_end = ltm_blend_i32(chroma, 0xe7c0, 0xe4e4, weight);
                } else {
                    gts = (unsigned)((1.f - (1.f - weight)) * 256 + (1.f - weight) * 320 + .5f);
                    gain_start = 461u;
                    gain_end = 4096u;
                    dlux_start = 5;
                    dlux_end = 20;
                }
                float product = ((float)ag * dg) / 65536.f;
                float previous = slot->strength;
                float previous_tone = slot->tone_strength;
                int had_tone = slot->tone.aec_frame && slot->tone.aec_frame == slot->aec.frame;
                slot->strength = windows_ltm_strength_params(product, aec.index, slot->aec.index,
                    slot->frames, aec.settled, previous, gts, gain_start, gain_end,
                    dlux_start, dlux_end);
                if (!tone.epoch) {
                    slot->tone = tone;
                    slot->tone_strength = 0;
                } else if (tone.epoch != slot->tone.epoch ||
                           (int32_t)(tone.source_frame - slot->tone.source_frame) > 0) {
                    int contiguous = tone.epoch == slot->tone.epoch;
                    slot->tone_strength = windows_ltm_strength_params(tone.gain_q8 / 256.f,
                        tone.index, contiguous ? slot->tone.index : 0, tone.count, tone.settled,
                        contiguous ? previous_tone : 0, gts, gain_start, gain_end,
                        dlux_start, dlux_end);
                    slot->tone = tone;
                } else if (tone_same_result(&tone, &slot->tone)) {
                    slot->tone.aec_frame = aec.frame;
                }
                slot->aec = aec;
                slot->ag = ag;
                slot->dg = dg;
                slot->time_us = now;
                if (!slot->restore || slot->strength != previous ||
                    had_tone || slot->tone.aec_frame == aec.frame) {
                    uint32_t dirty = 1;
                    memcpy((uint8_t *)ctx + 0x48, &dirty, sizeof(dirty));
                }
            }
        }
    }
    pthread_mutex_unlock(&guard);
    pthread_mutex_unlock(lock);
    return status;
}

/* Called under the donor trigger's context lock. Replace only the banks
 * being copied into the native queue. The native AEC algorithm and its
 * private cache remain available for an immediate fallback. */
EXPORT int talkman_ltm_dmi(void *ctx, void *state, writer_fn original)
{
    if (state)
        __atomic_store_n(&ltm_is_split_latest, tone_word(state, 0x3280) ? 1u : 0u,
                         __ATOMIC_RELAXED);
    struct ltm_frame frame = {0};
    pthread_mutex_lock(&guard);
    struct ltm_frame *slot = find_slot(ctx, 0);
    if (slot)
        frame = *slot;
    pthread_mutex_unlock(&guard);
    if (!frame.context)
        return original(ctx, state);

    uint64_t now = now_us();
    int re16 = enabled(RE16_LTM_PROPERTY);
    int matched = tone_re16_mode() == 2;
    unsigned profile = 0;
    int replace = re16 && enabled("persist.camera.talkman.winltmalgo") &&
        enabled("persist.camera.talkman.winltm") && frame.time_us && frame.re16 == re16 &&
        now >= frame.time_us && now - frame.time_us <= 250000u &&
        frame.chromatix && ltm_profile(ctx, state, matched, &profile) == frame.chromatix &&
        profile == frame.profile;
    if (!replace && !frame.restore)
        return original(ctx, state);

    /* libmmcamera_isp_ltm44.so:write_lut_to_dmi (0x3594) writes:
     *   +0x050 -> DMI 0x20/21 (MC), +0x150 -> 0x22/23 (MS),
     *   +0x250 -> DMI 0x26/27 (SS), +0x350 -> 0x24/25 (SC),
     *   +0x450 -> 0x28/29 (mask), +0x550 -> 0x2a/2b (weights).
     * Legacy pre-RE16 code swapped SC (+0x350) and SS (+0x250). */
    uint32_t *mc = (void *)((uint8_t *)state + 0x50);
    uint32_t *sc = (void *)((uint8_t *)state + (re16 ? 0x350 : 0x250));
    uint32_t *ss = (void *)((uint8_t *)state + (re16 ? 0x250 : 0x350));
    uint32_t saved_mc[64], saved_sc[64], saved_ss[64];
    uint8_t *ms = (uint8_t *)state + 0x150;
    uint8_t *mask = (uint8_t *)state + 0x450;
    uint8_t *weight = (uint8_t *)state + 0x550;
    uint32_t saved_ms[64], saved_mask[64], saved_weight[18];
    struct windows_tone_sample sample;
    int windows = replace && frame.tone.epoch && frame.tone.aec_frame == frame.aec.frame &&
        talkman_tone_sample(frame.profile, frame.session, &frame.aec, now, &sample) &&
        tone_same_result(&frame.tone, &sample);
    /* A stream can be invalidated between the event and the DMI queue.
     * Restore all native banks when a previous override is outstanding. */
    if (matched && !windows) {
        if (!frame.restore)
            return original(ctx, state);
        replace = 0;
    }
    float strength = windows ? frame.tone_strength : frame.strength;
    if (replace) {
        memcpy(saved_mc, mc, sizeof(saved_mc));
        memcpy(saved_sc, sc, sizeof(saved_sc));
        memcpy(saved_ss, ss, sizeof(saved_ss));
        windows_ltm_pack(mc, windows_ltm_mc, strength);
        memcpy(sc, windows_ltm_sc, sizeof(saved_sc));
        windows_ltm_pack(ss, windows_ltm_ss, strength);
        if (re16) {
            /* Clark load_default_tables (0x4c2a) selects the weights with
             * is_split. Match Windows 0x5266d6 using the donor topology. */
            const uint32_t *weights = tone_word(state, 0x3280) ?
                windows_ltm_weight_1x1 : windows_ltm_weight_3x3;
            memcpy(saved_ms, ms, sizeof(saved_ms));
            memcpy(saved_mask, mask, sizeof(saved_mask));
            memcpy(saved_weight, weight, sizeof(saved_weight));
            memcpy(ms, windows_ltm_ms, sizeof(saved_ms));
            memcpy(mask, windows_ltm_mask, sizeof(saved_mask));
            memcpy(weight, weights, sizeof(saved_weight));
        }
    }
    /* Writer 0x3594 normally queues only MC and SS after frame 5.
     * Select its six-bank path for the experimental queue and native restore. */
    uint32_t writer_flags[2], full_write[2] = {0};
    memcpy(writer_flags, (uint8_t *)state + 0x48, sizeof(writer_flags));
    memcpy((uint8_t *)state + 0x48, full_write, sizeof(full_write));
    int status = original(ctx, state);
    memcpy((uint8_t *)state + 0x48, writer_flags, sizeof(writer_flags));
    if (replace) {
        memcpy(mc, saved_mc, sizeof(saved_mc));
        memcpy(sc, saved_sc, sizeof(saved_sc));
        memcpy(ss, saved_ss, sizeof(saved_ss));
        if (re16) {
            memcpy(ms, saved_ms, sizeof(saved_ms));
            memcpy(mask, saved_mask, sizeof(saved_mask));
            memcpy(weight, saved_weight, sizeof(saved_weight));
        }
    }
    pthread_mutex_lock(&guard);
    slot = find_slot(ctx, 0);
    if (slot) {
        /* This donor returns 0 even on success. Keep a full restore pending
         * when the return value cannot rule out a partial queue failure. */
        slot->restore = replace || !status;
        if (replace)
            ++slot->reports;
    }
    pthread_mutex_unlock(&guard);
    if (replace && (frame.reports < 24 || frame.reports % 60 == 0))
        LOG("WINDOWS_LTM_DMI session=%08x aecSof=%u index=%d AG=%u DG=%u settled=%u frames=%u strength=%.6f SC=windows re16Ltm=%d indexSource=%s windowsSourceFrame=%u windowsGainQ8=%u proxyIndex=%d queue=attempted",
            frame.session, frame.aec.frame, windows ? frame.tone.index : frame.aec.index,
            frame.ag, frame.dg, windows ? frame.tone.settled : frame.aec.settled,
            windows ? frame.tone.count : frame.frames, strength, re16,
            windows ? "windows" : "clark", windows ? frame.tone.source_frame : 0,
            windows ? frame.tone.gain_q8 : 0, frame.aec.index);
    return status;
}

EXPORT int talkman_ltm_streamoff(void *module, void *ctx, void *event, event_fn original)
{
    forget(ctx);
    return original(module, ctx, event);
}
