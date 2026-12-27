#ifndef TALKMAN_CAMSCHED_H
#define TALKMAN_CAMSCHED_H

/* NOT 1:1 with Windows: Windows runs the camera pipeline inside one kernel
 * driver. On LineageOS/Linux the 3A math runs in separate camera-UID worker
 * processes while still rendering runs in talkman-icarosd / child renderers.
 *
 * Behind persist.vendor.camera.talkman.re16.camsched=1 (default OFF):
 * - Per-frame 3A worker threads run at nice -10 (matching mm-qcamera-daemon),
 *   applied only after startup/loader initialization completes. Non-3A helper
 *   threads (e.g. AF posture sensor/Binder reader) stay at nice 0.
 * - ARC photo rendering runs at nice +5: below 3A/daemon so it yields during
 *   preview/3A, yet <= 9 (sched_upmigrate_min_nice in init.talkman.power.sh)
 *   so it can still upmigrate onto A57 cores (CPUs 4-5) when nothing else
 *   needs CPU.
 * - Strictly SCHED_NORMAL (never realtime classes); never touches cpusets,
 *   governors, frequencies, or thermal limits.
 */

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/system_properties.h>
#include <unistd.h>

#define TALKMAN_CAMSCHED_PROP "persist.vendor.camera.talkman.re16.camsched"
#define TALKMAN_CAMSCHED_NICE_3A (-10)
#define TALKMAN_CAMSCHED_NICE_RENDER 5
#define TALKMAN_CAMSCHED_NICE_DEFAULT 0

enum talkman_camsched_role {
    TALKMAN_CAMSCHED_ROLE_3A = 1,
    TALKMAN_CAMSCHED_ROLE_RENDER = 2,
};

struct talkman_camsched_state {
    int applied;
    int last_enabled;
    int last_nice;
};

#define TALKMAN_CAMSCHED_STATE_INIT { 0, 0, 0 }

struct talkman_camsched_ops {
    int (*get_prop)(const char *name, char *value);
    int (*set_prio)(int which, id_t who, int prio);
    int (*get_prio)(int which, id_t who);
    int (*read_cpuset)(char *buf, size_t cap);
    void (*log_line)(const char *tag, const char *line);
};

static inline int talkman_camsched_default_get_prop(const char *name, char *value) {
    return __system_property_get(name, value);
}

static inline int talkman_camsched_default_set_prio(int which, id_t who, int prio) {
    return setpriority(which, who, prio);
}

static inline int talkman_camsched_default_get_prio(int which, id_t who) {
    return getpriority(which, who);
}

static inline int talkman_camsched_default_read_cpuset(char *buf, size_t cap) {
    if (!buf || cap < 2)
        return -1;
    int fd = open("/proc/self/cpuset", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, cap - 1);
    int saved = errno;
    close(fd);
    if (n <= 0) {
        errno = saved;
        return -1;
    }
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        --n;
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    return 0;
}

static inline void talkman_camsched_default_log_line(const char *tag, const char *line) {
    __android_log_print(ANDROID_LOG_INFO, tag ? tag : "TalkmanCamSched", "%s", line);
}

static inline int talkman_camsched_prop_is_enabled(const struct talkman_camsched_ops *ops) {
    char value[PROP_VALUE_MAX];
    memset(value, 0, sizeof(value));
    int (*getter)(const char *, char *) =
        (ops && ops->get_prop) ? ops->get_prop : talkman_camsched_default_get_prop;
    int len = getter(TALKMAN_CAMSCHED_PROP, value);
    return (len == 1 && value[0] == '1') ? 1 : 0;
}

static inline int talkman_camsched_enabled(void) {
    return talkman_camsched_prop_is_enabled(NULL);
}

static inline int talkman_camsched_target_nice(enum talkman_camsched_role role, int enabled) {
    if (!enabled)
        return TALKMAN_CAMSCHED_NICE_DEFAULT;
    if (role == TALKMAN_CAMSCHED_ROLE_3A)
        return TALKMAN_CAMSCHED_NICE_3A;
    if (role == TALKMAN_CAMSCHED_ROLE_RENDER)
        return TALKMAN_CAMSCHED_NICE_RENDER;
    return TALKMAN_CAMSCHED_NICE_DEFAULT;
}

static inline const char *talkman_camsched_role_name(enum talkman_camsched_role role) {
    if (role == TALKMAN_CAMSCHED_ROLE_3A)
        return "3a";
    if (role == TALKMAN_CAMSCHED_ROLE_RENDER)
        return "render";
    return "unknown";
}

