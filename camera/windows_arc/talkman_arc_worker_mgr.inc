/* Persistent ARC worker supervisor and parent-owned CPU/GPU boost manager for
 * talkman-icarosd (N5/N5b, pkt 24: persist.vendor.camera.talkman.re16.arcworker=1).
 *
 * Included by talkman_icarosd.c after LOG, now_ms, now_us, prop_on, copy_out,
 * set_sensor_temperature, front_lsc_publish, and talkman_arc_hal_lsc.inc.
 */
#include "talkman_arc_win1to1.h"

/* Optional N6 per-request metadata populated by talkman_icarosd when arcwin1to1=1. */
static struct arc_frame_v2 wmgr_active_f2;
static int wmgr_active_f2_valid;

static int set_sys_prop(const char *name, const char *value)
{
    typedef int (*prop_set_t)(const char *, const char *);
    static int resolved;
    static prop_set_t fn;
    if (!resolved) {
        fn = (prop_set_t)dlsym(RTLD_DEFAULT, "__system_property_set");
        resolved = 1;
    }
    if (fn)
        return fn(name, value);
    return 0;
}

static int read_small_file(const char *path, char *buf, size_t cap, int *out_errno)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (out_errno) *out_errno = errno;
        return 0;
    }
    ssize_t n = read(fd, buf, cap - 1);
    int err = (n <= 0) ? (n < 0 ? errno : EIO) : 0;
    close(fd);
    if (n <= 0) {
        if (out_errno) *out_errno = err;
        return 0;
    }
    buf[n] = '\0';
    if (out_errno) *out_errno = 0;
    return 1;
}

static void trim_ascii_tail(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

static int read_memavailable_kb(uint64_t *out_kb, int *out_errno)
{
    char buf[2048];
    if (!read_small_file(ARC_WORKER_MEMINFO_PATH, buf, sizeof(buf), out_errno))
        return 0;
    /* W2: kernel 3.10 has no MemAvailable -> 3.14-style estimate (log once). */
    static int est_logged;
    int estimated = 0;
    if (!arc_meminfo_available_kb(buf, out_kb, &estimated)) {
        if (out_errno) *out_errno = EINVAL;
        return 0;
    }
    if (estimated && !est_logged) {
        est_logged = 1;
        LOG("RE16_MEMAVAIL source=estimated-3.10 who=icarosd avail_kb=%llu",
            (unsigned long long)*out_kb);
    }
    if (out_errno) *out_errno = 0;
    return 1;
}

static int try_read_therm_file(const char *path, int32_t *out_mc)
{
    char buf[128];
    if (!read_small_file(path, buf, sizeof(buf), NULL))
        return 0;
    return arc_parse_thermal_mc(buf, out_mc);
}

/* Discovers msm_therm by sensor name instead of hardcoded hwmon index (N5b #3):
 * 1) /sys/class/thermal/thermal_zone* (type == "msm_therm" -> temp, sysfs_thermal)
 * 2) /sys/class/hwmon/hwmon* (device/msm_therm, msm_therm, or name == "msm_therm" -> temp1_input)
 * Caches resolved path; rescans if the cached node disappears. Fail-closed on error. */
static char g_therm_path[384];

static int discover_msm_therm_path(int32_t *out_mc)
{
    /* 1. Prefer /sys/class/thermal/thermal_zone* (same node as thermal-engine). */
    DIR *dir = opendir(ARC_WORKER_THERMAL_DIR);
    if (dir) {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL) {
            if (strncmp(de->d_name, "thermal_zone", 12) != 0)
                continue;
            char tpath[384], type_buf[64], vpath[384];
            int n1 = snprintf(tpath, sizeof(tpath), "%s/%s/type", ARC_WORKER_THERMAL_DIR, de->d_name);
            int n2 = snprintf(vpath, sizeof(vpath), "%s/%s/temp", ARC_WORKER_THERMAL_DIR, de->d_name);
            if (n1 <= 0 || (size_t)n1 >= sizeof(tpath) || n2 <= 0 || (size_t)n2 >= sizeof(vpath))
                continue;
            if (!read_small_file(tpath, type_buf, sizeof(type_buf), NULL))
                continue;
            trim_ascii_tail(type_buf);
            if (strcmp(type_buf, "msm_therm") == 0 && try_read_therm_file(vpath, out_mc)) {
                snprintf(g_therm_path, sizeof(g_therm_path), "%s", vpath);
                closedir(dir);
                return 1;
            }
        }
        closedir(dir);
    }

    /* 2. Fallback: scan /sys/class/hwmon/hwmon* by attribute or sensor name. */
    dir = opendir(ARC_WORKER_HWMON_DIR);
    if (dir) {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL) {
            if (strncmp(de->d_name, "hwmon", 5) != 0)
                continue;
            char cand[384];
            int n = snprintf(cand, sizeof(cand), "%s/%s/device/msm_therm", ARC_WORKER_HWMON_DIR, de->d_name);
            if (n > 0 && (size_t)n < sizeof(cand) && try_read_therm_file(cand, out_mc)) {
                snprintf(g_therm_path, sizeof(g_therm_path), "%s", cand);
                closedir(dir);
                return 1;
            }
            n = snprintf(cand, sizeof(cand), "%s/%s/msm_therm", ARC_WORKER_HWMON_DIR, de->d_name);
            if (n > 0 && (size_t)n < sizeof(cand) && try_read_therm_file(cand, out_mc)) {
                snprintf(g_therm_path, sizeof(g_therm_path), "%s", cand);
                closedir(dir);
                return 1;
            }
            char npath[384], name_buf[64];
            int nn = snprintf(npath, sizeof(npath), "%s/%s/name", ARC_WORKER_HWMON_DIR, de->d_name);
            n = snprintf(cand, sizeof(cand), "%s/%s/temp1_input", ARC_WORKER_HWMON_DIR, de->d_name);
            if (nn > 0 && (size_t)nn < sizeof(npath) && n > 0 && (size_t)n < sizeof(cand) &&
                read_small_file(npath, name_buf, sizeof(name_buf), NULL)) {
                trim_ascii_tail(name_buf);
                if (strcmp(name_buf, "msm_therm") == 0 && try_read_therm_file(cand, out_mc)) {
                    snprintf(g_therm_path, sizeof(g_therm_path), "%s", cand);
                    closedir(dir);
                    return 1;
                }
            }
        }
        closedir(dir);
    }
    return 0;
}

static int read_msm_therm_mc(int32_t *out_mc)
{
    if (g_therm_path[0]) {
        if (try_read_therm_file(g_therm_path, out_mc))
            return 1;
        g_therm_path[0] = '\0';
    }
    return discover_msm_therm_path(out_mc);
}

