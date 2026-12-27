/*
 * Host test of sensors_hal.c with a fake I2C bus, clock and talkman_steps
 * module. Built and run by run_hal.sh, which also builds it against the HAL
 * without the step counter (-DBASELINE) to compare bus traffic.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include <hardware/sensors.h>

#include "talkman_steps.h"
#include "talkman_winsteps.h"

static char g_trace[1 << 20];
static size_t g_trace_len;
static int full_trace;

static void trace(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    g_trace_len += vsnprintf(g_trace + g_trace_len,
                             sizeof(g_trace) - g_trace_len, fmt, ap);
    va_end(ap);
    if (g_trace_len >= sizeof(g_trace))
        abort();
}

/* ---- fake chip ---- */
static uint8_t g_bank;
static uint8_t g_regs[2][256];
static uint8_t g_who = 0xab;
static uint8_t g_mem[65536]; /* DMP memory, for the real talkman_steps.c */
static int g_bad_mem = -1;   /* a DMP address that reads wrong */
static const char *g_prop = "";
static const char *g_backend = "";
static const char *g_motion_prop = "";
static const char *g_sig_prop = "";
static const char *g_batch_prop = "";
static int64_t g_now = 1000000000LL;

#ifdef WIN_TEST
/* NOT 1:1 with Windows. Host ICM model: bank slots 0 and 1 map to
 * USER_BANK_0 and USER_BANK_2. Advance only from elapsed BOOTTIME.
 */
static uint8_t fifo[512];
static unsigned fill, generated, overflows;
static int short_read;
static int64_t previous, fraction, alarm_at, interval, suspended;
static int alarms, deny_alarm;
static void (*g_fifo_gen_cb)(unsigned idx, int16_t accel[3], int16_t gyro[3]);

static void advance_chip(void)
{
    uint8_t *r = g_regs[0];
    int64_t elapsed = g_now - previous;
    previous = g_now;
    uint8_t en2 = r[0x67];
    int has_a = (en2 & 0x10) != 0;
    int has_g = (en2 & 0x0e) == 0x0e;
    if (!(r[3] & 0x40) || !(has_a || has_g) || (r[6] & 0x40) || elapsed < 0)
        return;
    if (r[0x66] || (en2 & ~0x1e) || ((en2 & 0x0e) && !has_g)
            || r[0x68] || r[0x69] != 1 || r[0x76] || g_regs[1][0x14] != 1)
        abort();
    int div = has_a ? ((g_regs[1][0x10] << 8) + g_regs[1][0x11]) : g_regs[1][0x00];
    if (has_a && has_g && g_regs[1][0x00] != div)
        abort();
    unsigned fbytes = (has_a ? 6u : 0u) + (has_g ? 6u : 0u);
    int64_t denom = 1000000000LL * (1 + div);
    fraction += elapsed * 1125;
    while (fraction >= denom) {
        fraction -= denom;
        generated++;
        if (fill + fbytes > sizeof(fifo)) {
            r[0x1b] |= 1;
            overflows++;
            continue;
        }
        int16_t va[3] = { (int16_t)generated, -8192, 16384 };
        int16_t vg[3] = { 164, -328, 492 };
        if (g_fifo_gen_cb)
            g_fifo_gen_cb(generated, va, vg);
        if (has_a) {
            for (int j = 0; j < 3; j++) {
                fifo[fill++] = (uint16_t)va[j] >> 8;
                fifo[fill++] = (uint8_t)va[j];
            }
        }
        if (has_g) {
            for (int j = 0; j < 3; j++) {
                fifo[fill++] = (uint16_t)vg[j] >> 8;
                fifo[fill++] = (uint8_t)vg[j];
            }
        }
    }
}

#define ALARM_FD 3000
static clockid_t alarm_clock;
static int fake_timerfd_create(clockid_t id, int flags)
{
    if ((id != CLOCK_BOOTTIME_ALARM && id != CLOCK_BOOTTIME) || !(flags & TFD_NONBLOCK))
        abort();
    alarm_clock = id;
    if (deny_alarm) {
        errno = EPERM;
        return -1;
    }
    return ALARM_FD;
}

static int fake_timerfd_settime(int fd, int flags, const struct itimerspec *t,
                                struct itimerspec *old)
{
    if (fd != ALARM_FD || flags || old)
        abort();
    interval = t->it_interval.tv_sec * 1000000000LL + t->it_interval.tv_nsec;
    alarm_at = g_now + t->it_value.tv_sec * 1000000000LL + t->it_value.tv_nsec;
    return 0;
}

static int fake_ppoll(struct pollfd *fds, nfds_t n, const struct timespec *timeout,
                      const sigset_t *mask)
{
    if (n != 2 || fds[0].fd != ALARM_FD || !interval)
        abort();
    if (poll(fds + 1, 1, 0) > 0) /* real eventfd */
        return 1;
    if (timeout) {
        g_now += timeout->tv_sec * 1000000000LL + timeout->tv_nsec;
        if (g_now < alarm_at)
            return 0;
        alarm_at += interval;
        fds[0].revents = POLLIN;
        return 1;
    }
    if (++alarms > 1200)
        abort();
    int64_t wake = alarm_at + (alarms % 2 ? 160000000 : 0);
    suspended += wake - g_now;
    g_now = wake;
    alarm_at += interval;
    fds[0].revents = POLLIN;
    return 1;
}
#define timerfd_create fake_timerfd_create
#define timerfd_settime fake_timerfd_settime
#define ppoll fake_ppoll
#endif
static int idle, fail_power;

/* AK09912: identity, fuse ROM (only readable in its mode), data registers. */
static uint8_t g_ak_cntl2;
static uint8_t g_ak_asa[3] = { 128, 128, 128 };
static int16_t g_ak_h[3];
static int g_ak_drdy, g_ak_hofl, g_ak_reads;
static int g_ak_fail; /* the next transfers that fail */

static uint8_t ak_reg(uint8_t reg)
{
    if (reg < 2)
        return reg ? 0x04 : 0x48;
    if (reg == 0x10)
        return g_ak_drdy ? 1 : 0;
    if (reg >= 0x11 && reg <= 0x16)
        return (uint8_t)((uint16_t)g_ak_h[(reg - 0x11) / 2] >>
                         ((reg - 0x11) % 2 * 8));
    if (reg == 0x18)
        return g_ak_hofl ? 0x08 : 0;
    if (reg >= 0x60 && reg <= 0x62 && g_ak_cntl2 == 0x1f)
        return g_ak_asa[reg - 0x60];
    return 0;
}

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    struct i2c_rdwr_ioctl_data *x = arg;
    struct i2c_msg *m = x->msgs;
    unsigned i;

    if (req != I2C_RDWR)
        return -1;
    if (full_trace) {
        trace("fd %d n %u", fd, x->nmsgs);
        for (i = 0; i < x->nmsgs; i++)
            trace(" [%x %x %u]", m[i].addr, m[i].flags, m[i].len);
        trace("\n");
    }
#ifdef WIN_TEST
    if (m->addr == 0x68)
        advance_chip();
#endif
    if (fail_power && x->nmsgs == 1 && m->addr == 0x68 && m->buf[0] == 6) {
        errno = EIO;
        return -1;
    }
    if (m->addr == 0x0c && g_ak_fail > 0) {
        g_ak_fail--;
        errno = EIO;
        return -1;
    }
    if (x->nmsgs == 1) {
        trace("W %02x:", m->addr);
        for (i = 0; i < m->len; i++)
            trace(" %02x", m->buf[i]);
        trace("\n");
        if (m->addr == 0x0c && m->buf[0] == 0x31) {
            /* A running mode must be left through power-down. */
            if (g_ak_cntl2 != 0 && m->buf[1] != 0)
                abort();
            g_ak_cntl2 = m->buf[1];
        }
        if (m->addr == 0x68) {
#ifdef WIN_TEST
            if (m->buf[0] == 0x7f && m->buf[1] != 0 && m->buf[1] != 0x20)
                abort();
            if (!g_bank && m->buf[0] == 0x68 && m->buf[1] & 1)
                fill = fraction = 0;
#endif
            if (g_bank == 0 && m->buf[0] == 0x7d) {
                for (i = 1; i < m->len; i++)
                    g_mem[(g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++] = m->buf[i];
            } else if (m->buf[0] == 0x7f)
                g_bank = m->buf[1] ? 1 : 0;
            else
                g_regs[g_bank][m->buf[0]] = m->buf[1];
        }
        return 1;
    }
    trace("R %02x: %02x %u\n", m->addr, m[0].buf[0], (unsigned)m[1].len);
#ifdef WIN_TEST
    if (m->addr == 0x68 && !g_bank) {
        if (m->buf[0] == 0x72) {
            if (short_read) {
                short_read = 0;
                return 1;
            }
            if (m[1].len > fill)
                abort();
            memcpy(m[1].buf, fifo, m[1].len);
            fill -= m[1].len;
            memmove(fifo, fifo + m[1].len, fill);
            return 2;
        }
        g_regs[0][0x70] = fill >> 8;
        g_regs[0][0x71] = fill;
    }
#endif
    memset(m[1].buf, 0, m[1].len);
    if (m[0].addr == 0x0c && m[0].buf[0] == 0x10)
        g_ak_reads++;
    for (i = 0; i < m[1].len; i++) {
        uint8_t reg = (uint8_t)(m[0].buf[0] + i);
        if (m[0].addr == 0x68 && g_bank == 0 && m[0].buf[0] == 0x7d) {
            int addr = (g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++;
            m[1].buf[i] = g_mem[addr] ^ (addr == g_bad_mem ? 0xff : 0);
        }
        else if (m[0].addr == 0x68)
            m[1].buf[i] = (g_bank == 0 && reg == 0) ? g_who : g_regs[g_bank][reg];
        else if (m[0].addr == 0x0c)
            m[1].buf[i] = ak_reg(reg);
        else if (m[0].addr == 0x5c)
            m[1].buf[i] = (reg & 0x7f) == 0x0f ? 0xb9 : 0;
        else
            m[1].buf[i] = (reg & 0x1f) == 0x12 ? 0x39 : 0;
    }
    if (m->addr == 0x68 && !g_bank && m->buf[0] == 0x1b)
        g_regs[0][0x1b] = 0;
    if (full_trace) {
        for (i = 0; i < m[1].len; i++)
            trace(" %02x", m[1].buf[i]);
        trace("\n");
    }
    return 2;
}

static int64_t g_last_delta;
static int g_waits;
static void (*g_on_wait)(void);

static int fake_clock_gettime(clockid_t id, struct timespec *ts)
{
    (void)id;
    int64_t now = g_now;
#ifdef WIN_TEST
    if (id == CLOCK_MONOTONIC)
        now -= suspended;
#endif
    ts->tv_sec = now / 1000000000LL;
    ts->tv_nsec = now % 1000000000LL;
    return 0;
}

static int fake_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                          const struct timespec *ts)
{
    int64_t wake = ts->tv_sec * 1000000000LL + ts->tv_nsec;
    (void)c;
    (void)m;
    g_last_delta = wake - g_now;
    g_now = wake;
    if (++g_waits > 1000)
        abort();
    if (g_on_wait)
        g_on_wait();
    return 0;
}

