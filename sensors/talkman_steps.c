/*
 * Step counter of the Talkman motion sensor. See talkman_steps.h.
 *
 * NOT 1:1 with Windows: Windows 10 Mobile counts steps with its own algorithm
 * in the audio DSP, from 25 Hz accelerometer samples, with a walk/run split.
 * That cannot be reused while this driver owns the sensor bus, so this is the
 * InvenSense pedometer of the sensor itself, with its default thresholds.
 *
 * Every function returns 0 or a negative errno. The chip is always left in
 * user bank 0, because the accelerometer and gyroscope code relies on it.
 */

#include "talkman_steps.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define WHO_TALKMAN 0xab

/* Bank 0 registers. */
#define REG_WHO 0x00
#define REG_USER_CTRL 0x03
#define REG_INT_PIN_CFG 0x0f
#define REG_LP_CONFIG 0x05
#define REG_PWR_MGMT_1 0x06
#define REG_PWR_MGMT_2 0x07
#define REG_INT_ENABLE 0x10
#define REG_INT_ENABLE_1 0x11
#define REG_INT_ENABLE_2 0x12
#define REG_FIFO_EN_1 0x66
#define REG_FIFO_EN_2 0x67
#define REG_FIFO_RST 0x68
#define REG_MEM_START 0x7c
#define REG_MEM_RW 0x7d
#define REG_MEM_BANK 0x7e
#define REG_BANK_SEL 0x7f

/* Bank 2 registers. */
#define REG_GYRO_CONFIG_1 0x01
#define REG_ACCEL_DIV_1 0x10
#define REG_ACCEL_DIV_2 0x11
#define REG_ACCEL_CONFIG 0x14
#define REG_PRGM_START 0x50

#define BANK0 0x00
#define BANK2 0x20

#define USER_CTRL_DMP_EN 0x80
#define USER_CTRL_RUN 0xc0 /* DMP_EN | FIFO_EN */
#define PWR_RESET 0x80
#define PWR_AWAKE 0x01
#define PWR_SLEEP_BIT 0x40
#define PWR_LOW 0x21       /* LP_EN: DMP memory cannot be accessed */
#define PWR_SLEEP 0x41

/* DMP memory. All values are big-endian. */
#define DMP_LOAD_START 0x0090
#define DMP_PROGRAM 0x08d0
#define DMP_DATA_RDY 0x008a
#define DMP_OUT_CTL1 0x0040
#define DMP_OUT_CTL2 0x0042
#define DMP_EVENT_CTL 0x004e /* MOTION_EVENT_CTL */
#define DMP_STEPS 0x0360

#define DMP_GYRO_OFF 0x0200  /* OUT_CTL2 without the gyroscope */
#define DMP_PEDOMETER 0x4000
#define MEM_CHUNK 64

static int reg_write(struct ts_dev *dev, uint8_t reg, uint8_t val)
{
    return dev->bus.write(dev->bus.ctx, reg, &val, 1);
}

static int reg_read(struct ts_dev *dev, uint8_t reg, uint8_t *val)
{
    return dev->bus.read(dev->bus.ctx, reg, val, 1);
}

/* For restoring a safe state: try twice, but report the first error. */
static int reg_restore(struct ts_dev *dev, uint8_t reg, uint8_t val)
{
    int rc = reg_write(dev, reg, val);

    if (rc != 0)
        (void)reg_write(dev, reg, val);
    return rc;
}

static int bank2_write(struct ts_dev *dev, uint8_t reg, uint8_t val)
{
    int rc = reg_write(dev, REG_BANK_SEL, BANK2);
    int back;

    if (rc == 0)
        rc = reg_write(dev, reg, val);
    back = reg_restore(dev, REG_BANK_SEL, BANK0);
    return rc != 0 ? rc : back;
}

static int bank2_read(struct ts_dev *dev, uint8_t reg, uint8_t *buf, size_t len)
{
    int rc = reg_write(dev, REG_BANK_SEL, BANK2);
    int back;

    if (rc == 0)
        rc = dev->bus.read(dev->bus.ctx, reg, buf, len);
    back = reg_restore(dev, REG_BANK_SEL, BANK0);
    return rc != 0 ? rc : back;
}