static void send_lifecycle_msg(uint32_t event, uint32_t camera)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return;
    struct sockaddr_un addr;
    socklen_t alen = talkman_arc_lsc_address(&addr);
    struct arc_lifecycle_msg msg = {
        .magic = ARC_LIFECYCLE_MAGIC,
        .event = event,
        .camera = camera,
        .flags = 0,
        .time_us = now_us(),
    };
    ssize_t ignored = sendto(fd, &msg, sizeof(msg), MSG_DONTWAIT,
                             (struct sockaddr *)&addr, alen);
    (void)ignored;
    close(fd);
}

/* SIGCHLD self-pipe so the parent daemon reaps both worker and connection handler
 * children via waitpid() without SIG_IGN (eliminating PID-reuse races and allowing
 * instant boost release if a handler child is SIGKILLed). */
static int g_sigchld_pipe[2] = {-1, -1};
static volatile sig_atomic_t g_daemon_stop;

static void on_sigchld(int sig)
{
    (void)sig;
    int saved = errno;
    if (g_sigchld_pipe[1] >= 0) {
        char b = 'C';
        ssize_t ignored = write(g_sigchld_pipe[1], &b, 1);
        (void)ignored;
    }
    errno = saved;
}

static void on_daemon_term(int sig)
{
    (void)sig;
    g_daemon_stop = 1;
    // Wake poll even when the signal arrived between the loop test and poll.
    on_sigchld(sig);
}

