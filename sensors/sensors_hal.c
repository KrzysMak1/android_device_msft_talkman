/*
 * Talkman (Lumia 950 RM-1104) legacy sensors HAL.
 *
 *   /dev/i2c-4  AK09912 @ 0x0c, ZPA2326 @ 0x5c, ICM-20648 @ 0x68
 *   /dev/i2c-7  QPDS-T900 / APDS-9930 @ 0x39
 *   GPIO 42 / 75  hall (front / back cover)
 *
 * 0x68 is ICM-20648-class (WHO 0xAB). Leftover BMI160 / MPU6500 / LSM6
 * names and probes are not this phone. Mag is AK09912, not AK8963.
 *
 * VINTF lists android.hardware.sensors@1.0 as passthrough, so
 * SensorService loads android.hardware.sensors@1.0-impl in-process
 * and that impl opens this module as sensors.talkman.
 */

#define LOG_TAG "TalkmanSensors"

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/input.h>
#include <log/log.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include <hardware/sensors.h>

#include "talkman_steps.h"
#include "talkman_winsteps.h"
#include "talkman_motion.h"

#include "talkman_als.h"

#include "talkman_mag_cal.h"

#define I2C4_PATH "/dev/i2c-4"
#define I2C7_PATH "/dev/i2c-7"

#define AK_ADDR 0x0c
#define ZPA_ADDR 0x5c
#define IMU_ADDR 0x68
#define APDS_ADDR 0x39

#define HANDLE_MAG 1
#define HANDLE_PROX 2
#define HANDLE_LIGHT 3
#define HANDLE_PRESS 4
#define HANDLE_HALL_FRONT 5
#define HANDLE_HALL_BACK 6
#define HANDLE_ACCEL 7
#define HANDLE_GYRO 8
#define HANDLE_TEMP 9
#define HANDLE_STEPS 10
#define HANDLE_SIG_MOTION 11
#define HANDLE_PICK_UP 12
#define HANDLE_STATIONARY 13
#define HANDLE_MOTION 14
#define HANDLE_DEV_ORIENT 15
#define N_SENSORS 15

#define STEPS_PROPERTY "persist.vendor.sensors.talkman.steps"
#define STEPS_BACKEND_PROPERTY "persist.vendor.sensors.talkman.steps_backend"
#define MOTION_PROPERTY "persist.vendor.sensors.talkman.motion"
/* Android's doze keeps significant motion armed all night. Without an interrupt
 * line that is a wake-up every 3 s, so it has a switch of its own. */
#define SIG_MOTION_PROPERTY "persist.vendor.sensors.talkman.motion_sig"
#define BATCH_PROPERTY "persist.vendor.sensors.talkman.batch"
/* Opt-in Windows ALS timing (18 cycles / 49 ms) and gain thresholds; OFF by default. */
#define WIN_ALS_PROPERTY "persist.vendor.sensors.talkman.win_als"
/* Steps of this boot, for a HAL restart. Volatile: a reboot clears it. */
#define STEPS_TOTAL_PROPERTY "vendor.sensors.talkman.steps_total"
#define STEPS_SAVE_NS 60000000000LL
#define STEPS_PERIOD_NS 1000000000LL
#define STEPS_MAX_BACKOFF_NS 60000000000LL
#define STEPS_MAX_FAILURES 5 /* then only on the next activation */
/* Accelerometer and gyroscope start-up time (datasheet: 20 and 35 ms). */
#define IMU_SETTLE_NS 50000000LL
#define IMU_AG_MASK ((1 << HANDLE_ACCEL) | (1 << HANDLE_GYRO))
#define IMU_MOTION_MASK ((1 << HANDLE_SIG_MOTION) | (1 << HANDLE_PICK_UP) | \
                         (1 << HANDLE_STATIONARY) | (1 << HANDLE_MOTION) | \
                         (1 << HANDLE_DEV_ORIENT))
#define IMU_ONESHOT_MASK ((1 << HANDLE_SIG_MOTION) | (1 << HANDLE_PICK_UP) | \
                          (1 << HANDLE_STATIONARY) | (1 << HANDLE_MOTION))

/* OEM measurements: binary Hall state and internal die temperature. */
#define TYPE_HALL_FRONT (SENSOR_TYPE_DEVICE_PRIVATE_BASE + 1)
#define TYPE_HALL_BACK (SENSOR_TYPE_DEVICE_PRIVATE_BASE + 2)
#define TYPE_DIE_TEMP (SENSOR_TYPE_DEVICE_PRIVATE_BASE + 3)
#define HALL_INPUT_NAME "Talkman Hall switches"
/* Stable Linux input ABI, unnamed in these older Android/kernel headers.
 * Both headers already reserve SW_MAX=0x20, so code 0x10 fits their bitmap. */
#ifndef SW_MACHINE_COVER
#define SW_MACHINE_COVER 0x10
#endif

#define IMU_NONE 0
#define IMU_ICM 1

#define ICM_REG_WHO 0x00
#define ICM_REG_USER_CTRL 0x03
#define ICM_USER_CTRL_DMP_EN 0x80
#define ICM_REG_LP_CONFIG 0x05
#define ICM_REG_PWR_MGMT_1 0x06
#define ICM_REG_PWR_MGMT_2 0x07
#define ICM_PWR_SLEEP 0x40
#define ICM_REG_ACCEL_XOUT_H 0x2d
#define ICM_REG_GYRO_XOUT_H 0x33
#define ICM_REG_GYRO_SMPLRT_DIV 0x00 /* bank 2 */
#define ICM_REG_GYRO_CONFIG_1 0x01
#define ICM_REG_ACCEL_CONFIG 0x14
#define ICM_REG_ACCEL_DIV_1 0x10 /* bank 2 */
#define ICM_REG_ACCEL_DIV_2 0x11
#define ICM_REG_BANK_SEL 0x7f
/* FS_SEL=3 (+-2000 dps, the advertised range), low-pass filter on. */
#define ICM_GYRO_CONFIG_2000DPS 0x07
#define ICM_GYRO_LSB_PER_DPS 16.4f
_Static_assert(ICM_GYRO_CONFIG_2000DPS == TS_GYRO_CONFIG_1,
               "HAL and step counter must use one gyroscope range");
#define ICM_BANK0 0x00
#define ICM_BANK2 0x20
#define ICM_WHO_TALKMAN 0xab
#define ACCEL_SCALE_MS2 (9.80665f / 16384.0f)
#define ACCEL_OFFSET_PATH "/data/misc/sensors/talkman-accel-offset-v1.txt"

#define HALL_FRONT_GPIO 42
#define HALL_BACK_GPIO 75
#define HALL_FRONT_PATH "/sys/class/gpio/gpio42/value"
#define HALL_BACK_PATH "/sys/class/gpio/gpio75/value"

#define QMAX 256

#define AK_WIA1 0x00
#define AK_ST1 0x10
#define AK_HXL 0x11
#define AK_CNTL2 0x31
#define AK_CNTL3 0x32
#define AK_WIA1_VAL 0x48
#define AK_WIA2_VAL 0x04
#define AK_CNTL2_POWER_DOWN 0x00
#define AK_CNTL2_CONT_10HZ 0x02
#define AK_CNTL2_CONT_20HZ 0x04
#define AK_CNTL2_CONT_50HZ 0x06
#define AK_CNTL2_CONT_100HZ 0x08
#define AK_CNTL2_FUSE_ROM 0x1f
#define AK_ASAX 0x60
#define AK_MIN_PERIOD_NS 10000000LL
/* A sample that is not ready yet is asked for again soon, a few times. */
#define AK_RETRY_NS 3000000LL
#define AK_RETRY_MAX 5
/* No sample for this long: the mode was lost, set it again. */
#define AK_STALL_NS 1500000000LL
#define AK_MODE_UNKNOWN 0xff
#ifndef MAG_CAL_PATH
#define MAG_CAL_PATH "/data/misc/sensors/talkman-mag-cal-v1.txt"
#endif
#define AK_SCALE_UT 0.15f

#define ZPA_WHOAMI 0x0f
#define ZPA_CTRL0 0x20
#define ZPA_CTRL2 0x22
#define ZPA_CTRL3 0x23
#define ZPA_STATUS 0x27
#define ZPA_PRESS_XL 0x28
#define ZPA_TEMP_L 0x2b
#define ZPA_ENABLE 0x02
#define ZPA_TEMP_SCALE 0.00649f
#define ZPA_TEMP_OFFSET 176.83f
#define ZPA_ONE_SHOT 0x01
#define ZPA_SWRESET 0x04
#define ZPA_ODR_23HZ 0x70
#define ZPA_WHOAMI_VAL 0xb9
#define ZPA_HPA_DIV 6400.0f

#define APDS_CMD 0x80
#define APDS_AUTO 0xa0
#define APDS_ENABLE 0x00
#define APDS_ATIME 0x01
#define APDS_PTIME 0x02
#define APDS_WTIME 0x03
#define APDS_PPULSE 0x0e
#define APDS_CONTROL 0x0f
#define APDS_ID 0x12
#define APDS_CDATAL 0x14
#define APDS_PDATAL 0x18
#define APDS_ENABLE_PON 0x01
#define APDS_ENABLE_AEN 0x02
#define APDS_ENABLE_PEN 0x04
#define APDS_ID_VAL 0x39
#define APDS_PROX_NEAR 80
#define APDS_ATIME_CYCLES 37            /* ATIME 0xdb, about 101 ms */
#define APDS_ATIME_CYCLES_WIN 18        /* ATIME 0xee, 18 * 2.72 ms = 48.96 ms (Windows) */
#define APDS_CONTROL_BASE 0x20          /* 100 mA LED, CH1 photodiode, PGAIN 1x */
#define APDS_ALS_SETTLE_NS 250000000LL
/* 49 ms integration + PTIME/WTIME (~55 ms); ready by the next 100 ms poll, no extra I2C. */
#define APDS_ALS_SETTLE_WIN_NS 60000000LL
#define APDS_ALS_CAL_PATH "/data/system/lumia/als_qpds_t900.bin"

static const struct sensor_t k_list[] = {
    {
        .name = "AK09912 Magnetometer",
        .vendor = "Asahi Kasei",
        .version = 1,
        .handle = HANDLE_MAG,
        .type = SENSOR_TYPE_MAGNETIC_FIELD,
        .maxRange = 4900.0f,
        .resolution = 0.15f,
        .power = 1.1f,
        .minDelay = 10000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_MAGNETIC_FIELD,
        .requiredPermission = "",
        .maxDelay = 200000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
    },
    {
        .name = "QPDS-T900 Proximity",
        .vendor = "Avago",
        .version = 1,
        .handle = HANDLE_PROX,
        .type = SENSOR_TYPE_PROXIMITY,
        .maxRange = 5.0f,
        .resolution = 5.0f,
        .power = 0.2f,
        .minDelay = 0,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_PROXIMITY,
        .requiredPermission = "",
        .maxDelay = 0,
        .flags = SENSOR_FLAG_ON_CHANGE_MODE | SENSOR_FLAG_WAKE_UP,
    },
    {
        .name = "QPDS-T900 Light",
        .vendor = "Avago",
        .version = 1,
        .handle = HANDLE_LIGHT,
        .type = SENSOR_TYPE_LIGHT,
        .maxRange = ALS_LUX_SATURATED,
        .resolution = 1.0f,
        .power = 0.2f,
        .minDelay = 0,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_LIGHT,
        .requiredPermission = "",
        .maxDelay = 0,
        .flags = SENSOR_FLAG_ON_CHANGE_MODE,
    },
    {
        .name = "ZPA2326 Pressure",
        .vendor = "Murata",
        .version = 1,
        .handle = HANDLE_PRESS,
        .type = SENSOR_TYPE_PRESSURE,
        .maxRange = 1100.0f,
        .resolution = 0.0015625f,
        .power = 0.1f,
        .minDelay = 200000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_PRESSURE,
        .requiredPermission = "",
        .maxDelay = 1000000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
    },
    {
        .name = "Lumia Hall front magnet",
        .vendor = "Microsoft Mobile",
        .version = 1,
        .handle = HANDLE_HALL_FRONT,
        .type = TYPE_HALL_FRONT,
        .maxRange = 1.0f,
        .resolution = 1.0f,
        .power = 0.001f,
        .minDelay = 0,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = "com.microsoft.sensor.hall_front_magnet",
        .requiredPermission = "",
        .maxDelay = 0,
        .flags = SENSOR_FLAG_ON_CHANGE_MODE,
    },
    {
        .name = "Lumia Hall rear magnet",
        .vendor = "Microsoft Mobile",
        .version = 1,
        .handle = HANDLE_HALL_BACK,
        .type = TYPE_HALL_BACK,
        .maxRange = 1.0f,
        .resolution = 1.0f,
        .power = 0.001f,
        .minDelay = 0,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = "com.microsoft.sensor.hall_rear_magnet",
        .requiredPermission = "",
        .maxDelay = 0,
        .flags = SENSOR_FLAG_ON_CHANGE_MODE,
    },
    {
        .name = "ZPA2326 Die Temperature",
        .vendor = "Murata",
        .version = 1,
        .handle = HANDLE_TEMP,
        .type = TYPE_DIE_TEMP,
        .maxRange = 85.0f,
        .resolution = 0.00649f,
        .power = 0.1f,
        .minDelay = 200000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = "com.murata.sensor.zpa2326_die_temperature",
        .requiredPermission = "",
        .maxDelay = 1000000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
    },
};

static const struct sensor_t k_accel = {
    .name = "ICM-206xx Accelerometer",
    .vendor = "TDK InvenSense",
    .version = 1,
    .handle = HANDLE_ACCEL,
    .type = SENSOR_TYPE_ACCELEROMETER,
    /* ACCEL_CONFIG FS_SEL=0: +/-2 g, also confirmed by measured saturation. */
    .maxRange = 19.6133f,
    .resolution = 0.0012f,
    .power = 0.5f,
    .minDelay = 5000,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_ACCELEROMETER,
    .requiredPermission = "",
    .maxDelay = 200000,
    .flags = SENSOR_FLAG_CONTINUOUS_MODE,
};

static const struct sensor_t k_gyro = {
    .name = "ICM-206xx Gyroscope",
    .vendor = "TDK InvenSense",
    .version = 1,
    .handle = HANDLE_GYRO,
    .type = SENSOR_TYPE_GYROSCOPE,
    .maxRange = 34.9066f,
    .resolution = 0.001064f, /* one count: 1/16.4 dps */
    .power = 0.5f,
    .minDelay = 5000,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_GYROSCOPE,
    .requiredPermission = "",
    .maxDelay = 200000,
    .flags = SENSOR_FLAG_CONTINUOUS_MODE,
};

/* One on-change handle, owned by exactly one backend. */
static const struct sensor_t k_steps = {
    .name = "ICM-206xx Step Counter",
    .vendor = "TDK InvenSense",
    .version = 1,
    .handle = HANDLE_STEPS,
    .type = SENSOR_TYPE_STEP_COUNTER,
    .maxRange = 4294967295.0f,
    .resolution = 1.0f,
    .power = 0.1f,
    .minDelay = 0,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_STEP_COUNTER,
    .requiredPermission = "android.permission.ACTIVITY_RECOGNITION",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ON_CHANGE_MODE,
};

