/* LUKA 28 (E5): Windows DNG metadata of one RAW16 frame, passed from the camera
 * HAL (QCamera3HWI.cpp) to talkman-icaros-dng (ARC protocol v5, no app change).
 *
 * Opt-in: persist.vendor.camera.talkman.re16.dngwin=1 (default 0: nothing is
 * written or read and the DNG header stays byte for byte as before).
 *
 * The HAL appends one record per RAW16 result to a small ring file
 * (TALKMAN_DNG_META_PATH_REAR/FRONT, rewritten whole with tmp + rename, so a reader never sees a
 * torn file). talkman-icaros-dng matches the record by the sensor timestamp of
 * the packet header (words [10..11], the same ANDROID_SENSOR_TIMESTAMP).
 *
 * File: 16-byte header {magic "DWM1", version, slots, record bytes}, then
 * TALKMAN_DNG_META_SLOTS records of TALKMAN_DNG_META_RECORD_BYTES, oldest first.
 * Unused slots are zero (their checksum never matches).
 * Record (little endian):
 *   0 u32 version=1         4 u32 flags         8 u64 sensor timestamp ns
 *  16 u32 analog gain Q8   20 u32 digital gain Q8
 *  24 u16 black[4] (CFA order)   32 f64 noise S   40 f64 noise O (IEEE bits)
 *  48 s32 neutral {num,den} x3  72 u32 HAL sequence   76 u32 FNV-1a of bytes 0..75
 * The file is written by the HAL (cameraserver) and read by the DNG worker
 * (camera uid): both only use /data/vendor/camera, mode 0644.
 *
 * Plain C (also included from C++). Black/noise helpers for the worker are a C
 * copy of talkman_dng_win.h (the HAL uses the C++ original); the host test
 * compares both over the whole gain range. */
#ifndef TALKMAN_DNG_META_H
#define TALKMAN_DNG_META_H
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "../talkman_frameboard.h"

#define TALKMAN_DNG_META_PATH_REAR "/data/vendor/camera/dngwin-meta-rear.bin"
#define TALKMAN_DNG_META_PATH_FRONT "/data/vendor/camera/dngwin-meta-front.bin"
#define TALKMAN_DNG_META_MAGIC 0x314d5744u /* "DWM1" */
#define TALKMAN_DNG_META_VERSION 1u
#define TALKMAN_DNG_META_SLOTS 16u
#define TALKMAN_DNG_META_RECORD_BYTES 80u
#define TALKMAN_DNG_META_HEADER_BYTES 16u
#define TALKMAN_DNG_META_FILE_BYTES \
    (TALKMAN_DNG_META_HEADER_BYTES + TALKMAN_DNG_META_SLOTS * TALKMAN_DNG_META_RECORD_BYTES)

enum {
    TALKMAN_DNG_META_GAINS = 1u << 0,
    TALKMAN_DNG_META_BLACK = 1u << 1,
    TALKMAN_DNG_META_NOISE = 1u << 2,
    TALKMAN_DNG_META_NEUTRAL = 1u << 3,
    TALKMAN_DNG_META_FRONT = 1u << 4,
    TALKMAN_DNG_META_REGISTERS = 1u << 5,
    TALKMAN_DNG_META_KNOWN = (1u << 6) - 1u,
};

struct talkman_dng_meta {
    uint32_t flags;
    uint64_t timestamp_ns;
    uint32_t analog_q8, digital_q8;
    uint16_t black[4];
    double noise[2];
    int32_t neutral[3][2]; /* numerator, denominator */
    uint32_t sequence;
};