static int wmgr_init_signals(int enabled)
{
    if (!enabled) return signal(SIGCHLD, SIG_IGN) == SIG_ERR ? -1 : 0;
    if (pipe2(g_sigchld_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
        g_sigchld_pipe[0] = -1;
        g_sigchld_pipe[1] = -1;
        return -1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigchld;
    sa.sa_flags = SA_NOCLDSTOP;
    if (sigaction(SIGCHLD, &sa, NULL)) return -1;

    struct sigaction st;
    memset(&st, 0, sizeof(st));
    st.sa_handler = on_daemon_term;
    if (sigaction(SIGTERM, &st, NULL)) return -1;
    return sigaction(SIGINT, &st, NULL);
}

static void wmgr_child_reset_signals(void)
{
    if (g_sigchld_pipe[0] >= 0) { close(g_sigchld_pipe[0]); g_sigchld_pipe[0] = -1; }
    if (g_sigchld_pipe[1] >= 0) { close(g_sigchld_pipe[1]); g_sigchld_pipe[1] = -1; }
    signal(SIGCHLD, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGINT, SIG_DFL);
}

static void wmgr_drain_sigchld_pipe(void)
{
    if (g_sigchld_pipe[0] < 0)
        return;
    char buf[64];
    while (read(g_sigchld_pipe[0], buf, sizeof(buf)) > 0) {}
}

struct persistent_worker_mgr {
    unsigned config;
    unsigned next_config, next_camera;
    int retiring, shutdown_sent;
    uint64_t shutdown_deadline_ms;
    pid_t pid;
    pid_t stopping_pid;
    uint64_t stop_deadline_ms;
    int camera;
    int ready;
    int preview_sent;
    int ready_fd;
    char sock_path[96];
    uint64_t last_active_ms;
    uint64_t camera_lease_ms[2];
    struct arc_boost_state boost;
};

static struct persistent_worker_mgr g_wmgr = {
    .pid = -1, .stopping_pid = -1, .stop_deadline_ms = 0,
    .camera = -1, .ready = 0, .ready_fd = -1,
    .sock_path = {0}, .last_active_ms = 0, .camera_lease_ms = {0, 0},
};

/* Zero-impact boost property helper (N5b #1): never writes ARC_BOOST_STATE_PROP
 * when arcworker=0 unless recovering from a previously stuck arcboost=1. */
static void wmgr_set_boost_prop(int enable, const char *reason)
{
    if (enable) {
        set_sys_prop(ARC_BOOST_STATE_PROP, "1");
        LOG("RE16_ARC_BOOST state=1 ref=%u reason=%s", g_wmgr.boost.count, reason);
    } else if (prop_on(ARC_WORKER_PROP) || prop_on(ARC_BOOST_STATE_PROP)) {
        set_sys_prop(ARC_BOOST_STATE_PROP, "0");
        LOG("RE16_ARC_BOOST state=0 ref=%u reason=%s", g_wmgr.boost.count, reason);
    }
}

static void wmgr_startup_reset_boost(void)
{
    if (prop_on(ARC_WORKER_PROP) || prop_on(ARC_BOOST_STATE_PROP))
        set_sys_prop(ARC_BOOST_STATE_PROP, "0");
}

static void wmgr_boost_release_pid(pid_t pid, const char *reason)
{
    if (pid <= 0)
        return;
    if (arc_boost_release(&g_wmgr.boost, (int32_t)pid) < 0)
        wmgr_set_boost_prop(0, reason);
}

static void wmgr_boost_reset(const char *reason)
{
    if (arc_boost_reset(&g_wmgr.boost) < 0)
        wmgr_set_boost_prop(0, reason);
}

static void wmgr_clear_active_state(void)
{
    if (g_wmgr.ready_fd >= 0) {
        close(g_wmgr.ready_fd);
        g_wmgr.ready_fd = -1;
    }
    if (g_wmgr.sock_path[0]) {
        unlink(g_wmgr.sock_path);
        g_wmgr.sock_path[0] = '\0';
    }
    g_wmgr.camera = -1;
    g_wmgr.ready = 0;
}

static void wmgr_reap_children(void)
{
    for (;;) {
        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);
        if (pid <= 0)
            break;
        if (pid == g_wmgr.pid) {
            LOG("RE16_ARC_WORKER_EXITED pid=%ld camera=%d status=%d",
                (long)pid, g_wmgr.camera, status);
            g_wmgr.pid = -1;
            wmgr_clear_active_state();
        } else if (pid == g_wmgr.stopping_pid) {
            LOG("RE16_ARC_WORKER_REAPED pid=%ld status=%d", (long)pid, status);
            g_wmgr.stopping_pid = -1;
            g_wmgr.stop_deadline_ms = 0;
        } else {
            wmgr_boost_release_pid(pid, "handler-exit");
        }
    }
}

static void wmgr_wait_pid_exit(pid_t pid, uint64_t deadline_ms, const char *reason)
{
    if (pid <= 0)
        return;
    for (;;) {
        int status = 0;
        pid_t got = waitpid(pid, &status, WNOHANG);
        if (got == pid || (got < 0 && errno == ECHILD))
            return;
        if (now_ms() >= deadline_ms) {
            LOG("RE16_ARC_WORKER_SIGKILL pid=%ld reason=%s", (long)pid, reason);
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            return;
        }
        usleep(10000);
    }
}

static void wmgr_stop(const char *reason, int wait_exit)
{
    g_wmgr.retiring = g_wmgr.shutdown_sent = 0;
    wmgr_reap_children();
    if (g_wmgr.stopping_pid > 0 && wait_exit) {
        wmgr_wait_pid_exit(g_wmgr.stopping_pid, g_wmgr.stop_deadline_ms, reason);
        g_wmgr.stopping_pid = -1;
        g_wmgr.stop_deadline_ms = 0;
    }

    pid_t pid = g_wmgr.pid;
    int cam = g_wmgr.camera;
    char spath[96];
    strncpy(spath, g_wmgr.sock_path, sizeof(spath) - 1);
    spath[sizeof(spath) - 1] = '\0';

    g_wmgr.pid = -1;
    wmgr_clear_active_state();

    if (pid > 0) {
        LOG("RE16_ARC_WORKER_STOP pid=%ld camera=%d reason=%s",
            (long)pid, cam, reason);
        /* Try graceful shutdown command first if socket existed. */
        if (spath[0]) {
            int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
            if (s >= 0) {
                struct sockaddr_un a = {.sun_family = AF_UNIX};
                strncpy(a.sun_path, spath, sizeof(a.sun_path) - 1);
                if (connect(s, (struct sockaddr *)&a, sizeof(a)) == 0) {
                    struct arc_worker_job j = {
                        .magic = ARC_WORKER_JOB_MAGIC,
                        .version = ARC_WORKER_JOB_VERSION,
                        .flags = ARC_WFLAG_SHUTDOWN,
                    };
                    ssize_t ignored = send(s, &j, sizeof(j), MSG_NOSIGNAL | MSG_DONTWAIT);
                    (void)ignored;
                }
                close(s);
            }
        }
        kill(pid, SIGTERM);
        uint64_t deadline = now_ms() + ARC_WORKER_STOP_GRACE_MS;
        if (wait_exit) {
            wmgr_wait_pid_exit(pid, deadline, reason);
        } else {
            /* Brief non-intrusive wait; if still exiting, track for SIGKILL escalation. */
            int reaped = 0;
            for (int i = 0; i < 5; i++) {
                int st = 0;
                pid_t got = waitpid(pid, &st, WNOHANG);
                if (got == pid || (got < 0 && errno == ECHILD)) {
                    reaped = 1;
                    break;
                }
                usleep(10000);
            }
            if (!reaped) {
                if (g_wmgr.stopping_pid > 0)
                    wmgr_wait_pid_exit(g_wmgr.stopping_pid, g_wmgr.stop_deadline_ms, "superseded");
                g_wmgr.stopping_pid = pid;
                g_wmgr.stop_deadline_ms = deadline;
            }
        }
    }
    wmgr_boost_reset(reason);
}

/* NOT 1:1 with Windows. A warm process inherits its options at exec.
 * Key the listener too: WARM is asynchronous, so a handler must not
 * connect to the previous listener while the parent is replacing it. */
static unsigned wmgr_config(int cropped)
{
    if (!prop_on(ARC_WINFAST2_PROP)) return 0;
    return 1u | (prop_on(ARC_PREWARM_PROP)<<1) | (prop_on(ARC_FEEDOPT_PROP)<<2) |
        (prop_on("persist.vendor.camera.talkman.re16.shottime")<<3) |
        (prop_on("persist.vendor.camera.talkman.re16.rawfd")<<4) |
        (prop_on("persist.vendor.camera.talkman.re16.arccache")<<5) |
        (prop_on("persist.vendor.camera.talkman.re16.arcpbo")<<6) |
        (prop_on("persist.vendor.camera.talkman.re16.arcreserve")<<7) |
        (prop_on(ARC_WIN1TO1_PROP)<<8) | (prop_on(ARC_WIN_3A_PROP)<<9) |
        (!!cropped<<10);
}

static unsigned wmgr_listener(unsigned camera, unsigned config)
{
    return camera + 2u * config;
}

/* NOT 1:1 with Windows. The worker accepts one connection at a time.
 * Withdraw the listener before queuing shutdown behind all accepted and
 * queued jobs. Do not infer idleness from a best-effort boost datagram.
 * Retry a full backlog on tick. Bound the drain only after successful send. */
static void wmgr_retire(unsigned camera, unsigned config)
{
    g_wmgr.retiring = 1;
    g_wmgr.next_camera = camera;
    g_wmgr.next_config = config;
    if (g_wmgr.shutdown_sent) return;

    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    const char *path = g_wmgr.sock_path;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s.drain", path);
    if (!rename(path, a.sun_path)) {
        struct arc_worker_job j = {.magic = ARC_WORKER_JOB_MAGIC,
            .version = ARC_WORKER_JOB_VERSION, .flags = ARC_WFLAG_SHUTDOWN};
        if (!connect(fd, (struct sockaddr *)&a, sizeof(a)) &&
            send(fd, &j, sizeof(j), MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof(j)) {
            g_wmgr.shutdown_sent = 1;
            /* NOT 1:1 with Windows. Every connected request started before
             * withdrawal. Allow its full outer budget (30 s job + 5 s),
             * including a client still sampling temperature after connect. */
            g_wmgr.shutdown_deadline_ms = now_ms() + ARC_WORKER_REQUEST_MS;
            unlink(a.sun_path);
        } else if (rename(a.sun_path, path)) {
            LOG("RE16_ARC_DRAIN restore failed errno=%d", errno);
        }
    }
    close(fd);
}

static void wmgr_ensure(uint32_t camera, const char *trigger, unsigned config)
{
    if (camera > 1 || !prop_on(ARC_WORKER_PROP) || access(ARC_WORKER_EXE, X_OK) != 0)
        return;

    wmgr_reap_children();

    uint64_t avail_kb = 0;
    int mem_err = 0;
    int avail_ok = read_memavailable_kb(&avail_kb, &mem_err);
    if (!arc_worker_mem_allow_keep(avail_ok, avail_kb, 0, 0)) {
        LOG("RE16_ARC_WORKER_SKIP camera=%u reason=%s avail_kb=%llu limit_kb=%u errno=%d",
            camera, avail_ok ? "low-memory" : "meminfo-unreadable",
            (unsigned long long)avail_kb, (unsigned)ARC_WORKER_MIN_AVAIL_MEM_KB, mem_err);
        wmgr_stop(avail_ok ? "low-memory" : "meminfo-unreadable", 0);
        return;
    }

    if (g_wmgr.retiring) {
        g_wmgr.next_camera = camera;
        g_wmgr.next_config = config;
        return;
    }
    if (g_wmgr.pid > 0 && g_wmgr.camera == (int)camera && g_wmgr.config == config) {
        g_wmgr.last_active_ms = now_ms();
        return;
    }
    /* Wait for previous worker to exit completely before spawning a new one
     * so two workers never hold GPU/RAM simultaneously (N5b #9). */
    if (g_wmgr.pid > 0 && (config || g_wmgr.config)) {
        wmgr_retire(camera, config);
        return;
    }
    if (g_wmgr.pid > 0)
        wmgr_stop("camera-switch", 1);
    if (g_wmgr.stopping_pid > 0) {
        wmgr_wait_pid_exit(g_wmgr.stopping_pid, g_wmgr.stop_deadline_ms, "before-spawn");
        g_wmgr.stopping_pid = -1;
        g_wmgr.stop_deadline_ms = 0;
    }

    char spath[96];
    snprintf(spath, sizeof(spath), ARC_WORKER_SOCKET_FMT, wmgr_listener(camera, config));
    unlink(spath);
    int lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (lfd < 0)
        return;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strncpy(addr.sun_path, spath, sizeof(addr.sun_path) - 1);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) || listen(lfd, 4)) {
        close(lfd);
        unlink(spath);
        return;
    }
    chmod(spath, 0600);

    int rpipe[2] = {-1, -1};
    if (pipe2(rpipe, O_CLOEXEC)) {
        close(lfd);
        unlink(spath);
        return;
    }

    const char *dcc = camera ? "/vendor/etc/camera/windows-front.dcc" : "/vendor/etc/camera/windows-rear.dcc";
    const char *nvm = camera ? "/data/vendor/camera/windows-owner-front-parsed-nvm.bin"
                             : "/data/vendor/camera/windows-owner-parsed-nvm.bin";
    const char *factory = camera ? "/vendor/etc/camera/windows-factory-front.bin"
                                 : "/vendor/etc/camera/windows-factory-rear.bin";

    const int warm = config ? !!(config & 2) : prop_on(ARC_PREWARM_PROP);
    const int w12_shottime = config ? config & 8 : prop_on("persist.vendor.camera.talkman.re16.shottime");
    const int w12_rawfd = config ? config & 16 : prop_on("persist.vendor.camera.talkman.re16.rawfd");
    const int w12_arcpbo = config ? config & 64 : prop_on("persist.vendor.camera.talkman.re16.arcpbo");
    const int w12_arccache = config ? config & 32 : prop_on("persist.vendor.camera.talkman.re16.arccache");
    const int w12_arcreserve = config ? config & 128 : prop_on("persist.vendor.camera.talkman.re16.arcreserve");
    // Two RAW-sized buffers including page rounding. Keep W2 headroom.
    const int reserve_ok = avail_kb >= ARC_WORKER_MIN_AVAIL_MEM_KB + (camera ? 20480u : 79872u);

    const int opt = config ? !!(config & 4) : prop_on(ARC_FEEDOPT_PROP);
    pid_t pid = fork();
    if (pid < 0) {
        close(lfd);
        close(rpipe[0]);
        close(rpipe[1]);
        unlink(spath);
        return;
    }
    if (!pid) {
        wmgr_child_reset_signals();
        close(rpipe[0]);
        fcntl(lfd, F_SETFD, 0);
        fcntl(rpipe[1], F_SETFD, 0);
        int null = open("/dev/null", O_RDWR);
        if (null >= 0) {
            dup2(null, 0);
            dup2(null, 1);
            dup2(null, 2);
            if (null > 2) close(null);
        }
        char lstr[16], rstr[16], cstr[8];
        snprintf(lstr, sizeof(lstr), "%d", lfd);
        snprintf(rstr, sizeof(rstr), "%d", rpipe[1]);
        snprintf(cstr, sizeof(cstr), "%u", camera);
        if (w12_shottime) setenv("W12_shottime", "1", 1);
        if (w12_rawfd) setenv("W12_rawfd", "1", 1);
        if (w12_arcpbo) setenv("W12_arcpbo", "1", 1);
        if (w12_arccache) setenv("W12_arccache", "1", 1);
        if (w12_arcreserve && reserve_ok) setenv("W12_arcreserve", "1", 1);
        if (warm) setenv("TALKMAN_ARC_PREWARM", "1", 1);
        if (opt) setenv("TALKMAN_ARC_FEEDOPT", "1", 1);
        execl(ARC_WORKER_EXE, ARC_WORKER_EXE, ICAROS_IMAGE, CRT_IMAGE, dcc, nvm, factory,
              "--listen-fd", lstr, "--ready-fd", rstr, "--camera", cstr, (char *)NULL);
        _exit(127);
    }

    close(lfd);
    close(rpipe[1]);
    g_wmgr.pid = pid;
    g_wmgr.config = config;
    g_wmgr.preview_sent = 0;
    g_wmgr.camera = (int)camera;
    g_wmgr.ready = 0;
    g_wmgr.ready_fd = rpipe[0];
    strncpy(g_wmgr.sock_path, spath, sizeof(g_wmgr.sock_path) - 1);
    g_wmgr.last_active_ms = now_ms();
    LOG("RE16_ARC_WORKER_SPAWN pid=%ld camera=%u trigger=%s avail_kb=%llu prewarm=%d feedopt=%d",
        (long)pid, camera, trigger, (unsigned long long)avail_kb, warm, opt);
}