/* NOT 1:1 with Windows: standard Android motion/gesture sensors fed by the
 * 25 Hz ICM-20648 FIFO + talkman_wingest/talkman_motion (off by default). */
static const struct sensor_t k_sig_motion = {
    .name = "Talkman Significant Motion",
    .vendor = "Talkman",
    .version = 1,
    .handle = HANDLE_SIG_MOTION,
    .type = SENSOR_TYPE_SIGNIFICANT_MOTION,
    .maxRange = 1.0f,
    .resolution = 1.0f,
    .power = 0.5f,
    .minDelay = -1,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_SIGNIFICANT_MOTION,
    .requiredPermission = "",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ONE_SHOT_MODE | SENSOR_FLAG_WAKE_UP,
};

static const struct sensor_t k_pick_up = {
    .name = "Talkman Pick-Up Gesture",
    .vendor = "Talkman",
    .version = 1,
    .handle = HANDLE_PICK_UP,
    .type = SENSOR_TYPE_PICK_UP_GESTURE,
    .maxRange = 1.0f,
    .resolution = 1.0f,
    .power = 0.5f,
    .minDelay = -1,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_PICK_UP_GESTURE,
    .requiredPermission = "",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ONE_SHOT_MODE | SENSOR_FLAG_WAKE_UP,
};

static const struct sensor_t k_stationary = {
    .name = "Talkman Stationary Detect",
    .vendor = "Talkman",
    .version = 1,
    .handle = HANDLE_STATIONARY,
    .type = SENSOR_TYPE_STATIONARY_DETECT,
    .maxRange = 1.0f,
    .resolution = 1.0f,
    .power = 0.5f,
    .minDelay = -1,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_STATIONARY_DETECT,
    .requiredPermission = "",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ONE_SHOT_MODE | SENSOR_FLAG_WAKE_UP,
};

static const struct sensor_t k_motion = {
    .name = "Talkman Motion Detect",
    .vendor = "Talkman",
    .version = 1,
    .handle = HANDLE_MOTION,
    .type = SENSOR_TYPE_MOTION_DETECT,
    .maxRange = 1.0f,
    .resolution = 1.0f,
    .power = 0.5f,
    .minDelay = -1,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_MOTION_DETECT,
    .requiredPermission = "",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ONE_SHOT_MODE | SENSOR_FLAG_WAKE_UP,
};

static const struct sensor_t k_dev_orient = {
    .name = "Talkman Device Orientation",
    .vendor = "Talkman",
    .version = 1,
    .handle = HANDLE_DEV_ORIENT,
    .type = SENSOR_TYPE_DEVICE_ORIENTATION,
    .maxRange = 3.0f,
    .resolution = 1.0f,
    .power = 0.5f,
    .minDelay = 0,
    .fifoReservedEventCount = 0,
    .fifoMaxEventCount = 0,
    .stringType = SENSOR_STRING_TYPE_DEVICE_ORIENTATION,
    .requiredPermission = "",
    .maxDelay = 0,
    .flags = SENSOR_FLAG_ON_CHANGE_MODE,
};

static int g_i2c4 = -1;
static int g_i2c7 = -1;
static int g_enabled;
static int64_t g_period_ns[N_SENSORS + 1];
static int64_t g_next_ns[N_SENSORS + 1];
static int64_t g_max_latency_ns[N_SENSORS + 1];
static int g_have_prox;
static int g_have_light;
static int g_have_hall_front;
static int g_have_hall_back;
static float g_last_prox;
static float g_last_light;
static struct als_cal g_als_cal;
static int g_als_win_mode;              /* 0 = stock HAL, 1 = Windows 49 ms + 2-step gain */
static unsigned g_als_gain = 2;         /* 16x, as Windows starts */
static unsigned g_als_want_gain = 2;
static int g_als_restart;               /* the ALS still has to be (re)started */
static int64_t g_als_settle_ns;
static struct als_state g_als_state;
static float g_last_hall_front;
static float g_last_hall_back;
static int g_zpa_busy;
static int g_zpa_saw_busy;
static int64_t g_zpa_start_ns;
static int64_t g_zpa_poll_ns;
static int g_zpa_available;
static int g_zpa_probed;
static int g_hall_fd = -1;
static int g_hall_probed;
static int g_hall_available;
static int g_imu_kind;
static int g_imu_probed;
static float g_accel_offset[3];
static int g_accel_calibrated;
static int g_accel_calibration_loaded;
static struct sensor_t g_list[N_SENSORS];
static int g_list_n;

/* Step counter. g_have_steps stays 0 unless the feature is active. */
static struct ts_dev g_ts;
static int g_steps_image;       /* property set and program file loaded */
static int g_have_steps;
static int g_ts_mode = -1;      /* enum ts_mode last started, -1: none */
static int g_dmp_may_run;       /* DMP may run although g_ts says it does not */
static int g_imu_fallback;      /* woken for accel/gyro while the DMP is out */
static int64_t g_backoff_ns;    /* 0: no failure since the last good read */
static int64_t g_retry_ns;      /* no ts_start before this time */
static int g_ts_fail_logged;
static int g_imu_raw;           /* the chip is set up for accel and gyro */
static int g_ts_failures;       /* failed attempts since the last good read */
static int g_ts_deferred;       /* the program load waits for accel/gyro off */
static int g_have_count;
static uint64_t g_last_count;
static int g_saved;             /* g_saved_total is in the property */
static uint64_t g_saved_total;
static int64_t g_save_next_ns;  /* no periodic save before this time */

/* NOT 1:1 with Windows. AP FIFO path, exclusively under g_lock.
 *
 * One-owner ICM-20648 state table:
 *   1. OWNER_DMP   : g_steps_image && (g_enabled & STEPS). DMP owns the chip
 *                    and its internal FIFO; raw accel/gyro read registers;
 *                    motion sensors (if enabled) poll direct accel at 25 Hz.
 *   2. OWNER_FIFO  : !OWNER_DMP && any of:
 *                      - g_win && (g_enabled & STEPS)
 *                      - g_motion_en && (g_enabled & IMU_MOTION_MASK)
 *                      - g_batch_en && (ACCEL or GYRO has max_latency > 0)
 *                    Hardware FIFO runs in snapshot mode (FIFO_MODE=1) at a
 *                    shared ODR (1125 / (45/stride), stride in {1,3,5,9}) so
 *                    boxcar averaging produces an exact 25 Hz stream for steps
 *                    and motion while batched accel/gyro read the same frames.
 *                    Unbatched accel/gyro coexist via direct register reads.
 *   3. OWNER_DIRECT: !OWNER_DMP && !OWNER_FIFO && (g_enabled & IMU_AG_MASK).
 *                    Legacy raw register reads (accel/gyro at 1125 Hz, no FIFO).
 *   4. OWNER_NONE  : no IMU client enabled. FIFO/alarm off; DMP stopped/slept.
 */
static int g_win;
static int g_motion_en;
static int g_sig_motion_en;
static int g_batch_en;
static struct talkman_motion_state g_motion;
static int64_t g_motion_direct_next_ns;
static struct {
    talkman_winsteps_state state;
    uint64_t base, total;
    int alarm, notify;
    int stride, used, gyro_standby, started;
    uint8_t en2;            /* active FIFO_EN_2 mask: 0, 0x10, 0x0e, 0x1e */
    int frame_bytes;        /* 6 or 12 */
    int accel_batch, gyro_batch;
    int gyro_div_set;       /* 1 if GYRO_SMPLRT_DIV was written non-zero */
    int oneshot_fired;      /* 1 if a one-shot auto-disabled during drain */
    int64_t alarm_ns;       /* active timerfd interval (ns) */
    int64_t next_ns;        /* next opportunistic poll time (ns) */
    int64_t last_ns, observed_ns;
    int64_t frame_base_ns, frame_seq;
    int accel_skip, gyro_skip; /* frames until the next batched event */
    int wake;               /* the timer may wake the phone */
    int32_t sum[3];
} g_fifo = { .alarm = -1, .notify = -1 };

static sensors_event_t g_q[QMAX];
static int g_qhead;
static int g_qcount;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv;
static int g_cv_ready;
static int g_opened;

static int open_buses(void);

static int64_t clock_ns(clockid_t id)
{
    struct timespec ts;
    clock_gettime(id, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int64_t now_ns(void)
{
    return clock_ns(CLOCK_BOOTTIME);
}

static int64_t mono_ns(void)
{
    return clock_ns(CLOCK_MONOTONIC);
}

static int handle_index(int handle)
{
    if (handle >= HANDLE_MAG && handle <= HANDLE_TEMP)
        return handle;
    if (handle == HANDLE_STEPS && g_have_steps)
        return handle;
    if (handle >= HANDLE_SIG_MOTION && handle <= HANDLE_DEV_ORIENT
            && (handle != HANDLE_SIG_MOTION || g_sig_motion_en)
            && g_motion_en && g_imu_kind == IMU_ICM)
        return handle;
    return -1;
}

static int i2c_xfer(int fd, uint8_t addr, uint16_t flags,
                    uint8_t *buf, uint16_t len)
{
    struct i2c_msg msg = {
        .addr = addr,
        .flags = flags,
        .len = len,
        .buf = buf,
    };
    struct i2c_rdwr_ioctl_data xfer = {
        .msgs = &msg,
        .nmsgs = 1,
    };
    int rc = ioctl(fd, I2C_RDWR, &xfer);
    if (rc < 0)
        return -errno;
    if ((g_win || g_motion_en || g_batch_en) && addr == IMU_ADDR && rc != 1)
        return -EIO;
    return 0;
}

static int i2c_write_reg(int fd, uint8_t addr, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_xfer(fd, addr, 0, buf, 2);
}

static int i2c_read_regs(int fd, uint8_t addr, uint8_t reg,
                         uint8_t *buf, uint16_t len)
{
    struct i2c_msg msgs[2];
    struct i2c_rdwr_ioctl_data xfer;
    msgs[0].addr = addr;
    msgs[0].flags = 0;
    msgs[0].len = 1;
    msgs[0].buf = &reg;
    msgs[1].addr = addr;
    msgs[1].flags = I2C_M_RD;
    msgs[1].len = len;
    msgs[1].buf = buf;
    xfer.msgs = msgs;
    xfer.nmsgs = 2;
    int rc = ioctl(fd, I2C_RDWR, &xfer);
    if (rc < 0)
        return -errno;
    if ((g_win || g_motion_en || g_batch_en) && addr == IMU_ADDR && rc != 2)
        return -EIO;
    return 0;
}

static void enqueue_locked(const sensors_event_t *ev)
{
    int idx;
    if (g_qcount == QMAX) {
        g_qhead = (g_qhead + 1) % QMAX;
        g_qcount--;
    }
    idx = (g_qhead + g_qcount) % QMAX;
    g_q[idx] = *ev;
    g_qcount++;
    pthread_cond_signal(&g_cv);
}

static void drop_handle_locked(int handle)
{
    sensors_event_t tmp[QMAX];
    int n = 0;
    int i;
    for (i = 0; i < g_qcount; i++) {
        sensors_event_t *ev = &g_q[(g_qhead + i) % QMAX];
        int keep = 1;
        if (ev->type == SENSOR_TYPE_META_DATA) {
            if (ev->meta_data.sensor == handle)
                keep = 0;
        } else if (ev->sensor == handle) {
            keep = 0;
        }
        if (keep)
            tmp[n++] = *ev;
    }
    memcpy(g_q, tmp, (size_t)n * sizeof(tmp[0]));
    g_qhead = 0;
    g_qcount = n;
}

static void fill_common(sensors_event_t *ev, int handle, int type)
{
    memset(ev, 0, sizeof(*ev));
    ev->version = sizeof(sensors_event_t);
    ev->sensor = handle;
    ev->type = type;
    ev->timestamp = now_ns();
}

/* Magnetometer: factory sensitivity, soft-iron matrix and the hard-iron
 * calibration Windows runs on this phone (talkman_mag_cal.c). The state lives
 * as long as the HAL is open and is stored when the sensor stops.
 */
static talkman_mag_state g_mag_cal;
static float g_ak_scale[3] = { AK_SCALE_UT, AK_SCALE_UT, AK_SCALE_UT };
static int g_ak_ready;
static uint8_t g_ak_mode = AK_CNTL2_POWER_DOWN;
static int g_ak_retries;
static int64_t g_ak_alive_ns;

static int ak_init(void);

static int mag_cal_load(talkman_mag_saved *c)
{
    int version = 0;
    char extra;
    int fields;
    FILE *fp = fopen(MAG_CAL_PATH, "re");
    if (!fp)
        return 0;
    fields = fscanf(fp, "%d %d %d %d %d %d %d %u %u %c", &version,
                    &c->offset_x, &c->offset_y, &c->offset_z, &c->radius,
                    &c->residual, &c->score, &c->coverage, &c->error_margin,
                    &extra);
    fclose(fp);
    if (fields != 9 || version != 1 || c->radius <= 0 || c->residual < 0 ||
        c->coverage > 14 || c->error_margin > 180) {
        ALOGE("Invalid magnetometer calibration file; starting without it");
        return 0;
    }
    return 1;
}

/* Called when the sensor stops, as Windows does. */
static void mag_cal_store_locked(void)
{
    talkman_mag_saved c;
    int ok = 0;
    FILE *fp;

    if (!g_ak_ready || !talkman_mag_save(&g_mag_cal, &c))
        return;
    /* Written aside and renamed: a torn file is never read back. */
    fp = fopen(MAG_CAL_PATH ".tmp", "we");
    if (fp) {
        ok = fprintf(fp, "1 %d %d %d %d %d %d %u %u\n", c.offset_x,
                     c.offset_y, c.offset_z, c.radius, c.residual, c.score,
                     c.coverage, c.error_margin) > 0;
        if (fclose(fp) != 0)
            ok = 0;
    }
    if (!ok || rename(MAG_CAL_PATH ".tmp", MAG_CAL_PATH) != 0) {
        ALOGE("cannot store %s: %s", MAG_CAL_PATH, strerror(errno));
        unlink(MAG_CAL_PATH ".tmp");
        g_mag_cal.stored_offset[0] = NAN; /* try again at the next stop */
    }
}

static void ak_set_mode(uint8_t mode)
{
    if (mode == g_ak_mode)
        return;
    g_ak_alive_ns = now_ns();
    /* Modes are changed through power-down, with 100 us in between. */
    g_ak_mode = AK_MODE_UNKNOWN;
    if (i2c_write_reg(g_i2c4, AK_ADDR, AK_CNTL2, AK_CNTL2_POWER_DOWN) != 0)
        return;
    if (mode != AK_CNTL2_POWER_DOWN) {
        usleep(200);
        if (i2c_write_reg(g_i2c4, AK_ADDR, AK_CNTL2, mode) != 0)
            return;
    }
    g_ak_mode = mode;
}

/* Slowest chip rate that still has a new sample for every period. */
static uint8_t ak_mode_for(int64_t period_ns)
{
    if (period_ns < 20000000LL)
        return AK_CNTL2_CONT_100HZ;
    if (period_ns < 50000000LL)
        return AK_CNTL2_CONT_50HZ;
    if (period_ns < 100000000LL)
        return AK_CNTL2_CONT_20HZ;
    return AK_CNTL2_CONT_10HZ;
}

static void ak_apply_period_locked(void)
{
    int64_t period = g_period_ns[HANDLE_MAG];
    if (period < AK_MIN_PERIOD_NS)
        period = AK_MIN_PERIOD_NS;
    g_period_ns[HANDLE_MAG] = period;
    if (!g_ak_ready && ak_init() != 0)
        return;
    talkman_mag_set_interval_ms(&g_mag_cal, (uint32_t)(period / 1000000));
    ak_set_mode(ak_mode_for(period));
}

static int ak_init(void)
{
    uint8_t id[2] = { 0, 0 };
    uint8_t asa[3] = { 0, 0, 0 };
    talkman_mag_saved saved;
    int have_saved;
    int i;

    g_ak_ready = 0;
    g_ak_mode = AK_CNTL2_POWER_DOWN;
    if (i2c_read_regs(g_i2c4, AK_ADDR, AK_WIA1, id, 2) != 0)
        return -1;
    if (id[0] != AK_WIA1_VAL || id[1] != AK_WIA2_VAL) {
        ALOGE("AK09912 WIA %02x %02x (expected 48 04)", id[0], id[1]);
        return -1;
    }
    i2c_write_reg(g_i2c4, AK_ADDR, AK_CNTL3, 0x01);
    usleep(1000);
    /* Factory sensitivity of each axis: H * ((ASA - 128) / 256 + 1). */
    i2c_write_reg(g_i2c4, AK_ADDR, AK_CNTL2, AK_CNTL2_FUSE_ROM);
    usleep(1000);
    if (i2c_read_regs(g_i2c4, AK_ADDR, AK_ASAX, asa, 3) != 0)
        memset(asa, 0, sizeof(asa));
    i2c_write_reg(g_i2c4, AK_ADDR, AK_CNTL2, AK_CNTL2_POWER_DOWN);
    usleep(200);
    for (i = 0; i < 3; i++) {
        if (asa[i] == 0x00 || asa[i] == 0xff) {
            ALOGE("AK09912 axis %d: no factory sensitivity (%02x)", i, asa[i]);
            asa[i] = 128;
        }
        g_ak_scale[i] = AK_SCALE_UT * ((asa[i] - 128) / 256.0f + 1.0f);
    }
    have_saved = mag_cal_load(&saved);
    talkman_mag_init(&g_mag_cal, have_saved ? &saved : NULL);
    talkman_mag_set_matrix(&g_mag_cal, talkman_mag_matrix_lumia950);
    g_ak_ready = 1;
    ALOGI("AK09912 ok, ASA %02x %02x %02x, stored calibration: %s",
          asa[0], asa[1], asa[2], have_saved ? "yes" : "no");
    return 0;
}

/* A failed bus write or a chip reset must not silence the sensor for good. */
static void ak_check_stall_locked(void)
{
    if (now_ns() - g_ak_alive_ns < AK_STALL_NS)
        return;
    g_ak_alive_ns = now_ns();
    ALOGE("AK09912 gives no samples; setting it up again");
    g_ak_mode = AK_MODE_UNKNOWN;
    ak_apply_period_locked();
}

/* 1: event, 0: nothing new yet, -1: failed or magnetic overflow. */
static int ak_read(sensors_event_t *ev)
{
    /* Windows levels: 1 unreliable, 2 approximate, 3 high. */
    static const int8_t status[4] = {
        SENSOR_STATUS_UNRELIABLE, SENSOR_STATUS_UNRELIABLE,
        SENSOR_STATUS_ACCURACY_MEDIUM, SENSOR_STATUS_ACCURACY_HIGH,
    };
    uint8_t st1 = 0;
    uint8_t raw[8];
    float ut[3];
    talkman_mag_output out;
    int i;

    if (!g_ak_ready)
        return -1;
    if (i2c_read_regs(g_i2c4, AK_ADDR, AK_ST1, &st1, 1) != 0)
        return -1;
    if ((st1 & 0x01) == 0)
        return 0;
    if (i2c_read_regs(g_i2c4, AK_ADDR, AK_HXL, raw, 8) != 0)
        return -1;
    g_ak_alive_ns = now_ns();
    if (raw[7] & 0x08)
        return -1;
    /* The chip axes are the Android axes: HX right, HY up, HZ out of screen. */
    for (i = 0; i < 3; i++)
        ut[i] = (int16_t)(raw[2 * i] | (raw[2 * i + 1] << 8)) * g_ak_scale[i];
    fill_common(ev, HANDLE_MAG, SENSOR_TYPE_MAGNETIC_FIELD);
    talkman_mag_process(&g_mag_cal, ut, ev->timestamp, &out);
    ev->magnetic.x = out.field[0];
    ev->magnetic.y = out.field[1];
    ev->magnetic.z = out.field[2];
    ev->magnetic.status = status[out.accuracy & 3];
    return 1;
}

static int zpa_prepare(void)
{
    /* CTRL_REG3 is illegal until ENABLE + Tpup (~1–2 ms). One-shot
     * then drops the chip back to low power, so this must run every
     * sample, not only at open().
     */
    if (i2c_write_reg(g_i2c4, ZPA_ADDR, ZPA_CTRL0, ZPA_ENABLE) != 0)
        return -1;
    usleep(2000);
    if (i2c_write_reg(g_i2c4, ZPA_ADDR, ZPA_CTRL3, ZPA_ODR_23HZ) != 0)
        return -1;
    return 0;
}

static int zpa_init(void)
{
    uint8_t who = 0;
    if (i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_WHOAMI | 0x80), &who, 1) != 0)
        return -1;
    if (who != ZPA_WHOAMI_VAL) {
        ALOGE("Refusing unknown pressure/temperature device WHOAMI=%02x", who);
        return -1;
    }
    ALOGI("ZPA2326 WHOAMI ok");
    /* Reset is only legal after ENABLE. */
    if (i2c_write_reg(g_i2c4, ZPA_ADDR, ZPA_CTRL0, ZPA_ENABLE) != 0)
        return -1;
    usleep(2000);
    i2c_write_reg(g_i2c4, ZPA_ADDR, ZPA_CTRL2, ZPA_SWRESET);
    usleep(2000);
    return zpa_prepare();
}