/* Select a DMP address and return how many bytes one burst may move. */
static int mem_seek(struct ts_dev *dev, uint16_t addr, size_t len, size_t *chunk)
{
    size_t n = 256 - (addr & 0xff); /* a burst stays inside one bank */
    int rc;

    if (n > MEM_CHUNK)
        n = MEM_CHUNK;
    if (n > len)
        n = len;
    *chunk = n;
    rc = reg_write(dev, REG_MEM_BANK, (uint8_t)(addr >> 8));
    if (rc != 0)
        return rc;
    return reg_write(dev, REG_MEM_START, (uint8_t)(addr & 0xff));
}

static int mem_write(struct ts_dev *dev, uint16_t addr, const uint8_t *buf,
                     size_t len)
{
    while (len > 0) {
        size_t n;
        int rc = mem_seek(dev, addr, len, &n);

        if (rc == 0)
            rc = dev->bus.write(dev->bus.ctx, REG_MEM_RW, buf, n);
        if (rc != 0)
            return rc;
        addr = (uint16_t)(addr + n);
        buf += n;
        len -= n;
    }
    return 0;
}

/* Read DMP memory and compare it with the image at the same addresses. */
static int mem_compare(struct ts_dev *dev, uint16_t addr, int *same)
{
    uint8_t got[MEM_CHUNK];

    *same = 1;
    while (addr < TS_IMAGE_SIZE) {
        size_t n;
        int rc = mem_seek(dev, addr, TS_IMAGE_SIZE - addr, &n);

        if (rc == 0)
            rc = dev->bus.read(dev->bus.ctx, REG_MEM_RW, got, n);
        if (rc != 0)
            return rc;
        if (memcmp(got, dev->image + addr, n) != 0) {
            *same = 0;
            return 0;
        }
        addr = (uint16_t)(addr + n);
    }
    return 0;
}

static int mem_write16(struct ts_dev *dev, uint16_t addr, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)(val >> 8), (uint8_t)val };

    return mem_write(dev, addr, b, sizeof(b));
}

static int mem_write32(struct ts_dev *dev, uint16_t addr, uint32_t val)
{
    uint8_t b[4] = { (uint8_t)(val >> 24), (uint8_t)(val >> 16),
                     (uint8_t)(val >> 8), (uint8_t)val };

    return mem_write(dev, addr, b, sizeof(b));
}

static uint32_t be32(const uint8_t *b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16)
         | ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

/* The chip must be awake with LP_EN clear. */
static int read_count(struct ts_dev *dev, uint32_t *raw)
{
    uint8_t b[4];
    size_t n;
    int rc = mem_seek(dev, DMP_STEPS, sizeof(b), &n);

    if (rc == 0)
        rc = dev->bus.read(dev->bus.ctx, REG_MEM_RW, b, sizeof(b));
    if (rc == 0)
        *raw = be32(b);
    return rc;
}

/* Add the steps that are new in raw to the total. */
static void account(struct ts_dev *dev, uint32_t raw)
{
    if (dev->have_raw) {
        /* A smaller value means that the chip's counter restarted. */
        dev->total += raw >= dev->last_raw ? raw - dev->last_raw : raw;
    } else if (raw > dev->total) {
        dev->total = raw; /* adopted a running counter */
    }
    dev->last_raw = raw;
    dev->have_raw = 1;
}

static int check_who(struct ts_dev *dev)
{
    uint8_t who = 0;
    int rc = reg_read(dev, REG_WHO, &who);

    if (rc != 0)
        return rc;
    return who == WHO_TALKMAN ? 0 : -ENODEV;
}

/* Is our program in the chip? The DMP data below it changes while it runs. */
static int check_program(struct ts_dev *dev, int *same)
{
    uint8_t start[2];
    int rc;

    *same = 0;
    rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
    if (rc == 0)
        rc = bank2_read(dev, REG_PRGM_START, start, sizeof(start));
    if (rc != 0)
        return rc;
    if (((start[0] << 8) | start[1]) != DMP_PROGRAM)
        return 0;
    return mem_compare(dev, DMP_PROGRAM, same);
}

/* Wake the chip. After sleep it needs a moment before DMP memory is usable. */
static int wake(struct ts_dev *dev)
{
    uint8_t pwr = 0;
    int rc = reg_read(dev, REG_PWR_MGMT_1, &pwr);

    if (rc == 0)
        rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
    if (rc == 0 && (pwr & PWR_SLEEP_BIT))
        dev->bus.sleep_ms(dev->bus.ctx, 100);
    return rc;
}