static void wmgr_on_activity(uint32_t camera)
{
    if (camera > 1 || !prop_on(ARC_WORKER_PROP))
        return;
    uint64_t now = now_ms();
    if (g_wmgr.camera_lease_ms[camera] != 0u)
        g_wmgr.camera_lease_ms[camera] = now;
    if (g_wmgr.pid > 0 && g_wmgr.camera == (int)camera)
        g_wmgr.last_active_ms = now;
}

/* The listener exists before fork. Queue behind init, never wait for EGL
 * on the lifecycle path. A lost hint leaves lazy linking intact. */
static void wmgr_preview(uint32_t camera)
{
    if (g_wmgr.pid <= 0 || g_wmgr.camera != (int)camera || g_wmgr.preview_sent ||
        !prop_on(ARC_PREWARM_PROP))
        return;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strncpy(a.sun_path, g_wmgr.sock_path, sizeof(a.sun_path)-1);
    struct arc_worker_job j = {.magic = ARC_WORKER_JOB_MAGIC, .version = ARC_WORKER_JOB_VERSION,
                               .flags = ARC_WFLAG_PREWARM, .camera = camera};
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) ||
        send(fd, &j, sizeof(j), MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof(j))
        LOG("RE16_ARC_PREWARM_SKIP camera=%u errno=%d", camera, errno);
    else
        g_wmgr.preview_sent = 1;
    close(fd);
}

