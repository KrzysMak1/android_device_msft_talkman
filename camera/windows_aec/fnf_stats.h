#ifndef TALKMAN_FNF_STATS_H
#define TALKMAN_FNF_STATS_H
/* B03: the eight OPS.AEC.{NF,F}.{P97Index,P90Index,Average,LuxLevel} integers that Icaros 0x1011dab4
 * reads for the flash/no-flash decision (0x1020fc4c). Behind re16.fnfstats=1; plain C, host-testable.
 *
 * Measurement: the original analyzer (qccamcore 0x4ae0dc) leaves P97/P90/Average/LuxLevel of the last
 * AE step at aec+0x258+{0x94,0x98,0xa4,0xb8} (flash flag never set by the port, so every frame lands
 * in the no-flash struct). NF = last sample without any AIS LED sequence, F = last sample inside the
 * AIS pre-flash. NOT 1:1 with Windows: the pre-flash exposure is chosen by the native AE.
 * Transport: AEC worker -> camera daemon (query on the AEC socket) -> seqlock-style file -> icarosd. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "../talkman_frameboard.h"

#define TALKMAN_FNF_PROP "persist.vendor.camera.talkman.re16.fnfstats"
#define TALKMAN_FNF_ENV "TALKMAN_ARC_FNF_STATS"
#define TALKMAN_FNF_PATH_REAR "/data/vendor/camera/windows-fnfstats-rear.bin"
#define TALKMAN_FNF_QUERY_MAGIC 0x4d464e46u /* "FNFM" */
#define TALKMAN_FNF_FILE_MAGIC 0x53464e46u  /* "FNFS" */
#define TALKMAN_FNF_VERSION 1u
#define TALKMAN_FNF_MASK_ALL 0xffu

#define TALKMAN_FNF_LED_PREFLASH 1u
#define TALKMAN_FNF_LED_FOCUS 2u
#define TALKMAN_FNF_LED_STROBE 4u

/* Timing heuristics (not from Windows). */
#define TALKMAN_FNF_DARK_SETTLE_US 400000ull  /* LED off this long before a sample counts as no-flash */
#define TALKMAN_FNF_ONSET_US 150000ull        /* pre-flash on this long ... */
#define TALKMAN_FNF_ONSET_FRAMES 3u           /* ... and this many frames before a sample counts as lit */
#define TALKMAN_FNF_PAIR_US 3000000ull        /* NF to F, and sample to its still frame */
#define TALKMAN_FNF_AGE_US 10000000ull        /* F sample to the ARC request */

/* Order of v[]: P97Index, P90Index, Average, LuxLevel. */
struct talkman_fnf_query { uint32_t magic, version, sequence, frame; };
struct talkman_fnf_reply {
    uint32_t magic, version, sequence, frame, status; /* 0 = v[] belongs to this frame */
    int32_t v[4];
};

static inline int talkman_fnf_values_ok(const int32_t v[4])
{
    return v[0] >= 0 && v[0] <= 65535 && v[1] >= 0 && v[1] <= 65535 && v[2] >= 0 && v[2] <= 65535 &&
           v[3] >= 0 && v[3] <= 1000000;
}

/* Worker side, right after the original AE step. aec = original AEC object, alg = *(aec+8),
 * awb_lux = results+0x18bc (rounded AWB LuxLevelFloat, the AE step's lux input). Returns 1 only when
 * the analyzer ran for this step into the no-flash struct (0x4b441c/0x4ae0dc: alg+0x23, +0x19, +0x2f all
 * clear) and the stored lux is this frame's. */
static inline int talkman_fnf_collect(const uint8_t *aec, const uint8_t *alg, uint32_t awb_lux, int32_t v[4])
{
    static const uint16_t at[4] = {0x258 + 0x94, 0x258 + 0x98, 0x258 + 0xa4, 0x258 + 0xb8};
    if (!aec || !alg || alg[0x23] || alg[0x19] || alg[0x2f])
        return 0;
    for (unsigned i = 0; i < 4; ++i)
        memcpy(&v[i], aec + at[i], 4);
    return talkman_fnf_values_ok(v) && (uint32_t)v[3] == awb_lux;
}

