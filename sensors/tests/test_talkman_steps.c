/*
 * Host tests of talkman_steps.c with a fake chip. The program image here is
 * made up; it only passes the sanity rules.
 */

#include "talkman_steps.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { \
        if (!(x)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1); \
        } \
    } while (0)

struct chip {
    uint8_t reg0[128];
    uint8_t reg2[128];
    uint8_t mem[65536];
    uint8_t bank;
    unsigned need_sleep; /* ms still to wait before the next access */
    int after_reset;
    /* statistics and faults */
    int count;           /* bus transactions so far */
    int fail_at;         /* 1-based transaction to fail, 0: never */
    int fail_applied;    /* a failed write still reaches the chip */
    int failed;
    int resets;
    int bad_byte;        /* memory address that reads wrong, -1: none */
};

static struct chip chip;
static uint8_t image[TS_IMAGE_SIZE];
static char image_path[] = "/tmp/ts_image_XXXXXX";

static void chip_reset(void)
{
    memset(chip.reg0, 0, sizeof(chip.reg0));
    memset(chip.reg2, 0, sizeof(chip.reg2));
    memset(chip.mem, 0, sizeof(chip.mem));
    chip.reg0[0x00] = 0xab;
    chip.reg0[0x06] = 0x41;
    chip.bank = 0;
}

static void chip_new(void)
{
    memset(&chip, 0, sizeof(chip));
    chip.bad_byte = -1;
    chip_reset();
}

static void set_count(uint32_t v)
{
    chip.mem[0x360] = (uint8_t)(v >> 24);
    chip.mem[0x361] = (uint8_t)(v >> 16);
    chip.mem[0x362] = (uint8_t)(v >> 8);
    chip.mem[0x363] = (uint8_t)v;
}

static int fault(void)
{
    CHECK(chip.need_sleep == 0);
    if (++chip.count != chip.fail_at)
        return 0;
    chip.failed = 1;
    return 1;
}

/* One access to DMP memory. Returns the address of the first byte. */
static uint32_t mem_access(size_t len)
{
    uint32_t addr = ((uint32_t)chip.reg0[0x7e] << 8) | chip.reg0[0x7c];

    CHECK(!(chip.reg0[0x06] & 0x60)); /* no SLEEP, no LP_EN */
    CHECK(len >= 1 && len <= 64);
    CHECK(chip.reg0[0x7c] + len <= 256);
    chip.reg0[0x7c] = (uint8_t)(chip.reg0[0x7c] + len);
    return addr;
}

static void reg_store(uint8_t reg, uint8_t v)
{
    if (reg == 0x7f) {
        CHECK(v == 0x00 || v == 0x20);
        chip.bank = v;
        return;
    }
    if (chip.bank == 0x20) {
        chip.reg2[reg] = v;
        return;
    }
    if (reg == 0x06 && (v & 0x80)) {
        chip_reset();
        chip.resets++;
        chip.need_sleep = 100;
        chip.after_reset = 1;
        return;
    }
    if (reg == 0x06 && chip.after_reset) {
        chip.need_sleep = 100;
        chip.after_reset = 0;
    }
    if (reg == 0x03 && (v & 0x80)) {
        CHECK(chip.reg2[0x50] == 0x08 && chip.reg2[0x51] == 0xd0);
        CHECK(memcmp(chip.mem + 0x8d0, image + 0x8d0,
                     TS_IMAGE_SIZE - 0x8d0) == 0);
    }
    chip.reg0[reg] = v;
}

static int fake_write(void *ctx, uint8_t reg, const uint8_t *buf, size_t len)
{
    int bad = fault();
    size_t i;

    (void)ctx;
    if (bad && !chip.fail_applied)
        return -EIO;
    if (chip.bank == 0 && reg == 0x7d) {
        uint32_t addr = mem_access(len);

        /* Below 0x90 only these words may ever be written. */
        if (addr < 0x90)
            CHECK(len == 2 && (addr == 0x40 || addr == 0x42
                               || addr == 0x4e || addr == 0x8a));
        memcpy(chip.mem + addr, buf, len);
    } else {
        for (i = 0; i < len; i++)
            reg_store((uint8_t)(reg + i), buf[i]);
    }
    return bad ? -EIO : 0;
}