static int fake_open(const char *path, int flags, ...)
{
    (void)flags;
    if (strncmp(path, "/dev/i2c-", 9) == 0)
        return 1000 + atoi(path + 9);
    if (strncmp(path, "/sys/class/gpio/", 16) == 0)
        return 2000;
    errno = ENOENT;
    return -1;
}

/* Only the Hall GPIO files are read(): no magnet. */
static long fake_read(int fd, void *buf, size_t n)
{
#ifdef WIN_TEST
    if (fd == ALARM_FD) {
        *(uint64_t *)buf = 1;
        return sizeof(uint64_t);
    }
    if (fd < 1000)
        return read(fd, buf, n);
#endif
    if (fd != 2000 || n < 1)
        return -1;
    memcpy(buf, "1", 1);
    return 1;
}

static int fake_close(int fd)
{
#ifdef WIN_TEST
    if (fd < 1000)
        return close(fd);
#endif
    (void)fd;
    return 0;
}

/* The volatile step total; "" is unset. Only for an active step counter. */
static char g_total_prop[92];
static int g_total_sets;

static void total_name(const char *name)
{
    if (strcmp(name, "vendor.sensors.talkman.steps_total") != 0 ||
        (strcmp(g_backend, "win") && strcmp(g_prop, "1") && strcmp(g_prop, "true")))
        abort();
}

int __system_property_set(const char *name, const char *value)
{
    total_name(name);
    strcpy(g_total_prop, value);
    g_total_sets++;
    return 0;
}

int __system_property_get(const char *name, char *value)
{
    if (!strcmp(name, "persist.vendor.sensors.talkman.steps_backend")) {
        strcpy(value, g_backend);
        return (int)strlen(value);
    }
    if (!strcmp(name, "persist.vendor.sensors.talkman.motion")) {
        strcpy(value, g_motion_prop);
        return (int)strlen(value);
    }
    if (!strcmp(name, "persist.vendor.sensors.talkman.motion_sig")) {
        strcpy(value, g_sig_prop);
        return (int)strlen(value);
    }
    if (!strcmp(name, "persist.vendor.sensors.talkman.batch")) {
        strcpy(value, g_batch_prop);
        return (int)strlen(value);
    }
    if (strcmp(name, "persist.vendor.sensors.talkman.win_als") == 0) {
        value[0] = '\0';
        return 0;
    }
    if (!strcmp(name, "persist.vendor.sensors.talkman.idle")) {
        strcpy(value, idle ? "1" : "0");
        return 1;
    }
    if (strcmp(name, "persist.vendor.sensors.talkman.steps") != 0) {
        total_name(name);
        strcpy(value, g_total_prop);
        return (int)strlen(value);
    }
    strcpy(value, g_prop);
    return (int)strlen(value);
}

#define open(...) fake_open(__VA_ARGS__)
#define close(fd) fake_close(fd)
#define read(fd, buf, n) fake_read(fd, buf, n)
#define ioctl(fd, req, arg) fake_ioctl(fd, req, arg)
#define usleep(us) ((void)(us))
#define opendir(p) ((DIR *)NULL)
#define clock_gettime(id, ts) fake_clock_gettime(id, ts)
#define pthread_cond_timedwait(c, m, t) fake_timedwait(c, m, t)

#define MAG_CAL_PATH "mag-cal.txt" /* in the scratch directory of the run */

#include HAL_SRC
#undef ppoll

/* ---- fake talkman_steps, unless the real one is linked (REAL_TS) ---- */
#ifndef REAL_TS
static int g_load_rc, g_start_rc, g_read_rc;
static uint64_t g_count = 100;
static int g_reads;

void ts_init(struct ts_dev *dev, const struct ts_bus *bus)
{
    memset(dev, 0, sizeof(*dev));
    dev->bus = *bus;
}

int ts_load_image_file(struct ts_dev *dev, const char *path)
{
    if (strcmp(path, TS_IMAGE_PATH) != 0)
        abort();
    dev->have_image = g_load_rc == 0;
    return g_load_rc;
}

void ts_resume(struct ts_dev *dev, const uint64_t *total)
{
    if (total != NULL)
        dev->total = *total;
}

__attribute__((unused)) int ts_load(struct ts_dev *dev)
{
    (void)dev;
    return 0;
}

int ts_start(struct ts_dev *dev, enum ts_mode mode)
{
    trace("ts_start %d rc=%d\n", mode, g_start_rc);
    if (g_start_rc == 0) {
        dev->running = 1;
        dev->mode = mode;
    }
    return g_start_rc;
}

int ts_stop(struct ts_dev *dev)
{
    trace("ts_stop\n");
    dev->running = 0;
    return 0;
}

int ts_imu_sleep(struct ts_dev *dev)
{
    trace("ts_imu_sleep\n");
    dev->running = 0;
    return 0;
}

int ts_read(struct ts_dev *dev, uint64_t *steps)
{
    (void)dev;
    g_reads++;
    if (g_read_rc == 0)
        *steps = dev->total = g_count;
    return g_read_rc;
}
#else
/* The real module opens only its program file: a made up one that passes. */
FILE *test_fopen(const char *path, const char *mode)
{
    static uint8_t image[TS_IMAGE_SIZE];
    static const uint8_t head[4] = { 0xd8, 0xdc, 0xb8, 0xb0 };

    if (strcmp(path, TS_IMAGE_PATH) != 0)
        abort();
    image[0x1e0] = 0x02;
    image[0x4f5] = 0x08;
    memcpy(image + 0x8d0, head, sizeof(head));
    return fmemopen(image, sizeof(image), mode);
}
#endif

/* ---- helpers ---- */
#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n--- trace ---\n%s", __FILE__, __LINE__, #c, g_trace); \
    exit(1); } } while (0)

static const struct sensor_t *g_sensors;
static int g_n;
static struct sensors_poll_device_1 *g_dev;

static void load_list(void)
{
    g_n = HAL_MODULE_INFO_SYM.get_sensors_list(&HAL_MODULE_INFO_SYM, &g_sensors);
}

static void open_dev(void)
{
    struct hw_device_t *d = NULL;
    CHECK((HAL_MODULE_INFO_SYM.common.methods->open)(
              &HAL_MODULE_INFO_SYM.common, SENSORS_HARDWARE_POLL, &d) == 0);
    g_dev = (struct sensors_poll_device_1 *)d;
}

static int act(int handle, int on)
{
    return g_dev->v0.activate(&g_dev->v0, handle, on);
}

__attribute__((unused))
static const struct sensor_t *find(int type)
{
    int i;
    for (i = 0; i < g_n; i++)
        if (g_sensors[i].type == type)
            return &g_sensors[i];
    return NULL;
}

/* Run one sampling pass and drain the queue. */
static int g_nev;
static sensors_event_t g_ev[QMAX];

static void tick(int64_t advance_ns)
{
    g_now += advance_ns;
    sample_locked();
    g_nev = 0;
    while (g_qcount > 0) {
        g_ev[g_nev++] = g_q[g_qhead];
        g_qhead = (g_qhead + 1) % QMAX;
        g_qcount--;
    }
}

__attribute__((unused))
static const sensors_event_t *event_of(int type)
{
    int i;
    for (i = 0; i < g_nev; i++)
        if (g_ev[i].type == type)
            return &g_ev[i];
    return NULL;
}

/* Same calls on both builds; the complete output must not differ. */
static void scenario_trace(void)
{
    static const int ops[][2] = {
        {7, 1}, {8, 1}, {7, 0}, {8, 0}, {8, 1}, {7, 1}, {7, 1}, {8, 0},
        {7, 0}, {1, 1}, {1, 0},
    };
    unsigned i;
    int k;

    full_trace = 1;
    load_list();
    for (k = 0; k < g_n; k++)
        trace("sensor %d %d %s\n", g_sensors[k].handle, g_sensors[k].type,
              g_sensors[k].name);
    open_dev();
    trace("activate10 %d delay10 %d flush10 %d\n", act(10, 1),
          g_dev->v0.setDelay(&g_dev->v0, 10, 1000), g_dev->flush(g_dev, 10));
    for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        trace("# %d %d\n", ops[i][0], ops[i][1]);
        trace("rc %d\n", act(ops[i][0], ops[i][1]));
        tick(300000000LL);
        for (k = 0; k < g_nev; k++)
            trace("event %d %f\n", g_ev[k].type, g_ev[k].data[0]);
    }
    act(7, 1);
    (g_dev->v0.common.close)(&g_dev->v0.common);
    open_dev();
    act(8, 1);
    trace("mag reads %d, saves %d, wait %lld\n", g_ak_reads, g_total_sets,
          (long long)g_last_delta);
    fputs(g_trace, stdout);
}

#ifndef BASELINE
__attribute__((unused))
static int has(const char *s)
{
    return strstr(g_trace, s) != NULL;
}

__attribute__((unused))
static void clear(void)
{
    g_trace_len = 0;
    g_trace[0] = 0;
}

/* imu_icm_wake() is the only thing here that writes LP_CONFIG. */
#define WOKE "W 68: 05 00"

#ifndef REAL_TS
static void setup(void)
{
    g_prop = "1";
    g_regs[0][0x2d] = 0x40; /* accel x = 1 g */
    load_list();
    open_dev();
    clear();
}

static void scenario_list(void)
{
    const struct sensor_t *s;
    g_prop = "true";
    load_list();
    s = find(SENSOR_TYPE_STEP_COUNTER);
    CHECK(g_n == 10 && s);
    CHECK(s->handle == 10 && s->minDelay == 0 && s->maxDelay == 0);
    CHECK(s->flags == SENSOR_FLAG_ON_CHANGE_MODE);
    CHECK(s->resolution == 1.0f && s->power == 0.1f);
    CHECK(s->fifoMaxEventCount == 0 && s->fifoReservedEventCount == 0);
    CHECK(strcmp(s->requiredPermission, "android.permission.ACTIVITY_RECOGNITION") == 0);
    CHECK(strcmp(s->stringType, SENSOR_STRING_TYPE_STEP_COUNTER) == 0);
    CHECK(strcmp(s->name, "ICM-206xx Step Counter") == 0);
}

static void scenario_no_image(void)
{
    g_prop = "1";
    g_load_rc = -ENOENT;
    load_list();
    open_dev();
    CHECK(g_n == 9 && !find(SENSOR_TYPE_STEP_COUNTER));
    CHECK(act(10, 1) == -EINVAL);
    clear();
    act(7, 1);
    act(7, 0);
    CHECK(has(WOKE) && !has("ts_"));
}