static inline void talkman_dngm_put32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static inline void talkman_dngm_put64(uint8_t *p, uint64_t v)
{
    for (unsigned i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static inline uint32_t talkman_dngm_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint64_t talkman_dngm_get64(const uint8_t *p)
{
    return (uint64_t)talkman_dngm_get32(p) | (uint64_t)talkman_dngm_get32(p + 4) << 32;
}
static inline uint32_t talkman_dngm_fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

static inline void talkman_dngm_encode(const struct talkman_dng_meta *m,
                                       uint8_t out[TALKMAN_DNG_META_RECORD_BYTES])
{
    memset(out, 0, TALKMAN_DNG_META_RECORD_BYTES);
    talkman_dngm_put32(out, TALKMAN_DNG_META_VERSION);
    talkman_dngm_put32(out + 4, m->flags);
    talkman_dngm_put64(out + 8, m->timestamp_ns);
    talkman_dngm_put32(out + 16, m->analog_q8);
    talkman_dngm_put32(out + 20, m->digital_q8);
    for (unsigned i = 0; i < 4; i++) {
        out[24 + 2 * i] = (uint8_t)m->black[i];
        out[25 + 2 * i] = (uint8_t)(m->black[i] >> 8);
    }
    uint64_t bits;
    memcpy(&bits, &m->noise[0], 8);
    talkman_dngm_put64(out + 32, bits);
    memcpy(&bits, &m->noise[1], 8);
    talkman_dngm_put64(out + 40, bits);
    for (unsigned i = 0; i < 3; i++) {
        talkman_dngm_put32(out + 48 + 8 * i, (uint32_t)m->neutral[i][0]);
        talkman_dngm_put32(out + 52 + 8 * i, (uint32_t)m->neutral[i][1]);
    }
    talkman_dngm_put32(out + 72, m->sequence);
    talkman_dngm_put32(out + 76, talkman_dngm_fnv(out, 76));
}

/* Structure, checksum and value sanity. A record failing any check is ignored. */
static inline bool talkman_dngm_decode(const uint8_t in[TALKMAN_DNG_META_RECORD_BYTES],
                                       struct talkman_dng_meta *m)
{
    if (talkman_dngm_get32(in) != TALKMAN_DNG_META_VERSION ||
            talkman_dngm_get32(in + 76) != talkman_dngm_fnv(in, 76))
        return false;
    memset(m, 0, sizeof(*m));
    m->flags = talkman_dngm_get32(in + 4);
    if (m->flags & ~TALKMAN_DNG_META_KNOWN) return false;
    m->timestamp_ns = talkman_dngm_get64(in + 8);
    m->analog_q8 = talkman_dngm_get32(in + 16);
    m->digital_q8 = talkman_dngm_get32(in + 20);
    for (unsigned i = 0; i < 4; i++) m->black[i] = (uint16_t)(in[24 + 2 * i] | in[25 + 2 * i] << 8);
    uint64_t bits = talkman_dngm_get64(in + 32);
    memcpy(&m->noise[0], &bits, 8);
    bits = talkman_dngm_get64(in + 40);
    memcpy(&m->noise[1], &bits, 8);
    for (unsigned i = 0; i < 3; i++) {
        m->neutral[i][0] = (int32_t)talkman_dngm_get32(in + 48 + 8 * i);
        m->neutral[i][1] = (int32_t)talkman_dngm_get32(in + 52 + 8 * i);
    }
    m->sequence = talkman_dngm_get32(in + 72);
    if (!m->timestamp_ns) return false;
    if (m->flags & TALKMAN_DNG_META_BLACK)
        for (unsigned i = 0; i < 4; i++)
            if (m->black[i] > 1023) return false;
    if (m->flags & TALKMAN_DNG_META_NOISE)
        /* The positive comparisons also reject NaN. */
        if (!(m->noise[0] >= 0.0 && m->noise[0] <= 1.0e6 &&
                m->noise[1] >= 0.0 && m->noise[1] <= 1.0e6))
            return false;
    if (m->flags & TALKMAN_DNG_META_NEUTRAL)
        for (unsigned i = 0; i < 3; i++)
            if (m->neutral[i][0] <= 0 || m->neutral[i][1] <= 0) return false;
    return true;
}

/* Finds the record of this camera with exactly this sensor timestamp in a ring file image.
 * The newest matching slot wins. false = no usable record. */
static inline bool talkman_dngm_find(const uint8_t *file, size_t bytes, bool front,
                                     uint64_t timestamp_ns, struct talkman_dng_meta *out)
{
    if (!file || bytes != TALKMAN_DNG_META_FILE_BYTES || !timestamp_ns ||
            talkman_dngm_get32(file) != TALKMAN_DNG_META_MAGIC ||
            talkman_dngm_get32(file + 4) != TALKMAN_DNG_META_VERSION ||
            talkman_dngm_get32(file + 8) != TALKMAN_DNG_META_SLOTS ||
            talkman_dngm_get32(file + 12) != TALKMAN_DNG_META_RECORD_BYTES)
        return false;
    for (unsigned i = TALKMAN_DNG_META_SLOTS; i-- > 0;) {
        struct talkman_dng_meta m;
        const uint8_t *slot = file + TALKMAN_DNG_META_HEADER_BYTES + i * TALKMAN_DNG_META_RECORD_BYTES;
        if (!talkman_dngm_decode(slot, &m) || m.timestamp_ns != timestamp_ns ||
                !!(m.flags & TALKMAN_DNG_META_FRONT) != front ||
                !(m.flags & (TALKMAN_DNG_META_BLACK | TALKMAN_DNG_META_NOISE |
                             TALKMAN_DNG_META_NEUTRAL)))
            continue;
        *out = m;
        return true;
    }
    return false;
}

/* Reader: whole file, size must be exact. Returns false on any error. */
static inline bool talkman_dngm_load(const char *path, bool front, uint64_t timestamp_ns,
                                     struct talkman_dng_meta *out)
{
    /* NOT 1:1 with Windows. Zero tolerance, newest usable record wins. */
    uint8_t encoded[TALKMAN_DNG_META_RECORD_BYTES];
    int live = fb_read(front, FB_DNG, FB_TIME, timestamp_ns, 0, encoded, sizeof(encoded));
    if (live >= 0)
        return live && talkman_dngm_decode(encoded, out) && out->timestamp_ns == timestamp_ns &&
               !!(out->flags & TALKMAN_DNG_META_FRONT) == front &&
               (out->flags & (TALKMAN_DNG_META_BLACK | TALKMAN_DNG_META_NOISE | TALKMAN_DNG_META_NEUTRAL));
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    uint8_t buf[TALKMAN_DNG_META_FILE_BYTES + 1];
    struct stat st;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) &&
              st.st_size == (off_t)TALKMAN_DNG_META_FILE_BYTES;
    size_t done = 0;
    while (ok && done < sizeof(buf)) {
        ssize_t n = read(fd, buf + done, sizeof(buf) - done);
        if (n < 0) { ok = false; break; }
        if (!n) break;
        done += (size_t)n;
    }
    close(fd);
    return ok && done == TALKMAN_DNG_META_FILE_BYTES &&
           talkman_dngm_find(buf, done, front, timestamp_ns, out);
}

#ifdef TALKMAN_DNG_META_WRITER /* defined by the HAL (and the host test) before including this file */
#include <pthread.h>
/* Writer (HAL): keeps the last SLOTS encoded records per camera in memory and rewrites the whole
 * file atomically (mkstemp in the same directory + rename). Returns 0 on success. */
struct talkman_dngm_ring {
    pthread_mutex_t lock;
    uint8_t slots[TALKMAN_DNG_META_SLOTS][TALKMAN_DNG_META_RECORD_BYTES];
    unsigned used;
    uint32_t sequence;
};
static struct talkman_dngm_ring talkman_dngm_rings[2] = {
    {PTHREAD_MUTEX_INITIALIZER, {{0}}, 0, 0},
    {PTHREAD_MUTEX_INITIALIZER, {{0}}, 0, 0},
};

static inline int talkman_dngm_publish_frame(const char *path, const struct talkman_dng_meta *meta,
                                            uint32_t frame)
{
    struct talkman_dngm_ring *ring = &talkman_dngm_rings[!!(meta->flags & TALKMAN_DNG_META_FRONT)];
    struct talkman_dng_meta m = *meta;
    uint8_t file[TALKMAN_DNG_META_FILE_BYTES];
    char tmp[160];
    int rc = -1;
    if (!(m.flags & (TALKMAN_DNG_META_BLACK | TALKMAN_DNG_META_NOISE | TALKMAN_DNG_META_NEUTRAL)) ||
            !m.timestamp_ns || strlen(path) + 8 > sizeof(tmp))
        return -1;
    pthread_mutex_lock(&ring->lock);
    m.sequence = ++ring->sequence;
    if (ring->used == TALKMAN_DNG_META_SLOTS) {
        memmove(ring->slots[0], ring->slots[1],
                (TALKMAN_DNG_META_SLOTS - 1u) * TALKMAN_DNG_META_RECORD_BYTES);
        ring->used--;
    }
    talkman_dngm_encode(&m, ring->slots[ring->used++]);
    if (fb_enabled()) {
        struct talkman_dng_meta checked;
        const uint8_t *record = ring->slots[ring->used - 1];
        /* Invalid records still consume a slot but cannot shadow a valid duplicate. */
        uint64_t ns = talkman_dngm_decode(record, &checked) ? m.timestamp_ns : 0;
        if (fb_publish(!!(m.flags & TALKMAN_DNG_META_FRONT), FB_DNG, frame, ns, 0,
                       record, TALKMAN_DNG_META_RECORD_BYTES)) {
            pthread_mutex_unlock(&ring->lock);
            return 0;
        }
    }
    memset(file, 0, sizeof(file));
    talkman_dngm_put32(file, TALKMAN_DNG_META_MAGIC);
    talkman_dngm_put32(file + 4, TALKMAN_DNG_META_VERSION);
    talkman_dngm_put32(file + 8, TALKMAN_DNG_META_SLOTS);
    talkman_dngm_put32(file + 12, TALKMAN_DNG_META_RECORD_BYTES);
    memcpy(file + TALKMAN_DNG_META_HEADER_BYTES, ring->slots,
           ring->used * TALKMAN_DNG_META_RECORD_BYTES);
    strcpy(tmp, path);
    strcat(tmp, ".XXXXXX");
    int fd = mkstemp(tmp);
    if (fd >= 0) {
        bool ok = !fchmod(fd, 0644) && write(fd, file, sizeof(file)) == (ssize_t)sizeof(file);
        if (close(fd)) ok = false;
        if (ok && !rename(tmp, path)) rc = 0;
        else unlink(tmp);
    }
    pthread_mutex_unlock(&ring->lock);
    return rc;
}
static inline int talkman_dngm_publish_at(const char *path, const struct talkman_dng_meta *meta)
{
    return talkman_dngm_publish_frame(path, meta, 0);
}
static inline int talkman_dngm_publish_driver(const struct talkman_dng_meta *meta, uint32_t frame)
{
    return talkman_dngm_publish_frame((meta->flags & TALKMAN_DNG_META_FRONT) ?
            TALKMAN_DNG_META_PATH_FRONT : TALKMAN_DNG_META_PATH_REAR, meta, frame);
}

static inline int talkman_dngm_publish(const struct talkman_dng_meta *meta)
{
    return talkman_dngm_publish_driver(meta, 0);
}
#endif /* TALKMAN_DNG_META_WRITER */

/* C copy of talkman_dng_win_black/noise (talkman_dng_win.h, Clark rear 0AEACA05 and Ducati
 * front 0A214000 DCC; Windows 0x44a4fc BLC, 0x449cdc/0x4db9fc noise). */
static inline unsigned talkman_dngm_black(bool front, unsigned analogQ8, unsigned digitalQ8)
{
    if (digitalQ8 > 256u) return front ? 64u : 65u;
    if (front) return analogQ8 <= 1536u ? 66u : 65u;
    return analogQ8 >= 1536u ? 65u : 64u;
}
static inline void talkman_dngm_noise(bool front, unsigned analogQ8, unsigned digitalQ8,
                                      double profile[2])
{
    static const int coefficients[2][5] = {
        {317694, 5658697, 8006, -165709, -292488},
        {393098, 2102786, 16789, -180933, -210798},
    };
    const int *c = coefficients[front ? 1 : 0];
    const int64_t gain = ((int64_t)analogQ8 * digitalQ8) >> 8;
    const int64_t p1 = ((c[0] * gain) >> 4) + c[1];
    const int64_t p2 = ((((c[2] * gain) >> 10) * gain) >> 7) + ((c[3] * gain) >> 7) + c[4];
    const int32_t a = (int32_t)(uint32_t)p1;
    const int32_t b = (int32_t)(uint32_t)p2;
    const double scale = 1.0 / 34359738368.0; /* 2^-35 */
    profile[0] = a > 0 ? a * scale : 0.0;
    profile[1] = a > 0 ? fabs(b * scale) : 0.0;
}
#endif