static int fake_read(void *ctx, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    if (fault()) {
        memset(buf, 0xa5, len); /* garbage must never be used */
        return -EIO;
    }
    if (chip.bank == 0 && reg == 0x7d) {
        uint32_t addr = mem_access(len);

        memcpy(buf, chip.mem + addr, len);
        if (chip.bad_byte >= (int)addr && chip.bad_byte < (int)(addr + len))
            buf[chip.bad_byte - (int)addr] ^= 1;
    } else {
        CHECK(reg + len <= 128);
        memcpy(buf, (chip.bank ? chip.reg2 : chip.reg0) + reg, len);
    }
    return 0;
}

static void fake_sleep(void *ctx, unsigned ms)
{
    (void)ctx;
    chip.need_sleep = ms >= chip.need_sleep ? 0 : chip.need_sleep - ms;
}

static const struct ts_bus bus = { fake_write, fake_read, fake_sleep, NULL };

static void write_file(const uint8_t *data, size_t len)
{
    FILE *f = fopen(image_path, "wb");

    CHECK(f != NULL);
    CHECK(fwrite(data, 1, len, f) == len);
    CHECK(fclose(f) == 0);
}

static void make_image(void)
{
    static const uint8_t head[4] = { 0xd8, 0xdc, 0xb8, 0xb0 };
    uint32_t x = 12345;
    int i, fd;

    for (i = 0; i < TS_IMAGE_SIZE; i++) {
        x = x * 1103515245u + 12345u;
        image[i] = (uint8_t)(x >> 16);
    }
    memset(image + 0x1e0, 0, 4);
    image[0x1e0] = 0x02;
    memset(image + 0x4f4, 0, 4);
    image[0x4f5] = 0x08;
    memset(image + 0x360, 0, 4);
    memcpy(image + 0x8d0, head, 4);

    fd = mkstemp(image_path);
    CHECK(fd >= 0);
    close(fd);
}

static void dev_new(struct ts_dev *dev)
{
    ts_init(dev, &bus);
    write_file(image, sizeof(image));
    CHECK(ts_load_image_file(dev, image_path) == 0);
}

static uint64_t steps_of(struct ts_dev *dev)
{
    uint64_t s = 0;

    CHECK(ts_read(dev, &s) == 0);
    CHECK(chip.bank == 0);
    return s;
}

static uint32_t mem32(unsigned a)
{
    return ((uint32_t)chip.mem[a] << 24) | ((uint32_t)chip.mem[a + 1] << 16)
         | ((uint32_t)chip.mem[a + 2] << 8) | chip.mem[a + 3];
}

static uint32_t mem16(unsigned a)
{
    return ((uint32_t)chip.mem[a] << 8) | chip.mem[a + 1];
}

static void check_mode(enum ts_mode mode)
{
    int low = mode == TS_MODE_STEPS_ONLY;
    int gyro = mode == TS_MODE_SHARED_GYRO;

    CHECK(chip.bank == 0);
    CHECK(chip.reg0[0x06] == (low ? 0x21 : 0x01));
    CHECK(chip.reg0[0x07] == (gyro ? 0x40 : 0x47));
    CHECK(chip.reg0[0x05] == (low ? 0x50 : 0x00));
    CHECK(chip.reg0[0x03] == 0xc0);
    CHECK(chip.reg0[0x10] == 0 && chip.reg0[0x11] == 0 && chip.reg0[0x12] == 0);
    CHECK(chip.reg0[0x66] == 0 && chip.reg0[0x67] == 0);
    CHECK(chip.reg0[0x68] == 0x1e);
    CHECK(chip.reg2[0x10] == 0);
    CHECK(chip.reg2[0x11] == (low ? 9 : 4));
    CHECK(chip.reg2[0x14] == (low ? 0x19 : 0x11));
    CHECK(chip.reg2[0x50] == 0x08 && chip.reg2[0x51] == 0xd0);
    CHECK(mem32(0x1e0) == 0x02000000);
    CHECK(mem32(0x4f4) == 0x00080000);
    CHECK(mem16(0x5e4) == 0);
    CHECK(mem32(0x3a4) == 1);
    CHECK(mem32(0x5b0) == (low ? 0x3a492492u : 0x3d27d27du));
    CHECK(mem32(0x5c0) == (low ? 0x05b6db6eu : 0x02d82d83u));
    CHECK(mem32(0x10c) == (low ? 0x01d1745du : 0x00e8ba2eu));
    CHECK(mem16(0x8a) == 2);
    CHECK(mem16(0x40) == 0);
    CHECK(mem16(0x42) == (gyro ? 0 : 0x0200));
    CHECK(mem16(0x4e) == 0x4000);
}