/* ---- magnetometer ---- */
static void mag_file(const char *text)
{
    FILE *f;
    unlink(MAG_CAL_PATH);
    if (!text)
        return;
    f = fopen(MAG_CAL_PATH, "w");
    CHECK(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static void close_dev(void)
{
    (g_dev->v0.common.close)(&g_dev->v0.common);
}

static int near(float a, float b, float eps)
{
    return fabsf(a - b) <= eps;
}

static void scenario_mag_scale(void)
{
    const sensors_event_t *e;
    mag_file(NULL);
    g_ak_asa[0] = 192; /* +25 % */
    g_ak_asa[1] = 64;  /* -25 % */
    load_list();
    open_dev();
    CHECK(has("W 0c: 31 1f") && has("R 0c: 60 3") && g_ak_cntl2 == 0);
    g_ak_drdy = 1;
    g_ak_h[0] = 100; g_ak_h[1] = -200; g_ak_h[2] = 300;
    act(1, 1);
    tick(0);
    e = event_of(SENSOR_TYPE_MAGNETIC_FIELD);
    /* 18.75, -22.5, 45 uT through the soft-iron matrix */
    CHECK(e && near(e->magnetic.x, 20.6438f, 0.001f));
    CHECK(near(e->magnetic.y, -21.9221f, 0.001f));
    CHECK(near(e->magnetic.z, 46.2195f, 0.001f));
    CHECK(e->magnetic.status == SENSOR_STATUS_UNRELIABLE);
    g_ak_hofl = 1;
    tick(1000000000LL);
    CHECK(!event_of(SENSOR_TYPE_MAGNETIC_FIELD));
    act(1, 0);
    close_dev();
    /* No fuse data: neutral sensitivity, not half of it. */
    g_ak_hofl = 0;
    g_ak_asa[0] = 0; g_ak_asa[1] = 0xff;
    open_dev();
    CHECK(near(g_ak_scale[0], 0.15f, 1e-6f) && near(g_ak_scale[1], 0.15f, 1e-6f));
}

static void scenario_mag_rate(void)
{
    static const struct { int64_t period; uint8_t mode; } k[] = {
        { 5000000, 8 }, { 10000000, 8 }, { 20000000, 6 }, { 66000000, 4 },
        { 200000000, 2 }, { 1000000000, 2 },
    };
    unsigned i;
    int reads;
    mag_file(NULL);
    load_list();
    open_dev();
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        g_dev->v0.setDelay(&g_dev->v0, 1, k[i].period);
        CHECK(g_ak_cntl2 == (i ? k[i].mode : 0)); /* at once when running */
        act(1, 1);
        CHECK(g_ak_cntl2 == k[i].mode);
    }
    CHECK(g_period_ns[1] == 1000000000LL);
    act(1, 0);
    CHECK(g_ak_cntl2 == 0);
    g_dev->v0.setDelay(&g_dev->v0, 1, 1000);
    CHECK(g_ak_cntl2 == 0); /* a stopped chip stays stopped */
    act(1, 1);
    CHECK(g_period_ns[1] == 10000000LL && g_ak_cntl2 == 8);
    /* Not ready: asked again soon, but never in a busy loop. */
    g_dev->v0.setDelay(&g_dev->v0, 1, 200000000);
    g_ak_reads = 0;
    tick(200000000LL);
    for (i = 0; i < 100; i++)
        tick(1000000LL);
    reads = g_ak_reads;
    CHECK(reads == 1 + AK_RETRY_MAX);
    g_ak_drdy = 1;
    tick(200000000LL);
    CHECK(event_of(SENSOR_TYPE_MAGNETIC_FIELD));
}

static void rotate_with_hard_iron(int n, const float iron[3])
{
    int i;
    for (i = 0; i < n; i++) {
        float a = i * 0.11f, b = i * 0.037f;
        float f[3] = { 50 * cosf(a) * cosf(b), 50 * sinf(a) * cosf(b), 50 * sinf(b) };
        int k;
        /* H such that the matrix gives f + iron (inverse of a near identity) */
        float v[3] = { f[0] + iron[0], f[1] + iron[1], f[2] + iron[2] }, h[3];
        memcpy(h, v, sizeof(h));
        for (k = 0; k < 20; k++) {
            const int32_t *m = talkman_mag_matrix_lumia950;
            float w[3];
            int r;
            for (r = 0; r < 3; r++)
                w[r] = (m[3 * r] * h[0] + m[3 * r + 1] * h[1] + m[3 * r + 2] * h[2]) / 1e4f;
            for (r = 0; r < 3; r++)
                h[r] += v[r] - w[r];
        }
        for (k = 0; k < 3; k++)
            g_ak_h[k] = (int16_t)lrintf(h[k] / 0.15f);
        tick(20000000LL);
        CHECK(event_of(SENSOR_TYPE_MAGNETIC_FIELD));
    }
}

static float field_norm(void)
{
    const sensors_event_t *e = event_of(SENSOR_TYPE_MAGNETIC_FIELD);
    return sqrtf(e->magnetic.x * e->magnetic.x + e->magnetic.y * e->magnetic.y +
                 e->magnetic.z * e->magnetic.z);
}

static void scenario_mag_calibration(void)
{
    static const float iron[3] = { 120, -85, 210 };
    int32_t x, y, z;
    FILE *f;
    mag_file(NULL);
    load_list();
    open_dev();
    g_ak_drdy = 1;
    g_dev->v0.setDelay(&g_dev->v0, 1, 20000000);
    act(1, 1);
    rotate_with_hard_iron(1, iron);
    CHECK(field_norm() > 150);
    CHECK(event_of(SENSOR_TYPE_MAGNETIC_FIELD)->magnetic.status == SENSOR_STATUS_UNRELIABLE);
    rotate_with_hard_iron(800, iron);
    CHECK(event_of(SENSOR_TYPE_MAGNETIC_FIELD)->magnetic.status == SENSOR_STATUS_ACCURACY_HIGH);
    CHECK(near(field_norm(), 50, 1));
    CHECK(access(MAG_CAL_PATH, F_OK) != 0); /* stored when stopped */
    act(1, 0);
    f = fopen(MAG_CAL_PATH, "r");
    CHECK(f && fscanf(f, "1 %d %d %d", &x, &y, &z) == 3);
    fclose(f);
    CHECK(near(x / 1e4f, 120, 1) && near(y / 1e4f, -85, 1) && near(z / 1e4f, 210, 1));
    CHECK(access(MAG_CAL_PATH ".tmp", F_OK) != 0);
    /* The next start has it without any movement. */
    close_dev();
    open_dev();
    act(1, 1);
    rotate_with_hard_iron(2, iron);
    CHECK(near(field_norm(), 50, 1));
    /* Closing with the sensor on stores as well. */
    unlink(MAG_CAL_PATH);
    rotate_with_hard_iron(800, (const float[3]){ 10, 20, 30 });
    close_dev();
    CHECK(access(MAG_CAL_PATH, F_OK) == 0 && g_ak_cntl2 == 0);
}

static void scenario_mag_bad_file(void)
{
    static const char *const bad[] = {
        "", "2 1200000 1 1 500000 1 1 5 5\n", "1 1200000 1 1 500000 1 1 5\n",
        "1 1200000 1 1 0 1 1 5 5\n", "1 1200000 1 1 500000 1 1 99 5\n",
        "1 1200000 1 1 500000 1 1 5 999\n", "1 1200000 1 1 500000 1 1 5 5 x\n",
        "abc",
    };
    unsigned i;
    load_list();
    g_ak_drdy = 1;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        mag_file(bad[i]);
        open_dev();
        act(1, 1);
        tick(1000000000LL);
        CHECK(event_of(SENSOR_TYPE_MAGNETIC_FIELD) && near(field_norm(), 0, 0.001f));
        act(1, 0);
        close_dev();
    }
}

/* Data only while a mode runs, unlike g_ak_drdy alone. */
static int mag_events(int ms)
{
    int n = 0;
    for (; ms > 0; ms -= 20) {
        g_ak_drdy = g_ak_cntl2 != 0;
        tick(20000000LL);
        n += event_of(SENSOR_TYPE_MAGNETIC_FIELD) != NULL;
    }
    return n;
}

static void scenario_mag_recovery(void)
{
    int i;
    mag_file(NULL);
    load_list();
    /* No answer when opening: set up when it is needed. */
    g_ak_fail = 1;
    open_dev();
    CHECK(!g_ak_ready);
    g_dev->v0.setDelay(&g_dev->v0, 1, 20000000);
    act(1, 1);
    CHECK(g_ak_ready && mag_events(200) == 10);
    act(1, 0);
    /* No answer at start either: still comes back by itself. */
    g_ak_ready = 0;
    g_ak_fail = 1;
    act(1, 1);
    CHECK(!g_ak_ready && mag_events(4000) > 100);
    /* Lost mode writes, each of the two. */
    for (i = 1; i <= 2; i++) {
        act(1, 0);
        g_ak_fail = 0;
        CHECK(g_ak_cntl2 == 0);
        if (i == 1) {
            g_ak_fail = 1;
            act(1, 1);
        } else {
            act(1, 1);
            g_ak_cntl2 = 0; /* the chip was reset behind our back */
        }
        CHECK(g_ak_cntl2 == 0 && mag_events(1000) == 0);
        CHECK(mag_events(3000) > 100 && g_ak_cntl2 == 6);
    }
    /* A failed power-down is repeated at the next stop. */
    g_ak_fail = 1;
    act(1, 0);
    CHECK(g_ak_cntl2 == 6);
    act(1, 0);
    CHECK(g_ak_cntl2 == 0);
    /* A working slow sensor is never set up again. */
    g_dev->v0.setDelay(&g_dev->v0, 1, 1000000000);
    act(1, 1);
    clear();
    g_ak_drdy = 1;
    for (i = 0; i < 5; i++)
        tick(1000000000LL);
    CHECK(!has("W 0c:"));
}

static void scenario_mag_store_failure(void)
{
    static const float iron[3] = { 60, 20, -40 };
    mag_file(NULL);
    CHECK(mkdir(MAG_CAL_PATH ".tmp", 0700) == 0); /* cannot be written */
    load_list();
    open_dev();
    g_ak_drdy = 1;
    g_dev->v0.setDelay(&g_dev->v0, 1, 20000000);
    act(1, 1);
    rotate_with_hard_iron(800, iron);
    act(1, 0);
    CHECK(access(MAG_CAL_PATH, F_OK) != 0);
    rmdir(MAG_CAL_PATH ".tmp");
    act(1, 1);
    act(1, 0);
    CHECK(access(MAG_CAL_PATH, F_OK) == 0);
}

static void scenario_no_imu(void)
{
    g_prop = "1";
    g_who = 0x12;
    load_list();
    CHECK(!find(SENSOR_TYPE_STEP_COUNTER) && !find(SENSOR_TYPE_ACCELEROMETER));
}

static void scenario_modes(void)
{
    setup();
    act(10, 1);
    CHECK(has("ts_start 0") && !has(WOKE));
    clear(); act(7, 1); CHECK(has("ts_start 1") && !has(WOKE));
    clear(); act(8, 1); CHECK(has("ts_start 2") && !has(WOKE));
    clear(); act(7, 0); CHECK(!has("ts_") && !has(WOKE));
    clear(); act(7, 1); CHECK(!has("ts_") && !has(WOKE));
    clear(); act(8, 0); CHECK(has("ts_start 1") && !has(WOKE));
    clear(); act(7, 0); CHECK(has("ts_start 0") && !has(WOKE));
    clear(); act(8, 1); CHECK(has("ts_start 2") && !has(WOKE));
    clear(); act(10, 0);
    CHECK(has("ts_stop") && has(WOKE) && strstr(g_trace, "ts_stop") < strstr(g_trace, WOKE));
    /* The gyro is running: nothing is woken or reconfigured under it. */
    clear(); act(7, 1); CHECK(!has("ts_") && !has(WOKE));
    clear(); act(8, 0); CHECK(!has("ts_") && !has(WOKE));
    clear(); act(7, 0); CHECK(has("ts_imu_sleep") && !has(WOKE) && !has("ts_stop"));
    clear(); act(10, 1); act(10, 0);
    CHECK(has("ts_start 0") && has("ts_stop") && has("ts_imu_sleep") && !has(WOKE));
    clear(); act(1, 1); act(1, 0); CHECK(!has("ts_"));
}