static void wmgr_on_lifecycle(const struct arc_lifecycle_msg *msg, pid_t sender_pid, uid_t sender_uid)
{
    if (!arc_lifecycle_valid(msg) || !prop_on(ARC_WORKER_PROP))
        return;
    uint64_t now = now_ms();
    if (msg->event == ARC_LIFECYCLE_OPEN) {
        g_wmgr.camera_lease_ms[msg->camera] = now;
        /* OPEN has no geometry. Only a WARM request selects a new crop. */
        int same = g_wmgr.retiring ? g_wmgr.next_camera == msg->camera :
            g_wmgr.pid > 0 && g_wmgr.camera == (int)msg->camera;
        unsigned current = g_wmgr.retiring ? g_wmgr.next_config : g_wmgr.config;
        wmgr_ensure(msg->camera, "camera-open", wmgr_config(same && (current & (1u<<10))));
    } else if (msg->event == ARC_LIFECYCLE_HEARTBEAT) {
        if (g_wmgr.camera_lease_ms[msg->camera]) {
            wmgr_on_activity(msg->camera);
            wmgr_preview(msg->camera);
        }
    } else if (msg->event == ARC_LIFECYCLE_CLOSE) {
        g_wmgr.camera_lease_ms[msg->camera] = 0u;
        /* NOT 1:1 with Windows. Closing preview need not kill the saver. */
        if (g_wmgr.retiring) return;
        if (g_wmgr.camera == (int)msg->camera &&
            !(g_wmgr.config && prop_on(ARC_WINFAST2_PROP) &&
              prop_on("persist.vendor.camera.talkman.re16.arcbackground"))) {
            if (g_wmgr.config) wmgr_retire(2, 0);
            else wmgr_stop("camera-close", 0);
        }
    } else if (msg->event == ARC_LIFECYCLE_WARM || msg->event == ARC_LIFECYCLE_WARM_CROP) {
        int cropped = msg->event == ARC_LIFECYCLE_WARM_CROP;
        unsigned config = wmgr_config(cropped);
        if (cropped && (!config || sender_uid != geteuid() || sender_pid <= 0))
            return;
        if (g_wmgr.camera_lease_ms[msg->camera] != 0u)
            g_wmgr.camera_lease_ms[msg->camera] = now;
        wmgr_ensure(msg->camera, "job-request", config);
    } else if (msg->event == ARC_LIFECYCLE_BOOST_ACQ) {
        if (sender_uid != geteuid() || sender_pid <= 0)
            return;
        if (g_wmgr.camera_lease_ms[msg->camera] != 0u)
            g_wmgr.camera_lease_ms[msg->camera] = now;
        if (g_wmgr.pid > 0 && g_wmgr.camera == (int)msg->camera)
            g_wmgr.last_active_ms = now;
        int32_t therm_mc = 0;
        int therm_ok = read_msm_therm_mc(&therm_mc);
        int granted = 0;
        int tr = arc_boost_acquire(&g_wmgr.boost, (int32_t)sender_pid, now,
                                   prop_on(ARC_WORKER_PROP), therm_ok, therm_mc, &granted);
        if (tr > 0)
            wmgr_set_boost_prop(1, "job-start");
        else if (!granted)
            LOG("RE16_ARC_BOOST_SKIP pid=%ld camera=%u therm_ok=%d therm_mc=%d path=%s",
                (long)sender_pid, msg->camera, therm_ok, therm_mc,
                g_therm_path[0] ? g_therm_path : "none");
    } else if (msg->event == ARC_LIFECYCLE_BOOST_REL) {
        if (sender_uid != geteuid() || sender_pid <= 0)
            return;
        wmgr_boost_release_pid(sender_pid, "job-done");
    }
}

static void wmgr_on_ready_fd(void)
{
    if (g_wmgr.ready_fd < 0)
        return;
    uint8_t b = 0;
    ssize_t n = read(g_wmgr.ready_fd, &b, 1);
    close(g_wmgr.ready_fd);
    g_wmgr.ready_fd = -1;
    if (n == 1 && b == 'R') {
        g_wmgr.ready = 1;
        LOG("RE16_ARC_WORKER_WARM pid=%ld camera=%d", (long)g_wmgr.pid, g_wmgr.camera);
    } else {
        LOG("RE16_ARC_WORKER_WARM_FAIL pid=%ld camera=%d byte=%u",
            (long)g_wmgr.pid, g_wmgr.camera, (unsigned)b);
        wmgr_stop("warmup-failed", 0);
    }
}

static int wmgr_poll_timeout_ms(void)
{
    if (g_wmgr.retiring) return 100;
    if (g_wmgr.boost.active || g_wmgr.stopping_pid > 0)
        return 500;
    if (prop_on(ARC_WORKER_PROP) || g_wmgr.pid > 0)
        return 5000;
    return -1;
}

static void wmgr_tick(void)
{
    wmgr_reap_children();
    uint64_t now = now_ms();
    int worker_on = prop_on(ARC_WORKER_PROP);

    /* Escalate stopping worker to SIGKILL once grace period expires. */
    if (g_wmgr.stopping_pid > 0 && now >= g_wmgr.stop_deadline_ms) {
        LOG("RE16_ARC_WORKER_SIGKILL pid=%ld reason=stop-timeout", (long)g_wmgr.stopping_pid);
        kill(g_wmgr.stopping_pid, SIGKILL);
        int st = 0;
        while (waitpid(g_wmgr.stopping_pid, &st, 0) < 0 && errno == EINTR) {}
        g_wmgr.stopping_pid = -1;
        g_wmgr.stop_deadline_ms = 0;
    }

    /* Expire overdue boost holders or drop boost when prop turns 0. */
    if (arc_boost_tick(&g_wmgr.boost, now, worker_on) < 0)
        wmgr_set_boost_prop(0, worker_on ? "boost-timeout" : "prop-disabled");

    // A grant can span warmup and processing. Recheck at each poll tick
    // while active, clearing all leases on thermal veto or sensor loss.
    if (g_wmgr.boost.active) {
        int32_t mc = 0;
        int known = read_msm_therm_mc(&mc);
        if (!arc_worker_should_boost(worker_on, known, mc))
            wmgr_boost_reset(known ? "thermal-limit" : "thermal-unreadable");
    }

    /* Expire stale camera open leases (e.g. crashed provider or lost CLOSE). */
    for (uint32_t c = 0; c < 2; c++) {
        if (g_wmgr.camera_lease_ms[c] != 0u && !arc_worker_lease_active(now, g_wmgr.camera_lease_ms[c])) {
            g_wmgr.camera_lease_ms[c] = 0u;
            LOG("RE16_ARC_WORKER_LEASE_EXPIRED camera=%u", c);
            if (!g_wmgr.retiring && g_wmgr.pid > 0 && g_wmgr.camera == (int)c) {
                if (g_wmgr.config) wmgr_retire(2, 0);
                else wmgr_stop("lease-expired", 0);
            }
        }
    }

    if (g_wmgr.retiring && g_wmgr.shutdown_sent && g_wmgr.pid > 0 &&
        now >= g_wmgr.shutdown_deadline_ms) {
        wmgr_stop("drain-timeout", 0);
        g_wmgr.retiring = 1; /* retain pending configuration until reap */
    }
    if (g_wmgr.retiring && g_wmgr.pid <= 0) {
        if (g_wmgr.stopping_pid > 0) return;
        g_wmgr.retiring = g_wmgr.shutdown_sent = 0;
        if (worker_on && g_wmgr.next_camera <= 1)
            wmgr_ensure(g_wmgr.next_camera, "drained", g_wmgr.next_config);
        return;
    }
    if (g_wmgr.pid <= 0)
        return;
    if (!worker_on) {
        wmgr_stop("prop-disabled", 0);
        return;
    }

    uint64_t avail_kb = 0;
    int mem_err = 0;
    int avail_ok = read_memavailable_kb(&avail_kb, &mem_err);
    if (!arc_worker_mem_allow_keep(avail_ok, avail_kb, 0, 0)) {
        LOG("RE16_ARC_WORKER_MEM_DROP reason=%s avail_kb=%llu limit_kb=%u errno=%d",
            avail_ok ? "low-memory" : "meminfo-unreadable",
            (unsigned long long)avail_kb, (unsigned)ARC_WORKER_MIN_AVAIL_MEM_KB, mem_err);
        wmgr_stop(avail_ok ? "low-memory" : "meminfo-unreadable", 0);
        return;
    }

    if (g_wmgr.retiring) {
        wmgr_retire(g_wmgr.next_camera, g_wmgr.next_config);
        return;
    }
    int cam_open = (g_wmgr.camera >= 0 && g_wmgr.camera <= 1)
        ? arc_worker_lease_active(now, g_wmgr.camera_lease_ms[g_wmgr.camera]) : 0;
    if (!cam_open && arc_worker_is_idle_expired(now, g_wmgr.last_active_ms)) {
        if (g_wmgr.config) wmgr_retire(2, 0);
        else wmgr_stop("idle-timeout", 0);
    }
}