static void test_image_file(void)
{
    static const int bad[] = { 0x1e0, 0x4f4, 0x360, 0x8d0, 0x8d3 };
    uint8_t copy[TS_IMAGE_SIZE + 1];
    struct ts_dev dev;
    unsigned i;

    chip_new();
    ts_init(&dev, &bus);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == -EINVAL); /* no image */
    CHECK(ts_load_image_file(&dev, "/nonexistent/file") == -ENOENT);
    memcpy(copy, image, sizeof(image));
    copy[TS_IMAGE_SIZE] = 0;
    write_file(copy, TS_IMAGE_SIZE - 1);
    CHECK(ts_load_image_file(&dev, image_path) == -EINVAL);
    write_file(copy, TS_IMAGE_SIZE + 1);
    CHECK(ts_load_image_file(&dev, image_path) == -EINVAL);
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        copy[bad[i]] ^= 1;
        write_file(copy, TS_IMAGE_SIZE);
        CHECK(ts_load_image_file(&dev, image_path) == -EINVAL);
        copy[bad[i]] ^= 1;
    }
    CHECK(!dev.have_image && chip.count == 0);
    write_file(copy, TS_IMAGE_SIZE);
    CHECK(ts_load_image_file(&dev, image_path) == 0 && dev.have_image);
}

static void test_load_and_modes(void)
{
    struct ts_dev dev;
    int m;

    for (m = TS_MODE_STEPS_ONLY; m <= TS_MODE_SHARED_GYRO; m++) {
        chip_new();
        dev_new(&dev);
        CHECK(steps_of(&dev) == 0 && chip.count == 0); /* not started */
        CHECK(ts_start(&dev, (enum ts_mode)m) == 0);
        CHECK(chip.resets == 1);
        check_mode((enum ts_mode)m);
        CHECK(memcmp(chip.mem + 0x8d0, image + 0x8d0,
                     TS_IMAGE_SIZE - 0x8d0) == 0);
        CHECK(chip.mem[0x8f] == 0);
        CHECK(chip.reg2[0x01] == (m == TS_MODE_SHARED_GYRO ? 0x07 : 0));
        CHECK(steps_of(&dev) == 0);
        set_count(3);
        CHECK(steps_of(&dev) == 3);
        check_mode((enum ts_mode)m); /* LP_EN is back after the read */
    }
    CHECK(ts_start(&dev, (enum ts_mode)7) == -EINVAL);
}

static void test_verify_and_who(void)
{
    struct ts_dev dev;

    chip_new();
    dev_new(&dev);
    chip.bad_byte = 0x1000;
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == -EIO);
    CHECK(chip.bank == 0 && !dev.running && !(chip.reg0[0x03] & 0x80));

    chip_new();
    chip.reg0[0x00] = 0x70;
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == -ENODEV);
    CHECK(chip.resets == 0);
}

static void test_counting(void)
{
    struct ts_dev dev;

    chip_new();
    dev_new(&dev);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    set_count(0x01020304); /* big-endian, above 2^16 */
    CHECK(steps_of(&dev) == 0x01020304);
    set_count(0x01020304 + 10);
    CHECK(steps_of(&dev) == 0x01020304 + 10);
    set_count(5); /* the chip's counter restarted */
    CHECK(steps_of(&dev) == 0x01020304 + 15);
    set_count(0xfffffff0);
    CHECK(steps_of(&dev) == 0x01020304ull + 15 + 0xfffffff0u - 5);
}

static void test_mode_switch(void)
{
    static const enum ts_mode seq[] = {
        TS_MODE_SHARED_GYRO, TS_MODE_SHARED_ACCEL, TS_MODE_STEPS_ONLY,
    };
    struct ts_dev dev;
    uint32_t raw = 70000;
    unsigned i;

    chip_new();
    dev_new(&dev);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    set_count(raw);
    for (i = 0; i < 3; i++) {
        CHECK(ts_start(&dev, seq[i]) == 0);
        check_mode(seq[i]);
        CHECK(steps_of(&dev) == raw + i); /* nothing added twice */
        set_count(raw + i + 1);
        CHECK(steps_of(&dev) == raw + i + 1);
    }
    CHECK(chip.resets == 1);
}

