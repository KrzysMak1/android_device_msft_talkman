#ifndef TALKMAN_MICOPT_SHARE_H
#define TALKMAN_MICOPT_SHARE_H
/* E5 / LUKA 19: ContrastLUTY of the original Windows MICOPT step (qccamcore:0x49aca0) crosses from the
 * AEC worker (talkman-stock-awbd, runs the Windows code) to the camera daemon (libtalkman_windows_af.so ->
 * talkman_windows_aec_contrast_lut_v1 -> LA40 ioctl patch) through a small seqlock file per camera.
 * The 280-byte AEC reply ABI stays untouched. Plain C, host-testable. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "../talkman_frameboard.h"

#define TALKMAN_MICOPT_MAGIC 0x5450434du /* "MCPT" */
#define TALKMAN_MICOPT_VERSION 1u
#define TALKMAN_MICOPT_PATH_REAR "/data/vendor/camera/windows-micopt-rear.bin"
#define TALKMAN_MICOPT_PATH_FRONT "/data/vendor/camera/windows-micopt-front.bin"
#define TALKMAN_MICOPT_REFRESH_US 500000ull /* rewrite an unchanged LUT at most this often */

struct talkman_micopt_file {
    uint32_t magic, version, profile, seq_head;
    uint32_t frame, flags;      /* flags bit0: LUT is the identity ramp */
    uint64_t mono_us;           /* CLOCK_MONOTONIC us of the MICOPT run */
    uint8_t lut[256];           /* results+0x1a74: 8-bit ContrastLUTY, bits=8 (0x48f1b8 input) */
    uint32_t fnv, seq_tail;
};
_Static_assert(sizeof(struct talkman_micopt_file) == 296, "MICOPT share ABI v1");

static inline uint32_t talkman_micopt_fnv(const struct talkman_micopt_file *f)
{
    const uint8_t *b = (const uint8_t *)&f->profile;
    const size_t n = offsetof(struct talkman_micopt_file, fnv) - offsetof(struct talkman_micopt_file, profile);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

static inline int talkman_micopt_is_identity(const uint8_t lut[256])
{
    for (unsigned i = 0; i < 256u; ++i)
        if (lut[i] != i)
            return 0;
    return 1;
}

/* Worker side. state keeps the sequence number, last LUT and last write time. */
struct talkman_micopt_writer {
    uint32_t seq;
    uint64_t last_us;
    uint8_t last_lut[256];
    int have_last;
};

/* Returns 1 when the file was (re)written, 0 when skipped (unchanged and fresh), -1 on I/O error. */
static inline int talkman_micopt_publish(struct talkman_micopt_writer *w, const char *path, unsigned profile,
                                         uint32_t frame, uint64_t now_us, const uint8_t lut[256])
{
    if (!w || !path || profile > 1u || !lut)
        return -1;
    if (w->have_last && !memcmp(w->last_lut, lut, 256) &&
        now_us - w->last_us < TALKMAN_MICOPT_REFRESH_US && fb_legacy_current(profile, w->last_us))
        return 0;
    struct talkman_micopt_file f;
    memset(&f, 0, sizeof(f));
    f.magic = TALKMAN_MICOPT_MAGIC;
    f.version = TALKMAN_MICOPT_VERSION;
    f.profile = profile;
    f.seq_head = ++w->seq;
    f.frame = frame;
    f.flags = talkman_micopt_is_identity(lut) ? 1u : 0u;
    f.mono_us = now_us;
    memcpy(f.lut, lut, 256);
    f.fnv = talkman_micopt_fnv(&f);
    f.seq_tail = f.seq_head;
    /* NOT 1:1 with Windows. v2 in-reply frame LUTs never reach here. */
    if (!fb_publish(profile, FB_MICOPT, frame, 0, now_us, &f, sizeof(f))) {
        int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (fd < 0)
            return -1;
        ssize_t n = pwrite(fd, &f, sizeof(f), 0);
        close(fd);
        if (n != (ssize_t)sizeof(f))
            return -1;
    }
    memcpy(w->last_lut, lut, 256);
    w->have_last = 1;
    w->last_us = now_us;
    return 1;
}

/* Reader side: validates size, magic, version, profile, seqlock and checksum. */
static inline int talkman_micopt_parse(const void *buf, size_t n, unsigned profile, struct talkman_micopt_file *out)
{
    if (!buf || n != sizeof(*out))
        return 0;
    memcpy(out, buf, sizeof(*out));
    return out->magic == TALKMAN_MICOPT_MAGIC && out->version == TALKMAN_MICOPT_VERSION &&
           out->profile == profile && out->seq_head == out->seq_tail && out->mono_us &&
           out->fnv == talkman_micopt_fnv(out);
}

static inline int talkman_micopt_read(const char *path, unsigned profile, struct talkman_micopt_file *out)
{
    struct stat st;
    uint8_t buf[sizeof(*out) + 1];
    int live = fb_read(profile, FB_MICOPT, FB_LATEST, 0, 0, buf, sizeof(*out));
    if (live >= 0) return live && talkman_micopt_parse(buf, sizeof(*out), profile, out);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return 0;
    ssize_t n = (fstat(fd, &st) || !S_ISREG(st.st_mode)) ? -1 : pread(fd, buf, sizeof(buf), 0);
    close(fd);
    return n == (ssize_t)sizeof(*out) && talkman_micopt_parse(buf, (size_t)n, profile, out) &&
           fb_legacy_current(profile, out->mono_us);
}
#endif
