/*
 * Manual test tool for the Talkman step counter. Run as root with the Android
 * framework stopped ("adb shell stop"), so that nothing else drives the chip.
 * Start with the "test" command: it saves the chip registers first and puts
 * them back at the end, also after an error or Ctrl-C. See README.md.
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include "talkman_steps.h"

#define I2C_PATH "/dev/i2c-4"
#define IMU_ADDR 0x68
#define REG_WHO 0x00
#define REG_USER_CTRL 0x03
#define REG_LP_CONFIG 0x05
#define REG_PWR_MGMT_1 0x06
#define REG_PWR_MGMT_2 0x07
#define REG_ACCEL_XOUT_H 0x2d
#define REG_GYRO_XOUT_H 0x33
#define REG_BANK_SEL 0x7f
#define WHO_TALKMAN 0xab
#define USER_CTRL_DMP_EN 0x80

enum {
    EXIT_OK = 0,
    EXIT_USAGE = 1,
    EXIT_BUS = 2,
    EXIT_CHIP = 3,
    EXIT_FRAMEWORK = 4,
    EXIT_IMAGE = 5,
    EXIT_COUNTER = 6,
    EXIT_RESTORE = 7,  /* STOP: full power-off before anything else */
    EXIT_NO_STEPS = 8,
    EXIT_MOTION = 9,   /* accelerometer or gyroscope wrong while counting */
    EXIT_INTERRUPTED = 10, /* restored, but the test was cut short */
    EXIT_BUSY = 11,    /* another probe is running */
};

#define TEST_SECONDS 60

/*
 * Every register that the chip reset or talkman_steps.c can change, and that
 * can be written back. Bank, then register. USER_CTRL and PWR_MGMT_1 are
 * restored separately, the last one at the very end.
 */
static const struct { uint8_t bank, reg; } g_saved_regs[] = {
    { 0, 0x05 }, { 0, 0x07 }, { 0, 0x0f }, { 0, 0x10 }, { 0, 0x11 },
    { 0, 0x12 }, { 0, 0x13 }, { 0, 0x66 }, { 0, 0x67 }, { 0, 0x69 },
    { 0, 0x76 },
    { 1, 0x14 }, { 1, 0x15 }, { 1, 0x17 }, { 1, 0x18 }, { 1, 0x1a },
    { 1, 0x1b },
    { 2, 0x00 }, { 2, 0x01 }, { 2, 0x02 }, { 2, 0x03 }, { 2, 0x04 },
    { 2, 0x05 }, { 2, 0x06 }, { 2, 0x07 }, { 2, 0x08 }, { 2, 0x09 },
    { 2, 0x10 }, { 2, 0x11 }, { 2, 0x12 }, { 2, 0x13 }, { 2, 0x14 },
    { 2, 0x15 }, { 2, 0x50 }, { 2, 0x51 }, { 2, 0x52 }, { 2, 0x53 },
    { 3, 0x00 }, { 3, 0x01 }, { 3, 0x02 },
};
#define N_SAVED (sizeof(g_saved_regs) / sizeof(g_saved_regs[0]))

struct snapshot {
    uint8_t user_ctrl, pwr1;
    uint8_t value[N_SAVED];
};

static volatile sig_atomic_t g_interrupted;

static int g_fd = -1;
static struct ts_dev g_dev;

static int bus_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len)
{
    uint8_t buf[1 + 256];
    struct i2c_msg msg = { .addr = IMU_ADDR, .flags = 0, .buf = buf };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = &msg, .nmsgs = 1 };
    (void)ctx;
    if (len > sizeof(buf) - 1)
        return -EINVAL;
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    msg.len = (uint16_t)(len + 1);
    return ioctl(g_fd, I2C_RDWR, &xfer) < 0 ? -errno : 0;
}

static int bus_read(void *ctx, uint8_t reg, uint8_t *data, size_t len)
{
    struct i2c_msg msgs[2] = {
        { .addr = IMU_ADDR, .flags = 0, .len = 1, .buf = &reg },
        { .addr = IMU_ADDR, .flags = I2C_M_RD, .buf = data },
    };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
    (void)ctx;
    if (len > UINT16_MAX)
        return -EINVAL;
    msgs[1].len = (uint16_t)len;
    return ioctl(g_fd, I2C_RDWR, &xfer) < 0 ? -errno : 0;
}

static void bus_sleep_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    usleep(ms * 1000);
}

static int fail(int code, const char *what, int rc)
{
    fprintf(stderr, "%s failed: %s\n", what, strerror(-rc));
    return code;
}

static int read_reg(uint8_t reg, uint8_t *val)
{
    return bus_read(NULL, reg, val, 1);
}