static void test_adoption(void)
{
    struct ts_dev a, b;

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(1234);
    memset(chip.mem + 0x400, 0x5a, 16); /* DMP data changes while running */
    memset(chip.mem + 0x8c0, 0x5a, 16);
    dev_new(&b); /* HAL restart */
    CHECK(ts_start(&b, TS_MODE_SHARED_ACCEL) == 0);
    CHECK(chip.resets == 1);
    check_mode(TS_MODE_SHARED_ACCEL);
    CHECK(steps_of(&b) == 1234);
    set_count(1240);
    CHECK(steps_of(&b) == 1240);

    /* A different program is not adopted. */
    chip.mem[TS_IMAGE_SIZE - 1] ^= 1;
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    CHECK(chip.resets == 2 && steps_of(&a) == 0);

    /* Nor is one with another start address. */
    chip.reg2[0x51] = 0;
    set_count(9);
    dev_new(&b);
    CHECK(ts_start(&b, TS_MODE_STEPS_ONLY) == 0);
    CHECK(chip.resets == 3 && steps_of(&b) == 0);
}

static void test_reset_stop_sleep(void)
{
    struct ts_dev dev;

    chip_new();
    dev_new(&dev);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    set_count(100);
    CHECK(steps_of(&dev) == 100);
    chip_reset(); /* behind our back */
    CHECK(steps_of(&dev) == 100);
    CHECK(chip.resets == 2);
    check_mode(TS_MODE_STEPS_ONLY);
    set_count(7);
    CHECK(steps_of(&dev) == 107);

    set_count(9);
    CHECK(ts_stop(&dev) == 0);
    CHECK(chip.bank == 0 && chip.reg0[0x03] == 0 && mem16(0x4e) == 0);
    CHECK(chip.reg0[0x05] == 0 && chip.reg0[0x06] == 0x01);
    CHECK(chip.reg2[0x10] == 0 && chip.reg2[0x11] == 0);
    chip.count = 0;
    CHECK(steps_of(&dev) == 109 && chip.count == 0);

    CHECK(ts_start(&dev, TS_MODE_SHARED_GYRO) == 0);
    CHECK(steps_of(&dev) == 109);
    set_count(1);
    CHECK(steps_of(&dev) == 110);

    CHECK(ts_imu_sleep(&dev) == 0);
    CHECK(chip.bank == 0 && chip.reg0[0x03] == 0 && chip.reg0[0x06] == 0x41);
    chip.count = 0;
    CHECK(steps_of(&dev) == 110 && chip.count == 0);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    CHECK(steps_of(&dev) == 110);
}

/* A HAL restart must not report fewer steps than before it. */
static void test_restart_keeps_total(void)
{
    struct ts_dev a, b;

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(50);
    CHECK(ts_stop(&a) == 0); /* counter off, then on again */
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(mem32(0x360) + 5); /* the DMP counts on from its own value */
    CHECK(steps_of(&a) == 55);

    chip_reset(); /* power loss, then the program is loaded again */
    CHECK(steps_of(&a) == 55);
    set_count(mem32(0x360) + 1);
    CHECK(steps_of(&a) == 56);

    dev_new(&b); /* HAL restart, the DMP still runs */
    CHECK(ts_start(&b, TS_MODE_STEPS_ONLY) == 0);
    CHECK(steps_of(&b) == 56);
}

/* What an earlier process left: a total, or a count from before the reboot. */
static void test_resume(void)
{
    struct ts_dev a, b;
    uint64_t saved = 1000;

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(1234);

    dev_new(&b); /* first process of this boot */
    ts_resume(&b, NULL);
    CHECK(ts_stop(&b) == 0 && steps_of(&b) == 0);

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(1234);
    dev_new(&b);
    ts_resume(&b, NULL);
    CHECK(ts_start(&b, TS_MODE_STEPS_ONLY) == 0);
    CHECK(chip.resets == 2 && steps_of(&b) == 0);
    set_count(5);
    CHECK(ts_start(&b, TS_MODE_SHARED_ACCEL) == 0); /* ours now: adopted */
    CHECK(chip.resets == 2 && steps_of(&b) == 5);

    set_count(1007);
    dev_new(&a);
    ts_resume(&a, &saved);
    CHECK(ts_stop(&a) == 0 && steps_of(&a) == 1007);

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(4); /* lower than the saved total */
    dev_new(&b);
    ts_resume(&b, &saved);
    CHECK(ts_start(&b, TS_MODE_STEPS_ONLY) == 0);
    CHECK(steps_of(&b) == 1000);
    set_count(6);
    CHECK(steps_of(&b) == 1002);
}