static void scenario_events(void)
{
    const sensors_event_t *e;
    setup();
    act(10, 1);
    g_dev->v0.setDelay(&g_dev->v0, 10, 5000000);
    CHECK(g_period_ns[10] == 1000000000LL);
    tick(0);
    e = event_of(SENSOR_TYPE_STEP_COUNTER);
    CHECK(e && e->sensor == 10 && e->u64.step_counter == 100);
    tick(1000000000LL);
    CHECK(g_nev == 0 && g_reads == 2);
    g_count = 107;
    tick(500000000LL);
    CHECK(g_nev == 0 && g_reads == 2);
    tick(500000000LL);
    e = event_of(SENSOR_TYPE_STEP_COUNTER);
    CHECK(e && e->u64.step_counter == 107);
    act(10, 0);
    act(10, 1);
    tick(0);
    e = event_of(SENSOR_TYPE_STEP_COUNTER);
    CHECK(e && e->u64.step_counter == 107);
}

static void scenario_start_failure(void)
{
    setup();
    act(7, 1);
    g_start_rc = -EIO;
    clear();
    act(10, 1);
    CHECK(has("ts_start 1 rc=-5") && has(WOKE));
    tick(50000000LL); /* the chip has just been woken */
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER) && !event_of(SENSOR_TYPE_STEP_COUNTER));
    CHECK(g_reads == 0);
    clear();
    tick(100000000LL);
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER) && !has("ts_start") && !has(WOKE));
    clear();
    tick(900000000LL);
    CHECK(has("ts_start 1 rc=-5") && has(WOKE));
    g_start_rc = 0;
    clear();
    tick(1000000000LL);
    CHECK(!has("ts_start")); /* second failure: two seconds */
    tick(1000000000LL);
    CHECK(has("ts_start 1 rc=0") && !has(WOKE));
    CHECK(event_of(SENSOR_TYPE_STEP_COUNTER) && event_of(SENSOR_TYPE_ACCELEROMETER));
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER)->acceleration.x > 9.7f);
}

static void scenario_read_failure(void)
{
    setup();
    act(10, 1);
    g_read_rc = -EIO;
    clear();
    tick(0);
    CHECK(g_nev == 0 && !has(WOKE));
    g_read_rc = 0;
    clear();
    tick(1000000000LL);
    CHECK(has("ts_start 0") && event_of(SENSOR_TYPE_STEP_COUNTER));
    act(8, 1);
    g_read_rc = -EIO;
    clear();
    tick(1000000000LL);
    CHECK(has("ts_stop") && has(WOKE));
    CHECK(strstr(g_trace, "ts_stop") < strstr(g_trace, WOKE));
    CHECK(event_of(SENSOR_TYPE_GYROSCOPE));
}

static void scenario_backoff(void)
{
    const char *p;
    int i, starts = 0;

    setup();
    act(7, 1);
    g_start_rc = -EIO;
    clear();
    act(10, 1);
    for (i = 0; i < 200; i++)
        tick(1000000000LL);
    for (p = g_trace; (p = strstr(p, "ts_start")) != NULL; p++)
        starts++;
    CHECK(starts == 5); /* 0, 1, 3, 7, 15 s, then not before re-activation */
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER));

    /* A mode change after that starts nothing and leaves the chip alone. */
    clear();
    act(8, 1);
    CHECK(!has("ts_start") && !has("ts_stop") && !has(WOKE));
    tick(1000000000LL);
    CHECK(!has("ts_start"));
    CHECK(event_of(SENSOR_TYPE_GYROSCOPE));
    clear();
    act(8, 0);
    CHECK(!has("ts_start") && !has(WOKE));
    clear();
    act(7, 0);
    CHECK(!has("ts_start") && has("ts_imu_sleep") && !has(WOKE));

    /* Activating the counter again tries at once, with a fresh backoff. */
    act(10, 0);
    clear();
    act(10, 1);
    CHECK(has("ts_start 0"));
    clear();
    tick(1000000000LL);
    CHECK(has("ts_start 0"));

    /* A good read resets it too. */
    g_start_rc = 0;
    tick(2000000000LL);
    CHECK(event_of(SENSOR_TYPE_STEP_COUNTER));
    CHECK(g_backoff_ns == 0 && g_retry_ns == 0);
}

static void scenario_reopen(void)
{
    setup();
    act(10, 1);
    clear();
    (g_dev->v0.common.close)(&g_dev->v0.common);
    CHECK(has("ts_stop") && has("ts_imu_sleep") && !g_ts.running);
    open_dev();
    clear();
    act(10, 1);
    CHECK(has("ts_start 0"));
}

/* Review point 2: the gyro (camera EIS) must not stall. */
static void scenario_no_rewake(void)
{
    int64_t next;

    setup();
    act(8, 1);
    tick(100000000LL);
    next = g_next_ns[HANDLE_GYRO];
    clear();
    act(7, 1);
    act(7, 0);
    /* At most a bank select: nothing on the motion sensor is changed. */
    CHECK(!has("W 68: 05") && !has("W 68: 06") && !has("W 68: 07") && !has("ts_"));
    CHECK(g_next_ns[HANDLE_GYRO] == next);
    /* From sleep it is woken. */
    act(8, 0);
    clear();
    act(7, 1);
    CHECK(has(WOKE));
}

/* Review point 3: no endless retries. */
static void scenario_failure_limit(void)
{
    const char *p;
    int i, starts = 0;

    setup();
    g_start_rc = -EIO;
    act(10, 1);
    for (i = 0; i < 1000; i++)
        tick(1000000000LL);
    for (p = g_trace; (p = strstr(p, "ts_start")) != NULL; p++)
        starts++;
    CHECK(starts == 5);
    act(10, 0);
    clear();
    act(10, 1);
    CHECK(has("ts_start 0"));
}

static void running_probe(void)
{
    g_prop = "1";
    g_regs[0][0x03] = 0xc0;
    load_list();
    CHECK(find(SENSOR_TYPE_STEP_COUNTER) && find(SENSOR_TYPE_ACCELEROMETER));
    CHECK(!has(WOKE) && !has("W 68: 06"));
    open_dev();
    clear();
}

static void scenario_adopt(void)
{
    running_probe();
    act(10, 1);
    CHECK(has("ts_start 0") && !has(WOKE));
}

static void scenario_left_running(void)
{
    running_probe();
    act(7, 1);
    CHECK(has("ts_stop") && has(WOKE) && strstr(g_trace, "ts_stop") < strstr(g_trace, WOKE));
}

static void scenario_accel_first(void)
{
    running_probe();
    act(7, 1);
    act(10, 1);
    CHECK(strstr(g_trace, "ts_stop") < strstr(g_trace, WOKE));
    CHECK(has("ts_start 1"));
}
#else
static void set_dmp_count(uint32_t v)
{
    g_mem[0x360] = (uint8_t)(v >> 24);
    g_mem[0x361] = (uint8_t)(v >> 16);
    g_mem[0x362] = (uint8_t)(v >> 8);
    g_mem[0x363] = (uint8_t)v;
}

static uint32_t dmp_count(void)
{
    return ((uint32_t)g_mem[0x360] << 24) | ((uint32_t)g_mem[0x361] << 16)
         | ((uint32_t)g_mem[0x362] << 8) | g_mem[0x363];
}

/* A new HAL process: the property and the chip are what an earlier one left. */
static void restart(const char *total, int running, uint32_t count)
{
    g_prop = "1";
    strcpy(g_total_prop, total);
    g_regs[0][0x03] = running ? 0xc0 : 0;
    g_regs[1][0x50] = 0x08;
    g_regs[1][0x51] = 0xd0;
    g_mem[0x8d0] = 0xd8;
    g_mem[0x8d1] = 0xdc;
    g_mem[0x8d2] = 0xb8;
    g_mem[0x8d3] = 0xb0;
    set_dmp_count(count);
    load_list();
    open_dev();
}

#define RESET "W 68: 06 80"
#define DMP_ON() ((g_regs[0][0x03] & 0x80) != 0)

static unsigned seen(const char *s)
{
    const char *p;
    unsigned n = 0;

    for (p = g_trace; (p = strstr(p, s)) != NULL; p++)
        n++;
    return n;
}

static void boot(void)
{
    g_prop = "1";
    load_list();
    open_dev();
}

/* The chip lost the program, as after a power cut. */
static void lose_program(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_regs[1][0x50] = g_regs[1][0x51] = 0;
    g_regs[0][0x03] = 0;
}

/* The program goes in while nothing uses the chip; a later start resets nothing. */
static void scenario_preload(void)
{
    boot();
    CHECK(!DMP_ON());
    act(7, 1);
    clear();
    act(10, 1);
    CHECK(!has(RESET) && DMP_ON());
}

static void scenario_no_reset_in_use(void)
{
    int i;

    boot();
    act(7, 1);
    lose_program();
    clear();
    act(10, 1);
    for (i = 0; i < 200; i++)
        tick(1000000000LL);
    CHECK(!has(RESET) && !DMP_ON());
    act(8, 1);
    act(7, 0);
    CHECK(!has(RESET));
    act(8, 0); /* idle now: load and start */
    CHECK(has(RESET) && DMP_ON());
}

static void scenario_verify_fails(void)
{
    int i;

    g_bad_mem = 0x900;
    boot();
    act(10, 1);
    for (i = 0; i < 600; i++)
        tick(1000000000LL);
    CHECK(seen(RESET) <= 6 && !DMP_ON()); /* preload and five attempts */
    act(10, 0);
    act(7, 1);
    clear();
    act(10, 1);
    for (i = 0; i < 600; i++)
        tick(1000000000LL);
    CHECK(!has(RESET));
}

/* Review point 5: a restart found while reading lets the gyro start up. */
static void scenario_restart_settle(void)
{
    boot();
    g_dev->v0.setDelay(&g_dev->v0, 8, 5000000);
    act(8, 1);
    act(10, 1);
    tick(1000000000LL);
    g_regs[0][0x03] = 0; /* the DMP stopped behind the HAL's back */
    clear();
    tick(1000000000LL);
    CHECK(DMP_ON() && !has(RESET));
    CHECK(g_next_ns[HANDLE_GYRO] >= g_now + IMU_SETTLE_NS);
}

/* Review point 4: with the counter off, a leftover DMP is stopped. */
static void scenario_stray_dmp(void)
{
    g_prop = "";
    g_regs[0][0x03] = 0xc0;
    g_regs[1][0x10] = 0;
    g_regs[1][0x11] = 9;
    load_list();
    open_dev();
    CHECK(!DMP_ON() && g_regs[1][0x11] == 0 && g_bank == 0);
}

/* NOT 1:1 with Windows. Exercise the no-image path on the real HAL. */
static void scenario_idle(void)
{
    idle = 1;
    load_list();
    open_dev();
    CHECK(g_regs[0][6] == ICM_PWR_SLEEP);
    fail_power = 1;
    CHECK(act(7, 1) == -EIO && !(g_enabled & IMU_AG_MASK));
    fail_power = 0;
    CHECK(!act(7, 1) && g_regs[0][6] == 1);
    CHECK(!act(8, 1) && !act(7, 0) && g_regs[0][6] == 1);
    fail_power = 1;
    CHECK(!act(8, 0) && g_regs[0][6] == 1);
    fail_power = 0;
    CHECK(!act(8, 1) && !act(8, 0) && g_regs[0][6] == ICM_PWR_SLEEP);
    idle = 0;
    CHECK(!act(7, 1) && !act(7, 0) && g_regs[0][6] == 1);
    idle = 1;
    CHECK(!close_sensors(&g_dev->v0.common) && g_regs[0][6] == ICM_PWR_SLEEP);
}

