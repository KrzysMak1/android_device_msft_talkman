#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/* Host unit test for real production header ../talkman_camsched.h.
 * NOT 1:1 with Windows: verifies switch logic, default-OFF no-op, 3A vs render
 * priorities, helper-thread reset, runtime toggle, and privilege/cpuset failures.
 */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../talkman_camsched.h"

/* Stubs for bionic/liblog symbols used by default wrappers when linked. */
static char g_sysprop_val[PROP_VALUE_MAX];

int __system_property_get(const char *name, char *value) {
    if (!name || strcmp(name, TALKMAN_CAMSCHED_PROP) != 0) {
        value[0] = '\0';
        return 0;
    }
    size_t len = strlen(g_sysprop_val);
    memcpy(value, g_sysprop_val, len + 1);
    return (int)len;
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    (void)prio;
    (void)tag;
    (void)fmt;
    return 0;
}

/* Mock state for ops-injected tests of the real production functions. */
static char g_prop_val[PROP_VALUE_MAX];
static int g_prop_rc_override = -2;
static int g_current_nice = 0;
static int g_set_calls = 0;
static int g_last_which = -1;
static id_t g_last_who = (id_t)-1;
static int g_last_prio = 999;
static int g_fail_set_errno = 0;
static int g_fail_get_errno = 0;
static int g_fail_cpuset = 0;
static char g_cpuset[64] = "/";
static int g_log_calls = 0;
static char g_last_tag[64];
static char g_last_log[256];

static void reset_mocks(void) {
    memset(g_prop_val, 0, sizeof(g_prop_val));
    g_prop_rc_override = -2;
    g_current_nice = 0;
    g_set_calls = 0;
    g_last_which = -1;
    g_last_who = (id_t)-1;
    g_last_prio = 999;
    g_fail_set_errno = 0;
    g_fail_get_errno = 0;
    g_fail_cpuset = 0;
    snprintf(g_cpuset, sizeof(g_cpuset), "/");
    g_log_calls = 0;
    g_last_tag[0] = '\0';
    g_last_log[0] = '\0';
}

static int mock_get_prop(const char *name, char *value) {
    assert(strcmp(name, TALKMAN_CAMSCHED_PROP) == 0);
    if (g_prop_rc_override != -2)
        return g_prop_rc_override;
    size_t len = strlen(g_prop_val);
    memcpy(value, g_prop_val, len + 1);
    return (int)len;
}

static int mock_set_prio(int which, id_t who, int prio) {
    ++g_set_calls;
    g_last_which = which;
    g_last_who = who;
    g_last_prio = prio;
    if (g_fail_set_errno) {
        errno = g_fail_set_errno;
        return -1;
    }
    g_current_nice = prio;
    return 0;
}

static int mock_get_prio(int which, id_t who) {
    assert(which == PRIO_PROCESS);
    assert(who == 0);
    if (g_fail_get_errno) {
        errno = g_fail_get_errno;
        return -1;
    }
    return g_current_nice;
}

static int mock_read_cpuset(char *buf, size_t cap) {
    if (g_fail_cpuset)
        return -1;
    snprintf(buf, cap, "%s", g_cpuset);
    return 0;
}

static void mock_log_line(const char *tag, const char *line) {
    ++g_log_calls;
    snprintf(g_last_tag, sizeof(g_last_tag), "%s", tag ? tag : "");
    snprintf(g_last_log, sizeof(g_last_log), "%s", line ? line : "");
}

static const struct talkman_camsched_ops kMockOps = {
    mock_get_prop,
    mock_set_prio,
    mock_get_prio,
    mock_read_cpuset,
    mock_log_line,
};