/* ts_stop() in a new process, over a DMP that was left running. */
static void test_stop_left_running(void)
{
    struct ts_dev a, b;

    chip_new();
    dev_new(&a);
    CHECK(ts_start(&a, TS_MODE_STEPS_ONLY) == 0);
    set_count(1234);
    dev_new(&b);
    CHECK(ts_stop(&b) == 0);
    CHECK(chip.reg0[0x03] == 0 && chip.reg0[0x06] == 0x01);
    CHECK(chip.reg2[0x10] == 0 && chip.reg2[0x11] == 0);
    CHECK(steps_of(&b) == 1234);
    CHECK(ts_start(&b, TS_MODE_STEPS_ONLY) == 0);
    CHECK(steps_of(&b) == 1234);
    set_count(6);
    CHECK(steps_of(&b) == 1240);

    /* Another program is stopped without taking its number. */
    chip.mem[TS_IMAGE_SIZE - 1] ^= 1;
    set_count(999);
    dev_new(&a);
    CHECK(ts_stop(&a) == 0);
    CHECK(chip.reg0[0x03] == 0 && steps_of(&a) == 0);
}

/* Operations for the fault injection. */
enum op { COLD_START, READ_LOW, READ_SHARED, SWITCH_TO_GYRO, SWITCH_TO_LOW,
          ADOPT, READ_AFTER_RESET, STOP, STOP_LEFT, IMU_SLEEP, N_OPS };

static uint64_t setup(enum op op, struct ts_dev *dev)
{
    struct ts_dev old;
    enum ts_mode mode = TS_MODE_STEPS_ONLY;

    chip_new();
    dev_new(dev);
    if (op == COLD_START)
        return 0;
    if (op == READ_SHARED || op == SWITCH_TO_LOW)
        mode = TS_MODE_SHARED_ACCEL;
    if (op == ADOPT || op == STOP_LEFT) {
        dev_new(&old);
        CHECK(ts_start(&old, mode) == 0);
        set_count(50);
        return 50;
    }
    CHECK(ts_start(dev, mode) == 0);
    set_count(40);
    CHECK(steps_of(dev) == 40);
    if (op == READ_AFTER_RESET) {
        chip_reset();
        return 40;
    }
    set_count(50); /* not read yet: must not get lost */
    return 50;
}

static int run_op(enum op op, struct ts_dev *dev)
{
    uint64_t s = 0;

    switch (op) {
    case COLD_START:
    case ADOPT:
    case SWITCH_TO_LOW:
        return ts_start(dev, TS_MODE_STEPS_ONLY);
    case SWITCH_TO_GYRO:
        return ts_start(dev, TS_MODE_SHARED_GYRO);
    case STOP:
    case STOP_LEFT:
        return ts_stop(dev);
    case IMU_SLEEP:
        return ts_imu_sleep(dev);
    default:
        return ts_read(dev, &s);
    }
}

static void test_faults(void)
{
    struct ts_dev dev;
    int applied, op, n;

    for (applied = 0; applied < 2; applied++) {
        for (op = 0; op < N_OPS; op++) {
            for (n = 1; ; n++) {
                uint64_t want = setup((enum op)op, &dev);
                int rc;

                chip.count = 0;
                chip.failed = 0;
                chip.fail_at = n;
                chip.fail_applied = applied;
                rc = run_op((enum op)op, &dev);
                chip.fail_at = 0;
                if (!chip.failed) {
                    CHECK(rc == 0);
                    break;
                }
                CHECK(rc != 0);
                CHECK(chip.bank == 0);
                CHECK(dev.total <= want);
                if (op == READ_LOW)
                    CHECK(chip.reg0[0x06] == 0x21);

                /* Trying again works and no step is lost or doubled. */
                chip.need_sleep = 0;
                chip.after_reset = 0;
                CHECK(run_op((enum op)op, &dev) == 0);
                if (op == IMU_SLEEP) /* sleeping drops unread steps */
                    want = 40;
                CHECK(steps_of(&dev) == want);
            }
            CHECK(n > 1);
        }
    }
}

/* A failed mode switch is finished by the next read. */
static void test_read_repairs(void)
{
    struct ts_dev dev;
    int n;

    for (n = 1; ; n++) {
        chip_new();
        dev_new(&dev);
        CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
        set_count(30);
        chip.count = 0;
        chip.failed = 0;
        chip.fail_at = n;
        if (ts_start(&dev, TS_MODE_SHARED_GYRO) == 0)
            break;
        chip.fail_at = 0;
        chip.need_sleep = 0;
        chip.after_reset = 0;
        CHECK(steps_of(&dev) == 30);
        CHECK(chip.reg0[0x03] == 0xc0);
        if (dev.mode == TS_MODE_SHARED_GYRO)
            check_mode(TS_MODE_SHARED_GYRO);
    }
}

