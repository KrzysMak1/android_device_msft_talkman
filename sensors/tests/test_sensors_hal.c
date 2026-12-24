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
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include <hardware/sensors.h>

#include "talkman_steps.h"

static char g_trace[1 << 20];
static size_t g_trace_len;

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
static int g_mag_test;
static uint8_t g_mag_status, g_mag_frame[8];

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    struct i2c_rdwr_ioctl_data *x = arg;
    struct i2c_msg *m = x->msgs;
    unsigned i;

    if (req != I2C_RDWR)
        return -1;
    if (x->nmsgs == 1) {
        trace("W %02x:", m->addr);
        for (i = 0; i < m->len; i++)
            trace(" %02x", m->buf[i]);
        trace("\n");
        if (m->addr == 0x68) {
            if (g_bank == 0 && m->buf[0] == 0x7d) {
                for (i = 1; i < m->len; i++)
                    g_mem[(g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++] = m->buf[i];
            } else if (m->buf[0] == 0x7f)
                g_bank = m->buf[1] ? 1 : 0;
            else
                g_regs[g_bank][m->buf[0]] = m->buf[1];
        }
        return 0;
    }
    trace("R %02x: %02x %u\n", m->addr, m[0].buf[0], (unsigned)m[1].len);
    if (g_mag_test && m[0].addr == 0x0c) {
        if (m[0].buf[0] == 0x10 && m[1].len == 1) {
            m[1].buf[0] = g_mag_status;
            return 0;
        }
        if (m[0].buf[0] == 0x11 && m[1].len == sizeof(g_mag_frame)) {
            memcpy(m[1].buf, g_mag_frame, sizeof(g_mag_frame));
            return 0;
        }
        abort();
    }
    memset(m[1].buf, 0, m[1].len);
    for (i = 0; i < m[1].len; i++) {
        uint8_t reg = (uint8_t)(m[0].buf[0] + i);
        if (m[0].addr == 0x68 && g_bank == 0 && m[0].buf[0] == 0x7d) {
            int addr = (g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++;
            m[1].buf[i] = g_mem[addr] ^ (addr == g_bad_mem ? 0xff : 0);
        }
        else if (m[0].addr == 0x68)
            m[1].buf[i] = (g_bank == 0 && reg == 0) ? g_who : g_regs[g_bank][reg];
        else if (m[0].addr == 0x0c)
            m[1].buf[i] = i == 0 ? 0x48 : 0x04;
        else if (m[0].addr == 0x5c)
            m[1].buf[i] = (reg & 0x7f) == 0x0f ? 0xb9 : 0;
        else
            m[1].buf[i] = (reg & 0x1f) == 0x12 ? 0x39 : 0;
    }
    return 0;
}

static int64_t g_now = 1000000000LL;
static int64_t g_last_delta;
static int g_waits;
static void (*g_on_wait)(void);

static int fake_clock_gettime(clockid_t id, struct timespec *ts)
{
    (void)id;
    ts->tv_sec = g_now / 1000000000LL;
    ts->tv_nsec = g_now % 1000000000LL;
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
    if (fd != 2000 || n < 1)
        return -1;
    memcpy(buf, "1", 1);
    return 1;
}

static int fake_close(int fd)
{
    (void)fd;
    return 0;
}

/* The volatile step total; "" is unset. Only for an active step counter. */
static char g_total_prop[92];
static int g_total_sets;

static void total_name(const char *name)
{
    if (strcmp(name, "vendor.sensors.talkman.steps_total") != 0 ||
        (strcmp(g_prop, "1") != 0 && strcmp(g_prop, "true") != 0))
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

#include HAL_SRC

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

static void mag_sample(uint8_t ready, uint8_t overflow, int16_t x,
                       int16_t y, int16_t z, int event, int status)
{
    sensors_event_t ev = {0};
    uint16_t axes[] = { (uint16_t)x, (uint16_t)y, (uint16_t)z };
    g_mag_status = ready;
    for (unsigned i = 0; i < 3; i++) {
        g_mag_frame[2*i] = axes[i] & 0xff;
        g_mag_frame[2*i + 1] = axes[i] >> 8;
    }
    g_mag_frame[7] = overflow;
    CHECK(ak_read(&ev) == event);
    if (event) {
        CHECK(ev.type == SENSOR_TYPE_MAGNETIC_FIELD && ev.sensor == HANDLE_MAG);
        CHECK(ev.magnetic.x == x * AK_SCALE_UT);
        CHECK(ev.magnetic.y == y * AK_SCALE_UT);
        CHECK(ev.magnetic.z == z * AK_SCALE_UT);
        CHECK(ev.magnetic.status == status);
    }
}

static void scenario_mag_status(void)
{
    g_mag_test = 1;
    mag_sample(1, 0, 0, 0, 0, 1, SENSOR_STATUS_UNRELIABLE);
    mag_sample(1, 0, -267, 0, 0, 1, SENSOR_STATUS_ACCURACY_LOW);
    mag_sample(1, 0, 0, -32768, 0, 1, SENSOR_STATUS_ACCURACY_LOW);
    mag_sample(1, 0, 0, 0, 32767, 1, SENSOR_STATUS_ACCURACY_LOW);
    mag_sample(1, 0, -32768, 32767, -1, 1, SENSOR_STATUS_ACCURACY_LOW);
    mag_sample(0, 0, 1, 2, 3, 0, 0);
    mag_sample(1, 8, 1, 2, 3, 0, 0);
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

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    if (strcmp(argv[1], "trace") == 0) {
        g_prop = argc > 2 ? argv[2] : "";
#ifndef REAL_TS
        g_load_rc = argc > 3 ? -ENOENT : 0;
#endif
        scenario_trace();
        return 0;
    }
#ifndef BASELINE
    static const struct { const char *name; void (*fn)(void); } t[] = {
#ifdef REAL_TS
        { "accel_first_real", scenario_accel_first_real },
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
        { "no_imu", scenario_no_imu }, { "modes", scenario_modes },
        { "events", scenario_events }, { "mag_status", scenario_mag_status }, { "start_failure", scenario_start_failure },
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