static int zpa_read_sample(int32_t *press_out, uint16_t *temp_out,
                           uint8_t *ctrl0_out, uint8_t *status_out)
{
    uint8_t raw[5] = { 0, 0, 0, 0, 0 };
    uint8_t ctrl0 = 0;
    uint8_t status = 0;

    if (i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_CTRL0 | 0x80),
                      &ctrl0, 1) != 0)
        return -1;
    i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_STATUS | 0x80), &status, 1);
    if (i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_PRESS_XL | 0x80), raw, 3) != 0)
        return -1;
    if (i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_TEMP_L | 0x80), raw + 3, 2) != 0)
        return -1;
    *press_out = raw[0] | (raw[1] << 8) | (raw[2] << 16);
    *temp_out = (uint16_t)(raw[3] | (raw[4] << 8));
    *ctrl0_out = ctrl0;
    *status_out = status;
    return 0;
}

static float zpa_temp_c(uint16_t raw)
{
    return (float)raw * ZPA_TEMP_SCALE - ZPA_TEMP_OFFSET;
}

static int zpa_temp_sane(float c)
{
    return isfinite(c) && c >= -40.0f && c <= 85.0f;
}

static void zpa_finish_locked(int64_t t, int32_t press, uint16_t traw)
{
    sensors_event_t ev;
    float c;

    if ((g_enabled & (1 << HANDLE_PRESS)) && press != 0) {
        fill_common(&ev, HANDLE_PRESS, SENSOR_TYPE_PRESSURE);
        ev.pressure = press / ZPA_HPA_DIV;
        ev.data[0] = ev.pressure;
        enqueue_locked(&ev);
    }
    if (g_enabled & (1 << HANDLE_TEMP)) {
        c = zpa_temp_c(traw);
        if (zpa_temp_sane(c)) {
            fill_common(&ev, HANDLE_TEMP, TYPE_DIE_TEMP);
            ev.data[0] = c;
            ev.data[1] = traw; /* OEM ABI v1: raw unsigned temperature code. */
            enqueue_locked(&ev);
        }
    }
    g_next_ns[HANDLE_PRESS] = t + g_period_ns[HANDLE_PRESS];
    g_next_ns[HANDLE_TEMP] = t + g_period_ns[HANDLE_TEMP];
    g_zpa_busy = 0;
    g_zpa_saw_busy = 0;
}

/*
 * One-shot takes 40–90 ms. Do not spin here: Android 11 fusion
 * drops gyro samples more than 50 ms apart, which leaves gravity /
 * rotation vector / game RV at quaternion 0.
 */
static void zpa_sample_locked(int64_t t)
{
    int want = ((g_enabled & (1 << HANDLE_PRESS)) &&
                t >= g_next_ns[HANDLE_PRESS]) ||
               ((g_enabled & (1 << HANDLE_TEMP)) &&
                t >= g_next_ns[HANDLE_TEMP]);
    int32_t press = 0;
    uint16_t traw = 0;
    uint8_t ctrl0 = 0, status = 0;

    if (!g_zpa_available)
        return;
    if (!g_zpa_busy) {
        if (!want)
            return;
        if (zpa_prepare() != 0)
            return;
        if (i2c_write_reg(g_i2c4, ZPA_ADDR, ZPA_CTRL0,
                          ZPA_ENABLE | ZPA_ONE_SHOT) != 0)
            return;
        g_zpa_busy = 1;
        g_zpa_saw_busy = 0;
        g_zpa_start_ns = t;
        g_zpa_poll_ns = t + 10000000LL;
        g_next_ns[HANDLE_PRESS] = t + g_period_ns[HANDLE_PRESS];
        g_next_ns[HANDLE_TEMP] = t + g_period_ns[HANDLE_TEMP];
        return;
    }
    if (t < g_zpa_poll_ns)
        return;
    g_zpa_poll_ns = t + 10000000LL;
    if (i2c_read_regs(g_i2c4, ZPA_ADDR, (uint8_t)(ZPA_CTRL0 | 0x80), &ctrl0, 1) != 0) {
        g_zpa_busy = 0;
        return;
    }
    if (ctrl0 & ZPA_ONE_SHOT) {
        g_zpa_saw_busy = 1;
        if (t - g_zpa_start_ns > 250000000LL) {
            ALOGW("ZPA2326 oneshot timeout");
            g_zpa_busy = 0;
            g_next_ns[HANDLE_PRESS] = t + g_period_ns[HANDLE_PRESS];
            g_next_ns[HANDLE_TEMP] = t + g_period_ns[HANDLE_TEMP];
        }
        return;
    }
    if (!g_zpa_saw_busy && t - g_zpa_start_ns < 20000000LL)
        return;
    /* Do not pop the pressure FIFO or reuse temperature while conversion is busy. */
    if (zpa_read_sample(&press, &traw, &ctrl0, &status) != 0) {
        g_zpa_busy = 0;
        return;
    }
    ALOGD("ZPA oneshot raw=%d hPa=%.2f temp=%d C=%.1f CTRL0=%02x STATUS=%02x",
          press, press / ZPA_HPA_DIV, traw, zpa_temp_c(traw), ctrl0, status);
    zpa_finish_locked(t, press, traw);
}

static int hall_gpio_raw(const char *path)
{
    char buf[8];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n;
    if (fd < 0)
        return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    return buf[0] == '0' ? 0 : (buf[0] == '1' ? 1 : -1);
}