/* Native SOF callback side. */
struct talkman_fnf_led { uint32_t flags, since_frame; uint64_t since_us; };

static inline void talkman_fnf_led_update(struct talkman_fnf_led *l, uint32_t flags, uint64_t now_us,
                                          uint32_t frame)
{
    if (l->since_us && l->flags == flags)
        return;
    l->flags = flags;
    l->since_us = now_us;
    l->since_frame = frame;
}

/* Math thread side: latches the two samples of one stream epoch. */
struct talkman_fnf_tracker {
    uint64_t epoch, nf_us, f_us;
    uint32_t nf_frame, f_frame;
    int32_t nf[4], f[4];
};

/* led = LED state when the statistics frame was submitted. Returns 1 when a complete NF+F pair was
 * (re)taken and should be published. */
static inline int talkman_fnf_track(struct talkman_fnf_tracker *t, uint64_t epoch,
                                    const struct talkman_fnf_led *led, uint32_t frame, uint64_t sample_us,
                                    const int32_t v[4])
{
    if (t->epoch != epoch) {
        memset(t, 0, sizeof(*t));
        t->epoch = epoch;
    }
    if (!led->since_us || sample_us < led->since_us || !talkman_fnf_values_ok(v))
        return 0;
    const uint64_t held = sample_us - led->since_us;
    if (!led->flags) {
        if (held >= TALKMAN_FNF_DARK_SETTLE_US) {
            memcpy(t->nf, v, sizeof(t->nf));
            t->nf_us = sample_us;
            t->nf_frame = frame;
        }
        return 0;
    }
    if (led->flags != TALKMAN_FNF_LED_PREFLASH || held < TALKMAN_FNF_ONSET_US ||
        (int32_t)(frame - led->since_frame) < (int32_t)TALKMAN_FNF_ONSET_FRAMES || !t->nf_us ||
        led->since_us < t->nf_us || sample_us - t->nf_us > TALKMAN_FNF_PAIR_US)
        return 0;
    memcpy(t->f, v, sizeof(t->f));
    t->f_us = sample_us;
    t->f_frame = frame;
    return 1;
}

struct talkman_fnf_file {
    uint32_t magic, version, camera, seq_head;
    uint64_t nf_us, f_us; /* CLOCK_MONOTONIC us */
    uint32_t nf_frame, f_frame;
    int32_t v[8];         /* NF[4], F[4] */
    uint32_t mask, fnv, seq_tail, reserved;
};
_Static_assert(sizeof(struct talkman_fnf_file) == 88, "FnF stats record ABI v1");

static inline uint32_t talkman_fnf_hash(const struct talkman_fnf_file *f)
{
    const uint8_t *b = (const uint8_t *)&f->camera;
    const size_t n = offsetof(struct talkman_fnf_file, fnv) - offsetof(struct talkman_fnf_file, camera);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

static inline int talkman_fnf_publish(const char *path, unsigned camera, uint32_t *seq,
                                      const struct talkman_fnf_tracker *t)
{
    struct talkman_fnf_file f;
    memset(&f, 0, sizeof(f));
    f.magic = TALKMAN_FNF_FILE_MAGIC;
    f.version = TALKMAN_FNF_VERSION;
    f.camera = camera;
    f.seq_head = ++*seq;
    f.nf_us = t->nf_us;
    f.f_us = t->f_us;
    f.nf_frame = t->nf_frame;
    f.f_frame = t->f_frame;
    memcpy(f.v, t->nf, sizeof(t->nf));
    memcpy(f.v + 4, t->f, sizeof(t->f));
    f.mask = TALKMAN_FNF_MASK_ALL;
    f.fnv = talkman_fnf_hash(&f);
    f.seq_tail = f.seq_head;
    /* NOT 1:1 with Windows. Keep both halves in one atomic publication. */
    if (fb_publish(camera, FB_FNF, f.f_frame, 0, f.nf_us, &f, sizeof(f))) return 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0)
        return -1;
    const ssize_t n = pwrite(fd, &f, sizeof(f), 0);
    close(fd);
    return n == (ssize_t)sizeof(f) ? 0 : -1;
}

