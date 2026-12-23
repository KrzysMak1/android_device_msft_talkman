/*
 * Host test of "talkman-steps-probe test": a fake chip behind the real tool and
 * the real talkman_steps.c. Checks the STOP conditions and that the registers
 * are put back, also after bus errors and Ctrl-C.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "talkman_steps.h"

#define CHECK(x) do { \
        if (!(x)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1); \
        } \
    } while (0)

static uint8_t g_regs[4][128];
static uint8_t g_mem[65536];
static uint8_t g_bank;
static uint8_t image[TS_IMAGE_SIZE];
static char image_path[] = "/tmp/probe_image_XXXXXX";

static int g_xfers, g_fail_at;
static int g_steps_per_second = 2;
static int g_interrupt_after = -1; /* seconds */
static int g_seconds;
static const char *g_zygote = "stopped";
static uint8_t g_accel_z_high = 0x40; /* 1 g */

static void chip_defaults(void)
{
    memset(g_regs, 0, sizeof(g_regs));
    memset(g_mem, 0, sizeof(g_mem));
    g_regs[0][0x00] = 0xab;
    g_regs[0][0x06] = 0x41;
    g_bank = 0;
}

static uint32_t count(void)
{
    return ((uint32_t)g_mem[0x360] << 24) | ((uint32_t)g_mem[0x361] << 16)
         | ((uint32_t)g_mem[0x362] << 8) | g_mem[0x363];
}

static void add_steps(unsigned n)
{
    uint32_t v = count() + n;

    g_mem[0x360] = (uint8_t)(v >> 24);
    g_mem[0x361] = (uint8_t)(v >> 16);
    g_mem[0x362] = (uint8_t)(v >> 8);
    g_mem[0x363] = (uint8_t)v;
}

static void store(uint8_t reg, uint8_t v)
{
    if (reg == 0x7f) {
        g_bank = v >> 4;
        return;
    }
    if (g_bank == 0 && reg == 0x06 && (v & 0x80)) {
        chip_defaults();
        return;
    }
    g_regs[g_bank][reg] = v;
}

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    struct i2c_rdwr_ioctl_data *x = arg;
    struct i2c_msg *m = x->msgs;
    unsigned i;

    (void)fd;
    CHECK(req == I2C_RDWR && m[0].addr == 0x68);
    if (++g_xfers == g_fail_at) {
        errno = EIO;
        return -1;
    }
    if (x->nmsgs == 1) {
        for (i = 1; i < m->len; i++) {
            if (g_bank == 0 && m->buf[0] == 0x7d)
                g_mem[(g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++] = m->buf[i];
            else
                store((uint8_t)(m->buf[0] + i - 1), m->buf[i]);
        }
        return 0;
    }
    for (i = 0; i < m[1].len; i++) {
        uint8_t reg = (uint8_t)(m[0].buf[0] + i);

        if (g_bank == 0 && m[0].buf[0] == 0x7d)
            m[1].buf[i] = g_mem[(g_regs[0][0x7e] << 8) | g_regs[0][0x7c]++];
        else if (g_bank == 0 && reg == 0x31) /* ACCEL_ZOUT_H */
            m[1].buf[i] = g_accel_z_high;
        else
            m[1].buf[i] = g_regs[g_bank][reg];
    }
    return 0;
}

static unsigned fake_sleep(unsigned s)
{
    g_seconds += (int)s;
    add_steps((unsigned)g_steps_per_second * s);
    if (g_interrupt_after >= 0 && g_seconds >= g_interrupt_after) {
        g_interrupt_after = -1;
        raise(SIGINT);
    }
    return 0;
}

static int fake_usleep(useconds_t us)
{
    (void)us;
    return 0;
}

static int g_locked_elsewhere;

static int fake_flock(int fd, int op)
{
    (void)fd;
    (void)op;
    if (!g_locked_elsewhere)
        return 0;
    errno = EWOULDBLOCK;
    return -1;
}

static int fake_open(const char *path, int flags, ...)
{
    (void)path;
    (void)flags;
    return 100;
}

int __system_property_get(const char *name, char *value)
{
    (void)name;
    strcpy(value, g_zygote);
    return (int)strlen(value);
}

#define flock(fd, op) fake_flock(fd, op) /* sys/file.h is included above */
#define ioctl fake_ioctl
#define open fake_open
#define sleep fake_sleep
#define usleep fake_usleep
#define main probe_main
#include "../talkman_steps_probe.c"
#undef main
#undef open

static int run(const char *cmd, const char *seconds)
{
    char a0[] = "probe", a1[16], a2[16], a3[64];
    char *argv[] = { a0, a1, a2, a3, NULL };

    snprintf(a1, sizeof(a1), "%s", cmd);
    snprintf(a2, sizeof(a2), "%s", seconds);
    snprintf(a3, sizeof(a3), "%s", image_path);
    g_xfers = 0;
    g_seconds = 0;
    g_interrupted = 0;
    return probe_main(4, argv);
}