static int select_bank0(void)
{
    uint8_t bank = 0;
    return bus_write(NULL, REG_BANK_SEL, &bank, 1);
}

static int info(void)
{
    static const struct { const char *name; uint8_t reg; } regs[] = {
        { "WHO_AM_I", REG_WHO },
        { "PWR_MGMT_1", REG_PWR_MGMT_1 },
        { "PWR_MGMT_2", REG_PWR_MGMT_2 },
        { "USER_CTRL", REG_USER_CTRL },
        { "LP_CONFIG", REG_LP_CONFIG },
    };
    unsigned i;
    int rc = select_bank0();

    if (rc != 0)
        return fail(EXIT_BUS, "bank select", rc);
    for (i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        uint8_t val = 0;
        rc = read_reg(regs[i].reg, &val);
        if (rc != 0)
            return fail(EXIT_BUS, regs[i].name, rc);
        printf("%-10s (0x%02x) = 0x%02x\n", regs[i].name, regs[i].reg, val);
    }
    return EXIT_OK;
}

static int load_image(const char *path)
{
    int rc = ts_load_image_file(&g_dev, path);
    if (rc != 0) {
        fprintf(stderr, "program file %s: %s\n", path, strerror(-rc));
        return EXIT_IMAGE;
    }
    return EXIT_OK;
}

/* Start in steps-only mode. A counter that already runs is adopted. */
static int start(const char *path)
{
    uint8_t ctrl = 0;
    int rc = read_reg(REG_USER_CTRL, &ctrl);

    if (rc != 0)
        return fail(EXIT_BUS, "USER_CTRL", rc);
    rc = load_image(path);
    if (rc != EXIT_OK)
        return rc;
    printf("DMP was %s\n", ctrl & USER_CTRL_DMP_EN ? "running" : "not running");
    rc = ts_start(&g_dev, TS_MODE_STEPS_ONLY);
    if (rc != 0)
        return fail(EXIT_COUNTER, "load and verify / start", rc);
    printf("load and verify ok, counting in steps-only mode\n");
    return EXIT_OK;
}

