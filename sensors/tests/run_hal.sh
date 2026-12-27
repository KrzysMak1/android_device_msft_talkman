#!/bin/sh
# Compare complete transactions with HEAD, including the optional real DMP.
set -eu
dir=$(cd "$(dirname "$0")" && pwd)
src=$(dirname "$dir")
tmp=$(mktemp -d)
[ -n "${KEEP_TMP:-}" ] || trap 'rm -rf "$tmp"' EXIT
cc=${CC:-cc}

mkdir -p "$tmp/inc/hardware" "$tmp/inc/log" "$tmp/inc/sys"

cat > "$tmp/inc/log/log.h" <<'H'
#include <stdio.h>
#define ALOG_STUB(...) do { if (0) printf(__VA_ARGS__); } while (0)
#define ALOGD ALOG_STUB
#define ALOGI ALOG_STUB
#define ALOGW ALOG_STUB
#define ALOGE ALOG_STUB
H

cat > "$tmp/inc/sys/system_properties.h" <<'H'
#define PROP_VALUE_MAX 92
int __system_property_get(const char *name, char *value);
int __system_property_set(const char *name, const char *value);
H

cat > "$tmp/inc/hardware/sensors.h" <<'H'
#pragma once
#include <stdint.h>
struct hw_module_t;
struct hw_device_t;
struct hw_module_methods_t {
    int (*open)(const struct hw_module_t *, const char *, struct hw_device_t **);
};
struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version, hal_api_version;
    const char *id, *name, *author;
    struct hw_module_methods_t *methods;
};
struct hw_device_t {
    uint32_t tag, version;
    struct hw_module_t *module;
    int (*close)(struct hw_device_t *);
};
struct sensor_t {
    const char *name, *vendor;
    int version, handle, type;
    float maxRange, resolution, power;
    int32_t minDelay;
    uint32_t fifoReservedEventCount, fifoMaxEventCount;
    const char *stringType, *requiredPermission;
    int64_t maxDelay;
    uint64_t flags;
};
typedef struct { float x, y, z; int8_t status; } sensors_vec_t;
typedef struct { int32_t what, sensor; } meta_data_event_t;
typedef struct sensors_event_t {
    int32_t version, sensor, type, reserved0;
    int64_t timestamp;
    union {
        float data[16];
        sensors_vec_t acceleration, magnetic, gyro;
        float distance, light, pressure;
        meta_data_event_t meta_data;
        union { uint64_t data[8]; uint64_t step_counter; } u64;
    };
} sensors_event_t;
struct sensors_poll_device_t {
    struct hw_device_t common;
    int (*activate)(struct sensors_poll_device_t *, int, int);
    int (*setDelay)(struct sensors_poll_device_t *, int, int64_t);
    int (*poll)(struct sensors_poll_device_t *, sensors_event_t *, int);
};
typedef struct sensors_poll_device_1 {
    struct sensors_poll_device_t v0;
    int (*batch)(struct sensors_poll_device_1 *, int, int, int64_t, int64_t);
    int (*flush)(struct sensors_poll_device_1 *, int);
    int (*inject_sensor_data)(struct sensors_poll_device_1 *, const sensors_event_t *);
} sensors_poll_device_1_t;
struct sensors_module_t {
    struct hw_module_t common;
    int (*get_sensors_list)(struct sensors_module_t *, struct sensor_t const **);
    int (*set_operation_mode)(unsigned int);
};
#define HAL_MODULE_INFO_SYM HMI
#define HARDWARE_MODULE_TAG 1
#define HARDWARE_DEVICE_TAG 2
#define HARDWARE_HAL_API_VERSION 0x0100
#define SENSORS_HARDWARE_MODULE_ID "sensors"
#define SENSORS_HARDWARE_POLL "poll"
#define SENSORS_MODULE_API_VERSION_0_1 1
#define SENSORS_DEVICE_API_VERSION_1_3 0x103
#define SENSOR_HAL_NORMAL_MODE 0
#define SENSOR_TYPE_META_DATA 0
#define SENSOR_TYPE_ACCELEROMETER 1
#define SENSOR_TYPE_MAGNETIC_FIELD 2
#define SENSOR_TYPE_GYROSCOPE 4
#define SENSOR_TYPE_LIGHT 5
#define SENSOR_TYPE_PRESSURE 6
#define SENSOR_TYPE_PROXIMITY 8
#define SENSOR_TYPE_SIGNIFICANT_MOTION 17
#define SENSOR_TYPE_STEP_COUNTER 19
#define SENSOR_TYPE_PICK_UP_GESTURE 25
#define SENSOR_TYPE_DEVICE_ORIENTATION 27
#define SENSOR_TYPE_STATIONARY_DETECT 29
#define SENSOR_TYPE_MOTION_DETECT 30
#define SENSOR_TYPE_DEVICE_PRIVATE_BASE 0x10000
#define SENSOR_STRING_TYPE_ACCELEROMETER "android.sensor.accelerometer"
#define SENSOR_STRING_TYPE_MAGNETIC_FIELD "android.sensor.magnetic_field"
#define SENSOR_STRING_TYPE_GYROSCOPE "android.sensor.gyroscope"
#define SENSOR_STRING_TYPE_LIGHT "android.sensor.light"
#define SENSOR_STRING_TYPE_PRESSURE "android.sensor.pressure"
#define SENSOR_STRING_TYPE_PROXIMITY "android.sensor.proximity"
#define SENSOR_STRING_TYPE_SIGNIFICANT_MOTION "android.sensor.significant_motion"
#define SENSOR_STRING_TYPE_STEP_COUNTER "android.sensor.step_counter"
#define SENSOR_STRING_TYPE_PICK_UP_GESTURE "android.sensor.pick_up_gesture"
#define SENSOR_STRING_TYPE_DEVICE_ORIENTATION "android.sensor.device_orientation"
#define SENSOR_STRING_TYPE_STATIONARY_DETECT "android.sensor.stationary_detect"
#define SENSOR_STRING_TYPE_MOTION_DETECT "android.sensor.motion_detect"
#define SENSOR_FLAG_WAKE_UP 1
#define SENSOR_FLAG_CONTINUOUS_MODE 0
#define SENSOR_FLAG_ON_CHANGE_MODE 2
#define SENSOR_FLAG_ONE_SHOT_MODE 4
#define SENSOR_STATUS_UNRELIABLE 0
#define SENSOR_STATUS_ACCURACY_MEDIUM 2
#define SENSOR_STATUS_ACCURACY_HIGH 3
#define META_DATA_FLUSH_COMPLETE 1
H