static int cold_load(struct ts_dev *dev)
{
    int same;
    int rc;

    /*
     * The reset would also drop the pin and bypass setup of the boot. Keep the
     * first value seen: after a load that failed, the register holds the reset
     * value.
     */
    if (!dev->have_pin_cfg) {
        rc = reg_read(dev, REG_INT_PIN_CFG, &dev->pin_cfg);
        if (rc != 0)
            return rc;
        dev->have_pin_cfg = 1;
    }
    rc = reg_write(dev, REG_PWR_MGMT_1, PWR_RESET);
    if (rc != 0)
        return rc;
    dev->bus.sleep_ms(dev->bus.ctx, 100);
    rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
    if (rc != 0)
        return rc;
    dev->bus.sleep_ms(dev->bus.ctx, 100);

    if ((rc = check_who(dev)) != 0
            || (rc = reg_write(dev, REG_INT_PIN_CFG, dev->pin_cfg)) != 0
            || (rc = reg_write(dev, REG_USER_CTRL, 0)) != 0
            || (rc = mem_write(dev, DMP_LOAD_START,
                               dev->image + DMP_LOAD_START,
                               TS_IMAGE_SIZE - DMP_LOAD_START)) != 0
            || (rc = mem_compare(dev, DMP_LOAD_START, &same)) != 0)
        return rc;
    if (!same)
        return -EIO;

    /*
     * Only now: the start address also marks a program that was read back,
     * so that a stopped one can be started again without a reset.
     */
    if ((rc = bank2_write(dev, REG_PRGM_START, DMP_PROGRAM >> 8)) != 0
            || (rc = bank2_write(dev, REG_PRGM_START + 1,
                                 DMP_PROGRAM & 0xff)) != 0
            || (rc = mem_write16(dev, DMP_OUT_CTL1, 0)) != 0
            || (rc = mem_write16(dev, DMP_OUT_CTL2, 0)) != 0
            || (rc = mem_write16(dev, DMP_EVENT_CTL, 0)) != 0)
        return rc;
    /* The DMP counts on from here, so that a later process which adopts the
     * running counter does not report fewer steps than this one did.
     */
    return mem_write32(dev, DMP_STEPS, (uint32_t)dev->total);
}

/* Set up the rate and power of a mode and start the DMP. */
static int configure(struct ts_dev *dev, enum ts_mode mode)
{
    int low = mode == TS_MODE_STEPS_ONLY; /* 112 Hz, else 225 Hz */
    int gyro = mode == TS_MODE_SHARED_GYRO;
    uint32_t raw = 0;
    int rc, pwr_rc;

    if ((rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE)) != 0
            || (rc = reg_write(dev, REG_USER_CTRL, 0)) != 0
            || (rc = mem_write32(dev, 0x01e0, 0x02000000)) != 0
            || (rc = mem_write32(dev, 0x04f4, 0x00080000)) != 0 /* +/-2 g */
            || (rc = bank2_write(dev, REG_ACCEL_DIV_1, 0)) != 0
            || (rc = bank2_write(dev, REG_ACCEL_DIV_2, low ? 9 : 4)) != 0
            || (rc = bank2_write(dev, REG_ACCEL_CONFIG,
                                 low ? 0x19 : 0x11)) != 0
            || (rc = mem_write16(dev, 0x05e4, 0)) != 0
            || (rc = mem_write32(dev, 0x03a4, 1)) != 0
            || (rc = mem_write32(dev, 0x05b0,
                                 low ? 0x3a492492 : 0x3d27d27d)) != 0
            || (rc = mem_write32(dev, 0x05c0,
                                 low ? 0x05b6db6e : 0x02d82d83)) != 0
            || (rc = mem_write32(dev, 0x010c,
                                 low ? 0x01d1745d : 0x00e8ba2e)) != 0
            || (rc = mem_write16(dev, DMP_DATA_RDY, 0x0002)) != 0
            || (rc = mem_write16(dev, DMP_OUT_CTL1, 0)) != 0
            || (rc = mem_write16(dev, DMP_OUT_CTL2,
                                 gyro ? 0 : DMP_GYRO_OFF)) != 0
            || (rc = mem_write16(dev, DMP_EVENT_CTL, DMP_PEDOMETER)) != 0
            || (rc = reg_write(dev, REG_PWR_MGMT_2, gyro ? 0x40 : 0x47)) != 0
            || (rc = reg_write(dev, REG_LP_CONFIG, low ? 0x50 : 0x00)) != 0)
        return rc;
    if (gyro && (rc = bank2_write(dev, REG_GYRO_CONFIG_1, TS_GYRO_CONFIG_1)) != 0)
        return rc;
    if ((rc = reg_write(dev, REG_INT_ENABLE, 0)) != 0
            || (rc = reg_write(dev, REG_INT_ENABLE_1, 0)) != 0
            || (rc = reg_write(dev, REG_INT_ENABLE_2, 0)) != 0
            || (rc = reg_write(dev, REG_FIFO_EN_1, 0)) != 0
            || (rc = reg_write(dev, REG_FIFO_EN_2, 0)) != 0
            || (rc = reg_write(dev, REG_FIFO_RST, 0x1f)) != 0
            || (rc = reg_write(dev, REG_FIFO_RST, 0x1e)) != 0
            || (rc = reg_write(dev, REG_USER_CTRL, USER_CTRL_RUN)) != 0)
        return rc;

    /* New base for the next delta, read before LP_EN may be set. */
    rc = read_count(dev, &raw);
    pwr_rc = reg_restore(dev, REG_PWR_MGMT_1, low ? PWR_LOW : PWR_AWAKE);
    if (rc == 0)
        rc = pwr_rc;
    if (rc == 0) {
        dev->last_raw = raw;
        dev->have_raw = 1;
    }
    return rc;
}