enum { ARC_JOB_UNCONFIRMED = -2 };

/* Nonblocking seqpacket transport. A reply is required after handing over
 * output ownership. EINTR never extends the original absolute deadline. */
static int wmgr_wait_io(int fd, short events, uint64_t deadline)
{
    struct pollfd p = {fd, events, 0};
    for (;;) {
        int left = (int)arc_remaining_ms(deadline, now_ms(), ARC_WORKER_JOB_TIMEOUT_MS);
        if (!left) return 0;
        int rc = poll(&p, 1, left);
        if (rc < 0 && errno == EINTR) continue;
        return rc > 0 && (p.revents & events) && now_ms() < deadline;
    }
}

static int wmgr_connect_worker(unsigned listener, uint64_t deadline, uint64_t t0)
{
    char spath[96];
    snprintf(spath, sizeof(spath), ARC_WORKER_SOCKET_FMT, listener);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strncpy(addr.sun_path, spath, sizeof(addr.sun_path) - 1);

    int sock = -1;
    while (now_ms() < deadline) {
        sock = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (sock < 0)
            break;
        if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) == 0)
            break;
        close(sock);
        sock = -1;
        if (now_ms() - t0 >= ARC_WORKER_WARMUP_TIMEOUT_MS)
            break;
        usleep(20000);
    }
    return sock;
}

/* B01 face hint of the current request; the daemon sets it (tentative
 * definitions, so this file also builds on its own). */
static int arc_face_active;
static float arc_face_box[4];