/* The reset of a cold load must not drop the pin and bypass setup. */
static void test_pin_cfg_kept(void)
{
    struct ts_dev dev;

    chip_new();
    dev_new(&dev);
    chip.reg0[0x0f] = 0x32;
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    CHECK(chip.resets == 1);
    CHECK(chip.reg0[0x0f] == 0x32);
}

/* The reset value must not be taken for the boot setup after a failed load. */
static void test_pin_cfg_after_failure(void)
{
    struct ts_dev dev;
    int n, first_failed = 0;

    for (n = 1; n < 700; n++) {
        chip_new();
        dev_new(&dev);
        chip.reg0[0x0f] = 0x32;
        chip.fail_at = chip.count + n;
        if (ts_start(&dev, TS_MODE_STEPS_ONLY) == 0)
            continue;
        first_failed++;
        chip.fail_at = 0;
        chip.need_sleep = 0;
        CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
        CHECK(chip.reg0[0x0f] == 0x32);
    }
    CHECK(first_failed > 10);
}

/* A program that is in the chip is started again without another reset. */
static void test_warm_start(void)
{
    struct ts_dev dev;
    uint64_t steps = 0;

    chip_new();
    dev_new(&dev);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    set_count(7);
    CHECK(ts_read(&dev, &steps) == 0 && steps == 7);
    CHECK(ts_stop(&dev) == 0);
    CHECK(ts_imu_sleep(&dev) == 0);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) == 0);
    CHECK(chip.resets == 1);
    CHECK(ts_read(&dev, &steps) == 0 && steps == 7);
    set_count(9);
    CHECK(ts_read(&dev, &steps) == 0 && steps == 9);
}

/* A load that did not verify is never taken for a loaded program. */
static void test_bad_load_not_reused(void)
{
    struct ts_dev dev;

    chip_new();
    dev_new(&dev);
    chip.bad_byte = 0x200; /* below the program start */
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) != 0);
    CHECK(ts_start(&dev, TS_MODE_STEPS_ONLY) != 0);
    CHECK(chip.resets == 2);
}

#ifdef TS_LOAD_DEFERRED
static void test_no_load(void)
{
    struct ts_dev dev;
    uint64_t steps = 0;

    chip_new();
    dev_new(&dev);
    dev.no_load = 1;
    CHECK(ts_load(&dev) == TS_LOAD_DEFERRED);
    CHECK(ts_start(&dev, TS_MODE_SHARED_GYRO) == TS_LOAD_DEFERRED);
    CHECK(chip.resets == 0);
    dev.no_load = 0;
    CHECK(ts_load(&dev) == 0 && chip.resets == 1);
    CHECK(!(chip.reg0[0x03] & 0x80));
    dev.no_load = 1;
    CHECK(ts_start(&dev, TS_MODE_SHARED_GYRO) == 0 && chip.resets == 1);
    chip_reset(); /* lost behind our back */
    CHECK(ts_read(&dev, &steps) == TS_LOAD_DEFERRED && chip.resets == 1);
    dev.no_load = 0;
    CHECK(ts_read(&dev, &steps) == 0 && chip.resets == 2);
    CHECK(dev.restarts == 1);
}
#endif

int main(int argc, char **argv)
{
    const char *real = getenv("TS_REAL_IMAGE");

    make_image();
    if (argc > 1) { /* one of the tests added after review */
        if (strcmp(argv[1], "pin_cfg") == 0)
            test_pin_cfg_after_failure();
        else if (strcmp(argv[1], "warm_start") == 0)
            test_warm_start();
        else
            return 2;
        unlink(image_path);
        printf("ok %s\n", argv[1]);
        return 0;
    }
    test_pin_cfg_after_failure();
    test_warm_start();
    test_bad_load_not_reused();
#ifdef TS_LOAD_DEFERRED
    test_no_load();
#endif
    test_pin_cfg_kept();
    test_image_file();
    test_load_and_modes();
    test_verify_and_who();
    test_counting();
    test_mode_switch();
    test_adoption();
    test_reset_stop_sleep();
    test_stop_left_running();
    test_restart_keeps_total();
    test_resume();
    test_faults();
    test_read_repairs();
    unlink(image_path);
    if (real != NULL) {
        struct ts_dev dev;

        ts_init(&dev, &bus);
        CHECK(ts_load_image_file(&dev, real) == 0);
        printf("real image accepted\n");
    }
    printf("all tests passed\n");
    return 0;
}