/* Apply scheduling policy for the calling thread (initial or state-change).
 * When force_log is 0 (sync path), returns immediately if enabled state has
 * not changed since last application. When OFF on initial call, never invokes
 * setpriority() so default behavior stays identical to today. */
static inline int talkman_camsched_update_with_ops(struct talkman_camsched_state *state,
                                                   enum talkman_camsched_role role,
                                                   const char *log_tag,
                                                   const char *proc_name,
                                                   int force_log,
                                                   const struct talkman_camsched_ops *ops) {
    int enabled = talkman_camsched_prop_is_enabled(ops);
    if (!force_log && state && state->applied && state->last_enabled == enabled)
        return 0;

    int (*setter)(int, id_t, int) =
        (ops && ops->set_prio) ? ops->set_prio : talkman_camsched_default_set_prio;
    int (*getter)(int, id_t) =
        (ops && ops->get_prio) ? ops->get_prio : talkman_camsched_default_get_prio;
    int (*reader)(char *, size_t) =
        (ops && ops->read_cpuset) ? ops->read_cpuset : talkman_camsched_default_read_cpuset;
    void (*logger)(const char *, const char *) =
        (ops && ops->log_line) ? ops->log_line : talkman_camsched_default_log_line;

    int target = talkman_camsched_target_nice(role, enabled);
    int rc = 0;
    int set_err = 0;

    /* Call setpriority only when enabling, or when transitioning back to OFF
     * after a previous enabled state. Default OFF startup touches nothing. */
    if (enabled || (state && state->applied && state->last_enabled)) {
        errno = 0;
        rc = setter(PRIO_PROCESS, 0, target);
        if (rc != 0)
            set_err = errno ? errno : EPERM;
    }

    errno = 0;
    int actual_nice = getter(PRIO_PROCESS, 0);
    int nice_err = (actual_nice == -1 && errno != 0) ? errno : 0;

    char cpuset[64];
    if (reader(cpuset, sizeof(cpuset)) != 0)
        snprintf(cpuset, sizeof(cpuset), "unknown");

    char line[256];
    if (nice_err) {
        snprintf(line, sizeof(line),
                 "RE16_CAMSCHED proc=%s role=%s enabled=%d target=%d nice=err(%d) rc=%d errno=%d cpuset=%s",
                 proc_name ? proc_name : "unknown", talkman_camsched_role_name(role),
                 enabled, target, nice_err, rc, set_err, cpuset);
    } else {
        snprintf(line, sizeof(line),
                 "RE16_CAMSCHED proc=%s role=%s enabled=%d target=%d nice=%d rc=%d errno=%d cpuset=%s",
                 proc_name ? proc_name : "unknown", talkman_camsched_role_name(role),
                 enabled, target, actual_nice, rc, set_err, cpuset);
    }
    logger(log_tag, line);

    if (state) {
        state->applied = 1;
        state->last_enabled = enabled;
        if (!nice_err)
            state->last_nice = actual_nice;
    }
    return rc;
}

static inline int talkman_camsched_apply(struct talkman_camsched_state *state,
                                         enum talkman_camsched_role role,
                                         const char *log_tag,
                                         const char *proc_name) {
    return talkman_camsched_update_with_ops(state, role, log_tag, proc_name, 1, NULL);
}

static inline int talkman_camsched_sync(struct talkman_camsched_state *state,
                                        enum talkman_camsched_role role,
                                        const char *log_tag,
                                        const char *proc_name) {
    return talkman_camsched_update_with_ops(state, role, log_tag, proc_name, 0, NULL);
}

/* Reset a non-3A helper thread spawned by a 3A worker back to nice 0 when
 * camsched is enabled so only the per-frame 3A thread runs at -10.
 * Complete no-op when camsched is OFF. */
static inline int talkman_camsched_reset_helper_thread_with_ops(
    const struct talkman_camsched_ops *ops) {
    if (!talkman_camsched_prop_is_enabled(ops))
        return 0;
    int (*setter)(int, id_t, int) =
        (ops && ops->set_prio) ? ops->set_prio : talkman_camsched_default_set_prio;
    return setter(PRIO_PROCESS, 0, TALKMAN_CAMSCHED_NICE_DEFAULT);
}

static inline int talkman_camsched_reset_helper_thread(void) {
    return talkman_camsched_reset_helper_thread_with_ops(NULL);
}

#endif