/*
 * running && !have_raw means that the last configure did not finish.
 * ts_read() repairs that.
 */
static int start(struct ts_dev *dev, enum ts_mode mode)
{
    uint8_t user = 0;
    uint32_t raw = 0;
    int adopt = 0;
    int loaded = 0;
    int rc;

    if ((rc = reg_write(dev, REG_BANK_SEL, BANK0)) != 0
            || (rc = check_who(dev)) != 0
            || (rc = reg_read(dev, REG_USER_CTRL, &user)) != 0)
        return rc;

    if ((user & USER_CTRL_DMP_EN) && !dev->stale) {
        rc = check_program(dev, &adopt);
        if (rc == 0 && adopt)
            rc = read_count(dev, &raw); /* take the steps before stopping */
        if (rc != 0) {
            /* Nothing changed yet: keep the old mode and its low power. */
            if (dev->running && dev->mode == TS_MODE_STEPS_ONLY)
                (void)reg_restore(dev, REG_PWR_MGMT_1, PWR_LOW);
            return rc;
        }
        if (adopt)
            account(dev, raw);
    } else if (!dev->stale) {
        if ((rc = wake(dev)) != 0
                || (rc = check_program(dev, &loaded)) != 0)
            return rc;
    }
    if (!adopt && !loaded && dev->no_load)
        return TS_LOAD_DEFERRED;

    dev->mode = mode;
    dev->have_raw = 0;
    if (loaded) {
        rc = mem_write32(dev, DMP_STEPS, (uint32_t)dev->total);
        if (rc != 0)
            return rc;
    } else if (!adopt && (rc = cold_load(dev)) != 0) {
        return rc;
    }
    dev->stale = 0;
    rc = configure(dev, mode);
    if (rc == 0)
        dev->running = 1;
    return rc;
}

void ts_init(struct ts_dev *dev, const struct ts_bus *bus)
{
    memset(dev, 0, sizeof(*dev));
    dev->bus = *bus;
}

void ts_resume(struct ts_dev *dev, const uint64_t *total)
{
    if (total != NULL)
        dev->total = *total;
    else
        dev->stale = 1;
}

int ts_load_image_file(struct ts_dev *dev, const char *path)
{
    static const uint8_t program_head[4] = { 0xd8, 0xdc, 0xb8, 0xb0 };
    uint8_t buf[TS_IMAGE_SIZE + 1]; /* one more to see a longer file */
    size_t n;
    int failed;
    FILE *f;

    f = fopen(path, "rb");
    if (f == NULL)
        return -errno;
    n = fread(buf, 1, sizeof(buf), f);
    failed = ferror(f);
    fclose(f);
    if (failed)
        return -EIO;
    if (n != TS_IMAGE_SIZE
            || be32(buf + 0x1e0) != 0x02000000
            || be32(buf + 0x4f4) != 0x00080000
            || be32(buf + DMP_STEPS) != 0
            || memcmp(buf + DMP_PROGRAM, program_head,
                      sizeof(program_head)) != 0)
        return -EINVAL;
    memcpy(dev->image, buf, TS_IMAGE_SIZE);
    dev->have_image = 1;
    return 0;
}