static void test_default_off_and_malformed_values(void) {
    const char *off_values[] = { "", "0", "2", "10", "true", "on", " 1", "1 " };
    for (size_t i = 0; i < sizeof(off_values) / sizeof(off_values[0]); ++i) {
        reset_mocks();
        snprintf(g_prop_val, sizeof(g_prop_val), "%s", off_values[i]);

        struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;
        int rc = talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                                  "TalkmanWindowsAF", "talkman-stock-afd",
                                                  1, &kMockOps);
        assert(rc == 0);
        assert(g_set_calls == 0); /* Default OFF must never call setpriority */
        assert(g_current_nice == 0);
        assert(st.applied == 1 && st.last_enabled == 0 && st.last_nice == 0);
        assert(g_log_calls == 1);
        assert(strcmp(g_last_tag, "TalkmanWindowsAF") == 0);
        assert(strstr(g_last_log, "RE16_CAMSCHED proc=talkman-stock-afd role=3a enabled=0 target=0 nice=0 rc=0 errno=0 cpuset=/") != NULL);

        /* Helper thread reset must also be a complete no-op when OFF. */
        assert(talkman_camsched_reset_helper_thread_with_ops(&kMockOps) == 0);
        assert(g_set_calls == 0);
    }

    /* Negative property getter return must also fail closed (OFF). */
    reset_mocks();
    g_prop_rc_override = -1;
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_RENDER,
                                            "TalkmanWindowsARC", "talkman-icarosd",
                                            1, &kMockOps) == 0);
    assert(g_set_calls == 0);
    assert(st.last_enabled == 0);
}

static void test_enabled_3a_and_helper_thread_reset(void) {
    reset_mocks();
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;

    int rc = talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                              "TalkmanWindowsAF", "talkman-stock-afd",
                                              1, &kMockOps);
    assert(rc == 0);
    assert(g_set_calls == 1);
    assert(g_last_which == PRIO_PROCESS);
    assert(g_last_who == 0);
    assert(g_last_prio == -10);
    assert(g_current_nice == -10);
    assert(st.applied == 1 && st.last_enabled == 1 && st.last_nice == -10);
    assert(g_log_calls == 1);
    assert(strstr(g_last_log, "RE16_CAMSCHED proc=talkman-stock-afd role=3a enabled=1 target=-10 nice=-10 rc=0 errno=0 cpuset=/") != NULL);

    /* Non-3A helper thread spawned after 3A thread inherits -10 and must reset to 0. */
    assert(talkman_camsched_reset_helper_thread_with_ops(&kMockOps) == 0);
    assert(g_set_calls == 2);
    assert(g_last_which == PRIO_PROCESS);
    assert(g_last_who == 0);
    assert(g_last_prio == 0);
    assert(g_current_nice == 0);
}

static void test_enabled_render_priority_bounds(void) {
    /* Render nice must be > 0 (below 3A/daemon) and <= 9 (sched_upmigrate_min_nice). */
    assert(TALKMAN_CAMSCHED_NICE_RENDER > 0);
    assert(TALKMAN_CAMSCHED_NICE_RENDER <= 9);

    reset_mocks();
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;

    int rc = talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_RENDER,
                                              "TalkmanWindowsARC", "talkman-icarosd",
                                              1, &kMockOps);
    assert(rc == 0);
    assert(g_set_calls == 1);
    assert(g_last_which == PRIO_PROCESS);
    assert(g_last_who == 0);
    assert(g_last_prio == 5);
    assert(g_current_nice == 5);
    assert(st.last_nice == 5);
    assert(strstr(g_last_log, "RE16_CAMSCHED proc=talkman-icarosd role=render enabled=1 target=5 nice=5 rc=0 errno=0 cpuset=/") != NULL);
}

static void test_runtime_toggle_sync_no_reboot(void) {
    reset_mocks();
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;

    /* Boot with OFF: no setpriority, one log line. */
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            1, &kMockOps) == 0);
    assert(g_set_calls == 0 && g_log_calls == 1 && g_current_nice == 0);

    /* Sync while still OFF: complete no-op. */
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_set_calls == 0 && g_log_calls == 1);

    /* Flip 0 -> 1 without reboot: raises to -10 and logs once. */
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_set_calls == 1 && g_log_calls == 2 && g_current_nice == -10);

    /* Repeated sync while still 1: no-op, no log spam. */
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_set_calls == 1 && g_log_calls == 2);

    /* Flip 1 -> 0 without reboot: restores nice 0 and logs once. */
    snprintf(g_prop_val, sizeof(g_prop_val), "0");
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_set_calls == 2 && g_log_calls == 3 && g_current_nice == 0);
    assert(strstr(g_last_log, "enabled=0 target=0 nice=0 rc=0 errno=0") != NULL);

    /* Flip 0 -> 1 -> malformed "2": malformed returns to 0. */
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_current_nice == -10);
    snprintf(g_prop_val, sizeof(g_prop_val), "2");
    assert(talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAWB", "talkman-stock-awbd-rear",
                                            0, &kMockOps) == 0);
    assert(g_current_nice == 0);
}