static void probe_hall_input(void)
{
    DIR *dir;
    struct dirent *entry;
    if (g_hall_probed)
        return;
    g_hall_probed = 1;
    dir = opendir("/dev/input");
    if (dir) {
        while ((entry = readdir(dir))) {
            char path[128], name[128] = {0};
            int fd;
            if (strncmp(entry->d_name, "event", 5) != 0)
                continue;
            if (snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name) >= (int)sizeof(path))
                continue;
            fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0)
                continue;
            unsigned long caps[(SW_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
            unsigned long state[(SW_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
            if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && strcmp(name, HALL_INPUT_NAME) == 0 &&
                ioctl(fd, EVIOCGBIT(EV_SW, sizeof(caps)), caps) >= 0 &&
                (caps[SW_LID / (8 * sizeof(unsigned long))] & (1UL << (SW_LID % (8 * sizeof(unsigned long))))) &&
                (caps[SW_MACHINE_COVER / (8 * sizeof(unsigned long))] & (1UL << (SW_MACHINE_COVER % (8 * sizeof(unsigned long))))) &&
                ioctl(fd, EVIOCGSW(sizeof(state)), state) >= 0) {
                g_hall_fd = fd;
                g_hall_available = 3;
                ALOGI("Hall state from real kernel input switches: %s", path);
                break;
            }
            close(fd);
        }
        closedir(dir);
    }
    /* Real GPIO fallback for an older boot, without claiming kernel wakeup. */
    if (g_hall_fd < 0) {
        if (hall_gpio_raw(HALL_FRONT_PATH) >= 0) g_hall_available |= 1;
        if (hall_gpio_raw(HALL_BACK_PATH) >= 0) g_hall_available |= 2;
    }
}

static int hall_magnet_state(int handle)
{
    if (g_hall_fd >= 0) {
        unsigned long switches[(SW_MAX / (8 * sizeof(unsigned long))) + 1];
        int code = handle == HANDLE_HALL_FRONT ? SW_LID : SW_MACHINE_COVER;
        memset(switches, 0, sizeof(switches));
        if (ioctl(g_hall_fd, EVIOCGSW(sizeof(switches)), switches) < 0)
            return -1;
        return !!(switches[code / (8 * sizeof(unsigned long))] &
                  (1UL << (code % (8 * sizeof(unsigned long)))));
    }
    int raw = hall_gpio_raw(handle == HANDLE_HALL_FRONT ? HALL_FRONT_PATH : HALL_BACK_PATH);
    return raw < 0 ? -1 : !raw;
}

/* Measured polarity on both switches: 0=magnet absent, 1=magnet detected. */
static int hall_read(int handle, sensors_event_t *ev)
{
    int raw;
    float value;
    int *have;
    float *last;

    if (handle == HANDLE_HALL_FRONT) {
        have = &g_have_hall_front;
        last = &g_last_hall_front;
    } else {
        have = &g_have_hall_back;
        last = &g_last_hall_back;
    }
    raw = hall_magnet_state(handle);
    if (raw < 0)
        return -1;
    value = raw ? 1.0f : 0.0f;
    if (*have && value == *last)
        return 0;
    fill_common(ev, handle, handle == HANDLE_HALL_FRONT ? TYPE_HALL_FRONT : TYPE_HALL_BACK);
    ev->data[0] = value;
    *last = value;
    *have = 1;
    return 1;
}

static int apds_write(uint8_t reg, uint8_t val)
{
    return i2c_write_reg(g_i2c7, APDS_ADDR, (uint8_t)(APDS_CMD | reg), val);
}

static int apds_read(uint8_t reg, uint8_t *buf, uint16_t len)
{
    return i2c_read_regs(g_i2c7, APDS_ADDR, (uint8_t)(APDS_AUTO | reg), buf, len);
}

/* Factory calibration of this handset, copied from the DPP partition at boot. */
static void load_als_calibration(void)
{
    uint8_t buf[ALS_DPP_SIZE];
    size_t n = 0;
    FILE *fp = fopen(APDS_ALS_CAL_PATH, "re");
    als_cal_defaults(&g_als_cal);
    if (fp) {
        n = fread(buf, 1, sizeof(buf), fp);
        fclose(fp);
    }
    if (als_cal_parse(&g_als_cal, buf, n) == 0)
        ALOGI("ALS: factory calibration from DPP");
    else
        ALOGW("ALS: no valid DPP calibration (%zu bytes), using driver defaults", n);
}

static int apds_als_atime_cycles(void)
{
    return g_als_win_mode ? APDS_ATIME_CYCLES_WIN : APDS_ATIME_CYCLES;
}

static int64_t apds_als_settle_duration_ns(void)
{
    return g_als_win_mode ? APDS_ALS_SETTLE_WIN_NS : APDS_ALS_SETTLE_NS;
}

static void load_als_win_mode(void)
{
    char value[PROP_VALUE_MAX] = "";
    __system_property_get(WIN_ALS_PROPERTY, value);
    g_als_win_mode = (strcmp(value, "1") == 0 || strcmp(value, "true") == 0);
    if (g_als_win_mode)
        ALOGI("ALS: Windows timing/gain mode enabled (18 cycles / 49 ms)");
}

static int apds_init(void)
{
    uint8_t id = 0;
    load_als_win_mode();
    load_als_calibration();
    if (i2c_read_regs(g_i2c7, APDS_ADDR, (uint8_t)(APDS_CMD | APDS_ID), &id, 1) != 0)
        return -1;
    if (id != APDS_ID_VAL)
        ALOGW("APDS ID %02x (expected 39)", id);
    else
        ALOGI("APDS-9930 ID ok");
    apds_write(APDS_ENABLE, 0x00);
    apds_write(APDS_ATIME, (uint8_t)(256 - apds_als_atime_cycles()));
    apds_write(APDS_PTIME, 0xff);
    apds_write(APDS_WTIME, 0xff);
    apds_write(APDS_PPULSE, 0x08);
    apds_write(APDS_CONTROL, (uint8_t)(APDS_CONTROL_BASE | g_als_gain));
    return 0;
}

static int apds_write_retry(uint8_t reg, uint8_t val)
{
    int i;
    for (i = 0; i < 3; i++) {
        if (apds_write(reg, val) == 0)
            return 0;
    }
    return -1;
}

/*
 * Restart the ALS integration with g_als_want_gain so that the next sample uses
 * only that gain. After an I2C error g_als_restart stays set and the next poll
 * tries again; g_als_gain always is what the chip was last told.
 */
static void apds_restart_als(void)
{
    g_als_restart = 1;
    if (apds_write_retry(APDS_ENABLE, APDS_ENABLE_PON | APDS_ENABLE_PEN) != 0 ||
        apds_write_retry(APDS_ATIME, (uint8_t)(256 - apds_als_atime_cycles())) != 0 ||
        apds_write_retry(APDS_CONTROL,
                         (uint8_t)(APDS_CONTROL_BASE | g_als_want_gain)) != 0)
        return;
    g_als_gain = g_als_want_gain;
    if (apds_write_retry(APDS_ENABLE, APDS_ENABLE_PON | APDS_ENABLE_AEN |
                                      APDS_ENABLE_PEN) != 0)
        return;
    g_als_restart = 0;
    g_als_settle_ns = now_ns() + apds_als_settle_duration_ns();
}

static int apds_read_both(int *got_prox, sensors_event_t *prox,
                          int *got_light, sensors_event_t *light)
{
    uint8_t raw[6];
    uint16_t ch0, ch1, pdata;
    float distance;
    float lux;
    float step;
    unsigned next_gain;
    int skip = 0;
    int atime_cycles = apds_als_atime_cycles();
    *got_prox = 0;
    *got_light = 0;
    if (g_als_restart)
        apds_restart_als();
    if (apds_read(APDS_CDATAL, raw, 6) != 0)
        return -1;
    ch0 = (uint16_t)(raw[0] | (raw[1] << 8));
    ch1 = (uint16_t)(raw[2] | (raw[3] << 8));
    pdata = (uint16_t)(raw[4] | (raw[5] << 8));
    distance = pdata >= APDS_PROX_NEAR ? 0.0f : 5.0f;
    if ((g_enabled & (1 << HANDLE_PROX)) &&
        (!g_have_prox || distance != g_last_prox)) {
        fill_common(prox, HANDLE_PROX, SENSOR_TYPE_PROXIMITY);
        prox->distance = distance;
        g_last_prox = distance;
        g_have_prox = 1;
        *got_prox = 1;
    }
    if (!(g_enabled & (1 << HANDLE_LIGHT)) || g_als_restart ||
        now_ns() < g_als_settle_ns)
        return 0;
    if (g_als_win_mode) {
        next_gain = als_win_gain_step(ch0, atime_cycles, g_als_gain, &skip);
    } else {
        next_gain = als_next_gain(ch0, ch1, atime_cycles, g_als_gain);
        skip = als_skip_sample(ch0, ch1, atime_cycles, g_als_gain);
    }
    if (!skip &&
        als_lux(&g_als_cal, &g_als_state, ch0, ch1, atime_cycles,
                g_als_gain, &lux) == 0) {
        int report;
        if (g_als_win_mode) {
            report = als_win_should_report(g_have_light, g_last_light, lux);
        } else {
            /* Near darkness the brightness curve is steep: report smaller steps. */
            step = lux < 2.0f || g_last_light < 2.0f ? 0.1f : 1.0f;
            report = !g_have_light || fabsf(lux - g_last_light) >= step;
        }
        if (report) {
            fill_common(light, HANDLE_LIGHT, SENSOR_TYPE_LIGHT);
            light->light = lux;
            g_last_light = lux;
            g_have_light = 1;
            *got_light = 1;
        }
    }
    if (next_gain != g_als_gain) {
        g_als_want_gain = next_gain;
        apds_restart_als();
    }
    return 0;
}

static void load_accel_calibration(void)
{
    int version = 0;
    float x, y, z;
    char extra;
    FILE *fp;
    if (g_accel_calibration_loaded)
        return;
    g_accel_calibration_loaded = 1;
    fp = fopen(ACCEL_OFFSET_PATH, "r");
    if (!fp) {
        ALOGI("No device-specific accel offset; reporting uncalibrated measurements");
        return;
    }
    /* The optional file contains a measured static bias, not scale fitting or
     * normalization to gravity. No factory registers or NVM are modified.
     */
    int fields = fscanf(fp, "%d %f %f %f %c", &version, &x, &y, &z, &extra);
    fclose(fp);
    if (fields != 4 || version != 1 || !isfinite(x) || !isfinite(y) || !isfinite(z)
            || fabsf(x) > 5.0f || fabsf(y) > 5.0f || fabsf(z) > 5.0f) {
        ALOGE("Invalid device-specific accel offset; refusing calibration");
        return;
    }
    g_accel_offset[0] = x;
    g_accel_offset[1] = y;
    g_accel_offset[2] = z;
    g_accel_calibrated = 1;
    ALOGI("Loaded measured accel offset %.6f %.6f %.6f m/s2", x, y, z);
}

static int16_t be16(const uint8_t *p)
{
    return (int16_t)((p[0] << 8) | p[1]);
}

static int imu_icm_bank(uint8_t bank)
{
    return i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_BANK_SEL, bank) == 0;
}

static int imu_icm_wake(void)
{
    g_imu_raw = 0;
    if (!imu_icm_bank(ICM_BANK0))
        return 0;
    if (i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_PWR_MGMT_1, 0x01) != 0)
        return 0;
    usleep(100000);
    if (i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_PWR_MGMT_2, 0x00) != 0
            || i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_LP_CONFIG, 0x00) != 0)
        return 0;
    if (!imu_icm_bank(ICM_BANK2))
        return 0;
    int gyro_rc = i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_GYRO_CONFIG_1, ICM_GYRO_CONFIG_2000DPS);
    int accel_rc = i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_CONFIG, 0x01);
    uint8_t config = 0;
    int read_rc = i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_CONFIG, &config, 1);
    int bank_ok = imu_icm_bank(ICM_BANK0);
    g_imu_raw = gyro_rc == 0 && accel_rc == 0 && read_rc == 0 && config == 0x01
        && bank_ok;
    if (g_win && g_imu_raw)
        g_fifo.gyro_standby = 0;
    return g_imu_raw;
}

/* Bus access for talkman_steps.c, which selects the register bank itself. */
static int ts_bus_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len)
{
    uint8_t buf[1 + 256];
    (void)ctx;
    if (len > sizeof(buf) - 1)
        return -EINVAL;
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    return i2c_xfer(g_i2c4, IMU_ADDR, 0, buf, (uint16_t)(len + 1));
}

static int ts_bus_read(void *ctx, uint8_t reg, uint8_t *data, size_t len)
{
    (void)ctx;
    if (len > UINT16_MAX)
        return -EINVAL;
    return i2c_read_regs(g_i2c4, IMU_ADDR, reg, data, (uint16_t)len);
}

static void ts_bus_sleep_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    usleep(ms * 1000);
}

/* Decimal digits only, and they must fit. */
static int parse_total(const char *text, uint64_t *total)
{
    uint64_t value = 0;

    if (*text == '\0')
        return 0;
    for (; *text != '\0'; text++) {
        unsigned digit = (unsigned)(*text - '0');
        if (digit > 9 || value > (UINT64_MAX - digit) / 10)
            return 0;
        value = value * 10 + digit;
    }
    *total = value;
    return 1;
}

static void save_count_locked(uint64_t total)
{
    char value[PROP_VALUE_MAX];

    g_save_next_ns = now_ns() + STEPS_SAVE_NS;
    if (g_saved && g_saved_total == total)
        return;
    snprintf(value, sizeof(value), "%llu", (unsigned long long)total);
    if (__system_property_set(STEPS_TOTAL_PROPERTY, value) != 0) {
        ALOGE("cannot set %s", STEPS_TOTAL_PROPERTY);
        return;
    }
    g_saved = 1;
    g_saved_total = total;
}

static void save_total_locked(void)
{
    save_count_locked(g_ts.total);
}

/* Continue from an earlier HAL process of this boot, if there was one. */
static void load_total(void)
{
    char value[PROP_VALUE_MAX] = "";

    __system_property_get(STEPS_TOTAL_PROPERTY, value);
    g_saved = parse_total(value, &g_saved_total);
    if (!g_saved && value[0] != '\0')
        ALOGE("ignoring %s=%s", STEPS_TOTAL_PROPERTY, value);
    if (g_win)
        g_fifo.base = g_fifo.total = g_saved ? g_saved_total : 0;
    else
        ts_resume(&g_ts, g_saved ? &g_saved_total : NULL);
}

static int prop_is_true(const char *name)
{
    char value[PROP_VALUE_MAX] = "";

    __system_property_get(name, value);
    return strcmp(value, "1") == 0 || strcmp(value, "true") == 0;
}

/* Read the properties once and check the program file. No bus access. */
static void load_steps_image(void)
{
    static const struct ts_bus bus = {
        .write = ts_bus_write,
        .read = ts_bus_read,
        .sleep_ms = ts_bus_sleep_ms,
    };
    static int done;
    char value[PROP_VALUE_MAX] = "";
    int rc;

    if (done)
        return;
    done = 1;
    if (prop_is_true(MOTION_PROPERTY)) {
        g_motion_en = 1;
        g_sig_motion_en = prop_is_true(SIG_MOTION_PROPERTY);
        talkman_motion_init(&g_motion);
    }
    if (prop_is_true(BATCH_PROPERTY))
        g_batch_en = 1;
    __system_property_get(STEPS_BACKEND_PROPERTY, value);
    if (strcmp(value, "win") == 0) {
        g_win = 1;
        talkman_winsteps_init(&g_fifo.state);
        load_total();
#ifdef TALKMAN_WINSTEPS_STUB
        ALOGW("win step backend uses a stub: counts no steps");
#endif
        return;
    }
    __system_property_get(STEPS_PROPERTY, value);
    if (strcmp(value, "1") != 0 && strcmp(value, "true") != 0)
        return;
    ts_init(&g_ts, &bus);
    rc = ts_load_image_file(&g_ts, TS_IMAGE_PATH);
    if (rc != 0) {
        ALOGE("No step counter: %s: %s", TS_IMAGE_PATH, strerror(-rc));
        return;
    }
    load_total();
    g_steps_image = 1;
}

/* A HAL restart can find the counter still running. imu_icm_wake() would
 * overwrite its configuration, so identify the part without it then.
 */
static int imu_dmp_running(void)
{
    uint8_t who = 0, ctrl = 0;

    return imu_icm_bank(ICM_BANK0)
        && i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_WHO, &who, 1) == 0
        && who == ICM_WHO_TALKMAN
        && i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_USER_CTRL, &ctrl, 1) == 0
        && (ctrl & ICM_USER_CTRL_DMP_EN);
}

/*
 * A DMP keeps running across a HAL restart, and possibly across a warm reboot.
 * With the counter off nothing else would stop it. Only a read unless it runs.
 */
static void imu_stop_stray_dmp(void)
{
    uint8_t ctrl = 0;

    if (i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_USER_CTRL, &ctrl, 1) != 0
            || !(ctrl & ICM_USER_CTRL_DMP_EN))
        return;
    ALOGW("stopping a DMP left running by an earlier step counter");
    if (i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_USER_CTRL, 0) != 0
            || !imu_icm_bank(ICM_BANK2)
            || i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_DIV_1, 0) != 0
            || i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_DIV_2, 0) != 0)
        ALOGE("cannot stop it; power the phone off completely");
    imu_icm_bank(ICM_BANK0);
}