static uint64_t counted(void)
{
    const sensors_event_t *e;

    tick(1000000000LL);
    e = event_of(SENSOR_TYPE_STEP_COUNTER);
    CHECK(e);
    return e->u64.step_counter;
}

static void expect_total(uint64_t total)
{
    act(10, 1);
    CHECK(counted() == total);
    set_dmp_count(dmp_count() + 2);
    CHECK(counted() == total + 2);
}

/* The DMP ran over a reboot: its count is from the last boot. */
static void scenario_warm_reboot(void)
{
    restart("", 1, 1234);
    expect_total(0);
    CHECK(g_total_sets >= 1);
}

static void scenario_warm_reboot_accel(void)
{
    restart("", 1, 1234);
    act(7, 1);
    CHECK(strcmp(g_total_prop, "0") == 0);
    expect_total(0);
}

static void scenario_restart_on(void)
{
    restart("1000", 1, 1007);
    expect_total(1007);
}

static void scenario_restart_on_accel(void)
{
    restart("1000", 1, 1007);
    act(7, 1);
    CHECK(strcmp(g_total_prop, "1007") == 0);
    expect_total(1007);
}

static void scenario_restart_off(void)
{
    restart("1000", 0, 0);
    expect_total(1000);
}

/* The chip lost power, or its DMP restarted, while the HAL was away. */
static void scenario_restart_low(void)
{
    restart("1000", 1, 4);
    expect_total(1000);
}

static void scenario_total_64bit(void)
{
    restart("5000000000", 0, 0);
    expect_total(5000000000ull);
}

static void scenario_total_bad(const char *value)
{
    restart(value, 1, 1234);
    expect_total(0);
}

static void scenario_total_text(void) { scenario_total_bad("12x"); }
static void scenario_total_sign(void) { scenario_total_bad("-5"); }
static void scenario_total_huge(void) { scenario_total_bad("18446744073709551616"); }

/* HAL restart with the DMP counting, accelerometer activated first. */
static void scenario_accel_first_real(void)
{
    const sensors_event_t *e;

    g_prop = "1";
    strcpy(g_total_prop, "1200");
    g_regs[0][0x03] = 0xc0;
    g_regs[1][0x50] = 0x08;
    g_regs[1][0x51] = 0xd0;
    g_regs[1][0x11] = 9;
    g_mem[0x362] = 1234 >> 8;
    g_mem[0x363] = 1234 & 0xff;
    g_mem[0x8d0] = 0xd8;
    g_mem[0x8d1] = 0xdc;
    g_mem[0x8d2] = 0xb8;
    g_mem[0x8d3] = 0xb0;
    load_list();
    CHECK(find(SENSOR_TYPE_STEP_COUNTER));
    open_dev();
    act(7, 1);
    CHECK(g_regs[0][0x03] == 0 && g_regs[1][0x11] == 0 && g_ts.total == 1234);
    tick(50000000LL);
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER));
    act(10, 1);
    CHECK((g_regs[0][0x03] & 0x80) && g_regs[1][0x11] == 4);
    tick(1000000000LL);
    e = event_of(SENSOR_TYPE_STEP_COUNTER);
    CHECK(e && e->u64.step_counter == 1234);
}
#endif

#ifndef REAL_TS
/* The chip is configured, or reset, right before the next sampling pass. */
static void scenario_settle(void)
{
    static const int ops[][2] = { {10, 1}, {8, 1}, {10, 0} };
    unsigned i;

    setup();
    /* The probe left the chip set up: nothing to wait for. */
    act(7, 1);
    tick(0);
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER));
    for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        act(ops[i][0], ops[i][1]);
        tick(0);
        CHECK(!event_of(SENSOR_TYPE_ACCELEROMETER));
        CHECK(!event_of(SENSOR_TYPE_GYROSCOPE));
        tick(50000000LL);
        CHECK(event_of(SENSOR_TYPE_ACCELEROMETER));
    }
}

static int g_change_after;

/* +-2000 dps: register value 0x07 in every path that wakes the gyroscope. */
static void scenario_gyro_scale(void)
{
    const sensors_event_t *e;
    const float rad = 3.14159265f / 180.0f;

    setup();
    CHECK(find(SENSOR_TYPE_GYROSCOPE)->maxRange > 34.9f);
    CHECK(find(SENSOR_TYPE_GYROSCOPE)->resolution > 0.00106f
          && find(SENSOR_TYPE_GYROSCOPE)->resolution < 0.00107f);
    g_regs[1][0x01] = 0x01; /* the reset value, +-250 dps */
    g_regs[0][0x06] = 0x41; /* a reset chip is also asleep */
    act(8, 1); /* woken by the HAL itself */
    CHECK(g_regs[1][0x01] == 0x07);
    g_regs[0][0x33] = 0x7f; g_regs[0][0x34] = 0xff; /* x near full scale */
    g_regs[0][0x35] = 0x00; g_regs[0][0x36] = 0xa4; /* y = 164 = 10 dps */
    g_regs[0][0x37] = 0xff; g_regs[0][0x38] = 0x5c; /* z = -164 */
    tick(50000000LL);
    e = event_of(SENSOR_TYPE_GYROSCOPE);
    CHECK(e && e->gyro.x > 34.8f && e->gyro.x < 34.91f);
    CHECK(e->gyro.y > 10 * rad - 1e-4f && e->gyro.y < 10 * rad + 1e-4f);
    CHECK(e->gyro.z > -10 * rad - 1e-4f && e->gyro.z < -10 * rad + 1e-4f);
}

static void scenario_total_writes(void)
{
    int i;

    setup();
    act(10, 1);
    CHECK(g_total_sets == 1); /* marks this boot */
    tick(0); /* the first event: within a minute of that write */
    CHECK(g_total_sets == 1);
    for (i = 0; i < 180; i++) {
        g_count++;
        tick(1000000000LL);
    }
    CHECK(g_total_sets == 4); /* once a minute while counting */
    for (i = 0; i < 180; i++)
        tick(1000000000LL);
    CHECK(g_total_sets == 4); /* nothing new: nothing written */
    g_count += 3;
    tick(1000000000LL);
    act(10, 0); /* off: the total is kept, and written only if it changed */
    CHECK(g_total_sets == 5 && strcmp(g_total_prop, "283") == 0);
}

static void on_wait(void)
{
    if (g_change_after && g_waits == g_change_after)
        g_count++;
}

static void scenario_poll(void)
{
    sensors_event_t ev[4];
    int64_t start;
    setup();
    g_on_wait = on_wait;
    act(10, 1);
    CHECK(g_dev->v0.poll(&g_dev->v0, ev, 4) == 1 && ev[0].u64.step_counter == 100);
    g_waits = 0;
    g_change_after = 3;
    start = g_now;
    CHECK(g_dev->v0.poll(&g_dev->v0, ev, 4) == 1 && ev[0].u64.step_counter == 101);
    CHECK(g_waits <= 4 && g_now - start >= 2000000000LL);
    CHECK(g_last_delta > 900000000LL);
}
#endif
#endif

#if defined(WIN_TEST) && !defined(BASELINE)
static int pushed, breaks, test_hour;
static int group_first;
static int64_t last_ms;
static uint64_t walk_result, run_result;

/* Observe the actual stub. Inject confirmed totals only after checking
 * its real results, to exercise Android reporting without a step algorithm.
 */
void __real_talkman_winsteps_push(talkman_winsteps_state *, const int64_t *,
                                  const float *, const float *, const float *, size_t);
void __real_talkman_winsteps_break(talkman_winsteps_state *);
void __real_talkman_winsteps_get(const talkman_winsteps_state *, uint64_t *,
                                 uint64_t *, uint64_t *, uint64_t *);

void __wrap_talkman_winsteps_push(talkman_winsteps_state *s, const int64_t *ms,
                                   const float *x, const float *y, const float *z, size_t n)
{
    __real_talkman_winsteps_push(s, ms, x, y, z, n);
    for (size_t i = 0; i < n; i++) {
        CHECK(!last_ms || ms[i] == last_ms + 40);
        CHECK(ms[i] <= g_now / 1000000);
        last_ms = ms[i];
        pushed++;
        if (test_hour)
            CHECK(x[i] == (int16_t)pushed * ACCEL_SCALE_MS2 - 0.125f);
        if (group_first) {
            CHECK(fabsf(x[i] - ((group_first + 4) * ACCEL_SCALE_MS2 - 0.125f)) < 0.00001f);
            group_first += 9;
        }
        if (!g_fifo_gen_cb && !full_trace) {
            CHECK(fabsf(y[i] + 9.80665f / 2 + 0.25f) < 0.00001f);
            CHECK(fabsf(z[i] - 9.80665f + 0.5f) < 0.00001f);
        }
    }
}

void __wrap_talkman_winsteps_break(talkman_winsteps_state *s)
{
    __real_talkman_winsteps_break(s);
    breaks++;
    last_ms = 0;
}

void __wrap_talkman_winsteps_get(const talkman_winsteps_state *s, uint64_t *walk,
                                  uint64_t *run, uint64_t *wm, uint64_t *rm)
{
    uint64_t a, b;
    __real_talkman_winsteps_get(s, walk, run, &a, &b);
    CHECK(!*walk && !*run && !a && !b);
    if (pushed == 90000 && test_hour) {
        walk_result = 7;
        run_result = 3;
    }
    *walk = walk_result;
    *run = run_result;
}

