#ifndef TALKMAN_NATIVE_GUARD_H
#define TALKMAN_NATIVE_GUARD_H

/* Fail-safe for the experimental binned preview slots (7 and 8).
 *
 * A bad sensor/CSI/ISP program is only visible to the stock blobs and the
 * kernel: the failure ends as an IOMMU fault and a SIGABRT of
 * mm-qcamera-daemon a few seconds after the preview was started, and the
 * camera then stays unusable for as long as the property selects the mode.
 * The sensor library cannot observe that, but it can observe its own death:
 *
 *   pick  -> write PENDING (content = variant), start a detached timer;
 *   timer -> after the grace period unlink PENDING (the session survived);
 *   next daemon start -> PENDING still there means the daemon died inside the
 *            grace period: turn it into FAILED (content = variant) and keep
 *            the binned preview off until the variant property changes or the
 *            file is removed. The camera falls back to the legacy preview.
 *
 * Known false positive: a daemon that is stopped on purpose inside the grace
 * period (service restart, reboot, kill) also leaves PENDING behind.
 *
 * Files live in /data/vendor/camera, where the camera domain already has
 * create_file_perms (create, unlink, rename); no property, no sepolicy rule. */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { NATIVE_GUARD_TEXT = 32, NATIVE_GUARD_PATH = 128 };

static inline int native_guard_read(const char *path, char *text)
{
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    const ssize_t n = read(fd, text, NATIVE_GUARD_TEXT - 1);
    close(fd);
    if (n < 0)
        return -1;
    size_t length = (size_t)n;
    while (length && (text[length - 1] == '\n' || text[length - 1] == '\r'))
        --length;
    text[length] = 0;
    return (int)length;
}

static inline int native_guard_write(const char *path, const char *text)
{
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0)
        return -1;
    const size_t length = strlen(text);
    const int ok = write(fd, text, length) == (ssize_t)length &&
                   write(fd, "\n", 1) == 1;
    close(fd);
    return ok ? 0 : -1;
}

/* Daemon start. Returns 1 when `variant` has failed before and the binned
 * preview must stay off, 0 otherwise. *crashed is set when this start found a
 * PENDING marker, i.e. the previous daemon died inside the grace period. */
static inline int talkman_native_guard_begin(const char *pending, const char *failed,
                                             const char *variant, int *crashed)
{
    char pending_text[NATIVE_GUARD_TEXT], failed_text[NATIVE_GUARD_TEXT];
    const int had_pending = native_guard_read(pending, pending_text) >= 0;
    if (crashed)
        *crashed = had_pending;
    if (had_pending) {
        /* An unreadable or empty marker still means a crash: blame the
         * variant that is requested now. */
        if (native_guard_write(failed, pending_text[0] ? pending_text : variant) == 0)
            unlink(pending);
    }
    const int n = native_guard_read(failed, failed_text);
    if (n < 0)
        return 0;
    if (!strcmp(failed_text, variant))
        return 1;
    unlink(failed); /* a different variant is requested: try again */
    return 0;
}

static const char *native_guard_path;
static unsigned native_guard_ms;
static unsigned native_guard_generation;

static inline void *native_guard_wait(void *arg)
{
    /* An early wake-up only shortens the guarded window. */
    const struct timespec grace = { native_guard_ms / 1000,
                                    (long)(native_guard_ms % 1000) * 1000000L };
    nanosleep(&grace, 0);
    /* A later arm() owns the marker now. */
    if (__atomic_load_n(&native_guard_generation, __ATOMIC_ACQUIRE) == (unsigned)(uintptr_t)arg)
        unlink(native_guard_path);
    return 0;
}

/* A binned preview slot was picked. Returns 0 when the marker is written and
 * the timer runs, -1 when the session runs unguarded (the marker is removed
 * so that a missing timer cannot trip the next start). */
static inline int talkman_native_guard_arm(const char *pending, const char *variant,
                                           unsigned grace_ms)
{
    native_guard_path = pending;
    native_guard_ms = grace_ms;
    const unsigned generation = __atomic_add_fetch(&native_guard_generation, 1, __ATOMIC_ACQ_REL);
    if (native_guard_write(pending, variant))
        return -1;
    pthread_t thread;
    if (pthread_create(&thread, 0, native_guard_wait, (void *)(uintptr_t)generation)) {
        unlink(pending);
        return -1;
    }
    pthread_detach(thread);
    return 0;
}

#endif