static int imu_try_icm(float *ax, float *ay, float *az)
{
    uint8_t who = 0, raw[6];

    if (!imu_icm_bank(ICM_BANK0))
        return 0;
    if (i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_WHO, &who, 1) != 0)
        return 0;
    /* Identify this board's actual 0xAB part. A power-register value alone
     * must never identify a different IMU as this device.
     */
    if (who != ICM_WHO_TALKMAN)
        return 0;
    if (!imu_icm_wake())
        return 0;
    if (!g_steps_image)
        imu_stop_stray_dmp();
    usleep(50000);
    if (i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_XOUT_H, raw, 6) != 0)
        return 0;
    *ax = be16(raw) * ACCEL_SCALE_MS2 - g_accel_offset[0];
    *ay = be16(raw + 2) * ACCEL_SCALE_MS2 - g_accel_offset[1];
    *az = be16(raw + 4) * ACCEL_SCALE_MS2 - g_accel_offset[2];
    /* Presence is verified by identity, configuration readback and a real
     * transfer. Do not permanently hide the sensor if the phone happens to
     * be moving/free-falling during its one-time initialization.
     */
    return 1;
}

static int imu_probe(void)
{
    float ax = 0, ay = 0, az = 0;
    uint8_t who = 0, pwr1 = 0;

    i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_WHO, &who, 1);
    i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_PWR_MGMT_1, &pwr1, 1);
    ALOGI("IMU 0x68 WHO=%02x PWR_MGMT_1=%02x (ICM-206xx, not BMI160)",
          who, pwr1);

    if (g_steps_image) {
        int running = imu_dmp_running();

        if (running && !g_ts.stale) {
            ALOGI("IMU map=ICM206xx, step counter already running");
            g_dmp_may_run = 1;
            return IMU_ICM;
        }
        /*
         * Nothing uses the chip yet: put the program in now, so that the
         * counter can start later without resetting a sensor in use.
         */
        int rc = ts_load(&g_ts);
        if (rc != 0)
            ALOGE("step counter program not loaded: %d", rc);
        else
            save_total_locked(); /* marks this boot */
        g_dmp_may_run = running && rc != 0;
    }
    if (imu_try_icm(&ax, &ay, &az)) {
        ALOGI("IMU map=ICM206xx accel=%.2f %.2f %.2f", ax, ay, az);
        return IMU_ICM;
    }
    ALOGW("IMU 0x68 not published (identity/configuration/sample transfer failed)");
    return IMU_NONE;
}

/* NOT 1:1 with Windows. Without a steps image g_ts.bus may be uninitialized. */
static int imu_idle_enabled(void)
{
    char value[PROP_VALUE_MAX] = "";

    __system_property_get("persist.vendor.sensors.talkman.idle", value);
    return !strcmp(value, "1") || !strcmp(value, "true");
}

static void imu_idle_locked(void)
{
    /* Motion and batching own the chip's power state themselves. */
    if (g_have_steps || g_motion_en || g_batch_en || g_imu_kind != IMU_ICM
            || (g_enabled & IMU_AG_MASK) || !imu_idle_enabled())
        return;
    if (!imu_icm_bank(ICM_BANK0) ||
            i2c_write_reg(g_i2c4, IMU_ADDR, ICM_REG_PWR_MGMT_1, ICM_PWR_SLEEP) != 0) {
        ALOGE("IMU idle sleep failed");
        return;
    }
    g_imu_raw = 0;
}

static void imu_enable(void)
{
    if (g_imu_kind == IMU_ICM)
        imu_icm_wake();
}

/* Stop the DMP if it runs, or may run. */
static void ts_stop_locked(void)
{
    g_imu_raw = 0;
    int rc = ts_stop(&g_ts);

    if (rc != 0) {
        ALOGE("step counter stop failed: %s", strerror(-rc));
        return;
    }
    g_dmp_may_run = 0;
    save_total_locked();
}

/* The chip was just reset or reconfigured: its data registers are not valid
 * yet, so do not report them at once.
 */
static void imu_settle_locked(void)
{
    g_next_ns[HANDLE_ACCEL] = g_next_ns[HANDLE_GYRO] = now_ns() + IMU_SETTLE_NS;
}

/* Waking stalls a running gyro for over 100 ms, so only do it when needed. */
static void imu_wake_if_needed_locked(void)
{
    uint8_t pwr = 0;

    /* A chip that was reset behind our back reads as asleep. */
    if (!g_imu_raw || !imu_icm_bank(ICM_BANK0)
            || i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_PWR_MGMT_1, &pwr, 1) != 0
            || (pwr & ICM_PWR_SLEEP)) {
        imu_icm_wake();
        imu_settle_locked();
    }
}

static int imu_sleep_locked(void)
{
    g_imu_raw = 0;
    return ts_imu_sleep(&g_ts);
}

/* The counter is not running: accel and gyro go on without the DMP. */
static void imu_fallback_locked(void)
{
    if (g_enabled & IMU_AG_MASK) {
        if (g_ts.running || g_dmp_may_run)
            ts_stop_locked();
        imu_wake_if_needed_locked();
        g_imu_fallback = 1;
    } else if (g_imu_fallback) {
        imu_sleep_locked();
        g_imu_fallback = 0;
    }
}

static void ts_failed_locked(const char *what, int rc)
{
    if (!g_ts_fail_logged) {
        ALOGE("step counter %s failed: %s (retrying)", what, strerror(-rc));
        g_ts_fail_logged = 1;
    }
    g_ts_mode = -1;
    g_dmp_may_run = 1;
    g_imu_raw = 0;
    g_backoff_ns = g_backoff_ns ? g_backoff_ns * 2 : STEPS_PERIOD_NS;
    if (g_backoff_ns > STEPS_MAX_BACKOFF_NS)
        g_backoff_ns = STEPS_MAX_BACKOFF_NS;
    /* Half a tick early, so that the tick at that time is not just missed. */
    g_retry_ns = now_ns() + g_backoff_ns - STEPS_PERIOD_NS / 2;
    if (++g_ts_failures >= STEPS_MAX_FAILURES) {
        ALOGE("step counter gives up until it is switched on again");
        g_retry_ns = INT64_MAX;
    }
    /* The failed attempt may have left the chip reset or half configured. */
    imu_fallback_locked();
    if (g_ts_failures >= STEPS_MAX_FAILURES && !(g_enabled & IMU_AG_MASK))
        imu_sleep_locked();
}

/* Loading the program resets the chip: wait until accel and gyro are off. */
static void ts_deferred_locked(void)
{
    if (!g_ts_deferred)
        ALOGI("step counter starts when accelerometer and gyroscope are off");
    g_ts_deferred = 1;
    g_ts_mode = -1;
    imu_fallback_locked();
}

/*
 * NOT 1:1 with Windows. ICM-20648 DS-000179 rev 1.5, banks 0 and 2.
 * 1125 / (44 + 1) = 25. With a raw accelerometer client use 1125 / 5
 * = 225 (above the HAL's 200 Hz maximum), then average groups of nine.
 * A fixed shared ODR avoids touching the chip on setDelay/batch.
 */
#define FIFO_STATUS_2 0x1b
#define FIFO_EN_1 0x66
#define FIFO_EN_2 0x67
#define FIFO_RST 0x68
#define FIFO_MODE 0x69
#define FIFO_COUNTH 0x70
#define FIFO_R_W 0x72
#define FIFO_CFG 0x76
#define FIFO_ENABLE 0x40
#define FIFO_ACCEL 0x10
#define FIFO_GYRO 0x0e
#define FIFO_BYTES 512
#define FIFO_FRAMES (FIFO_BYTES / 6)
#define FIFO_BATCH_RESERVED (FIFO_BYTES / 12) /* 42: accel + gyro shared */
#define FIFO_BATCH_MAX (FIFO_BYTES / 6)       /* 85: single sensor */
#define FIFO_PERIOD_NS (TALKMAN_WINSTEPS_SAMPLE_MS * 1000000LL)

static uint32_t motion_bit_for(int handle)
{
    switch (handle) {
    case HANDLE_SIG_MOTION: return TM_SIG_MOTION;
    case HANDLE_PICK_UP:    return TM_PICK_UP;
    case HANDLE_STATIONARY: return TM_STATIONARY;
    case HANDLE_MOTION:     return TM_MOTION;
    case HANDLE_DEV_ORIENT: return TM_DEV_ORIENT;
    default:                return 0u;
    }
}

static int fifo_write(uint8_t reg, uint8_t value)
{
    return i2c_write_reg(g_i2c4, IMU_ADDR, reg, value);
}

static int fifo_read(uint8_t reg, uint8_t *data, int n)
{
    return i2c_read_regs(g_i2c4, IMU_ADDR, reg, data, n);
}

static int fifo_plan_locked(int *out_stride, uint8_t *out_en2,
                            int *out_accel_batch, int *out_gyro_batch,
                            int64_t *out_alarm_ns)
{
    int dmp_active = g_steps_image && (g_enabled & (1 << HANDLE_STEPS));
    int need_steps = g_win && (g_enabled & (1 << HANDLE_STEPS));
    int need_motion = g_motion_en && (g_enabled & IMU_MOTION_MASK);
    int accel_batch = g_batch_en && (g_enabled & (1 << HANDLE_ACCEL))
        && g_max_latency_ns[HANDLE_ACCEL] > 0;
    int gyro_batch = g_batch_en && (g_enabled & (1 << HANDLE_GYRO))
        && g_max_latency_ns[HANDLE_GYRO] > 0;
    int need_25hz = need_steps || need_motion;
    int raw_accel = (g_enabled & (1 << HANDLE_ACCEL)) && !accel_batch;
    uint8_t en2 = 0;
    int stride = 0;
    int64_t alarm_ns = 0;

    if (!dmp_active && (need_25hz || accel_batch || gyro_batch)) {
        if (need_25hz || accel_batch)
            en2 |= FIFO_ACCEL;
        if (gyro_batch)
            en2 |= FIFO_GYRO;

        if (raw_accel) {
            stride = 9; /* 225 Hz for raw unbatched accel client */
        } else {
            int64_t min_p = FIFO_PERIOD_NS;
            if (accel_batch && g_period_ns[HANDLE_ACCEL] > 0
                    && g_period_ns[HANDLE_ACCEL] < min_p)
                min_p = g_period_ns[HANDLE_ACCEL];
            if (gyro_batch && g_period_ns[HANDLE_GYRO] > 0
                    && g_period_ns[HANDLE_GYRO] < min_p)
                min_p = g_period_ns[HANDLE_GYRO];
            if (min_p >= 40000000LL)
                stride = 1;       /* 25 Hz (div=44) */
            else if (min_p >= 13333333LL)
                stride = 3;       /* 75 Hz (div=14) */
            else if (min_p >= 8000000LL)
                stride = 5;       /* 125 Hz (div=8) */
            else
                stride = 9;       /* 225 Hz (div=4) */
        }

        int frame_bytes = ((en2 & FIFO_ACCEL) ? 6 : 0) + ((en2 & FIFO_GYRO) ? 6 : 0);
        int max_frames = FIFO_BYTES / frame_bytes;
        int64_t safe_ns;
        if (frame_bytes == 6 && stride == 1)
            safe_ns = 3000000000LL;
        else if (frame_bytes == 6 && stride == 9)
            safe_ns = 200000000LL;
        else
            safe_ns = ((int64_t)max_frames * FIFO_PERIOD_NS / stride) * 3 / 4;

        alarm_ns = safe_ns;
        if (accel_batch && g_max_latency_ns[HANDLE_ACCEL] < alarm_ns)
            alarm_ns = g_max_latency_ns[HANDLE_ACCEL];
        if (gyro_batch && g_max_latency_ns[HANDLE_GYRO] < alarm_ns)
            alarm_ns = g_max_latency_ns[HANDLE_GYRO];
        if (need_motion) {
            int64_t m_lat = (g_enabled & (1 << HANDLE_DEV_ORIENT)) ? 400000000LL
                : (g_enabled & (1 << HANDLE_PICK_UP)) ? 1000000000LL
                : 3000000000LL;
            if (m_lat < alarm_ns)
                alarm_ns = m_lat;
        }
        if (alarm_ns < 20000000LL)
            alarm_ns = 20000000LL;
        if (alarm_ns > safe_ns)
            alarm_ns = safe_ns;
    }

    if (out_stride)      *out_stride = stride;
    if (out_en2)         *out_en2 = en2;
    if (out_accel_batch) *out_accel_batch = (!dmp_active && accel_batch);
    if (out_gyro_batch)  *out_gyro_batch = (!dmp_active && gyro_batch);
    if (out_alarm_ns)    *out_alarm_ns = alarm_ns;
    return stride != 0;
}

/* Never change I2C_MST_EN, bypass, gyro range or the auxiliary bus. */
static int fifo_config_locked(int stride, uint8_t en2)
{
    uint8_t ctrl, status;
    uint8_t div = stride ? (uint8_t)(45 / stride - 1) : 0;
    int failed;

    if (!imu_icm_bank(ICM_BANK0) || fifo_read(ICM_REG_USER_CTRL, &ctrl, 1)
            || (ctrl & ICM_USER_CTRL_DMP_EN))
        return -EIO;
    ctrl &= ~FIFO_ENABLE;
    if (fifo_write(ICM_REG_USER_CTRL, ctrl) || fifo_write(FIFO_EN_2, 0)
            || fifo_write(FIFO_EN_1, 0) || fifo_write(FIFO_CFG, 0)
            || fifo_write(FIFO_MODE, stride ? 1 : 0)
            || fifo_write(FIFO_RST, 0x1f) || fifo_write(FIFO_RST, 0)
            || fifo_read(FIFO_STATUS_2, &status, 1))
        return -EIO;
    failed = !imu_icm_bank(ICM_BANK2)
        || fifo_write(ICM_REG_ACCEL_DIV_1, 0)
        || fifo_write(ICM_REG_ACCEL_DIV_2, div);
    if (!failed && (en2 & FIFO_GYRO)) {
        failed = fifo_write(ICM_REG_GYRO_SMPLRT_DIV, div);
        if (!failed)
            g_fifo.gyro_div_set = 1;
    } else if (!failed && g_fifo.gyro_div_set) {
        failed = fifo_write(ICM_REG_GYRO_SMPLRT_DIV, 0);
        if (!failed)
            g_fifo.gyro_div_set = 0;
    }
    if (!imu_icm_bank(ICM_BANK0) || failed)
        return -EIO;
    if (stride && en2 && (fifo_write(FIFO_EN_2, en2)
                          || fifo_write(ICM_REG_USER_CTRL, ctrl | FIFO_ENABLE)))
        return -EIO;
    return 0;
}

static void fifo_emit_motion_locked(const struct talkman_motion_events *mev)
{
    static const struct {
        int handle;
        int type;
        uint32_t bit;
        int oneshot;
    } map[5] = {
        { HANDLE_SIG_MOTION, SENSOR_TYPE_SIGNIFICANT_MOTION, TM_SIG_MOTION, 1 },
        { HANDLE_PICK_UP,    SENSOR_TYPE_PICK_UP_GESTURE,    TM_PICK_UP,    1 },
        { HANDLE_STATIONARY, SENSOR_TYPE_STATIONARY_DETECT,  TM_STATIONARY, 1 },
        { HANDLE_MOTION,     SENSOR_TYPE_MOTION_DETECT,      TM_MOTION,     1 },
        { HANDLE_DEV_ORIENT, SENSOR_TYPE_DEVICE_ORIENTATION, TM_DEV_ORIENT, 0 },
    };

    if (!mev || !mev->fired)
        return;
    for (int i = 0; i < 5; i++) {
        int h = map[i].handle;
        if (!(mev->fired & map[i].bit) || !(g_enabled & (1 << h)))
            continue;
        sensors_event_t ev;
        fill_common(&ev, h, map[i].type);
        ev.timestamp = mev->ts_ns[i];
        ev.data[0] = (h == HANDLE_DEV_ORIENT) ? (float)mev->orientation : 1.0f;
        enqueue_locked(&ev);
        if (map[i].oneshot) {
            g_enabled &= ~(1 << h);
            g_fifo.oneshot_fired = 1;
        }
    }
}