static void sharing_table(void)
{
    const int periods[] = { 0, 200, 100, 50, 40, 20, 13, 10, 5 };
    g_ak_drdy = 1;
    g_accel_calibrated = 1;
    g_regs[0][0x2d] = 0x40;
    g_regs[0][0x33] = 0x02;
    g_regs[0][0x34] = 0x90; /* 656 LSB = 40 dps */
    for (int mask = 0; mask < 8; mask++) {
        int steps = mask & 1, gyro = !!(mask & 2), mag = !!(mask & 4);
        CHECK(!act(10, steps) && !act(8, gyro) && !act(1, mag));
        CHECK(!g_dev->v0.setDelay(&g_dev->v0, 8, 5000000));
        CHECK(!g_dev->v0.setDelay(&g_dev->v0, 1, 10000000));
        for (unsigned i = 0; i < sizeof(periods) / sizeof(periods[0]); i++) {
            int p = periods[i];
            clear();
            if (i <= 1)
                CHECK(!act(7, p != 0));
            if (p)
                CHECK(!g_dev->batch(g_dev, 7, 0, p * 1000000LL, 0));
            CHECK(!g_bank && !g_regs[1][0x10]);
            CHECK(g_regs[1][0x11] == (steps ? (p ? 4 : 44) : 0));
            CHECK(g_regs[0][0x67] == (steps ? 0x10 : 0));
            CHECK(g_regs[0][3] == (steps ? 0x60 : 0x20));
            CHECK(g_regs[0][7] == (steps && !gyro ? 7 : 0));
            CHECK(g_regs[1][1] == 7 && g_regs[1][0x14] == 1);
            CHECK(g_ak_cntl2 == (mag ? 8 : 0));
            CHECK(interval == (steps ? (p ? 200000000LL : 3000000000LL) : 0));
            if (i > 1)
                CHECK(!g_trace_len);
            tick(200000000);
            const sensors_event_t *a = event_of(SENSOR_TYPE_ACCELEROMETER);
            const sensors_event_t *g = event_of(SENSOR_TYPE_GYROSCOPE);
            CHECK(!!a == !!p && !!g == gyro);
            CHECK(!!event_of(SENSOR_TYPE_MAGNETIC_FIELD) == mag);
            if (a)
                CHECK(a->acceleration.x == 9.80665f - 0.125f &&
                      a->acceleration.status == SENSOR_STATUS_ACCURACY_MEDIUM);
            if (g)
                CHECK(fabsf(g->gyro.x - 0.6981317f) < 0.00001f);
            int before = pushed, lost = breaks;
            int ac = 0, gc = 0, mc = 0;
            for (int ms = 1; ms <= 400; ms++) {
                tick(1000000);
                ac += !!event_of(SENSOR_TYPE_ACCELEROMETER);
                gc += !!event_of(SENSOR_TYPE_GYROSCOPE);
                mc += !!event_of(SENSOR_TYPE_MAGNETIC_FIELD);
                if (steps && !p && !gyro && ms % 200 == 0)
                    CHECK(!g_dev->flush(g_dev, 10));
            }
            CHECK(ac == (p ? 400 / p : 0) && gc == 80 * gyro && mc == 40 * mag);
            CHECK(pushed - before == 10 * steps && breaks == lost);
        }
        CHECK(!act(7, 0));
    }
    puts("ok 72 sharing states, calibrated raw rates, compass and 25 Hz output");
}

static void scenario_win(void)
{
    g_backend = "win";
    strcpy(g_total_prop, "31");
    g_regs[0][3] = 0x20;
    load_list();
    open_dev();
    g_accel_offset[0] = 0.125f;
    g_accel_offset[1] = 0.25f;
    g_accel_offset[2] = 0.5f;
    deny_alarm = 1;
    CHECK(act(10, 1) == -EPERM && !g_enabled && !interval);
    deny_alarm = 0;
    CHECK(find(SENSOR_TYPE_STEP_COUNTER) && act(10, 1) == 0);
    CHECK(g_regs[1][0x11] == 44 && g_regs[0][0x67] == 0x10);
    CHECK(g_regs[0][3] == 0x60 && interval == 3000000000LL);
    test_hour = 1;
    int64_t start = g_now;
    sensors_event_t ev;
    CHECK(g_dev->v0.poll(&g_dev->v0, &ev, 1) == 1 && ev.u64.step_counter == 31);
    CHECK(g_dev->v0.poll(&g_dev->v0, &ev, 1) == 1 && ev.u64.step_counter == 41);
    CHECK(alarms == 1200 && generated == 90000 && pushed == 90000);
    CHECK(!overflows && !breaks && !fill && last_ms == start / 1000000 + 3600000);
    CHECK(mono_ns() == start && now_ns() == start + 3600000000000LL);
    puts("ok 1 h suspended, 1200 alarms, 90000 calibrated frames, 40 ms spacing");
    test_hour = 0;
    clear();
    tick(3600000000LL);
    CHECK(overflows && breaks == 1 && !fill && pushed == 90000);
    tick(3000000000LL);
    CHECK(pushed == 90075 && !g_nev);
    short_read = 1;
    tick(3000000000LL);
    CHECK(breaks == 2 && !fill && pushed == 90075);
    g_now += 3600000000LL;
    advance_chip();
    g_regs[0][0x1b] = 0; /* full snapshot, no latched interrupt */
    tick(0);
    CHECK(breaks == 3 && !fill && pushed == 90075);
    g_regs[0][0x67] = 0; /* stalled source */
    tick(4040000000LL);
    CHECK(breaks == 4 && g_regs[0][0x67] == 0x10 && pushed == 90075);
    puts("ok full snapshot without status, stalled FIFO after 4040 ms");
    CHECK(act(10, 0) == 0 && !interval && g_regs[0][3] == 0x20);
    CHECK(act(10, 1) == 0);
    tick(0);
    CHECK(g_nev == 1 && g_ev[0].u64.step_counter == 41);
    CHECK(act(10, 0) == 0);
    puts("ok alarm denial, overflow, short transfer, recovery and monotonic toggle");
    generated = 0;
    CHECK(!act(7, 1) && !act(10, 1));
    group_first = 1;
    tick(53000000);
    tick(51000000);
    tick(96000000);
    CHECK(group_first == 46 && generated == 45);
    group_first = 0;
    int lost = breaks;
    g_now -= 100000000;
    CHECK(!g_dev->flush(g_dev, 10) && breaks == lost + 1);
    tick(0);
    walk_result = 9;
    g_now += 40000000;
    CHECK(!g_dev->flush(g_dev, 10));
    CHECK(g_qcount == 2 && g_q[g_qhead].u64.step_counter == 43 &&
          g_q[(g_qhead + 1) % QMAX].meta_data.what == META_DATA_FLUSH_COMPLETE);
    tick(0);
    CHECK(!(g_dev->v0.common.close)(&g_dev->v0.common) && !interval);
    open_dev();
    CHECK(!act(10, 1));
    tick(0);
    CHECK(g_nev == 1 && g_ev[0].u64.step_counter == 43 && !strcmp(g_total_prop, "43"));
    puts("ok split 9:1 groups, backward time, flush ordering and reopen");
    sharing_table();
    CHECK(!act(1, 0) && !act(8, 0) && !act(7, 1));
    clear();
    CHECK(!g_dev->v0.setDelay(&g_dev->v0, 7, 5000000));
    int before = pushed;
    for (int i = 0; i <= 200; i++) {
        CHECK(g_dev->v0.poll(&g_dev->v0, &ev, 1) == 1 && ev.sensor == 7);
        if (!i)
            start = ev.timestamp;
        CHECK(ev.timestamp == start + i * 5000000LL);
    }
    CHECK(pushed - before == 25);
    puts("ok shared poll: 200 Hz delivery, 25 Hz FIFO output");
    (g_dev->v0.common.close)(&g_dev->v0.common);
    CHECK(g_regs[1][0x11] == 0 && !interval && !g_regs[0][0x67]);
}

static void scenario_win_priority(void)
{
    g_backend = "win";
    g_prop = "true";
    load_list();
    open_dev();
    CHECK(!g_steps_image && act(10, 1) == 0 && g_regs[0][3] == 0x40);
    CHECK(!has("W 68: 7d ") && !has("W 68: 06 80"));
    (g_dev->v0.common.close)(&g_dev->v0.common);
}

/* ---- Motion, gesture, and FIFO batching scenarios ---- */

static int16_t g_to_lsb(float g)
{
    float v = g * 16384.0f;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (int16_t)v;
}

static int g_wave_mode;
static unsigned g_wave_base;

static void motion_wave_cb(unsigned idx, int16_t a[3], int16_t g[3])
{
    unsigned k = idx - g_wave_base;
    float x = 0.0f, y = 0.0f, z = 1.0f;
    g[0] = 164; g[1] = -328; g[2] = 492; /* +10, -20, +30 dps */

    switch (g_wave_mode) {
    case 0: /* Flat still face-up */
        break;
    case 1: /* Table vibration (+/- 0.08 g alternating jitter) */
        x = (k & 1) ? 0.08f : -0.08f;
        y = (k & 2) ? 0.05f : -0.05f;
        z = 1.0f + ((k & 1) ? 0.04f : -0.04f);
        break;
    case 2: /* Slow yaw/tilt turn (constant |a| = 1.0 g, ~12 deg/s) */
    {
        float ang = (float)k * 0.008f;
        x = 0.35f * sinf(ang);
        y = 0.35f * cosf(ang);
        z = sqrtf(1.0f - x * x - y * y);
        break;
    }
    case 3: /* Walking (2 Hz dynamic vertical/forward steps, +/- 0.55 g) */
    {
        float ph = (float)k * 0.50f;
        x = 0.15f * sinf(ph);
        y = 0.85f + 0.45f * sinf(ph);
        z = 0.25f + 0.30f * cosf(ph);
        break;
    }
    case 4: /* Pick-up from flat table to portrait viewing angle (45-65 deg) */
        if (k < 25) {
            x = 0.0f; y = 0.0f; z = 1.0f; /* 1 s flat rest */
        } else if (k < 40) {
            float u = (float)(k - 25) / 15.0f;
            float ang = u * 1.05f; /* 0 -> 60 deg */
            float boost = 0.30f * sinf(u * 3.14159265f);
            x = 0.05f;
            y = sinf(ang) * (1.0f + boost);
            z = cosf(ang) * (1.0f + boost);
        } else {
            x = 0.02f; y = 0.82f; z = 0.57f; /* settled viewing angle */
        }
        break;
    case 5: /* Portrait upright (0) */
        x = 0.0f; y = 0.98f; z = 0.18f;
        break;
    case 6: /* Landscape left (1) */
        x = 0.98f; y = 0.0f; z = 0.18f;
        break;
    case 7: /* Reverse portrait (2) */
        x = 0.0f; y = -0.98f; z = 0.18f;
        break;
    case 8: /* Landscape right (3) */
        x = -0.98f; y = 0.0f; z = 0.18f;
        break;
    case 9: /* Near 45-deg deadband between portrait(0) and landscape-right(3) */
        x = -0.68f; y = 0.72f; z = 0.10f;
        break;
    case 10: /* Brief single 0.4 s bump on table */
        if (k >= 10 && k < 20) {
            x = 0.4f; y = -0.3f; z = 1.3f;
        }
        break;
    }
    a[0] = g_to_lsb(x);
    a[1] = g_to_lsb(y);
    a[2] = g_to_lsb(z);
}

static void set_wave(int mode)
{
    g_wave_mode = mode;
    g_wave_base = generated;
}

static int drain_events_for(int type, int64_t total_ms, int64_t step_ms, float *last_val)
{
    int count = 0;
    for (int64_t t = 0; t < total_ms; t += step_ms) {
        tick(step_ms * 1000000LL);
        for (int i = 0; i < g_nev; i++) {
            if (g_ev[i].type == type) {
                count++;
                if (last_val)
                    *last_val = g_ev[i].data[0];
            }
        }
    }
    return count;
}