static double seconds(clockid_t id)
{
    struct timespec ts;
    clock_gettime(id, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int print_count(void)
{
    uint64_t steps = 0;
    int rc = ts_read(&g_dev, &steps);

    if (rc != 0)
        return fail(EXIT_COUNTER, "read", rc);
    printf("steps=%llu boottime=%.1f monotonic=%.1f\n",
           (unsigned long long)steps, seconds(CLOCK_BOOTTIME),
           seconds(CLOCK_MONOTONIC));
    fflush(stdout);
    return EXIT_OK;
}

static void on_signal(int sig)
{
    (void)sig;
    g_interrupted = 1;
}

static int write_reg(uint8_t reg, uint8_t val)
{
    return bus_write(NULL, reg, &val, 1);
}

static int select_bank(uint8_t bank)
{
    return write_reg(REG_BANK_SEL, (uint8_t)(bank << 4));
}

/* Ends in bank 0. */
static int take_snapshot(struct snapshot *snap)
{
    unsigned i;
    int rc = select_bank(0);

    if (rc == 0)
        rc = read_reg(REG_USER_CTRL, &snap->user_ctrl);
    if (rc == 0)
        rc = read_reg(REG_PWR_MGMT_1, &snap->pwr1);
    for (i = 0; rc == 0 && i < N_SAVED; i++) {
        rc = select_bank(g_saved_regs[i].bank);
        if (rc == 0)
            rc = read_reg(g_saved_regs[i].reg, &snap->value[i]);
    }
    if (select_bank(0) != 0 && rc == 0)
        rc = -EIO;
    return rc;
}

/* Write everything back and read it again. Returns the number of problems. */
static int restore_snapshot(const struct snapshot *snap)
{
    struct snapshot now;
    unsigned i;
    int bad = 0;

    bad += select_bank(0) != 0;
    bad += write_reg(REG_USER_CTRL, 0) != 0;
    bad += write_reg(REG_PWR_MGMT_1, 0x01) != 0; /* awake to write the rest */
    usleep(50000);
    for (i = 0; i < N_SAVED; i++) {
        bad += select_bank(g_saved_regs[i].bank) != 0
            || write_reg(g_saved_regs[i].reg, snap->value[i]) != 0;
    }
    bad += select_bank(0) != 0;
    bad += write_reg(REG_USER_CTRL, snap->user_ctrl) != 0;
    bad += write_reg(REG_PWR_MGMT_1, snap->pwr1) != 0;

    if (take_snapshot(&now) != 0) {
        fprintf(stderr, "restore: cannot read the chip back\n");
        return bad + 1;
    }
    if (now.user_ctrl != snap->user_ctrl || now.pwr1 != snap->pwr1) {
        fprintf(stderr, "restore: USER_CTRL %02x/%02x PWR_MGMT_1 %02x/%02x\n",
                now.user_ctrl, snap->user_ctrl, now.pwr1, snap->pwr1);
        bad++;
    }
    for (i = 0; i < N_SAVED; i++) {
        if (now.value[i] != snap->value[i]) {
            fprintf(stderr, "restore: bank %u reg 0x%02x is %02x, was %02x\n",
                    g_saved_regs[i].bank, g_saved_regs[i].reg, now.value[i],
                    snap->value[i]);
            bad++;
        }
    }
    return bad;
}

static int read_axes(uint8_t reg, float scale, float out[3])
{
    uint8_t raw[6];
    int i, rc = select_bank(0);

    if (rc == 0)
        rc = bus_read(NULL, reg, raw, sizeof(raw));
    if (rc != 0)
        return rc;
    for (i = 0; i < 3; i++)
        out[i] = (int16_t)((raw[2 * i] << 8) | raw[2 * i + 1]) / scale;
    return 0;
}

/* Accelerometer and gyroscope while the DMP counts, with the phone at rest. */
static int check_motion_data(void)
{
    float a[3], g[3], norm;
    int rc = ts_start(&g_dev, TS_MODE_SHARED_GYRO);

    if (rc != 0)
        return fail(EXIT_COUNTER, "switch to shared mode", rc);
    usleep(500000);
    rc = read_axes(REG_ACCEL_XOUT_H, 16384.0f, a);
    if (rc == 0)
        rc = read_axes(REG_GYRO_XOUT_H, TS_GYRO_LSB_PER_DPS, g);
    if (rc != 0)
        return fail(EXIT_BUS, "read accel/gyro", rc);
    norm = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
    printf("accel g = %.2f %.2f %.2f  gyro dps = %.1f %.1f %.1f\n",
           a[0], a[1], a[2], g[0], g[1], g[2]);
    if (norm < 0.8f * 0.8f || norm > 1.2f * 1.2f
            || g[0] > 30 || g[0] < -30 || g[1] > 30 || g[1] < -30
            || g[2] > 30 || g[2] < -30) {
        fprintf(stderr, "accel or gyro wrong (was the phone at rest?)\n");
        return EXIT_MOTION;
    }
    rc = ts_start(&g_dev, TS_MODE_STEPS_ONLY);
    if (rc != 0)
        return fail(EXIT_COUNTER, "switch back to steps-only", rc);
    return EXIT_OK;
}

static int run_test(const char *path, int seconds_to_walk)
{
    struct snapshot snap;
    uint64_t first = 0, steps = 0, previous = 0;
    int i, result, rc;

    rc = load_image(path);
    if (rc != EXIT_OK)
        return rc;
    rc = take_snapshot(&snap);
    if (rc != 0)
        return fail(EXIT_BUS, "save registers", rc);
    printf("saved: USER_CTRL=%02x PWR_MGMT_1=%02x%s\n", snap.user_ctrl,
           snap.pwr1, snap.user_ctrl & USER_CTRL_DMP_EN
           ? " (a DMP was already running)" : "");
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    /* Under nohup (walking without the cable) a hang-up stays ignored. */
    if (signal(SIGHUP, on_signal) == SIG_IGN)
        signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    printf("keep the phone still...\n");
    fflush(stdout);
    rc = ts_start(&g_dev, TS_MODE_STEPS_ONLY);
    result = rc ? fail(EXIT_COUNTER, "load and verify / start", rc) : EXIT_OK;
    if (result == EXIT_OK) {
        printf("load and verify ok\n");
        sleep(2);
        result = check_motion_data();
    }
    if (result == EXIT_OK && (rc = ts_read(&g_dev, &first)) != 0)
        result = fail(EXIT_COUNTER, "read", rc);
    if (result == EXIT_OK) {
        printf("now walk for %d seconds with the phone in a pocket\n",
               seconds_to_walk);
        fflush(stdout);
    }
    previous = first;
    for (i = 0; result == EXIT_OK && i < seconds_to_walk && !g_interrupted; i++) {
        sleep(1);
        rc = ts_read(&g_dev, &steps);
        if (rc != 0) {
            result = fail(EXIT_COUNTER, "read", rc);
        } else if (steps < previous) {
            fprintf(stderr, "count went backwards\n");
            result = EXIT_COUNTER;
        } else {
            previous = steps;
            printf("t=%3d s steps=%llu\n", i + 1,
                   (unsigned long long)(steps - first));
            fflush(stdout);
        }
    }
    if (result == EXIT_OK && (rc = ts_stop(&g_dev)) != 0)
        result = fail(EXIT_COUNTER, "stop", rc);

    if (restore_snapshot(&snap) != 0) {
        fprintf(stderr, "STOP: the sensor was not restored. Power the phone off completely "
                        "and take the battery out.\n");
        return EXIT_RESTORE;
    }
    printf("registers restored\n");
    if (result != EXIT_OK)
        return result;
    if (g_interrupted) {
        printf("interrupted: not a result, repeat the test\n");
        return EXIT_INTERRUPTED;
    }
    if (previous == first) {
        printf("FAIL: no steps counted\n");
        return EXIT_NO_STEPS;
    }
    printf("PASS: %llu steps counted\n", (unsigned long long)(previous - first));
    return EXIT_OK;
}

static int usage(void)
{
    fprintf(stderr,
            "usage: talkman-steps-probe [--force] <command> [image]\n"
            "  info   read the chip registers\n"
            "  test [seconds]  first step: load, count, restore (default 60)\n"
            "  start  load the program and count steps\n"
            "  read   print the count (starts the counter if needed)\n"
            "  watch  print the count every second\n"
            "  stop   stop the counter\n"
            "  sleep  put the motion sensor to sleep\n"
            "default image: %s\n", TS_IMAGE_PATH);
    return EXIT_USAGE;
}

int main(int argc, char **argv)
{
    static const struct ts_bus bus = {
        .write = bus_write,
        .read = bus_read,
        .sleep_ms = bus_sleep_ms,
    };
    char zygote[PROP_VALUE_MAX] = "";
    const char *cmd, *path = TS_IMAGE_PATH;
    int walk = TEST_SECONDS;
    uint8_t who = 0;
    int force = 0, arg = 1, rc;

    if (arg < argc && strcmp(argv[arg], "--force") == 0) {
        force = 1;
        arg++;
    }
    if (arg >= argc || argc - arg > 3)
        return usage();
    cmd = argv[arg++];
    if (strcmp(cmd, "test") == 0 && arg < argc) {
        char *end = NULL;
        long n = strtol(argv[arg], &end, 10);
        if (end != argv[arg] && *end == '\0') {
            if (n < 1 || n > 3600)
                return usage();
            walk = (int)n;
            arg++;
        }
    }
    if (argc - arg > 1)
        return usage();
    if (arg < argc)
        path = argv[arg];
    if (strcmp(cmd, "info") && strcmp(cmd, "test") && strcmp(cmd, "start") &&
        strcmp(cmd, "read") &&
        strcmp(cmd, "watch") && strcmp(cmd, "stop") && strcmp(cmd, "sleep"))
        return usage();

    g_fd = open(I2C_PATH, O_RDWR | O_CLOEXEC);
    if (g_fd < 0)
        return fail(EXIT_BUS, "open " I2C_PATH, -errno);
    /* Two probes would switch register banks under each other. */
    if (flock(g_fd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "another talkman-steps-probe is running\n");
        return EXIT_BUSY;
    }
    if (strcmp(cmd, "info") == 0)
        return info();

    __system_property_get("init.svc.zygote", zygote);
    if (!force && strcmp(zygote, "running") == 0) {
        fprintf(stderr, "Android is running: run \"stop\" first, or use --force\n");
        return EXIT_FRAMEWORK;
    }
    rc = select_bank0();
    if (rc == 0)
        rc = read_reg(REG_WHO, &who);
    if (rc != 0)
        return fail(EXIT_BUS, "WHO_AM_I", rc);
    if (who != WHO_TALKMAN) {
        fprintf(stderr, "WHO_AM_I is 0x%02x, not 0xab: refusing\n", who);
        return EXIT_CHIP;
    }

    ts_init(&g_dev, &bus);
    if (strcmp(cmd, "test") == 0)
        return run_test(path, walk);
    if (strcmp(cmd, "stop") == 0) {
        rc = ts_stop(&g_dev);
        return rc ? fail(EXIT_COUNTER, "stop", rc) : EXIT_OK;
    }
    if (strcmp(cmd, "sleep") == 0) {
        rc = ts_imu_sleep(&g_dev);
        return rc ? fail(EXIT_COUNTER, "sleep", rc) : EXIT_OK;
    }
    rc = start(path);
    if (rc != EXIT_OK || strcmp(cmd, "start") == 0)
        return rc;
    rc = print_count();
    while (rc == EXIT_OK && strcmp(cmd, "watch") == 0) {
        sleep(1);
        rc = print_count();
    }
    return rc;
}
