#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/system_properties.h>
#include <time.h>

#ifdef __clang__
#pragma clang fp contract(off)
#endif

#include "windows_tone_index.h"
#include "windows_ltm_algo.h"
#include "windows_ltm_luts.h"

#define EXPORT __attribute__((visibility("default")))
#define LOG(...) __android_log_print(4, "TalkmanWindowsLTM", __VA_ARGS__)

typedef int (*event_fn)(void *, void *, void *);
typedef int (*writer_fn)(void *, void *);

struct ltm_frame {
    void *context;
    const void *chromatix;
    uint32_t session, ag, dg, frames;
    struct tone_aec aec;
    struct windows_tone_sample tone;
    float strength, tone_strength;
    uint64_t time_us;
    unsigned reports;
    int restore;
};

static struct ltm_frame slots[8];
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;

static int enabled(const char *key)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(key, value);
    return value[0] == '1' && !value[1];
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

/* Only the optional rear snapshot/default_video providers have both these
 * fingerprints and the expected R01 pair. Skip all special effect curves. */
static const void *rear_profile(const void *ctx, const void *state)
{
    const uint8_t *chroma = ptr_at(ctx, 0x1c);
    if (!chroma || !state || tone_word(state, 0x32f8) ||
        tone_word(chroma, 0xe49c) != 1 || tone_word(chroma, 0xe7b0) != 256 ||
        tone_word(chroma, 0xe4d4) != 320)
        return NULL;
    uint32_t hash = 2166136261u;
    for (unsigned i = 0x4080; i < 0x4184; ++i)
        hash = (hash ^ chroma[i]) * 16777619u;
    return hash == 0x352a339e || hash == 0x519d04c0 ? chroma : NULL;
}