static void scenario_motion_false_triggers(void)
{
    g_motion_prop = g_sig_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();

    CHECK(find(SENSOR_TYPE_SIGNIFICANT_MOTION));
    CHECK(find(SENSOR_TYPE_PICK_UP_GESTURE));
    CHECK(find(SENSOR_TYPE_STATIONARY_DETECT));
    CHECK(find(SENSOR_TYPE_MOTION_DETECT));
    CHECK(find(SENSOR_TYPE_DEVICE_ORIENTATION));
    /* Batch switch is off: accel/gyro still report 0 FIFO. */
    CHECK(find(SENSOR_TYPE_ACCELEROMETER)->fifoMaxEventCount == 0);
    CHECK(find(SENSOR_TYPE_GYROSCOPE)->fifoMaxEventCount == 0);

    /* 1. Table vibration for 8 s: no false triggers on SMD, pick-up, motion, or orientation. */
    set_wave(1);
    CHECK(!act(HANDLE_SIG_MOTION, 1));
    CHECK(!act(HANDLE_PICK_UP, 1));
    CHECK(!act(HANDLE_MOTION, 1));
    CHECK(!act(HANDLE_DEV_ORIENT, 1));
    CHECK(drain_events_for(SENSOR_TYPE_SIGNIFICANT_MOTION, 8000, 500, NULL) == 0);
    CHECK((g_enabled & (1 << HANDLE_SIG_MOTION)) != 0);
    CHECK((g_enabled & (1 << HANDLE_PICK_UP)) != 0);
    CHECK((g_enabled & (1 << HANDLE_MOTION)) != 0);

    /* 2. Slow turn for 8 s: no false triggers, AND stationary_detect must NOT fire while turning. */
    CHECK(!act(HANDLE_STATIONARY, 1));
    set_wave(2);
    for (int i = 0; i < 16; i++) {
        tick(500000000LL);
        CHECK(!event_of(SENSOR_TYPE_SIGNIFICANT_MOTION));
        CHECK(!event_of(SENSOR_TYPE_PICK_UP_GESTURE));
        CHECK(!event_of(SENSOR_TYPE_MOTION_DETECT));
        CHECK(!event_of(SENSOR_TYPE_STATIONARY_DETECT));
    }

    /* 3. Brief single bump (< 0.5 s) on flat table: no false SMD/motion. */
    set_wave(10);
    for (int i = 0; i < 6; i++) {
        tick(500000000LL);
        CHECK(!event_of(SENSOR_TYPE_SIGNIFICANT_MOTION));
        CHECK(!event_of(SENSOR_TYPE_MOTION_DETECT));
        CHECK(!event_of(SENSOR_TYPE_PICK_UP_GESTURE));
    }

    (g_dev->v0.common.close)(&g_dev->v0.common);
    CHECK(!interval && !g_regs[0][0x67]);
}

static void scenario_motion_oneshot_and_orient(void)
{
    float val = -1.0f;

    g_motion_prop = g_sig_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();

    /* One-shot sensors must reject flush() with -EINVAL (Android HAL 1.3). */
    CHECK(!act(HANDLE_SIG_MOTION, 1));
    CHECK(g_dev->flush(g_dev, HANDLE_SIG_MOTION) == -EINVAL);

    /* SIGNIFICANT_MOTION: triggers once on walking, auto-disables, stops FIFO.
     * Note rare 3 s wake alarm when only SIGNIFICANT_MOTION is enabled. */
    CHECK(interval == 3000000000LL);
    set_wave(3);
    CHECK(drain_events_for(SENSOR_TYPE_SIGNIFICANT_MOTION, 4000, 500, &val) == 1);
    CHECK(val == 1.0f);
    CHECK((g_enabled & (1 << HANDLE_SIG_MOTION)) == 0);
    CHECK(!g_fifo.stride && !interval); /* FIFO + alarm shut down once idle! */
    /* Continuing to walk must not fire again. */
    CHECK(drain_events_for(SENSOR_TYPE_SIGNIFICANT_MOTION, 4000, 500, NULL) == 0);

    /* PICK_UP_GESTURE: flat -> lift -> settled portrait viewing angle -> fires once. */
    CHECK(!act(HANDLE_PICK_UP, 1));
    CHECK(g_dev->flush(g_dev, HANDLE_PICK_UP) == -EINVAL);
    CHECK(interval == 1000000000LL);
    set_wave(4);
    val = 0.0f;
    CHECK(drain_events_for(SENSOR_TYPE_PICK_UP_GESTURE, 3500, 500, &val) == 1);
    CHECK(val == 1.0f);
    CHECK((g_enabled & (1 << HANDLE_PICK_UP)) == 0);
    CHECK(!g_fifo.stride && !interval);

    /* STATIONARY_DETECT: 5 s still -> fires once and auto-disables. */
    CHECK(!act(HANDLE_STATIONARY, 1));
    CHECK(g_dev->flush(g_dev, HANDLE_STATIONARY) == -EINVAL);
    set_wave(0);
    val = 0.0f;
    CHECK(drain_events_for(SENSOR_TYPE_STATIONARY_DETECT, 7000, 500, &val) == 1);
    CHECK(val == 1.0f);
    CHECK((g_enabled & (1 << HANDLE_STATIONARY)) == 0);

    /* MOTION_DETECT: 5 s walking -> fires once and auto-disables. */
    CHECK(!act(HANDLE_MOTION, 1));
    CHECK(g_dev->flush(g_dev, HANDLE_MOTION) == -EINVAL);
    set_wave(3);
    val = 0.0f;
    CHECK(drain_events_for(SENSOR_TYPE_MOTION_DETECT, 7000, 500, &val) == 1);
    CHECK(val == 1.0f);
    CHECK((g_enabled & (1 << HANDLE_MOTION)) == 0);

    /* DEVICE_ORIENTATION (on-change): 0 -> 1 -> 2 -> 3 -> flat (holds 3) -> deadband (holds 3). */
    CHECK(!act(HANDLE_DEV_ORIENT, 1));
    set_wave(5);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1000, 200, &val) == 1 && val == 0.0f);
    set_wave(6);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1000, 200, &val) == 1 && val == 1.0f);
    set_wave(7);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1000, 200, &val) == 1 && val == 2.0f);
    set_wave(8);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1000, 200, &val) == 1 && val == 3.0f);
    /* Flat: holds last orientation, emits 0 events. */
    set_wave(0);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1200, 200, NULL) == 0);
    /* Deadband near 45 deg: hysteresis prevents chatter. */
    set_wave(9);
    CHECK(drain_events_for(SENSOR_TYPE_DEVICE_ORIENTATION, 1200, 200, NULL) == 0);
    /* flush() on on-change DEVICE_ORIENTATION must succeed with FLUSH_COMPLETE. */
    CHECK(g_dev->flush(g_dev, HANDLE_DEV_ORIENT) == 0);
    tick(0);
    CHECK(event_of(SENSOR_TYPE_META_DATA) &&
          event_of(SENSOR_TYPE_META_DATA)->meta_data.sensor == HANDLE_DEV_ORIENT);

    (g_dev->v0.common.close)(&g_dev->v0.common);
}

static void scenario_motion_disable_during_event(void)
{
    g_motion_prop = g_sig_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();

    CHECK(!act(HANDLE_PICK_UP, 1));
    set_wave(4);
    /* Advance chip and drain into HAL queue without consuming via poll(). */
    for (int i = 0; i < 6; i++) {
        g_now += 500000000LL;
        sample_locked();
        if (g_qcount > 0)
            break;
    }
    CHECK(g_qcount == 1 && g_q[g_qhead].type == SENSOR_TYPE_PICK_UP_GESTURE);
    /* Client disables sensor before reading the queued event: must be dropped! */
    CHECK(!act(HANDLE_PICK_UP, 0));
    CHECK(g_qcount == 0);

    (g_dev->v0.common.close)(&g_dev->v0.common);
}

static void scenario_motion_overflow_and_suspend(void)
{
    g_motion_prop = g_sig_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();

    CHECK(!act(HANDLE_SIG_MOTION, 1));
    CHECK(!act(HANDLE_STATIONARY, 1));

    /* 1. FIFO overflow while still: must break & recover without false trigger. */
    set_wave(0);
    tick(2000000000LL);
    tick(4000000000LL); /* > 3.4 s -> overflows 512 B FIFO */
    CHECK(overflows > 0);
    CHECK(!event_of(SENSOR_TYPE_SIGNIFICANT_MOTION));
    CHECK(!event_of(SENSOR_TYPE_STATIONARY_DETECT));
    CHECK((g_enabled & (1 << HANDLE_SIG_MOTION)) != 0);
    CHECK((g_enabled & (1 << HANDLE_STATIONARY)) != 0);

    /* 2. Suspend gap (> 4 s jump while monotonic clock stopped): break & recover, no false trigger. */
    suspended += 10000000000LL;
    g_now += 10000000000LL;
    tick(0);
    CHECK(!event_of(SENSOR_TYPE_SIGNIFICANT_MOTION));
    CHECK(!event_of(SENSOR_TYPE_STATIONARY_DETECT));
    /* After recovery, 5 s continuous stillness triggers STATIONARY_DETECT cleanly. */
    float val = 0.0f;
    CHECK(drain_events_for(SENSOR_TYPE_STATIONARY_DETECT, 7000, 500, &val) == 1 && val == 1.0f);
    /* And walking triggers SIGNIFICANT_MOTION cleanly. */
    set_wave(3);
    CHECK(drain_events_for(SENSOR_TYPE_SIGNIFICANT_MOTION, 4000, 500, &val) == 1 && val == 1.0f);

    (g_dev->v0.common.close)(&g_dev->v0.common);
}