/* The state after a boot of the HAL without the counter. */
static void boot_state(void)
{
    chip_defaults();
    g_regs[0][0x06] = 0x01;
    g_regs[0][0x0f] = 0x02;
    g_regs[1][0x14] = 0x5a; /* accel offset */
    g_regs[2][0x01] = 0x07;
    g_regs[2][0x14] = 0x01;
}

static uint8_t before[4][128];

static void save(void)
{
    memcpy(before, g_regs, sizeof(before));
}

static int restored(void)
{
    unsigned i;

    if (g_regs[0][0x03] != before[0][0x03] || g_regs[0][0x06] != before[0][0x06])
        return 0;
    for (i = 0; i < N_SAVED; i++) {
        uint8_t b = g_saved_regs[i].bank, r = g_saved_regs[i].reg;
        if (g_regs[b][r] != before[b][r])
            return 0;
    }
    return 1;
}

static void make_image(void)
{
    static const uint8_t head[4] = { 0xd8, 0xdc, 0xb8, 0xb0 };
    FILE *f;
    int fd;

    memset(image, 0x11, sizeof(image));
    memset(image + 0x1e0, 0, 4);
    image[0x1e0] = 0x02;
    memset(image + 0x4f4, 0, 4);
    image[0x4f5] = 0x08;
    memset(image + 0x360, 0, 4);
    memcpy(image + 0x8d0, head, 4);
    fd = mkstemp(image_path);
    CHECK(fd >= 0);
    close(fd);
    f = fopen(image_path, "wb");
    CHECK(f && fwrite(image, 1, sizeof(image), f) == sizeof(image));
    CHECK(fclose(f) == 0);
}

int main(void)
{
    int total, k, rc, restore_failures = 0;

    CHECK(freopen("/dev/null", "w", stdout) != NULL);
    make_image();

    boot_state(); save();
    CHECK(run("test", "5") == EXIT_OK && restored());
    total = g_xfers;
    fprintf(stderr, "ok pass with steps, registers restored (%d transfers)\n",
            total);

    boot_state(); save(); g_steps_per_second = 0;
    CHECK(run("test", "5") == EXIT_NO_STEPS && restored());
    g_steps_per_second = 2;
    fprintf(stderr, "ok no steps reported\n");

    boot_state(); save(); g_accel_z_high = 0;
    CHECK(run("test", "5") == EXIT_MOTION && restored());
    g_accel_z_high = 0x40;
    fprintf(stderr, "ok wrong accelerometer data stops the test\n");

    boot_state(); save(); g_interrupt_after = 4;
    rc = run("test", "3600");
    CHECK(rc == 10 /* EXIT_INTERRUPTED */ && restored());
    CHECK(g_seconds < 20);
    fprintf(stderr, "ok Ctrl-C restores\n");

    boot_state(); save(); g_locked_elsewhere = 1;
    CHECK(run("test", "5") == 11 /* EXIT_BUSY */ && g_xfers == 0 && restored());
    g_locked_elsewhere = 0;
    fprintf(stderr, "ok second probe refused\n");

    boot_state(); save(); signal(SIGHUP, SIG_IGN);
    CHECK(run("test", "5") == EXIT_OK && restored());
    CHECK(signal(SIGHUP, SIG_DFL) == SIG_IGN);
    fprintf(stderr, "ok hang-up stays ignored under nohup\n");

    boot_state(); save(); g_regs[0][0x00] = 0x68; before[0][0x00] = 0x68;
    CHECK(run("test", "5") == EXIT_CHIP && restored() && g_xfers <= 3);
    fprintf(stderr, "ok wrong chip refused without writes\n");

    boot_state(); save(); g_zygote = "running";
    CHECK(run("test", "5") == EXIT_FRAMEWORK && g_xfers == 0 && restored());
    g_zygote = "stopped";
    fprintf(stderr, "ok framework running refused\n");

    /*
     * One failing transfer at every place. Either the registers are back, or
     * the tool says STOP (EXIT_RESTORE). It never passes silently.
     */
    for (k = 1; k <= total; k++) {
        boot_state(); save();
        g_fail_at = k;
        rc = run("test", "5");
        g_fail_at = 0;
        if (rc == EXIT_RESTORE) {
            restore_failures++;
        } else if (!restored()) {
            fprintf(stderr, "FAIL transfer %d: exit %d, not restored\n", k, rc);
            return 1;
        }
    }
    fprintf(stderr, "ok single bus error at any of %d transfers: restored, "
            "or STOP (%d times)\n", total, restore_failures);
    unlink(image_path);
    fprintf(stderr, "all probe tests passed\n");
    return 0;
}