static uint64_t rear_gain(void)
{
    void *lib = dlopen("/vendor/lib/libmmcamera_mot_imx230_longexp.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (!lib)
        return 0;
    uint64_t (*get)(void) = dlsym(lib, "talkman_sensor_components_q8");
    uint64_t gains = get ? get() : 0;
    dlclose(lib);
    return gains;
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
    int opted_in = enabled("persist.camera.talkman.winltmalgo") &&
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
    uint64_t gain = valid ? rear_gain() : 0;
    unsigned ag = gain >> 32, dg = (uint32_t)gain;
    pthread_mutex_t *lock = (void *)((uint8_t *)ctx + 0x10);
    pthread_mutex_lock(lock);
    const void *chroma = valid && tone_word(ctx, 0x50) && tone_word(ctx, 0x5c) &&
        tone_gain_matches(ag, dg, aec.gain) ? rear_profile(ctx, ptr_at(ctx, 0x312c)) : NULL;
    uint64_t now = now_us();
    struct windows_tone_sample tone = {0};
    if (chroma)
        talkman_tone_sample(0, session, &aec, now, &tone);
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
        if (slot->chromatix != chroma || slot->session != session || now - slot->time_us > 250000u)
            *slot = (struct ltm_frame){.context = ctx, .chromatix = chroma,
                                      .session = session, .restore = slot->restore};
        if (!slot->frames || (int32_t)(aec.frame - slot->aec.frame) > 0) {
            if (slot->frames < 20)
                ++slot->frames;
            float weight;
            memcpy(&weight, (const uint8_t *)chroma + 0xe4c8, sizeof(weight));
            if (weight >= 0 && weight <= 1) {
                unsigned gts = (unsigned)((1.f - (1.f - weight)) * 256 + (1.f - weight) * 320 + .5f);
                float product = ((float)ag * dg) / 65536.f;
                float previous = slot->strength;
                float previous_tone = slot->tone_strength;
                int had_tone = slot->tone.aec_frame && slot->tone.aec_frame == slot->aec.frame;
                slot->strength = windows_ltm_strength(product, aec.index, slot->aec.index,
                    slot->frames, aec.settled, previous, gts);
                if (!tone.epoch) {
                    slot->tone = tone;
                    slot->tone_strength = 0;
                } else if (tone.epoch != slot->tone.epoch ||
                           (int32_t)(tone.source_frame - slot->tone.source_frame) > 0) {
                    int contiguous = tone.epoch == slot->tone.epoch;
                    slot->tone_strength = windows_ltm_strength(tone.gain_q8 / 256.f, tone.index,
                        contiguous ? slot->tone.index : 0, tone.count, tone.settled,
                        contiguous ? previous_tone : 0, gts);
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
    struct ltm_frame frame = {0};
    pthread_mutex_lock(&guard);
    struct ltm_frame *slot = find_slot(ctx, 0);
    if (slot)
        frame = *slot;
    pthread_mutex_unlock(&guard);
    if (!frame.context)
        return original(ctx, state);

    uint64_t now = now_us();
    int replace = enabled("persist.camera.talkman.winltmalgo") &&
        enabled("persist.camera.talkman.winltm") && frame.time_us &&
        now >= frame.time_us && now - frame.time_us <= 250000u &&
        frame.chromatix && rear_profile(ctx, state) == frame.chromatix;
    if (!replace && !frame.restore)
        return original(ctx, state);

    uint32_t *mc = (void *)((uint8_t *)state + 0x50);
    uint32_t *sc = (void *)((uint8_t *)state + 0x250);
    uint32_t *ss = (void *)((uint8_t *)state + 0x350);
    uint32_t saved_mc[64], saved_sc[64], saved_ss[64];
    struct windows_tone_sample sample;
    int windows = replace && frame.tone.epoch && frame.tone.aec_frame == frame.aec.frame &&
        talkman_tone_sample(0, frame.session, &frame.aec, now, &sample) &&
        tone_same_result(&frame.tone, &sample);
    float strength = windows ? frame.tone_strength : frame.strength;
    if (replace) {
        memcpy(saved_mc, mc, sizeof(saved_mc));
        memcpy(saved_sc, sc, sizeof(saved_sc));
        memcpy(saved_ss, ss, sizeof(saved_ss));
        windows_ltm_pack(mc, windows_ltm_mc, strength);
        memcpy(sc, windows_ltm_sc, sizeof(saved_sc));
        windows_ltm_pack(ss, windows_ltm_ss, strength);
    }
    /* Writer 0x3594 normally skips SS after frame 5. Select its full
     * six-bank path for the experimental queue and the native restore. */
    uint32_t writer_flags[2], full_write[2] = {0};
    memcpy(writer_flags, (uint8_t *)state + 0x48, sizeof(writer_flags));
    memcpy((uint8_t *)state + 0x48, full_write, sizeof(full_write));
    int status = original(ctx, state);
    memcpy((uint8_t *)state + 0x48, writer_flags, sizeof(writer_flags));
    if (replace) {
        memcpy(mc, saved_mc, sizeof(saved_mc));
        memcpy(sc, saved_sc, sizeof(saved_sc));
        memcpy(ss, saved_ss, sizeof(saved_ss));
    }
    pthread_mutex_lock(&guard);
    slot = find_slot(ctx, 0);
    if (slot) {
        /* A partial queue failure may have copied some experimental banks. */
        slot->restore = replace || !status;
        if (replace)
            ++slot->reports;
    }
    pthread_mutex_unlock(&guard);
    if (status && replace && (frame.reports < 24 || frame.reports % 60 == 0))
        LOG("WINDOWS_LTM_DMI session=%08x aecSof=%u index=%d AG=%u DG=%u settled=%u frames=%u strength=%.6f SC=windows indexSource=%s windowsSourceFrame=%u windowsGainQ8=%u proxyIndex=%d",
            frame.session, frame.aec.frame, windows ? frame.tone.index : frame.aec.index,
            frame.ag, frame.dg, windows ? frame.tone.settled : frame.aec.settled,
            windows ? frame.tone.count : frame.frames, strength,
            windows ? "windows" : "clark", windows ? frame.tone.source_frame : 0,
            windows ? frame.tone.gain_q8 : 0, frame.aec.index);
    return status;
}

EXPORT int talkman_ltm_streamoff(void *module, void *ctx, void *event, event_fn original)
{
    forget(ctx);
    return original(module, ctx, event);
}