/* Every how many frames a batched client gets one: evenly spaced and never
 * slower than it asked for. */
static int fifo_decimate(int handle)
{
    int64_t n = (g_period_ns[handle] + 500000LL) * g_fifo.stride / FIFO_PERIOD_NS;

    return n < 1 ? 1 : n > 1000 ? 1000 : (int)n;
}

/* Return only complete, unambiguous frames. Snapshot mode prevents overwrite
 * while reading. Check for an overflow during the burst before committing it.
 */
/* The I2C controller times out on a read above 256 bytes (seen on the phone
 * with 294 and 300). FIFO_R_W does not advance, so the read can be split;
 * 240 is a whole number of 6 and 12 byte frames.
 */
#ifndef FIFO_READ_MAX
#define FIFO_READ_MAX 240
#endif
static int fifo_read_data(uint8_t *data, int bytes)
{
    for (int done = 0; done < bytes; done += FIFO_READ_MAX) {
        int n = bytes - done < FIFO_READ_MAX ? bytes - done : FIFO_READ_MAX;
        if (fifo_read(FIFO_R_W, data + done, n))
            return -EIO;
    }
    return 0;
}

static int fifo_drain_locked(void)
{
    uint8_t data[FIFO_BYTES], count[2], status, ctrl;
    float xyz[3][FIFO_FRAMES];
    int64_t ms[FIFO_FRAMES];
    int64_t now = now_ns();
    int fbytes = g_fifo.frame_bytes;
    int max_frames = fbytes ? FIFO_BYTES / fbytes : 0;
    int max_bytes = max_frames * fbytes;
    int need_25hz = (g_win && (g_enabled & (1 << HANDLE_STEPS)))
        || (g_motion_en && (g_enabled & IMU_MOTION_MASK));
    const float dps_to_rad = 3.14159265f / 180.0f;
    int n = 0;

    if (!fbytes || now < g_fifo.observed_ns || !imu_icm_bank(ICM_BANK0)
            || fifo_read(ICM_REG_USER_CTRL, &ctrl, 1)
            || (ctrl & (ICM_USER_CTRL_DMP_EN | FIFO_ENABLE)) != FIFO_ENABLE
            || fifo_read(FIFO_STATUS_2, &status, 1) || (status & 0x1f)
            || fifo_read(FIFO_COUNTH, count, 2))
        return -EIO;
    int bytes = ((count[0] & 0x1f) << 8) | count[1];
    /* No interrupt pin is used. Even without a latched status, a full
     * snapshot beyond its retention time is ambiguous.
     */
    if (bytes > max_bytes || bytes % fbytes
            || (bytes == max_bytes && now - g_fifo.observed_ns >
                (int64_t)max_frames * FIFO_PERIOD_NS / g_fifo.stride)
            || fifo_read_data(data, bytes)
            || fifo_read(FIFO_STATUS_2, &status, 1) || (status & 0x1f))
        return -EIO;

    /* Count samples, not wakeups. Correct initial phase for a first frame
     * that arrived early. A clock slip must not splice two different grids
     * into one continuous sequence.
     */
    int frames = bytes / fbytes;
    int64_t end = g_fifo.frame_base_ns +
        ((g_fifo.frame_seq + frames) * FIFO_PERIOD_NS) / g_fifo.stride;
    if (now - end > TALKMAN_WINSTEPS_GAP_MS * 1000000LL)
        return -EIO;
    if (frames && (end > now || now - end >= 2 * FIFO_PERIOD_NS)) {
        if (g_fifo.started) {
            if (g_win)
                talkman_winsteps_break(&g_fifo.state);
            if (g_motion_en)
                talkman_motion_break(&g_motion);
        }
        g_fifo.frame_base_ns = now - ((int64_t)frames * FIFO_PERIOD_NS) / g_fifo.stride;
        g_fifo.frame_seq = 0;
        g_fifo.last_ns = g_fifo.frame_base_ns;
    }
    g_fifo.observed_ns = now;

    for (int f = 0; f < frames; f++) {
        const uint8_t *p = data + f * fbytes;
        g_fifo.frame_seq++;
        int64_t f_ts = g_fifo.frame_base_ns +
            (g_fifo.frame_seq * FIFO_PERIOD_NS) / g_fifo.stride;

        if (g_fifo.en2 & FIFO_ACCEL) {
            int16_t raw_a[3];
            for (int j = 0; j < 3; j++)
                raw_a[j] = be16(p + 2 * j);
            p += 6;

            if (g_fifo.accel_batch && (g_enabled & (1 << HANDLE_ACCEL))) {
                if (g_fifo.accel_skip-- <= 0) {
                    sensors_event_t ev;
                    fill_common(&ev, HANDLE_ACCEL, SENSOR_TYPE_ACCELEROMETER);
                    ev.timestamp = f_ts;
                    ev.acceleration.x = raw_a[0] * ACCEL_SCALE_MS2 - g_accel_offset[0];
                    ev.acceleration.y = raw_a[1] * ACCEL_SCALE_MS2 - g_accel_offset[1];
                    ev.acceleration.z = raw_a[2] * ACCEL_SCALE_MS2 - g_accel_offset[2];
                    ev.acceleration.status = g_accel_calibrated
                        ? SENSOR_STATUS_ACCURACY_MEDIUM : SENSOR_STATUS_UNRELIABLE;
                    enqueue_locked(&ev);
                    g_fifo.accel_skip = fifo_decimate(HANDLE_ACCEL) - 1;
                }
            }
            if (need_25hz) {
                for (int j = 0; j < 3; j++)
                    g_fifo.sum[j] += raw_a[j];
                if (++g_fifo.used >= g_fifo.stride) {
                    for (int j = 0; j < 3; j++) {
                        xyz[j][n] = g_fifo.sum[j] * ACCEL_SCALE_MS2 / g_fifo.stride
                            - g_accel_offset[j];
                        g_fifo.sum[j] = 0;
                    }
                    g_fifo.used = 0;
                    g_fifo.last_ns = f_ts;
                    ms[n++] = f_ts / 1000000LL;
                }
            }
        }

        if (g_fifo.en2 & FIFO_GYRO) {
            int16_t raw_g[3];
            for (int j = 0; j < 3; j++)
                raw_g[j] = be16(p + 2 * j);
            if (g_fifo.gyro_batch && (g_enabled & (1 << HANDLE_GYRO))) {
                if (g_fifo.gyro_skip-- <= 0) {
                    sensors_event_t ev;
                    fill_common(&ev, HANDLE_GYRO, SENSOR_TYPE_GYROSCOPE);
                    ev.timestamp = f_ts;
                    ev.gyro.x = raw_g[0] / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
                    ev.gyro.y = raw_g[1] / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
                    ev.gyro.z = raw_g[2] / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
                    ev.gyro.status = SENSOR_STATUS_ACCURACY_MEDIUM;
                    enqueue_locked(&ev);
                    g_fifo.gyro_skip = fifo_decimate(HANDLE_GYRO) - 1;
                }
            }
        }
    }

    if (n) {
        if (g_win && (g_enabled & (1 << HANDLE_STEPS)))
            talkman_winsteps_push(&g_fifo.state, ms, xyz[0], xyz[1], xyz[2], n);
        if (g_motion_en && (g_enabled & IMU_MOTION_MASK)) {
            struct talkman_motion_events mev;
            talkman_motion_push(&g_motion, ms, xyz[0], xyz[1], xyz[2], n, &mev);
            fifo_emit_motion_locked(&mev);
        }
        g_fifo.started = 1;
    } else if (frames) {
        g_fifo.started = 1;
    }
    return 0;
}

static void fifo_report_locked(void)
{
    sensors_event_t ev;
    uint64_t walk, run;

    if (!g_win)
        return;
    talkman_winsteps_get(&g_fifo.state, &walk, &run, NULL, NULL);
    uint64_t count = UINT64_MAX;
    if (walk <= UINT64_MAX - g_fifo.base && run <= UINT64_MAX - g_fifo.base - walk)
        count = g_fifo.base + walk + run;
    if (count > g_fifo.total) {
        g_fifo.total = count;
        save_count_locked(count); /* volatile, cleared by reboot */
    }
    if (!(g_enabled & (1 << HANDLE_STEPS))
            || (g_have_count && g_fifo.total == g_last_count))
        return;
    fill_common(&ev, HANDLE_STEPS, SENSOR_TYPE_STEP_COUNTER);
    ev.u64.step_counter = g_last_count = g_fifo.total;
    g_have_count = 1;
    enqueue_locked(&ev);
}

/* Only wake-up sensors, and the counter that would lose steps, may wake the
 * phone. For the others the frames of a long sleep are lost, as Android
 * expects of a non-wake-up sensor. */
static int fifo_wake_locked(void)
{
    return (g_win && (g_enabled & (1 << HANDLE_STEPS)))
        || (g_motion_en && (g_enabled & IMU_ONESHOT_MASK));
}

/* One periodic wake alarm. No ICM interrupt fd exists in this HAL. */
static int fifo_alarm_locked(int64_t alarm_ns)
{
    struct itimerspec spec = { 0 };
    int wake = fifo_wake_locked();

    if (alarm_ns > 0) {
        /* A poll still waiting on the old timer is woken by the caller. */
        if (g_fifo.alarm >= 0 && wake != g_fifo.wake) {
            close(g_fifo.alarm);
            g_fifo.alarm = -1;
        }
        if (g_fifo.notify < 0)
            g_fifo.notify = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (g_fifo.notify < 0)
            return -errno;
        if (g_fifo.alarm < 0)
            g_fifo.alarm = timerfd_create(wake ? CLOCK_BOOTTIME_ALARM : CLOCK_BOOTTIME,
                                          TFD_CLOEXEC | TFD_NONBLOCK);
        if (g_fifo.alarm < 0)
            return -errno;
        g_fifo.wake = wake;
        spec.it_interval.tv_sec = alarm_ns / 1000000000LL;
        spec.it_interval.tv_nsec = alarm_ns % 1000000000LL;
        spec.it_value = spec.it_interval;
    }
    if (g_fifo.alarm >= 0 && timerfd_settime(g_fifo.alarm, 0, &spec, NULL))
        return -errno;
    g_fifo.alarm_ns = alarm_ns;
    return 0;
}

static void fifo_break_locked(void)
{
    if (g_win)
        talkman_winsteps_break(&g_fifo.state);
    if (g_motion_en)
        talkman_motion_break(&g_motion);
    g_fifo.started = 0;
    g_fifo.used = 0;
    memset(g_fifo.sum, 0, sizeof(g_fifo.sum));
    g_fifo.stride = 0;
    g_fifo.en2 = 0;
    g_fifo.frame_bytes = 0;
    g_fifo.accel_batch = 0;
    g_fifo.gyro_batch = 0;
    g_fifo.accel_skip = 0;
    g_fifo.gyro_skip = 0;
}

static int fifo_gyro_locked(int standby)
{
    if (g_fifo.gyro_standby == standby)
        return 0;
    if (!imu_icm_bank(ICM_BANK0) || fifo_write(ICM_REG_PWR_MGMT_2, standby ? 7 : 0))
        return -EIO;
    g_fifo.gyro_standby = standby;
    if (!standby && (g_enabled & (1 << HANDLE_GYRO)))
        g_next_ns[HANDLE_GYRO] = now_ns() + IMU_SETTLE_NS;
    return 0;
}

static int fifo_apply_locked(void)
{
    int stride = 0, accel_batch = 0, gyro_batch = 0;
    uint8_t en2 = 0;
    int64_t alarm_ns = 0;
    int rc;

    fifo_plan_locked(&stride, &en2, &accel_batch, &gyro_batch, &alarm_ns);
    int standby = stride && !(g_enabled & (1 << HANDLE_GYRO));
    if (stride == g_fifo.stride && en2 == g_fifo.en2
            && accel_batch == g_fifo.accel_batch && gyro_batch == g_fifo.gyro_batch
            && alarm_ns == g_fifo.alarm_ns
            && (!stride || g_fifo.wake == fifo_wake_locked()) && !fifo_gyro_locked(standby))
        return 0;
    if (g_fifo.stride) {
        if (!fifo_drain_locked())
            fifo_report_locked();
        /* Re-plan if a one-shot auto-disabled during the drain. */
        if (g_fifo.oneshot_fired) {
            g_fifo.oneshot_fired = 0;
            fifo_plan_locked(&stride, &en2, &accel_batch, &gyro_batch, &alarm_ns);
            standby = stride && !(g_enabled & (1 << HANDLE_GYRO));
        }
        fifo_break_locked();
    }
    rc = fifo_alarm_locked(alarm_ns);
    if (!rc)
        rc = fifo_gyro_locked(standby);
    if (!rc)
        rc = fifo_config_locked(stride, en2);
    if (rc) {
        ALOGE("IMU FIFO setup failed: %d", rc);
        fifo_alarm_locked(0);
        if (fifo_config_locked(0, 0))
            ALOGE("cannot restore raw accelerometer divider");
        if (fifo_gyro_locked(0))
            ALOGE("cannot restore gyroscope power");
        return rc;
    }
    g_fifo.stride = stride;
    g_fifo.en2 = en2;
    g_fifo.frame_bytes = ((en2 & FIFO_ACCEL) ? 6 : 0) + ((en2 & FIFO_GYRO) ? 6 : 0);
    g_fifo.accel_batch = accel_batch;
    g_fifo.gyro_batch = gyro_batch;
    g_fifo.last_ns = g_fifo.observed_ns = g_fifo.frame_base_ns = now_ns();
    g_fifo.frame_seq = 0;
    g_fifo.next_ns = g_fifo.last_ns;
    g_next_ns[HANDLE_STEPS] = g_fifo.last_ns;
    return 0;
}

static int fifo_owned_mask_locked(void)
{
    int m = 0;
    if (g_win && g_fifo.stride)
        m |= (1 << HANDLE_STEPS);
    if (g_motion_en && g_fifo.stride)
        m |= IMU_MOTION_MASK;
    if (g_fifo.accel_batch)
        m |= (1 << HANDLE_ACCEL);
    if (g_fifo.gyro_batch)
        m |= (1 << HANDLE_GYRO);
    return m;
}