if [ -n "${BASELINE_HAL:-}" ]; then
    cp "$BASELINE_HAL" "$tmp/baseline_hal.c" # no git in this tree
else
    git -C "$src" show "${BASE_REV:-HEAD}:sensors/sensors_hal.c" > "$tmp/baseline_hal.c"
fi

flags="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -ffp-contract=off -I$tmp/inc -I$src"
flags="$flags -D_GNU_SOURCE ${CFLAGS:-}"
$cc $flags -fPIC -c "$src/talkman_mag_cal.c" -o "$tmp/mag.o"
$cc $flags -fPIC -c "$src/talkman_winsteps_stub.c" -o "$tmp/win.o"
wingest=$src/talkman_wingest.c
[ -f "$wingest" ] || wingest=$src/talkman_wingest_stub.c
$cc $flags -fPIC -c "$wingest" -o "$tmp/wingest.o"
$cc $flags -fPIC -c "$src/talkman_motion.c" -o "$tmp/motion.o"
$cc $flags -DHAL_SRC="\"$src/sensors_hal.c\"" \
    "$dir/test_sensors_hal.c" "$tmp/mag.o" "$tmp/win.o" "$tmp/wingest.o" "$tmp/motion.o" \
    -o "$tmp/new" -lm -lpthread
cd "$tmp" # the magnetometer tests write their calibration file here

for t in list no_image no_imu modes events start_failure read_failure reopen \
         adopt left_running poll backoff accel_first settle gyro_scale total_writes \
         no_rewake failure_limit mag_scale mag_rate mag_calibration mag_bad_file mag_recovery mag_store_failure; do
    "$tmp/new" "$t"
done

