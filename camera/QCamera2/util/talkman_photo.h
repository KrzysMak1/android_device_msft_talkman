/* NOT 1:1 with Windows. Match hardware PIX IDs, never Android request
 * numbers or a guessed offset from the SMIA retiming bit. */
#ifndef TALKMAN_PHOTO_H
#define TALKMAN_PHOTO_H
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

#define TALKMAN_PHOTO_PROP "persist.vendor.camera.talkman.re16.flashphoto"
struct hill_window {
    int tag, rc, status, count;
    unsigned frame[3];
    long long ns[3];
};

static inline long long hill_clock_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static inline int hill_parse_window(struct hill_window *w, const char *s,
        int tag, long long start, long long end)
{
    char extra;
    if (sscanf(s, "%d %d %d %d %u %lld %u %lld %u %lld %c",
            &w->tag, &w->rc, &w->status, &w->count,
            &w->frame[0], &w->ns[0], &w->frame[1], &w->ns[1],
            &w->frame[2], &w->ns[2], &extra) != 10 ||
            tag < 2 || w->tag != tag || w->rc || w->count != 3 ||
            (w->status != 0 && w->status != 1) || start <= 0 ||
            end < start || end - start > 500000000LL ||
            w->ns[0] < start || w->ns[2] > end) return 0;
    for (int i = 0; i < 3; ++i) {
        if (!w->frame[i] || w->ns[i] < start || w->ns[i] > end) return 0;
        if (i && (w->frame[i] != w->frame[i-1] + 1 ||
                w->ns[i] - w->ns[i-1] < 2000000LL)) return 0;
    }
    return w->ns[2] - w->ns[0] <= 250000000LL;
}

/* A single write, including on EINTR. No retry after an ambiguous error. */
static inline int hill_photo_shoot_if(struct hill_window *w, int (*commit)(int))
{
    char buf[192];
    long long start = hill_clock_ns();
    int tag = 2 + (int)((start / 1000) % 2147483645LL);
    w->tag = tag;
    w->rc = -1;
    int fd = open("/sys/module/msm_flash/parameters/hill_photo_result", O_RDONLY | O_CLOEXEC);
    /* Check read permission and a working result node before arming. */
    if (fd < 0 || !start || read(fd, buf, sizeof(buf)) <= 0 ||
            lseek(fd, 0, SEEK_SET) < 0) {
        if (fd >= 0) close(fd);
        return 0;
    }
    int len = snprintf(buf, sizeof(buf), "%d", tag);
    int arm = open("/sys/class/leds/flash-torch/hill_sensor_arm", O_WRONLY | O_CLOEXEC);
    ssize_t n = arm < 0 || (commit && !commit(tag)) ? -1 : write(arm, buf, len);
    if (arm >= 0) close(arm);
    n = n == len ? read(fd, buf, sizeof(buf) - 1) : -1;
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    if (hill_parse_window(w, buf, tag, start, hill_clock_ns())) return 1;
    w->tag = tag;
    w->rc = -1;
    return 0;
}

static inline int hill_photo_shoot(struct hill_window *w)
{
    return hill_photo_shoot_if(w, NULL);
}

/* NOT 1:1 with Windows. A sequence can be reused after a stream restart.
 * Monotonic buffer times can trail PIX (ISP completion), so this is a
 * freshness veto only. Never assign a frame by nearest timestamp. */
static inline int hill_buffer_current(const struct hill_window *w, unsigned id,
        long long ns)
{
    for (int i = 0; i < 3; ++i) {
        if (w->frame[i] != id || ns <= 0) continue;
        long long delta = ns - w->ns[i];
        return delta >= -5000000LL && delta <= 100000000LL;
    }
    return 0;
}

/* NOT 1:1 with Windows. Index 3 is the optional immediate predecessor. */
enum { HILL_BANDS = 16 };
struct hill_sample {
    long long exposure, skew;
    int iso, fired, partial, valid;
    double band[HILL_BANDS];
};

static inline int hill_index(const struct hill_window *w, unsigned id)
{
    for (int i = 0; i < 3; ++i)
        if (w->frame[i] == id) return i;
    return id && id == w->frame[0] - 1 ? 3 : -1;
}

static inline int hill_current(const struct hill_window *w, unsigned id, long long ns)
{
    if (hill_index(w, id) == 3)
        return ns > 0 && ns >= w->ns[0] - 250000000LL && ns < w->ns[0];
    return hill_buffer_current(w, id, ns);
}

