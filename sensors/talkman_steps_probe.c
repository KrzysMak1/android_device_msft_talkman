/*
 * Manual test tool for the Talkman step counter. Run as root with the Android
 * framework stopped ("adb shell stop"), so that nothing else drives the chip.
 * See README.md.
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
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
};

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

static int usage(void)
{
    fprintf(stderr,
            "usage: talkman-steps-probe [--force] <command> [image]\n"
            "  info   read the chip registers\n"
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
    uint8_t who = 0;
    int force = 0, arg = 1, rc;

    if (arg < argc && strcmp(argv[arg], "--force") == 0) {
        force = 1;
        arg++;
    }
    if (arg >= argc || argc - arg > 2)
        return usage();
    cmd = argv[arg++];
    if (arg < argc)
        path = argv[arg];
    if (strcmp(cmd, "info") && strcmp(cmd, "start") && strcmp(cmd, "read") &&
        strcmp(cmd, "watch") && strcmp(cmd, "stop") && strcmp(cmd, "sleep"))
        return usage();

    g_fd = open(I2C_PATH, O_RDWR | O_CLOEXEC);
    if (g_fd < 0)
        return fail(EXIT_BUS, "open " I2C_PATH, -errno);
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