static void test_failing_cases_eacces_and_cpuset_and_getprio(void) {
    /* Failing case 1: setpriority returns EACCES (e.g. missing RLIMIT_NICE). */
    reset_mocks();
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    g_fail_set_errno = EACCES;
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;

    int rc = talkman_camsched_update_with_ops(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                              "TalkmanWindowsLSC", "talkman-stock-lscd-rear",
                                              1, &kMockOps);
    assert(rc == -1);
    assert(g_set_calls == 1);
    assert(g_current_nice == 0); /* Unchanged on failure */
    assert(g_log_calls == 1);
    char expect[64];
    snprintf(expect, sizeof(expect), "target=-10 nice=0 rc=-1 errno=%d cpuset=/", EACCES);
    assert(strstr(g_last_log, expect) != NULL);

    /* Failing case 2: unreadable /proc/self/cpuset -> graceful "unknown". */
    reset_mocks();
    snprintf(g_prop_val, sizeof(g_prop_val), "1");
    g_fail_cpuset = 1;
    struct talkman_camsched_state st2 = TALKMAN_CAMSCHED_STATE_INIT;
    rc = talkman_camsched_update_with_ops(&st2, TALKMAN_CAMSCHED_ROLE_RENDER,
                                          "TalkmanWindowsARC", "talkman-icarosd",
                                          1, &kMockOps);
    assert(rc == 0);
    assert(strstr(g_last_log, "cpuset=unknown") != NULL);

    /* Edge case 3: legitimate nice -1 vs real getpriority error. */
    reset_mocks();
    g_current_nice = -1;
    struct talkman_camsched_state st3 = TALKMAN_CAMSCHED_STATE_INIT;
    assert(talkman_camsched_update_with_ops(&st3, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAF", "talkman-stock-afd",
                                            1, &kMockOps) == 0);
    assert(strstr(g_last_log, "nice=-1 rc=0") != NULL);

    reset_mocks();
    g_fail_get_errno = ESRCH;
    struct talkman_camsched_state st4 = TALKMAN_CAMSCHED_STATE_INIT;
    assert(talkman_camsched_update_with_ops(&st4, TALKMAN_CAMSCHED_ROLE_3A,
                                            "TalkmanWindowsAF", "talkman-stock-afd",
                                            1, &kMockOps) == 0);
    assert(strstr(g_last_log, "nice=err(") != NULL);
}

static void test_real_host_default_wrappers(void) {
    /* Exercise real default wrappers (OFF path: no setpriority, real /proc/self/cpuset). */
    g_sysprop_val[0] = '\0';
    struct talkman_camsched_state st = TALKMAN_CAMSCHED_STATE_INIT;
    assert(talkman_camsched_enabled() == 0);
    assert(talkman_camsched_apply(&st, TALKMAN_CAMSCHED_ROLE_3A,
                                  "TalkmanWindowsAF", "host-test") == 0);
    assert(talkman_camsched_reset_helper_thread() == 0);

    char cpuset[64];
    int crc = talkman_camsched_default_read_cpuset(cpuset, sizeof(cpuset));
    assert(crc == 0 || crc == -1);
    if (crc == 0)
        assert(cpuset[0] == '/');
}

int main(void) {
    test_default_off_and_malformed_values();
    test_enabled_3a_and_helper_thread_reset();
    test_enabled_render_priority_bounds();
    test_runtime_toggle_sync_no_reboot();
    test_failing_cases_eacces_and_cpuset_and_getprio();
    test_real_host_default_wrappers();
    printf("camsched_test: ALL PASS\n");
    return 0;
}