static void fifo_sample_locked(void)
{
    g_fifo.oneshot_fired = 0;
    if (g_fifo.stride && fifo_drain_locked()) {
        ALOGW("IMU FIFO discontinuity; restarting");
        fifo_break_locked();
        imu_wake_if_needed_locked();
    }
    if (!g_fifo.stride || g_fifo.oneshot_fired) {
        g_fifo.oneshot_fired = 0;
        if (fifo_apply_locked()) {
            g_fifo.next_ns = now_ns() + STEPS_PERIOD_NS;
            g_next_ns[HANDLE_STEPS] = g_fifo.next_ns;
            return;
        }
    }
    fifo_report_locked();
    /* Drain opportunistically on other non-FIFO clients' polls. Only the alarm
     * schedules a wake for FIFO-only clients.
     */
    int non_fifo = g_enabled & ~fifo_owned_mask_locked();
    g_fifo.next_ns = now_ns() + (non_fifo ? FIFO_PERIOD_NS : g_fifo.alarm_ns);
    g_next_ns[HANDLE_STEPS] = g_fifo.next_ns;
}


/* With the step counter active, the only place that sets the IMU state. */
static void imu_apply_locked(void)
{
    int rc;

    if (g_enabled & (1 << HANDLE_STEPS)) {
        enum ts_mode mode = TS_MODE_STEPS_ONLY;
        if (g_enabled & (1 << HANDLE_GYRO))
            mode = TS_MODE_SHARED_GYRO;
        else if (g_enabled & (1 << HANDLE_ACCEL))
            mode = TS_MODE_SHARED_ACCEL;
        if (g_ts_mode == (int)mode)
            return;
        if (now_ns() < g_retry_ns) {
            imu_fallback_locked();
            return;
        }
        g_ts.no_load = (g_enabled & IMU_AG_MASK) != 0;
        rc = ts_start(&g_ts, mode);
        if (rc == TS_LOAD_DEFERRED) {
            ts_deferred_locked();
            return;
        }
        if (rc != 0) {
            ts_failed_locked("start", rc);
            return;
        }
        g_ts_mode = mode;
        g_dmp_may_run = 0;
        g_imu_raw = 0;
        g_ts_deferred = 0;
        g_imu_fallback = 0;
        imu_settle_locked();
        save_total_locked();
        return;
    }

    g_ts_mode = -1;
    g_imu_fallback = 0;
    g_ts_deferred = 0;
    if (g_ts.running || g_dmp_may_run)
        ts_stop_locked();
    if (g_enabled & IMU_AG_MASK) {
        imu_wake_if_needed_locked();
    } else {
        rc = imu_sleep_locked();
        if (rc != 0)
            ALOGE("IMU sleep failed: %s", strerror(-rc));
    }
}

/* Called once a second while the step counter is enabled. */
static void steps_sample_locked(void)
{
    sensors_event_t ev;
    uint64_t count = 0;
    unsigned restarts;
    int rc;

    if (g_ts_mode < 0 && now_ns() >= g_retry_ns
            && !(g_ts_deferred && (g_enabled & IMU_AG_MASK)))
        imu_apply_locked();
    if (g_ts_mode < 0)
        return;
    g_ts.no_load = (g_enabled & IMU_AG_MASK) != 0;
    restarts = g_ts.restarts;
    rc = ts_read(&g_ts, &count);
    if (rc == TS_LOAD_DEFERRED) {
        ts_deferred_locked();
        return;
    }
    if (rc != 0) {
        ts_failed_locked("read", rc);
        return;
    }
    if (g_ts.restarts != restarts) {
        g_imu_raw = 0;
        imu_settle_locked(); /* accel and gyro were set up again */
    }
    g_ts_fail_logged = 0;
    g_ts_failures = 0;
    g_backoff_ns = 0;
    g_retry_ns = 0;
    if (g_have_count && count == g_last_count)
        return;
    fill_common(&ev, HANDLE_STEPS, SENSOR_TYPE_STEP_COUNTER);
    ev.u64.step_counter = count;
    enqueue_locked(&ev);
    g_last_count = count;
    g_have_count = 1;
    if (now_ns() >= g_save_next_ns)
        save_total_locked();
}

static int imu_read_accel(sensors_event_t *ev)
{
    uint8_t raw[6];
    float ax, ay, az;

    if (g_imu_kind != IMU_ICM)
        return 0;
    if (!imu_icm_bank(ICM_BANK0))
        return -1;
    if (i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_ACCEL_XOUT_H, raw, 6) != 0) {
        g_imu_raw = 0;
        return -1;
    }
    ax = be16(raw) * ACCEL_SCALE_MS2 - g_accel_offset[0];
    ay = be16(raw + 2) * ACCEL_SCALE_MS2 - g_accel_offset[1];
    az = be16(raw + 4) * ACCEL_SCALE_MS2 - g_accel_offset[2];
    fill_common(ev, HANDLE_ACCEL, SENSOR_TYPE_ACCELEROMETER);
    ev->acceleration.x = ax;
    ev->acceleration.y = ay;
    ev->acceleration.z = az;
    ev->acceleration.status = g_accel_calibrated
        ? SENSOR_STATUS_ACCURACY_MEDIUM : SENSOR_STATUS_UNRELIABLE;
    return 1;
}

static int imu_read_gyro(sensors_event_t *ev)
{
    uint8_t raw[6];
    float gx, gy, gz;
    const float dps_to_rad = 3.14159265f / 180.0f;

    if (g_imu_kind != IMU_ICM)
        return 0;
    if (!imu_icm_bank(ICM_BANK0))
        return -1;
    if (i2c_read_regs(g_i2c4, IMU_ADDR, ICM_REG_GYRO_XOUT_H, raw, 6) != 0) {
        g_imu_raw = 0;
        return -1;
    }
    gx = be16(raw) / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
    gy = be16(raw + 2) / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
    gz = be16(raw + 4) / ICM_GYRO_LSB_PER_DPS * dps_to_rad;
    fill_common(ev, HANDLE_GYRO, SENSOR_TYPE_GYROSCOPE);
    ev->gyro.x = gx;
    ev->gyro.y = gy;
    ev->gyro.z = gz;
    ev->gyro.status = SENSOR_STATUS_ACCURACY_MEDIUM;
    return 1;
}

static void ensure_sensor_list(void)
{
    load_accel_calibration();
    if (g_imu_probed)
        return;
    if (open_buses() != 0) {
        memcpy(g_list, k_list, sizeof(k_list));
        g_list_n = (int)(sizeof(k_list) / sizeof(k_list[0]));
        return;
    }
    load_steps_image();
    g_imu_kind = imu_probe();
    if ((g_win || ((g_motion_en || g_batch_en) && !g_steps_image))
            && g_imu_kind == IMU_ICM && fifo_config_locked(0, 0)) {
        ALOGE("cannot initialize IMU FIFO");
        g_win = 0;
        g_motion_en = 0;
        g_batch_en = 0;
    }
    g_imu_probed = 1;
    probe_hall_input();
    if (!g_zpa_probed) {
        g_zpa_available = zpa_init() == 0;
        g_zpa_probed = 1;
    }
    g_list_n = 0;
    for (unsigned i = 0; i < sizeof(k_list) / sizeof(k_list[0]); i++) {
        int handle = k_list[i].handle;
        if (handle == HANDLE_HALL_FRONT && !(g_hall_available & 1)) continue;
        if (handle == HANDLE_HALL_BACK && !(g_hall_available & 2)) continue;
        if ((handle == HANDLE_TEMP || handle == HANDLE_PRESS) && !g_zpa_available) continue;
        g_list[g_list_n++] = k_list[i];
    }
    if (g_imu_kind != IMU_NONE) {
        g_list[g_list_n] = k_accel;
        if (g_batch_en && g_imu_kind == IMU_ICM) {
            g_list[g_list_n].fifoReservedEventCount = FIFO_BATCH_RESERVED;
            g_list[g_list_n].fifoMaxEventCount = FIFO_BATCH_MAX;
        }
        g_list_n++;
        g_list[g_list_n] = k_gyro;
        if (g_batch_en && g_imu_kind == IMU_ICM) {
            g_list[g_list_n].fifoReservedEventCount = FIFO_BATCH_RESERVED;
            g_list[g_list_n].fifoMaxEventCount = FIFO_BATCH_MAX;
        }
        g_list_n++;
        if (g_steps_image || g_win) {
            g_list[g_list_n] = k_steps;
            if (g_win) {
                g_list[g_list_n].name = "Talkman CPU Step Counter";
                g_list[g_list_n].power = k_accel.power;
            }
            g_list_n++;
            g_have_steps = 1;
        }
        if (g_motion_en && g_imu_kind == IMU_ICM) {
            if (g_sig_motion_en)
                g_list[g_list_n++] = k_sig_motion;
            g_list[g_list_n++] = k_pick_up;
            g_list[g_list_n++] = k_stationary;
            g_list[g_list_n++] = k_motion;
            g_list[g_list_n++] = k_dev_orient;
        }
        imu_idle_locked();
    }
}

static int open_buses(void)
{
    if (g_i2c4 < 0) {
        g_i2c4 = open(I2C4_PATH, O_RDWR | O_CLOEXEC);
        if (g_i2c4 < 0) {
            ALOGE("open %s: %s", I2C4_PATH, strerror(errno));
            return -errno;
        }
    }
    if (g_i2c7 < 0) {
        g_i2c7 = open(I2C7_PATH, O_RDWR | O_CLOEXEC);
        if (g_i2c7 < 0) {
            ALOGE("open %s: %s", I2C7_PATH, strerror(errno));
            return -errno;
        }
    }
    return 0;
}

static void sample_locked(void)
{
    int64_t t = now_ns();
    sensors_event_t ev;

    if ((g_enabled & (1 << HANDLE_ACCEL)) && !g_fifo.accel_batch
            && t >= g_next_ns[HANDLE_ACCEL]) {
        if (imu_read_accel(&ev) > 0)
            enqueue_locked(&ev);
        g_next_ns[HANDLE_ACCEL] = t + g_period_ns[HANDLE_ACCEL];
    }
    if ((g_enabled & (1 << HANDLE_GYRO)) && !g_fifo.gyro_batch
            && t >= g_next_ns[HANDLE_GYRO]) {
        if (imu_read_gyro(&ev) > 0)
            enqueue_locked(&ev);
        g_next_ns[HANDLE_GYRO] = t + g_period_ns[HANDLE_GYRO];
    }
    if ((g_enabled & (1 << HANDLE_MAG)) && t >= g_next_ns[HANDLE_MAG]) {
        int n = ak_read(&ev);
        if (n > 0)
            enqueue_locked(&ev);
        else
            ak_check_stall_locked();
        if (n == 0 && g_ak_retries < AK_RETRY_MAX) {
            g_ak_retries++;
            g_next_ns[HANDLE_MAG] = t + AK_RETRY_NS;
        } else {
            g_ak_retries = 0;
            g_next_ns[HANDLE_MAG] = t + g_period_ns[HANDLE_MAG];
        }
    }
    if ((g_enabled & ((1 << HANDLE_PROX) | (1 << HANDLE_LIGHT))) &&
        t >= g_next_ns[HANDLE_PROX]) {
        sensors_event_t prox, light;
        int gp, gl;
        if (apds_read_both(&gp, &prox, &gl, &light) == 0) {
            if (gp)
                enqueue_locked(&prox);
            if (gl)
                enqueue_locked(&light);
        }
        g_next_ns[HANDLE_PROX] = t + 100000000LL;
        g_next_ns[HANDLE_LIGHT] = g_next_ns[HANDLE_PROX];
    }
    if ((g_enabled & (1 << HANDLE_HALL_FRONT)) && t >= g_next_ns[HANDLE_HALL_FRONT]) {
        if (hall_read(HANDLE_HALL_FRONT, &ev) > 0)
            enqueue_locked(&ev);
        g_next_ns[HANDLE_HALL_FRONT] = t + 100000000LL;
    }
    if ((g_enabled & (1 << HANDLE_HALL_BACK)) && t >= g_next_ns[HANDLE_HALL_BACK]) {
        if (hall_read(HANDLE_HALL_BACK, &ev) > 0)
            enqueue_locked(&ev);
        g_next_ns[HANDLE_HALL_BACK] = t + 100000000LL;
    }
    if (g_steps_image && (g_enabled & (1 << HANDLE_STEPS))
            && t >= g_next_ns[HANDLE_STEPS]) {
        steps_sample_locked();
        g_next_ns[HANDLE_STEPS] = t + STEPS_PERIOD_NS;
    }
    if (g_motion_en && (g_enabled & IMU_MOTION_MASK)
            && g_steps_image && (g_enabled & (1 << HANDLE_STEPS))
            && t >= g_motion_direct_next_ns) {
        /* DMP owns the chip: feed motion detectors from 25 Hz direct accel. */
        if (imu_read_accel(&ev) > 0) {
            int64_t ms = t / 1000000LL;
            struct talkman_motion_events mev;
            talkman_motion_push(&g_motion, &ms,
                                &ev.acceleration.x, &ev.acceleration.y,
                                &ev.acceleration.z, 1, &mev);
            fifo_emit_motion_locked(&mev);
        }
        g_motion_direct_next_ns = t + FIFO_PERIOD_NS;
    }
    if ((g_fifo.stride || fifo_plan_locked(NULL, NULL, NULL, NULL, NULL))
            && t >= g_fifo.next_ns) {
        fifo_sample_locked();
    }
    zpa_sample_locked(t);
}

static void enqueue_flush_locked(int handle)
{
    sensors_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.version = sizeof(sensors_event_t);
    ev.sensor = 0;
    ev.type = SENSOR_TYPE_META_DATA;
    ev.timestamp = now_ns();
    ev.meta_data.what = META_DATA_FLUSH_COMPLETE;
    ev.meta_data.sensor = handle;
    enqueue_locked(&ev);
}

/* NOT 1:1 with Windows. Wake a poll blocked on either the legacy condition
 * variable or a suspend-aware alarm. eventfd retains the signal across unlock.
 */
static void signal_poll_locked(void)
{
    pthread_cond_signal(&g_cv);
    if (g_fifo.notify >= 0) {
        uint64_t one = 1;
        while (write(g_fifo.notify, &one, sizeof(one)) < 0 && errno == EINTR)
            ;
    }
}