int ts_load(struct ts_dev *dev)
{
    int loaded = 0;
    int rc;

    if (!dev->have_image)
        return -EINVAL;
    if ((rc = reg_write(dev, REG_BANK_SEL, BANK0)) != 0
            || (rc = check_who(dev)) != 0)
        return rc;
    if (!dev->stale && ((rc = wake(dev)) != 0
                        || (rc = check_program(dev, &loaded)) != 0))
        return rc;
    if (loaded)
        return 0;
    if (dev->no_load)
        return TS_LOAD_DEFERRED;
    rc = cold_load(dev);
    if (rc == 0)
        dev->stale = 0;
    return rc;
}

int ts_start(struct ts_dev *dev, enum ts_mode mode)
{
    if (!dev->have_image || (mode != TS_MODE_STEPS_ONLY
            && mode != TS_MODE_SHARED_ACCEL && mode != TS_MODE_SHARED_GYRO))
        return -EINVAL;
    return start(dev, mode);
}

int ts_stop(struct ts_dev *dev)
{
    uint8_t user = 0;
    uint32_t raw = 0;
    int rc;

    if ((rc = reg_write(dev, REG_BANK_SEL, BANK0)) != 0)
        return rc;
    rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
    if (rc == 0)
        rc = reg_read(dev, REG_USER_CTRL, &user);
    if (rc == 0 && (user & USER_CTRL_DMP_EN)) {
        int ours = dev->running;

        /* Left running by an earlier process: its count is still wanted. */
        if (!ours && !dev->stale && dev->have_image)
            rc = check_program(dev, &ours);
        if (rc == 0 && ours)
            rc = read_count(dev, &raw);
        if (rc == 0 && ours)
            account(dev, raw);
    }
    if (rc == 0)
        rc = reg_write(dev, REG_USER_CTRL, 0);
    if (rc != 0) {
        /* Still counting: go back to low power. */
        if (dev->running && dev->mode == TS_MODE_STEPS_ONLY)
            (void)reg_restore(dev, REG_PWR_MGMT_1, PWR_LOW);
        return rc;
    }
    dev->running = 0;
    dev->have_raw = 0;

    /* The reset value: do not leave the accelerometer at the DMP's rate. */
    if ((rc = bank2_write(dev, REG_ACCEL_DIV_1, 0)) != 0
            || (rc = bank2_write(dev, REG_ACCEL_DIV_2, 0)) != 0
            || (rc = mem_write16(dev, DMP_EVENT_CTL, 0)) != 0
            || (rc = reg_write(dev, REG_LP_CONFIG, 0)) != 0)
        return rc;
    return reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
}

int ts_imu_sleep(struct ts_dev *dev)
{
    int rc;

    if ((rc = reg_write(dev, REG_BANK_SEL, BANK0)) != 0
            || (rc = reg_write(dev, REG_USER_CTRL, 0)) != 0)
        return rc;
    dev->running = 0;
    dev->have_raw = 0;
    return reg_write(dev, REG_PWR_MGMT_1, PWR_SLEEP);
}

int ts_read(struct ts_dev *dev, uint64_t *steps)
{
    int low = dev->mode == TS_MODE_STEPS_ONLY;
    uint8_t user = 0;
    uint32_t raw = 0;
    int rc, pwr_rc = 0;

    if (!dev->running) {
        *steps = dev->total;
        return 0;
    }
    if ((rc = reg_write(dev, REG_BANK_SEL, BANK0)) != 0
            || (rc = reg_read(dev, REG_USER_CTRL, &user)) != 0)
        return rc;

    if (!(user & USER_CTRL_DMP_EN) || !dev->have_raw) {
        /* The chip was reset, or the last mode switch failed. */
        rc = start(dev, dev->mode);
        if (rc == 0)
            dev->restarts++;
    } else {
        if (low)
            rc = reg_write(dev, REG_PWR_MGMT_1, PWR_AWAKE);
        if (rc == 0)
            rc = read_count(dev, &raw);
        if (low)
            pwr_rc = reg_restore(dev, REG_PWR_MGMT_1, PWR_LOW);
        if (rc == 0)
            rc = pwr_rc;
        if (rc == 0)
            account(dev, raw);
    }
    if (rc == 0)
        *steps = dev->total;
    return rc;
}