static void scenario_batch_accel_gyro(void)
{
    g_batch_prop = "1";
    g_motion_prop = g_sig_prop = "1";
    g_backend = "win";
    g_fifo_gen_cb = motion_wave_cb;
    g_accel_calibrated = 1;
    g_accel_offset[0] = 0.1f;
    g_accel_offset[1] = 0.2f;
    g_accel_offset[2] = 0.3f;
    load_list();
    open_dev();

    /* Advertised FIFO counts: accel & gyro > 0; compass unchanged (0). */
    CHECK(find(SENSOR_TYPE_ACCELEROMETER)->fifoReservedEventCount == 42);
    CHECK(find(SENSOR_TYPE_ACCELEROMETER)->fifoMaxEventCount == 85);
    CHECK(find(SENSOR_TYPE_GYROSCOPE)->fifoReservedEventCount == 42);
    CHECK(find(SENSOR_TYPE_GYROSCOPE)->fifoMaxEventCount == 85);
    CHECK(find(SENSOR_TYPE_MAGNETIC_FIELD)->fifoMaxEventCount == 0);

    /* Negative max_latency rejected. */
    CHECK(g_dev->batch(g_dev, HANDLE_ACCEL, 0, 40000000LL, -1) == -EINVAL);

    /* 1. Accel-only batching at 25 Hz, max_latency = 600 ms. */
    set_wave(5);
    CHECK(!g_dev->batch(g_dev, HANDLE_ACCEL, 0, 40000000LL, 600000000LL));
    CHECK(!act(HANDLE_ACCEL, 1));
    CHECK(g_regs[0][0x67] == 0x10 && g_regs[1][0x11] == 44 && interval == 600000000LL);
    tick(600000000LL);
    int ac = 0;
    int64_t prev_ts = 0;
    for (int i = 0; i < g_nev; i++) {
        if (g_ev[i].type == SENSOR_TYPE_ACCELEROMETER) {
            if (prev_ts)
                CHECK(g_ev[i].timestamp == prev_ts + 40000000LL);
            CHECK(g_ev[i].timestamp <= g_now);
            CHECK(fabsf(g_ev[i].acceleration.y - (0.98f * 9.80665f - 0.2f)) < 0.02f);
            prev_ts = g_ev[i].timestamp;
            ac++;
        }
    }
    CHECK(ac == 15);
    /* Flush drains pending batched frames BEFORE FLUSH_COMPLETE. */
    g_now += 200000000LL;
    CHECK(!g_dev->flush(g_dev, HANDLE_ACCEL));
    tick(0);
    int fl_idx = -1, last_a_idx = -1, flushed_a = 0;
    for (int i = 0; i < g_nev; i++) {
        if (g_ev[i].type == SENSOR_TYPE_ACCELEROMETER) { last_a_idx = i; flushed_a++; }
        if (g_ev[i].type == SENSOR_TYPE_META_DATA &&
            g_ev[i].meta_data.sensor == HANDLE_ACCEL) fl_idx = i;
    }
    CHECK(flushed_a == 5 && fl_idx > last_a_idx);

    /* 2. Shared Accel + Gyro batching at 75 Hz (stride=3, div=14, 12 B/frame). */
    CHECK(!g_dev->batch(g_dev, HANDLE_ACCEL, 0, 13333333LL, 300000000LL));
    CHECK(!g_dev->batch(g_dev, HANDLE_GYRO, 0, 13333333LL, 300000000LL));
    CHECK(!act(HANDLE_GYRO, 1));
    CHECK(g_regs[0][0x67] == 0x1e && g_regs[1][0x11] == 14 && g_regs[1][0x00] == 14);
    CHECK(g_regs[0][7] == 0); /* gyro awake */
    tick(300000000LL);
    int gc = 0;
    ac = 0;
    for (int i = 0; i < g_nev; i++) {
        if (g_ev[i].type == SENSOR_TYPE_ACCELEROMETER) ac++;
        if (g_ev[i].type == SENSOR_TYPE_GYROSCOPE) {
            CHECK(fabsf(g_ev[i].gyro.x - (10.0f * 3.14159265f / 180.0f)) < 0.01f);
            gc++;
        }
    }
    CHECK(ac >= 20 && gc >= 20 && ac == gc);

    /* 3. Coexistence: winsteps + motion + batched accel + batched gyro + compass! */
    g_ak_drdy = 1;
    CHECK(!act(HANDLE_STEPS, 1));
    CHECK(!act(HANDLE_DEV_ORIENT, 1));
    CHECK(!act(HANDLE_MAG, 1));
    int before_push = pushed;
    set_wave(6); /* landscape left */
    int saw_orient = 0, saw_mag = 0;
    for (int i = 0; i < 4; i++) {
        tick(200000000LL);
        if (event_of(SENSOR_TYPE_DEVICE_ORIENTATION)) saw_orient = 1;
        if (event_of(SENSOR_TYPE_MAGNETIC_FIELD)) saw_mag = 1;
    }
    CHECK(pushed - before_push >= 18); /* ~20 samples at 25 Hz in 800 ms */
    CHECK(saw_orient && saw_mag);

    /* 4. Switching gyro back to direct (max_latency=0) restores GYRO_SMPLRT_DIV=0. */
    CHECK(!g_dev->batch(g_dev, HANDLE_GYRO, 0, 20000000LL, 0));
    CHECK(g_regs[0][0x67] == 0x10 && g_regs[1][0x00] == 0);

    /* 5. Batch FIFO overflow recovery. */
    unsigned ov_before = overflows;
    tick(2000000000LL); /* > 1.13 s at 75 Hz -> overflows 512 B FIFO */
    CHECK(overflows > ov_before);
    tick(200000000LL);
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER) != NULL);

    (g_dev->v0.common.close)(&g_dev->v0.common);
    CHECK(g_regs[1][0x11] == 0 && g_regs[1][0x00] == 0 && !g_regs[0][0x67] && !interval);
}

/* A non-wake-up client must not wake the phone, every wake-up one must. */
static void scenario_batch_no_wake(void)
{
    g_batch_prop = g_motion_prop = "1";
    g_backend = "win";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();
    /* significant motion has a switch of its own: doze would hold it all night */
    CHECK(!find(SENSOR_TYPE_SIGNIFICANT_MOTION));
    CHECK(act(HANDLE_SIG_MOTION, 1) == -EINVAL);
    CHECK(!g_dev->batch(g_dev, HANDLE_ACCEL, 0, 40000000LL, 60000000000LL));
    CHECK(!act(HANDLE_ACCEL, 1));
    CHECK(interval && alarm_clock == CLOCK_BOOTTIME);
    CHECK(!act(HANDLE_PICK_UP, 1));
    CHECK(interval && alarm_clock == CLOCK_BOOTTIME_ALARM);
    CHECK(!act(HANDLE_PICK_UP, 0));
    CHECK(interval && alarm_clock == CLOCK_BOOTTIME);
    CHECK(!act(HANDLE_STEPS, 1));
    CHECK(interval && alarm_clock == CLOCK_BOOTTIME_ALARM);
    CHECK(!act(HANDLE_STEPS, 0) && !act(HANDLE_ACCEL, 0) && !interval);
    CHECK(!act(HANDLE_DEV_ORIENT, 1));
    CHECK(interval && alarm_clock == CLOCK_BOOTTIME);
    (g_dev->v0.common.close)(&g_dev->v0.common);
}

/* Delivered rate: never below the request, less than twice above it unless
 * the request is under the 25 Hz floor, and evenly spaced. */
static void scenario_batch_rates(void)
{
    const int us[] = { 5000, 6000, 8000, 10000, 12000, 15000, 20000, 25000,
                       30000, 33333, 40000, 50000, 66667, 100000, 200000 };

    g_batch_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();
    for (unsigned i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        int64_t per = us[i] * 1000LL, prev = 0, dmin = INT64_MAX, dmax = 0;
        CHECK(!g_dev->batch(g_dev, HANDLE_ACCEL, 0, per, 200000000LL));
        CHECK(!g_dev->batch(g_dev, HANDLE_GYRO, 0, per, 200000000LL));
        CHECK(!act(HANDLE_ACCEL, 1) && !act(HANDLE_GYRO, 1));
        int gyro = 0, accel = 0;
        for (int k = 0; k < 20; k++) {
            tick(100000000LL);
            for (int e = 0; e < g_nev; e++) {
                gyro += g_ev[e].type == SENSOR_TYPE_GYROSCOPE;
                if (g_ev[e].type != SENSOR_TYPE_ACCELEROMETER)
                    continue;
                accel++;
                int64_t d = g_ev[e].timestamp - prev;
                if (prev && d < dmin) dmin = d;
                if (prev && d > dmax) dmax = d;
                prev = g_ev[e].timestamp;
            }
        }
        CHECK(accel > 5 && accel == gyro);
        CHECK(dmax <= per + 1000000LL && dmin * 2 > per);
        CHECK(dmax - dmin <= 1);
        CHECK(!act(HANDLE_ACCEL, 0) && !act(HANDLE_GYRO, 0));
    }
    (g_dev->v0.common.close)(&g_dev->v0.common);
}

static void scenario_batch_coexist_dmp(void)
{
    /* Verify one-owner rule when DMP step counter is enabled alongside motion+batch. */
    g_prop = "1";
    g_motion_prop = g_sig_prop = "1";
    g_batch_prop = "1";
    g_fifo_gen_cb = motion_wave_cb;
    load_list();
    open_dev();

    /* Enable DMP step counter: DMP owns the chip. */
    CHECK(!act(HANDLE_STEPS, 1));
    CHECK(DMP_ON());
    /* Enabling batched accel while DMP runs must NOT enable raw FIFO over DMP! */
    CHECK(!g_dev->batch(g_dev, HANDLE_ACCEL, 0, 40000000LL, 500000000LL));
    CHECK(!act(HANDLE_ACCEL, 1));
    CHECK(DMP_ON() && !g_fifo.stride);
    /* Direct accel still delivers while DMP owns chip. */
    g_regs[0][0x2d] = 0x40;
    tick(100000000LL);
    CHECK(event_of(SENSOR_TYPE_ACCELEROMETER) != NULL);
    /* Stopping DMP hands ownership cleanly to hardware FIFO for batched accel! */
    CHECK(!act(HANDLE_STEPS, 0));
    CHECK(!DMP_ON() && g_fifo.stride == 1 && g_regs[0][0x67] == 0x10);

    (g_dev->v0.common.close)(&g_dev->v0.common);
}
#endif

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    if (strcmp(argv[1], "trace") == 0) {
        g_prop = argc > 2 ? argv[2] : "";
        g_motion_prop = argc > 3 ? argv[3] : "";
        g_batch_prop = argc > 4 ? argv[4] : "";
        g_backend = argc > 5 ? argv[5] : "";
#ifndef REAL_TS
        g_load_rc = argc > 3 ? -ENOENT : 0;
#endif
        scenario_trace();
        return 0;
    }
#ifndef BASELINE
    static const struct { const char *name; void (*fn)(void); } t[] = {
#ifdef REAL_TS
#ifdef WIN_TEST
        { "win", scenario_win },
        { "win_priority", scenario_win_priority },
        { "motion_false_triggers", scenario_motion_false_triggers },
        { "motion_oneshot_and_orient", scenario_motion_oneshot_and_orient },
        { "motion_disable_during_event", scenario_motion_disable_during_event },
        { "motion_overflow_and_suspend", scenario_motion_overflow_and_suspend },
        { "batch_accel_gyro", scenario_batch_accel_gyro },
        { "batch_no_wake", scenario_batch_no_wake },
        { "batch_rates", scenario_batch_rates },
        { "batch_coexist_dmp", scenario_batch_coexist_dmp },
#endif
        { "accel_first_real", scenario_accel_first_real },
        { "idle", scenario_idle },
        { "warm_reboot", scenario_warm_reboot },
        { "warm_reboot_accel", scenario_warm_reboot_accel },
        { "restart_on", scenario_restart_on },
        { "restart_on_accel", scenario_restart_on_accel },
        { "restart_off", scenario_restart_off },
        { "restart_low", scenario_restart_low },
        { "total_64bit", scenario_total_64bit },
        { "total_text", scenario_total_text },
        { "total_sign", scenario_total_sign },
        { "total_huge", scenario_total_huge },
        { "preload", scenario_preload },
        { "no_reset_in_use", scenario_no_reset_in_use },
        { "verify_fails", scenario_verify_fails },
        { "restart_settle", scenario_restart_settle },
        { "stray_dmp", scenario_stray_dmp },
#else
        { "backoff", scenario_backoff }, { "accel_first", scenario_accel_first },
        { "list", scenario_list }, { "no_image", scenario_no_image },
        { "mag_scale", scenario_mag_scale }, { "mag_rate", scenario_mag_rate },
        { "mag_calibration", scenario_mag_calibration },
        { "mag_bad_file", scenario_mag_bad_file },
        { "mag_recovery", scenario_mag_recovery },
        { "mag_store_failure", scenario_mag_store_failure },
        { "no_imu", scenario_no_imu }, { "modes", scenario_modes },
        { "events", scenario_events }, { "start_failure", scenario_start_failure },
        { "read_failure", scenario_read_failure }, { "reopen", scenario_reopen },
        { "adopt", scenario_adopt }, { "left_running", scenario_left_running },
        { "poll", scenario_poll }, { "settle", scenario_settle }, { "gyro_scale", scenario_gyro_scale }, { "total_writes", scenario_total_writes },
        { "no_rewake", scenario_no_rewake }, { "failure_limit", scenario_failure_limit },
#endif
    };
    for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (strcmp(argv[1], t[i].name) == 0) {
            t[i].fn();
            printf("ok %s\n", t[i].name);
            return 0;
        }
    }
#endif
    fprintf(stderr, "unknown scenario %s\n", argv[1]);
    return 1;
}