if [ -f "$src/talkman_steps.c" ]; then
    $cc $flags -c "$src/talkman_steps.c" -o "$tmp/ts.o"
    $cc $flags -c "$src/talkman_steps_probe.c" -o "$tmp/probe.o"
    printf 'int __system_property_get(const char *n, char *v) { *v = 0; return 0; }\nint __system_property_set(const char *n, const char *v) { return 0; }\n' > "$tmp/prop.c"
    $cc $flags "$tmp/probe.o" "$tmp/ts.o" "$tmp/prop.c" -o "$tmp/probe"
    $cc -shared -fPIC $flags "$src/sensors_hal.c" "$src/talkman_steps.c" "$tmp/mag.o" "$tmp/win.o" \
        "$tmp/wingest.o" "$tmp/motion.o" "$tmp/prop.c" \
        -Wl,--no-undefined -o "$tmp/hal.so" -lm -lpthread
    echo "ok real talkman_steps.c builds and links with the HAL and the probe"
    $cc $flags -Dfopen=test_fopen -c "$src/talkman_steps.c" -o "$tmp/ts_test.o"
    $cc $flags -DREAL_TS -DWIN_TEST -DBASELINE -DHAL_SRC="\"$tmp/baseline_hal.c\"" \
        "$dir/test_sensors_hal.c" "$tmp/ts_test.o" "$tmp/mag.o" "$tmp/win.o" -o "$tmp/base" -lm -lpthread
    $cc $flags -DREAL_TS -DWIN_TEST -DHAL_SRC="\"$src/sensors_hal.c\"" \
        "$dir/test_sensors_hal.c" "$tmp/ts_test.o" "$tmp/mag.o" "$tmp/win.o" \
        "$tmp/wingest.o" "$tmp/motion.o" \
        -Wl,--wrap=talkman_winsteps_push,--wrap=talkman_winsteps_break,--wrap=talkman_winsteps_get \
        -o "$tmp/real" -lm -lpthread
    # The same without the split of long FIFO reads, to compare with HEAD.
    $cc $flags -DFIFO_READ_MAX=512 -DREAL_TS -DWIN_TEST -DHAL_SRC="\"$src/sensors_hal.c\"" \
        "$dir/test_sensors_hal.c" "$tmp/ts_test.o" "$tmp/mag.o" "$tmp/win.o" \
        "$tmp/wingest.o" "$tmp/motion.o" \
        -Wl,--wrap=talkman_winsteps_push,--wrap=talkman_winsteps_break,--wrap=talkman_winsteps_get \
        -o "$tmp/whole" -lm -lpthread
    for prop in "" 0 false 1 true; do
        "$tmp/base" trace "$prop" > "$tmp/base.txt"
        "$tmp/whole" trace "$prop" > "$tmp/new.txt"
        cmp "$tmp/base.txt" "$tmp/new.txt"
        echo "ok identical HEAD trace (DMP '${prop:-unset}', motion/batch unset)"
    done
    for mb in 0 false; do
        "$tmp/base" trace "" > "$tmp/base.txt"
        "$tmp/whole" trace "" "$mb" "$mb" > "$tmp/new.txt"
        cmp "$tmp/base.txt" "$tmp/new.txt"
        echo "ok identical HEAD trace (motion='$mb', batch='$mb')"
    done
    "$tmp/base" trace "" "" "" win > "$tmp/base.txt"
    "$tmp/whole" trace "" "" "" win > "$tmp/new.txt"
    cmp "$tmp/base.txt" "$tmp/new.txt"
    echo "ok identical HEAD trace (steps_backend='win', motion/batch unset)"
    if [ -f "$dir/test_wingest.c" ]; then
        $cc $flags "$dir/test_wingest.c" "$tmp/wingest.o" "$tmp/motion.o" -o "$tmp/wingest" -lm
        "$tmp/wingest"
    else
        echo "SKIP: the Windows gesture algorithm is not in this tree"
    fi
    "$tmp/real" win
    "$tmp/real" win_priority
    for t in motion_false_triggers motion_oneshot_and_orient motion_disable_during_event \
             motion_overflow_and_suspend batch_accel_gyro batch_no_wake batch_rates batch_coexist_dmp; do
        "$tmp/real" "$t"
    done
    for t in accel_first_real warm_reboot warm_reboot_accel restart_on restart_on_accel restart_off restart_low total_64bit total_text total_sign total_huge \
        preload no_reset_in_use verify_fails restart_settle stray_dmp idle; do
        "$tmp/real" "$t"
    done
else
    echo "SKIP: talkman_steps.c not present, real module not compiled"
fi