/* Structural check: size, magic, version, camera, matching sequence, checksum, complete value set. */
static inline int talkman_fnf_parse(const void *buf, size_t n, unsigned camera, struct talkman_fnf_file *out)
{
    if (!buf || n != sizeof(*out))
        return 0;
    memcpy(out, buf, sizeof(*out));
    return out->magic == TALKMAN_FNF_FILE_MAGIC && out->version == TALKMAN_FNF_VERSION &&
           out->camera == camera && out->seq_head == out->seq_tail && out->mask == TALKMAN_FNF_MASK_ALL &&
           out->fnv == talkman_fnf_hash(out) && talkman_fnf_values_ok(out->v) &&
           talkman_fnf_values_ok(out->v + 4);
}

static inline int talkman_fnf_read(const char *path, unsigned camera, struct talkman_fnf_file *out)
{
    struct stat st;
    uint8_t buf[sizeof(*out) + 1];
    int live = fb_read(camera, FB_FNF, FB_LATEST, 0, 0, buf, sizeof(*out));
    if (live >= 0) return live && talkman_fnf_parse(buf, sizeof(*out), camera, out);
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return 0;
    const ssize_t n = (fstat(fd, &st) || !S_ISREG(st.st_mode)) ? -1 : pread(fd, buf, sizeof(buf), 0);
    close(fd);
    return n == (ssize_t)sizeof(*out) && talkman_fnf_parse(buf, (size_t)n, camera, out) &&
           fb_legacy_current(camera, out->nf_us);
}

static inline uint64_t talkman_fnf_distance(uint64_t a, uint64_t b)
{
    return a > b ? a - b : b - a;
}

/* Service side: does the record belong to this reference (no flash) / flash pair? Frame times are
 * the sensor timestamps of the two raw packets. */
static inline int talkman_fnf_matches(const struct talkman_fnf_file *f, uint64_t now_us,
                                      uint64_t ref_us, uint64_t flash_us)
{
    return ref_us && flash_us && f->nf_us && f->f_us > f->nf_us && f->f_us <= now_us &&
           f->f_us - f->nf_us <= TALKMAN_FNF_PAIR_US && now_us - f->f_us <= TALKMAN_FNF_AGE_US &&
           talkman_fnf_distance(f->nf_us, ref_us) <= TALKMAN_FNF_PAIR_US &&
           talkman_fnf_distance(f->f_us, flash_us) <= TALKMAN_FNF_PAIR_US &&
           flash_us + 100000u >= f->f_us;
}

static inline int talkman_fnf_format(const int32_t v[8], char *out, size_t n)
{
    const int len = snprintf(out, n, "%d,%d,%d,%d,%d,%d,%d,%d", (int)v[0], (int)v[1], (int)v[2], (int)v[3],
                             (int)v[4], (int)v[5], (int)v[6], (int)v[7]);
    return len > 0 && (size_t)len < n;
}

/* Harness side: exactly eight comma separated non-negative decimals, nothing else. */
static inline int talkman_fnf_env_parse(const char *s, int32_t v[8])
{
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t x = 0;
        unsigned digits = 0;
        for (; s && *s >= '0' && *s <= '9' && digits < 8; ++s, ++digits)
            x = x * 10u + (uint32_t)(*s - '0');
        if (!digits || *s != (i == 7 ? '\0' : ','))
            return 0;
        v[i] = (int32_t)x;
        ++s;
    }
    return talkman_fnf_values_ok(v) && talkman_fnf_values_ok(v + 4);
}

/* Model of Icaros 0x1020fc4c for logs and tests. 1 = fuse the flash frame, 0 = keep the reference.
 * v = NF[4], F[4]; tunes are the Arc.FnF_Msft floats (port default 1.0). */
static inline int talkman_fnf_model(const int32_t v[8], float tune_dark_average, float tune_dark_p90,
                                    float tune_noflash_lux)
{
    const int32_t diff = v[6] - v[2];
    if (!((float)v[3] <= tune_noflash_lux * 400.0f))
        return 0;
    return !((float)(diff < 0 ? -diff : diff) > tune_dark_average * 10.0f &&
             (float)v[1] < tune_dark_p90 * 30.0f);
}
#endif
