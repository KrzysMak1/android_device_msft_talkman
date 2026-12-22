/*
 * Step counter of the Talkman motion sensor (ICM-206xx, WHO 0xAB).
 *
 * The chip has its own small processor (DMP). It counts steps in its own RAM
 * and does not need the application processor, so counting is expected to
 * continue while the phone is suspended. This has not been measured yet.
 *
 * The DMP program is not part of this repository. extract/ cuts it out of the
 * user's own Windows file and it is installed as TS_IMAGE_PATH.
 *
 * This module has no Android dependency and no global state. All bus access
 * goes through struct ts_bus, so it can be tested on a PC.
 */
#ifndef TALKMAN_STEPS_H
#define TALKMAN_STEPS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TS_IMAGE_PATH "/vendor/etc/sensors/talkman-icm-dmp3.bin"
/* The file is the DMP memory from address 0. Bytes below 0x90 are never sent. */
#define TS_IMAGE_SIZE 7165

/*
 * Gyroscope setting shared by the HAL and this module (bank 2, GYRO_CONFIG_1):
 * DLPFCFG 0, FS_SEL 3 (+-2000 dps), FCHOICE 1. Change both values together.
 */
#define TS_GYRO_CONFIG_1 0x07
#define TS_GYRO_LSB_PER_DPS 16.4f

/* 0 on success, negative errno on failure. reg is in the selected user bank. */
struct ts_bus {
    int (*write)(void *ctx, uint8_t reg, const uint8_t *buf, size_t len);
    int (*read)(void *ctx, uint8_t reg, uint8_t *buf, size_t len);
    void (*sleep_ms)(void *ctx, unsigned ms);
    void *ctx;
};

/* Accelerometer rate while the DMP runs. */
enum ts_mode {
    TS_MODE_STEPS_ONLY,  /* 112 Hz, low power, gyroscope off */
    TS_MODE_SHARED_ACCEL,/* 225 Hz, normal power, gyroscope off */
    TS_MODE_SHARED_GYRO, /* 225 Hz, normal power, gyroscope on */
};

struct ts_dev {
    struct ts_bus bus;
    uint8_t image[TS_IMAGE_SIZE];
    int have_image;
    int running;
    enum ts_mode mode;
    int have_raw;        /* last_raw is a valid base for the next delta */
    uint32_t last_raw;
    uint64_t total;
    int stale;           /* a running DMP is from before this boot */
};

void ts_init(struct ts_dev *dev, const struct ts_bus *bus);

/*
 * For a process that may not be the first one. total is what was counted in
 * this boot so far: counting goes on from it, or from the running DMP's count
 * if that is higher. NULL means that nothing was counted in this boot, so a
 * DMP that already runs is left over from before a reboot and its count is
 * dropped. Call right after ts_init(). Without this call a running DMP is
 * adopted as it is (the probe tool).
 */
void ts_resume(struct ts_dev *dev, const uint64_t *total);

/* Read and check the program file. -EINVAL: wrong size or content. */
int ts_load_image_file(struct ts_dev *dev, const char *path);

/*
 * Start counting, or switch the mode of a running counter without losing steps.
 * If the DMP already runs this program (HAL restart), it is kept and its count
 * is adopted. Otherwise the program is loaded and read back byte for byte.
 */
int ts_start(struct ts_dev *dev, enum ts_mode mode);

/*
 * Take the last steps, stop the DMP and reset the accelerometer sample rate
 * divider. Accel and gyro registers stay usable. If this process has not
 * counted yet, a DMP left running with our program is read before it stops.
 */
int ts_stop(struct ts_dev *dev);

/* Put the whole IMU to sleep. Only when nobody uses accel, gyro or steps. */
int ts_imu_sleep(struct ts_dev *dev);

/*
 * Steps so far. Never goes backwards. If the chip was reset behind our back,
 * the program is loaded again and counting goes on from the current total.
 */
int ts_read(struct ts_dev *dev, uint64_t *steps);

#ifdef __cplusplus
}
#endif
#endif