static int imu_reconfigure_locked(int handle, int enabled)
{
    int rc = 0;
    int want_fifo = fifo_plan_locked(NULL, NULL, NULL, NULL, NULL);

    if (g_steps_image) {
        if (g_enabled & (1 << HANDLE_STEPS)) {
            if (g_fifo.stride)
                fifo_apply_locked();
            imu_apply_locked();
            if (g_motion_en && (g_enabled & IMU_MOTION_MASK))
                g_motion_direct_next_ns = now_ns();
            return 0;
        }
        if (g_ts.running || g_dmp_may_run)
            ts_stop_locked();
        if (want_fifo || g_fifo.stride) {
            if (want_fifo && !g_fifo.stride)
                imu_wake_if_needed_locked();
            rc = fifo_apply_locked();
            if (rc && enabled && (motion_bit_for(handle) != 0u)) {
                g_enabled &= ~(1 << handle);
                talkman_motion_set_enabled(&g_motion, motion_bit_for(handle), 0);
            }
            if (!want_fifo)
                imu_apply_locked();
            return rc;
        }
        imu_apply_locked();
        return 0;
    }

    if (g_win || g_motion_en || g_batch_en) {
        if ((enabled || want_fifo) && !g_fifo.stride)
            imu_wake_if_needed_locked();
        rc = fifo_apply_locked();
        if (rc && enabled && (handle == HANDLE_STEPS || motion_bit_for(handle) != 0u)) {
            g_enabled &= ~(1 << handle);
            if (motion_bit_for(handle))
                talkman_motion_set_enabled(&g_motion, motion_bit_for(handle), 0);
        } else if (rc && handle != HANDLE_STEPS && !motion_bit_for(handle)) {
            g_fifo.next_ns = now_ns() + STEPS_PERIOD_NS;
            g_next_ns[HANDLE_STEPS] = g_fifo.next_ns;
            rc = 0; /* keep raw clients running, retry FIFO from poll */
        }
    }
    return rc;
}

static int activate(struct sensors_poll_device_t *dev, int handle, int enabled)
{
    int idx = handle_index(handle);
    int rc = 0;
    uint32_t mbit = motion_bit_for(handle);
    (void)dev;
    if (idx < 0)
        return -EINVAL;
    pthread_mutex_lock(&g_lock);
    drop_handle_locked(handle);
    if (enabled) {
        g_enabled |= (1 << handle);
        if (g_period_ns[handle] <= 0)
            g_period_ns[handle] = 50000000;
        g_next_ns[handle] = now_ns();
        if (handle == HANDLE_MAG)
            ak_apply_period_locked();
        if (handle == HANDLE_PROX || handle == HANDLE_LIGHT) {
            apds_write(APDS_ENABLE,
                       APDS_ENABLE_PON | APDS_ENABLE_AEN | APDS_ENABLE_PEN);
            g_have_prox = 0;
            g_have_light = 0;
            if (handle == HANDLE_LIGHT) {
                /* Every activation starts at 16x, as Windows does. */
                g_als_want_gain = 2;
                apds_restart_als();
            }
        }
        if (handle == HANDLE_HALL_FRONT)
            g_have_hall_front = 0;
        if (handle == HANDLE_HALL_BACK)
            g_have_hall_back = 0;
        if (handle == HANDLE_PRESS || handle == HANDLE_TEMP) {
            zpa_prepare();
            g_period_ns[handle] = 200000000;
            g_zpa_busy = 0;
            g_zpa_saw_busy = 0;
        }
        if (handle == HANDLE_STEPS) {
            g_period_ns[handle] = STEPS_PERIOD_NS;
            g_have_count = 0;
            g_backoff_ns = 0; /* asked for again: try now */
            g_retry_ns = 0;
            g_ts_failures = 0;
        }
        if (mbit) {
            talkman_motion_set_enabled(&g_motion, mbit, 1);
            g_motion_direct_next_ns = now_ns();
        }
        if (!g_have_steps && !g_motion_en && !g_batch_en
                && (handle == HANDLE_ACCEL || handle == HANDLE_GYRO)) {
            imu_enable();
            if (!g_imu_raw && imu_idle_enabled()) {
                g_enabled &= ~(1 << handle);
                imu_idle_locked();
                pthread_mutex_unlock(&g_lock);
                return -EIO;
            }
        }
    } else {
        g_enabled &= ~(1 << handle);
        if (handle == HANDLE_ACCEL || handle == HANDLE_GYRO)
            imu_idle_locked();
        if (handle == HANDLE_MAG) {
            ak_set_mode(AK_CNTL2_POWER_DOWN);
            mag_cal_store_locked();
        }
        if ((g_enabled & ((1 << HANDLE_PROX) | (1 << HANDLE_LIGHT))) == 0)
            apds_write(APDS_ENABLE, 0x00);
        if (handle == HANDLE_HALL_FRONT)
            g_have_hall_front = 0;
        if (handle == HANDLE_HALL_BACK)
            g_have_hall_back = 0;
        if (mbit)
            talkman_motion_set_enabled(&g_motion, mbit, 0);
    }
    if ((g_have_steps || g_motion_en || g_batch_en)
            && (handle == HANDLE_ACCEL || handle == HANDLE_GYRO ||
                handle == HANDLE_STEPS || mbit)) {
        rc = imu_reconfigure_locked(handle, enabled);
    }
    if (g_fifo.stride && enabled) {
        g_fifo.next_ns = now_ns();
        g_next_ns[HANDLE_STEPS] = g_fifo.next_ns;
    }
    signal_poll_locked();
    pthread_mutex_unlock(&g_lock);
    ALOGI("activate handle=%d enabled=%d", handle, enabled);
    return rc;
}

static int set_delay(struct sensors_poll_device_t *dev, int handle,
                     int64_t period_ns)
{
    int idx = handle_index(handle);
    (void)dev;
    if (idx < 0)
        return -EINVAL;
    if ((handle == HANDLE_PRESS || handle == HANDLE_TEMP) &&
        period_ns < 200000000)
        period_ns = 200000000;
    if (period_ns < 5000000)
        period_ns = 5000000;
    if (period_ns > 1000000000LL)
        period_ns = 1000000000LL;
    if (handle == HANDLE_STEPS)
        period_ns = STEPS_PERIOD_NS;
    pthread_mutex_lock(&g_lock);
    g_period_ns[handle] = period_ns;
    if (handle == HANDLE_MAG && (g_enabled & (1 << HANDLE_MAG)))
        ak_apply_period_locked();
    if (g_batch_en && (handle == HANDLE_ACCEL || handle == HANDLE_GYRO)
            && (g_enabled & (1 << handle)) && g_max_latency_ns[handle] > 0)
        imu_reconfigure_locked(handle, 1);
    if ((g_win || g_motion_en || g_batch_en) && g_fifo.stride)
        signal_poll_locked();
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static void fifo_wait_locked(int64_t delta)
{
    struct pollfd fds[] = {
        { .fd = g_fifo.alarm, .events = POLLIN },
        { .fd = g_fifo.notify, .events = POLLIN },
    };
    struct timespec timeout = { delta / 1000000000LL, delta % 1000000000LL };
    int only_fifo = (g_enabled & ~fifo_owned_mask_locked()) == 0;
    uint64_t ticks;

    pthread_mutex_unlock(&g_lock);
    int ready = ppoll(fds, 2, only_fifo ? NULL : &timeout, NULL);
    pthread_mutex_lock(&g_lock);
    if (ready <= 0)
        return;
    if ((fds[1].revents & POLLIN) && g_fifo.notify == fds[1].fd) {
        while (read(g_fifo.notify, &ticks, sizeof(ticks)) < 0 && errno == EINTR)
            ;
    }
    if ((fds[0].revents & POLLIN) && g_fifo.alarm == fds[0].fd
            && read(g_fifo.alarm, &ticks, sizeof(ticks)) == sizeof(ticks)) {
        g_fifo.next_ns = 0;
        g_next_ns[HANDLE_STEPS] = 0;
    }
}

static int poll_events(struct sensors_poll_device_t *dev,
                       sensors_event_t *data, int count)
{
    int copied = 0;
    (void)dev;
    if (count <= 0)
        return -EINVAL;
    pthread_mutex_lock(&g_lock);
    while (g_qcount == 0) {
        struct timespec ts;
        int64_t now = now_ns();
        int fifo_mask = fifo_owned_mask_locked();
        int64_t delta = g_enabled == (1 << HANDLE_STEPS)
            ? STEPS_PERIOD_NS : 200000000LL;
        int64_t wake;
        int i;
        for (i = HANDLE_MAG; i <= N_SENSORS; i++) {
            if (fifo_mask & (1 << i))
                continue;
            if (motion_bit_for(i))
                continue;
            if ((g_enabled & (1 << i)) && g_next_ns[i] > 0) {
                int64_t d = g_next_ns[i] - now;
                if (d < delta)
                    delta = d;
            }
        }
        if (g_motion_en && (g_enabled & IMU_MOTION_MASK)
                && g_steps_image && (g_enabled & (1 << HANDLE_STEPS))) {
            int64_t d = g_motion_direct_next_ns - now;
            if (d < delta)
                delta = d;
        }
        if (g_zpa_busy && g_zpa_poll_ns - now < delta)
            delta = g_zpa_poll_ns - now;
        if (delta < 2000000LL)
            delta = 2000000LL;
        wake = mono_ns() + delta;
        ts.tv_sec = wake / 1000000000LL;
        ts.tv_nsec = wake % 1000000000LL;
        if (g_fifo.stride)
            fifo_wait_locked(delta);
        else
            pthread_cond_timedwait(&g_cv, &g_lock, &ts);
        if ((g_win || g_motion_en || g_batch_en) && !g_opened) {
            pthread_mutex_unlock(&g_lock);
            return -ENODEV;
        }
        sample_locked();
        if (g_qcount == 0 && g_enabled == 0) {
            /* Nothing enabled: wait for activate instead of spinning. */
            pthread_cond_wait(&g_cv, &g_lock);
        }
    }
    while (copied < count && g_qcount > 0) {
        data[copied++] = g_q[g_qhead];
        g_qhead = (g_qhead + 1) % QMAX;
        g_qcount--;
    }
    pthread_mutex_unlock(&g_lock);
    return copied;
}

static int batch(struct sensors_poll_device_1 *dev, int handle, int flags,
                 int64_t period_ns, int64_t max_latency_ns)
{
    int rc;
    (void)flags;
    if (max_latency_ns < 0)
        return -EINVAL;
    rc = set_delay(&dev->v0, handle, period_ns);
    if (rc != 0)
        return rc;
    if (g_batch_en && (handle == HANDLE_ACCEL || handle == HANDLE_GYRO)) {
        pthread_mutex_lock(&g_lock);
        g_max_latency_ns[handle] = max_latency_ns;
        if (g_enabled & (1 << handle)) {
            rc = imu_reconfigure_locked(handle, 1);
            signal_poll_locked();
        }
        pthread_mutex_unlock(&g_lock);
    }
    return rc;
}

static int flush_sensor(struct sensors_poll_device_1 *dev, int handle)
{
    int idx = handle_index(handle);
    (void)dev;
    if (idx < 0)
        return -EINVAL;
    if ((1 << handle) & IMU_ONESHOT_MASK)
        return -EINVAL; /* Android HAL 1.3: one-shot sensors cannot be flushed */
    pthread_mutex_lock(&g_lock);
    if ((g_enabled & (1 << handle)) == 0) {
        pthread_mutex_unlock(&g_lock);
        return -EINVAL;
    }
    if (g_fifo.stride && ((1 << handle) & fifo_owned_mask_locked()))
        fifo_sample_locked();
    else if (g_win && handle == HANDLE_STEPS)
        fifo_sample_locked();
    enqueue_flush_locked(handle);
    if (g_fifo.stride)
        signal_poll_locked();
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static int inject_sensor_data(struct sensors_poll_device_1 *dev,
                              const sensors_event_t *data)
{
    (void)dev;
    (void)data;
    return -EPERM;
}

static int close_sensors(struct hw_device_t *dev)
{
    (void)dev;
    pthread_mutex_lock(&g_lock);
    if (g_enabled & (1 << HANDLE_MAG)) {
        ak_set_mode(AK_CNTL2_POWER_DOWN);
        mag_cal_store_locked();
    }
    g_enabled = 0;
    if (g_motion_en)
        talkman_motion_init(&g_motion);
    if (g_win || g_motion_en || g_batch_en) {
        fifo_apply_locked();
        signal_poll_locked();
        if (g_fifo.alarm >= 0)
            close(g_fifo.alarm);
        if (g_fifo.notify >= 0)
            close(g_fifo.notify);
        g_fifo.alarm = g_fifo.notify = -1;
        drop_handle_locked(HANDLE_STEPS);
        for (int h = HANDLE_SIG_MOTION; h <= HANDLE_DEV_ORIENT; h++)
            drop_handle_locked(h);
        if (g_batch_en) {
            drop_handle_locked(HANDLE_ACCEL);
            drop_handle_locked(HANDLE_GYRO);
            g_max_latency_ns[HANDLE_ACCEL] = 0;
            g_max_latency_ns[HANDLE_GYRO] = 0;
        }
    }
    /* Stop a running counter while the bus is open; its total is kept. */
    if (g_have_steps && g_ts.running)
        imu_apply_locked();
    imu_idle_locked();
    g_ts_mode = -1;
    if (g_i2c4 >= 0) {
        close(g_i2c4);
        g_i2c4 = -1;
    }
    if (g_i2c7 >= 0) {
        close(g_i2c7);
        g_i2c7 = -1;
    }
    g_opened = 0;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static sensors_poll_device_1_t g_device;

static int open_sensors(const struct hw_module_t *module, const char *id,
                        struct hw_device_t **device)
{
    int err;
    if (!id || strcmp(id, SENSORS_HARDWARE_POLL) != 0)
        return -EINVAL;
    if (!g_cv_ready) {
        pthread_condattr_t attr;
        pthread_condattr_init(&attr);
        pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        pthread_cond_init(&g_cv, &attr);
        pthread_condattr_destroy(&attr);
        g_cv_ready = 1;
    }
    err = open_buses();
    if (err != 0)
        return err;
    ak_init();
    apds_init();
    pthread_mutex_lock(&g_lock);
    ensure_sensor_list();
    pthread_mutex_unlock(&g_lock);
    memset(&g_device, 0, sizeof(g_device));
    g_device.v0.common.tag = HARDWARE_DEVICE_TAG;
    g_device.v0.common.version = SENSORS_DEVICE_API_VERSION_1_3;
    g_device.v0.common.module = (struct hw_module_t *)module;
    g_device.v0.common.close = close_sensors;
    g_device.v0.activate = activate;
    g_device.v0.setDelay = set_delay;
    g_device.v0.poll = poll_events;
    g_device.batch = batch;
    g_device.flush = flush_sensor;
    g_device.inject_sensor_data = inject_sensor_data;
    g_opened = 1;
    *device = &g_device.v0.common;
    ALOGI("opened sensors poll device");
    return 0;
}

static int get_sensors_list(struct sensors_module_t *module,
                            struct sensor_t const **list)
{
    (void)module;
    pthread_mutex_lock(&g_lock);
    ensure_sensor_list();
    pthread_mutex_unlock(&g_lock);
    *list = g_list;
    ALOGI("get_sensors_list n=%d imu=%d", g_list_n, g_imu_kind);
    return g_list_n;
}

static int set_operation_mode(unsigned int mode)
{
    if (mode == SENSOR_HAL_NORMAL_MODE)
        return 0;
    return -EINVAL;
}

static struct hw_module_methods_t g_methods = {
    .open = open_sensors,
};

struct sensors_module_t HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = SENSORS_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = SENSORS_HARDWARE_MODULE_ID,
        .name = "Talkman I2C Sensors",
        .author = "talkman",
        .methods = &g_methods,
    },
    .get_sensors_list = get_sensors_list,
    .set_operation_mode = set_operation_mode,
};
