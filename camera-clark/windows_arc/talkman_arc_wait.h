#ifndef TALKMAN_ARC_WAIT_H
#define TALKMAN_ARC_WAIT_H

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum arcfast_mode {
    ARCFAST_OFF,
    ARCFAST_TRACE,
    ARCFAST_ON,
    ARCFAST_SECOND,
};

struct arc_wait_stats {
    struct rusage usage;
    int fast_error;
};

static inline enum arcfast_mode arcfast_mode(const char *value)
{
    if (!strcmp(value, "2")) return ARCFAST_SECOND;
    if (!strcmp(value, "1")) return ARCFAST_ON;
    if (!strcmp(value, "trace")) return ARCFAST_TRACE;
    return ARCFAST_OFF;
}

static inline uint64_t now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + now.tv_nsec / 1000000u;
}

static inline int arc_wait_timeout(pid_t pid, int *status, struct rusage *usage)
{
    kill(pid, SIGKILL);
    while (wait4(pid, status, 0, usage) < 0 && errno == EINTR) {}
    return 22;
}

/* The connection handler has SIGCHLD at SIG_DFL and one worker. Block
 * SIGCHLD before the first wait4 to avoid missing exit between wait4 and
 * sigtimedwait. An earlier exit is already visible to wait4. */
static inline int arc_wait_event(pid_t pid, uint64_t start, uint32_t timeout,
                                 int *status, struct arc_wait_stats *stats)
{
    sigset_t child, previous;
    sigemptyset(&child);
    sigaddset(&child, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &child, &previous) < 0) {
        stats->fast_error = errno;
        return 21;
    }

    int rc;
    for (;;) {
        pid_t got = wait4(pid, status, WNOHANG, &stats->usage);
        if (got == pid) {
            rc = 0;
            break;
        }
        if (got < 0 && errno != EINTR) {
            stats->fast_error = errno;
            rc = 21;
            break;
        }

        uint64_t elapsed = now_ms() - start;
        if (elapsed > timeout) {
            rc = arc_wait_timeout(pid, status, &stats->usage);
            break;
        }
        uint64_t left = timeout - elapsed + 1;
        struct timespec remaining = {left / 1000u, (left % 1000u) * 1000000u};
        if (sigtimedwait(&child, NULL, &remaining) < 0 &&
            errno != EINTR && errno != EAGAIN) {
            stats->fast_error = errno;
            rc = 21;
            break;
        }
    }

    sigprocmask(SIG_SETMASK, &previous, NULL);
    return rc;
}

static inline int arc_wait(pid_t pid, uint64_t start, uint32_t timeout,
                           int *status, enum arcfast_mode mode,
                           struct arc_wait_stats *stats)
{
    if (mode == ARCFAST_ON || mode == ARCFAST_SECOND) {
        int rc = arc_wait_event(pid, start, timeout, status, stats);
        if (!stats->fast_error) return rc;
    }

    struct rusage *usage = mode == ARCFAST_OFF ? NULL : &stats->usage;
    for (;;) {
        pid_t got = wait4(pid, status, WNOHANG, usage);
        if (got == pid) return 0;
        if (got < 0 && errno != EINTR) return 21;
        if (now_ms() - start > timeout) return arc_wait_timeout(pid, status, usage);
        usleep(20000);
    }
}

#endif