/* 0 success, -1 safe to retry, -2 output ownership unknown. */
static int run_persistent_analyzer(uint32_t camera, int packet, int output,
                                   uint32_t w, uint32_t h, uint32_t *elapsed,
                                   int lsc_fd, uint32_t seq, uint64_t deadline)
{
    if (!prop_on(ARC_WORKER_PROP) || access(ARC_WORKER_EXE, X_OK) != 0)
        return -1;

    uint64_t avail_kb = 0;
    int mem_err = 0;
    int avail_ok = read_memavailable_kb(&avail_kb, &mem_err);
    if (!arc_worker_mem_allow_keep(avail_ok, avail_kb, 0, 0)) {
        LOG("RE16_ARC_WORKER_FALLBACK seq=%u reason=%s avail_kb=%llu errno=%d",
            seq, avail_ok ? "low-memory" : "meminfo-unreadable",
            (unsigned long long)avail_kb, mem_err);
        return -1;
    }

    const int timing = prop_on("persist.vendor.camera.talkman.re16.shottime");
    if (timing) LOG("RE16_SHOT_TIME stage=worker_warm us=%llu seq=%u",
                    (unsigned long long)now_us(), seq);
    /* A retry must reach the same sensor, geometry and startup options. */
    const int cropped = !camera && h == 3008;
    const unsigned config = wmgr_config(cropped);
    const unsigned listener = wmgr_listener(camera, config);
    send_lifecycle_msg(config && cropped ? ARC_LIFECYCLE_WARM_CROP : ARC_LIFECYCLE_WARM, camera);

    const int keep_metadata = prop_on(ARC_DIAG_PROP);
    const int front_dng_meta = (camera == 1 && lsc_fd >= 0 && prop_on(FRONT_DNG_PROP) &&
                                prop_on("persist.vendor.camera.talkman.re16.dngwin"));
    const int win1to1 = prop_on(ARC_WIN1TO1_PROP);
    const int win_3a = frame_active || raw_lsc_active || win1to1 || arc_win_3a_enabled(camera);
    /* NOT 1:1 with Windows. Skip the intermediate NV12 file and copy.
     * The caller verified distinct FDs. Still require the exact byte count. */
    const int direct = prop_on(ARC_DIRECT_PROP) || (!camera && prop_on(ARC_WINFAST2_PROP));
    const int add_inputs = prop_on("persist.camera.talkman.arc_inputs") ||
                           (camera == 0 && prop_on(ARC_GAIN_PROP)) || win_3a;

    if (prop_on("persist.camera.talkman.arcdump")) {
        struct stat st;
        if (!fstat(packet, &st))
            dump(camera ? "/data/vendor/camera/arc-dump-front.packet"
                        : "/data/vendor/camera/arc-dump-rear.packet",
                 packet, (size_t)st.st_size);
        if (lsc_fd >= 0 && keep_metadata)
            dump(camera ? "/data/vendor/camera/arc-dump-front-lsc.f32"
                        : "/data/vendor/camera/arc-dump-rear-lsc.f32",
                 lsc_fd, TALKMAN_ARC_LSC_FLOATS * sizeof(float));
    }

    static unsigned wserial;
    char dir[96] = {0}, outfile[160] = {0}, meta[160] = {0};
    int need_dir = !direct || keep_metadata || front_dng_meta;
    if (need_dir) {
        mkdir(WORK_DIR, 0750);
        snprintf(dir, sizeof(dir), WORK_DIR "/w%d-%u", getpid(), ++wserial);
        if (mkdir(dir, 0750))
            return -1;
        snprintf(outfile, sizeof(outfile), "%s/frame0-output0.bin", dir);
        snprintf(meta, sizeof(meta), "%s/frame0-output0-metadata.kurre", dir);
    }

    if (direct && ftruncate(output, 0)) {
        if (need_dir) rmdir(dir);
        return -1;
    }

    /* W6: a cold worker can take up to 10 s to connect. Optionally select
     * from the RAW-bound history after warm-up. Retry remains <=1 s (worker
     * receive timeout 5 s), outside the boost lease, within the outer deadline. */
    const int late_temp = win1to1 && !camera &&
            prop_on("persist.vendor.camera.talkman.re16.tempconnect");
    int sock = -1;
    uint64_t t0 = 0, origin = 0;
    if (late_temp) {
        t0 = now_ms();
        origin = keep_metadata ? now_us() : 0;
        sock = wmgr_connect_worker(listener, deadline, t0);
        if (sock < 0) {
            if (need_dir) rmdir(dir);
            LOG("RE16_ARC_WORKER_FALLBACK seq=%u camera=%u reason=connect-timeout waited_ms=%u",
                seq, camera, (unsigned)(now_ms() - t0));
            return -1;
        }
    }

    /* Optional rear sensor temperature (same source as cold path; N6 adds bounded
     * <=1 s retry + sysfs fallback). Fetched BEFORE boost acquire and job_deadline
     * so CPU/GPU boost is never held during retry sleep and job_deadline is intact. */
    int32_t sensor_temp = 0;
    int has_sensor_temp = 0;
    if (camera == 0 && prop_on(TALKMAN_TEMP_PROP)) {
        struct talkman_temp_record trec;
        struct talkman_temp_sample tsmp;
        uint64_t raw_ns = 0;
        if (pread(packet, &raw_ns, sizeof(raw_ns), 40) == sizeof(raw_ns) && raw_ns) {
            uint64_t raw_us = raw_ns / 1000u;
            uint64_t entered = now_us();
            for (;;) {
                enum talkman_temp_status ipc = talkman_temp_snapshot(&trec);
                int ipc_err = ipc == TEMP_OPEN ? errno : 0;
                uint64_t nu = now_us();
                enum talkman_temp_status st = (ipc == TEMP_OK)
                    ? talkman_temp_select(&trec, nu, raw_us, &tsmp) : ipc;
                if (st == TEMP_OK) {
                    sensor_temp = tsmp.celsius;
                    has_sensor_temp = 1;
                    break;
                }
                if (!win1to1)
                    break;
                int may_arrive = (st == TEMP_NO_NEAR_SAMPLE || st == TEMP_NO_STREAM ||
                                  (st == TEMP_OPEN && ipc_err == ENOENT));
                if (!may_arrive || raw_us > nu || nu - raw_us >= TALKMAN_TEMP_MAX_AFTER_US ||
                    !entered || nu < entered || nu - entered >= 1000000u ||
                    (deadline && now_ms() + 50 >= deadline))
                    break;
                usleep(25000);
            }
        }
    }
    if (win1to1 && camera == 0 && !has_sensor_temp && add_inputs) {
        int tfd = open("/sys/module/msm_sensor/parameters/talkman_sensor_temperature", O_RDONLY | O_CLOEXEC);
        char tbuf[16] = {0};
        ssize_t tn = tfd >= 0 ? read(tfd, tbuf, sizeof(tbuf) - 1) : -1;
        if (tfd >= 0) close(tfd);
        int tv = tn > 0 ? atoi(tbuf) : -128;
        if (tv > -128 && tv <= 127) {
            sensor_temp = tv;
            has_sensor_temp = 1;
        }
    }

    if (timing) LOG("RE16_SHOT_TIME stage=temperature_end us=%llu seq=%u",
                    (unsigned long long)now_us(), seq);
    int32_t therm_mc = 0;
    int therm_ok = read_msm_therm_mc(&therm_mc);
    int boosted = arc_worker_should_boost(1, therm_ok, therm_mc);
    /* Request parent-owned boost refcount lease (authenticated via SCM_CREDENTIALS). */
    send_lifecycle_msg(ARC_LIFECYCLE_BOOST_ACQ, camera);

    if (!late_temp) {
        t0 = now_ms();
        origin = keep_metadata ? now_us() : 0;
        sock = wmgr_connect_worker(listener, deadline, t0);
    }
    if (sock < 0) {
        send_lifecycle_msg(ARC_LIFECYCLE_BOOST_REL, camera);
        if (need_dir) rmdir(dir);
        LOG("RE16_ARC_WORKER_FALLBACK seq=%u camera=%u reason=connect-timeout waited_ms=%u",
            seq, camera, (unsigned)(now_ms() - t0));
        return -1;
    }

    const uint64_t job_start = now_ms();
    if (timing) LOG("RE16_SHOT_TIME stage=worker_submit us=%llu seq=%u",
                    (unsigned long long)now_us(), seq);
    const uint64_t job_deadline = job_start +
            arc_remaining_ms(deadline, job_start, ARC_WORKER_JOB_TIMEOUT_MS);

    struct arc_worker_job_v2 job2;
    memset(&job2, 0, sizeof(job2));
    job2.base.magic = ARC_WORKER_JOB_MAGIC;
    job2.base.version = ARC_WORKER_JOB_VERSION;
    job2.base.sequence = seq;
    job2.base.camera = camera;
    job2.base.isp_q8 = isp_q8[0] ? isp_q8[0] : 256u;
    job2.base.origin_us = origin;
    if (win_3a) job2.base.flags |= ARC_WFLAG_WIN_3A;
    if (add_inputs) job2.base.flags |= ARC_WFLAG_ARC_INPUTS;
    if (direct) job2.base.flags |= ARC_WFLAG_DIRECT_FD;
    if (lsc_fd >= 0) job2.base.flags |= ARC_WFLAG_HAS_LSC;
    if (keep_metadata || front_dng_meta) job2.base.flags |= ARC_WFLAG_KEEP_META;
    if (keep_metadata) job2.base.flags |= ARC_WFLAG_ARCDIAG;
    if (has_sensor_temp) {
        job2.base.sensor_temp = sensor_temp;
        job2.base.flags |= ARC_WFLAG_HAS_TEMP;
    }
    if (need_dir) strncpy(job2.base.work_dir, dir, sizeof(job2.base.work_dir) - 1);

    size_t job_send_len = sizeof(struct arc_worker_job);
    if (win1to1) {
        uint32_t ph[14] = {0};
        if (pread(packet, ph, sizeof(ph), 0) == (ssize_t)sizeof(ph)) {
            job2.base.version = ARC_WORKER_JOB_VERSION_V2;
            job2.base.flags |= ARC_WFLAG_WIN1TO1;
            job2.win_iso_value = talkman_arc_win_iso_value(camera, ph[12], ph[13], job2.base.isp_q8);
            if (wmgr_active_f2_valid && wmgr_active_f2.camera == camera) {
                if (wmgr_active_f2.has_ev_awb & 4u) {
                    job2.flash_power = wmgr_active_f2.flash_power;
                    job2.exif_flash_mode = wmgr_active_f2.exif_flash_mode;
                    job2.win_flags |= ARC_WINFLAG_FLASH;
                }
                if (wmgr_active_f2.has_ev_awb & 1u) {
                    job2.exif_exposure_bias = (float)wmgr_active_f2.ev_sixths / 6.0f;
                    job2.win_flags |= ARC_WINFLAG_BIAS;
                }
                job2.orient_flip = wmgr_active_f2.orient_flip;
                job2.orient_mirror = wmgr_active_f2.orient_mirror;
                job2.win_flags |= ARC_WINFLAG_ORIENT;
            } else {
                job2.flash_power = 0;
                job2.exif_flash_mode = 0;
                job2.win_flags |= ARC_WINFLAG_FLASH | ARC_WINFLAG_ORIENT;
                if ((ph[8] >> 24) == 0xE5u) {
                    job2.exif_exposure_bias = (float)(int8_t)((ph[8] >> 16) & 0xffu) / 6.0f;
                    job2.win_flags |= ARC_WINFLAG_BIAS;
                }
            }
            job_send_len = sizeof(struct arc_worker_job_v2);
        }
    }

    /* B01: a face job is v3. A worker built before B01 refuses it untouched and
     * gets the v1/v2 job again, so the photo is rendered without the face. */
    struct arc_worker_job_v3 job3;
    memset(&job3, 0, sizeof(job3));
    job3.v2 = job2;
    int face = arc_face_active;
    if (face) {
        job3.v2.base.version = ARC_WORKER_JOB_VERSION_V3;
        job3.v2.base.flags |= ARC_WFLAG_FACE_ROI;
        memcpy(job3.face, arc_face_box, sizeof(job3.face));
        job_send_len = sizeof(job3);
    }

    int send_fds[3] = {packet, output, lsc_fd};
    unsigned nfd = lsc_fd >= 0 ? 3u : 2u;
    char control[CMSG_SPACE(3 * sizeof(int))];
    memset(control, 0, sizeof(control));
    struct iovec iov = {&job3, job_send_len};
    struct msghdr m = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control, .msg_controllen = CMSG_SPACE(nfd * sizeof(int)),
    };
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(nfd * sizeof(int));
    memcpy(CMSG_DATA(c), send_fds, nfd * sizeof(int));

    struct arc_worker_reply rep;
    ssize_t sn, rn;
    for (;;) {
        memset(&rep, 0, sizeof(rep));
        sn = wmgr_wait_io(sock, POLLOUT, job_deadline) ? sendmsg(sock, &m, MSG_NOSIGNAL) : -1;
        rn = sn == (ssize_t)job_send_len && wmgr_wait_io(sock, POLLIN, job_deadline) ?
                recv(sock, &rep, sizeof(rep), MSG_TRUNC) : -1;
        close(sock);
        if (!face || !arc_worker_reply_is_bad_job(&rep, (long)rn))
            break;
        LOG("RE16_ARC_FACE seq=%u camera=%u worker=old reason=job-v3-refused sent=0", seq, camera);
        face = 0;
        job_send_len = arc_worker_job_drop_face(&job3);
        iov.iov_len = job_send_len;
        sock = wmgr_connect_worker(listener, job_deadline, now_ms());
        if (sock < 0) {
            sn = -1; /* refused job: nobody owns the output, a retry is safe */
            rn = -1;
            break;
        }
    }
    if (face)
        LOG("RE16_ARC_FACE seq=%u camera=%u sent=1 via=job-v3", seq, camera);
    send_lifecycle_msg(ARC_LIFECYCLE_BOOST_REL, camera);
    *elapsed = (uint32_t)(now_ms() - t0);

    const int confirmed = rn == (ssize_t)sizeof(rep) && rep.magic == ARC_WORKER_JOB_MAGIC &&
                          rep.sequence == seq;
    if (!confirmed || rep.status != 0) {
        if (need_dir) {
            unlink(outfile);
            unlink(meta);
            rmdir(dir);
        }
        if (sn >= 0 && !confirmed) return ARC_JOB_UNCONFIRMED;
        LOG("RE16_ARC_WORKER_FALLBACK seq=%u camera=%u reason=job-failed rn=%zd status=%u elapsed_ms=%u",
            seq, camera, rn, rep.status, *elapsed);
        return -1;
    }

    const size_t expect = (size_t)w * h * 3 / 2;
    if (timing) LOG("RE16_SHOT_TIME stage=worker_reply us=%llu seq=%u setup_us=%llu reserve_us=%llu output_us=%llu",
                    (unsigned long long)now_us(), seq, (unsigned long long)rep.setup_us,
                    (unsigned long long)rep.reserve_us, (unsigned long long)rep.output_us);
    int copy_rc = 0;
    if (!direct) {
        copy_rc = copy_out(outfile, output, expect, 0);
    } else {
        struct stat st;
        if (fstat(output, &st) || st.st_size != (off_t)expect)
            copy_rc = copy_out(outfile, output, expect, 0);
    }

    if (!copy_rc && front_dng_meta && win_3a) {
        uint64_t ts = 0;
        int ok = pread(packet, &ts, sizeof(ts), 40) == sizeof(ts) && front_lsc_publish(meta, ts);
        LOG("RE16_DNG_LSC camera=1 raw_ns=%llu saved=%d", (unsigned long long)ts, ok);
    }
    if (keep_metadata && !copy_rc) {
        const char *path = camera ? "/data/vendor/camera/arc-dump-front-metadata.kurre"
                                  : "/data/vendor/camera/arc-dump-rear-metadata.kurre";
        int r = rename(meta, path);
        uint64_t raw_ns = 0;
        if (pread(packet, &raw_ns, sizeof(raw_ns), 40) != sizeof(raw_ns)) raw_ns = 0;
        LOG("RE16_ARC_META camera=%u status=%d errno=%d raw_ns=%llu path=%s",
            camera, r, r ? errno : 0, (unsigned long long)raw_ns, path);
    }
    if (need_dir) {
        unlink(outfile);
        unlink(meta);
        rmdir(dir);
    }

    LOG("RE16_ARC_WORKER_JOB seq=%u camera=%u job=%u status=%d compiles=%u links=%u "
        "setup_us=%llu feed_us=%llu total_us=%llu elapsed_ms=%u rss_kb=%u live_bytes=%u "
        "boost=%d therm_mc=%d therm_ok=%d",
        seq, camera, rep.job_index, copy_rc, rep.compiles, rep.links,
        (unsigned long long)rep.setup_us, (unsigned long long)rep.feed_us,
        (unsigned long long)rep.total_us, *elapsed, rep.rss_kb, rep.live_bytes,
        boosted, therm_mc, therm_ok);
    return copy_rc ? -1 : 0;
}