/* NOT 1:1 with Windows. Compare each band against the strongest other
 * exposure-normalized sample. Require quiet controls as well as a large
 * signal in every band. A daemon FIRED can veto, never rescue a band.
 * Return the window index, or -1. Log ratios even on partial illumination. */
static inline int hill_decide(const struct hill_window *w, struct hill_sample s[4],
        int yuv, const char *failure, char *line, size_t size)
{
    int n = s[3].valid ? 4 : 3;
    if (!failure && (w->tag < 2 || w->rc || w->count != 3 ||
            (w->status != 0 && w->status != 1) || !w->frame[0] ||
            w->frame[1] != w->frame[0] + 1 || w->frame[2] != w->frame[1] + 1))
        failure = "window";
    int winner = -1, partial = 0, conflict = 0;
    for (int i = 0; i < n; ++i) {
        if (!failure && (!s[i].valid || s[i].exposure <= 0 || s[i].iso <= 0))
            failure = "missing";
    }
    int used = snprintf(line, size, "tag=%d status=%d", w->tag, w->status);
    for (int i = 0; i < n; ++i) {
        double mean = 0, sum = 0, lo = 0, hi = 0;
        int bright = 0, quiet = 1;
        char bands[192];
        int pos = 0;
        bands[0] = 0;
        for (int b = 0; b < HILL_BANDS; ++b) {
            double value = s[i].band[b], high = 0, low = 1e30;
            mean += value;
            if (failure) continue;
            for (int j = 0; j < n; ++j) {
                if (i == j) continue;
                double scale = (double)s[i].exposure * s[i].iso /
                        ((double)s[j].exposure * s[j].iso);
                double ref = s[j].band[b] * scale;
                if (ref > high) high = ref;
                if (ref < low) low = ref;
                /* ISP Y is nonlinear. Also require separation in code
                 * values if the candidate used less gain/integration. */
                if (yuv && s[j].band[b] > high) high = s[j].band[b];
            }
            double ratio = value / (high > 4 ? high : 4);
            if (ratio >= 1.5 && value - high >= 8) ++bright;
            if (high > low * 1.25 + 4) quiet = 0;
            if (!b || ratio < lo) lo = ratio;
            if (ratio > hi) hi = ratio;
            sum += ratio;
            if (pos >= 0 && (size_t)pos < sizeof(bands))
                pos += snprintf(bands + pos, sizeof(bands) - pos, "%s%.2f", b ? "," : "", ratio);
        }
        if (i < 3) {
            if (bright == HILL_BANDS && quiet) winner = i;
            if ((bright && bright < HILL_BANDS) || s[i].partial) partial = 1;
        }
        /* Slack for fitting the entire pulse inside every integration.
         * Unknown skew means unknown margin, never assume a global shutter. */
        char margin[32] = "?", overlap[32] = "?";
        if (s[i].skew > 0 && s[i].exposure > 0)
            snprintf(overlap, sizeof(overlap), "%.3f", (s[i].exposure - (double)s[i].skew) / 1e6 + 8);
        if (s[i].skew > 0 && s[i].exposure > 0)
            snprintf(margin, sizeof(margin), "%.3f", (s[i].exposure - (double)s[i].skew) / 1e6 - 8);
        if (used >= 0 && (size_t)used < size)
            used += snprintf(line + used, size - used,
                    " id=%u us=%lld iso=%d fired=%d mean=%.1f ratio=%.2f[%.2f,%.2f] margin_ms=%s overlap_ms=%s bands=%s",
                    i == 3 ? w->frame[0] - 1 : w->frame[i], s[i].exposure / 1000,
                    s[i].iso, s[i].fired, mean / HILL_BANDS, sum / HILL_BANDS, lo, hi, margin, overlap, bands);
    }
    for (int i = 0; i < 3; ++i)
        if (s[i].fired && i != winner) conflict = 1;
    if (!failure && partial) failure = "partial";
    if (!failure && winner >= 0 && conflict) failure = "conflict";
    if (!failure && winner < 0) failure = "unlit";
    if (used >= 0 && (size_t)used < size)
        snprintf(line + used, size - used, " frame=%u decision=%s",
                failure ? 0 : w->frame[winner], failure ? failure : "lit");
    return failure ? -1 : winner;
}
#endif
