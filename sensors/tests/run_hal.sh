#!/bin/sh
# Host test of the sensors HAL. The baseline is the HAL before the step counter:
# BASELINE_HAL=<file>, BASE_REV, the parent of the commit that added
# talkman_steps.h, or HEAD.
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
#define SENSOR_TYPE_STEP_COUNTER 19
#define SENSOR_TYPE_DEVICE_PRIVATE_BASE 0x10000
#define SENSOR_STRING_TYPE_ACCELEROMETER "android.sensor.accelerometer"
#define SENSOR_STRING_TYPE_MAGNETIC_FIELD "android.sensor.magnetic_field"
#define SENSOR_STRING_TYPE_GYROSCOPE "android.sensor.gyroscope"
#define SENSOR_STRING_TYPE_LIGHT "android.sensor.light"
#define SENSOR_STRING_TYPE_PRESSURE "android.sensor.pressure"
#define SENSOR_STRING_TYPE_PROXIMITY "android.sensor.proximity"
#define SENSOR_STRING_TYPE_STEP_COUNTER "android.sensor.step_counter"
#define SENSOR_FLAG_WAKE_UP 1
#define SENSOR_FLAG_CONTINUOUS_MODE 0
#define SENSOR_FLAG_ON_CHANGE_MODE 2
#define SENSOR_STATUS_UNRELIABLE 0
#define SENSOR_STATUS_ACCURACY_MEDIUM 2
#define SENSOR_STATUS_ACCURACY_HIGH 3
#define META_DATA_FLUSH_COMPLETE 1
H

if [ -n "${BASELINE_HAL:-}" ]; then
    cp "$BASELINE_HAL" "$tmp/baseline_hal.c" # no git in this tree
else
    added=$(git -C "$src" log --diff-filter=A --format=%H -- talkman_steps.h | tail -n 1)
    base=${BASE_REV:-${added:+$added^}}
    git -C "$src" show "${base:-HEAD}:sensors/sensors_hal.c" > "$tmp/baseline_hal.c"
    # The one deliberate change since the baseline: the gyroscope range is +-2000 dps.
    sed -i -e 's/ICM_REG_GYRO_CONFIG_1, 0x01)/ICM_REG_GYRO_CONFIG_1, 0x07)/' \
        -e 's|/ 131\.0f|/ 16.4f|g' -e 's/\.resolution = 0\.001f,/.resolution = 0.001064f,/' \
        "$tmp/baseline_hal.c"
fi

flags="-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -ffp-contract=off -I$tmp/inc -I$src"
$cc $flags -DBASELINE -DHAL_SRC="\"$tmp/baseline_hal.c\"" \
    "$dir/test_sensors_hal.c" -o "$tmp/base" -lm -lpthread
$cc $flags -fPIC -c "$src/talkman_mag_cal.c" -o "$tmp/mag.o"
$cc $flags -DHAL_SRC="\"$src/sensors_hal.c\"" \
    "$dir/test_sensors_hal.c" "$tmp/mag.o" -o "$tmp/new" -lm -lpthread
cd "$tmp" # the magnetometer tests write their calibration file here

# The magnetometer has its own tests; its traffic is not part of the baseline.
"$tmp/base" trace | grep -v '^[RW] 0c: ' > "$tmp/base.txt"
for args in "" "0" "false" "1 noimage"; do
    # shellcheck disable=SC2086
    "$tmp/new" trace $args > "$tmp/new.txt"
    # The only addition: one read of USER_CTRL, to find a leftover DMP.
    [ "$(grep -c '^R 68: 03 1$' "$tmp/new.txt")" = 1 ]
    grep -v -e '^R 68: 03 1$' -e '^[RW] 0c: ' "$tmp/new.txt" > "$tmp/new_rest.txt"
    diff -u "$tmp/base.txt" "$tmp/new_rest.txt"
    echo "ok same list and bus trace as baseline: property '${args:-unset}'"
done

for t in list no_image no_imu modes events start_failure read_failure reopen \
         adopt left_running poll backoff accel_first settle gyro_scale total_writes \
         no_rewake failure_limit mag_scale mag_rate mag_calibration mag_bad_file mag_recovery mag_store_failure; do
    "$tmp/new" "$t"
done

if [ -f "$src/talkman_steps.c" ]; then
    $cc $flags -c "$src/talkman_steps.c" -o "$tmp/ts.o"
    $cc $flags -c "$src/talkman_steps_probe.c" -o "$tmp/probe.o"
    printf 'int __system_property_get(const char *n, char *v) { *v = 0; return 0; }\nint __system_property_set(const char *n, const char *v) { return 0; }\n' > "$tmp/prop.c"
    $cc "$tmp/probe.o" "$tmp/ts.o" "$tmp/prop.c" -o "$tmp/probe"
    $cc -shared -fPIC $flags "$src/sensors_hal.c" "$src/talkman_steps.c" "$tmp/mag.o" "$tmp/prop.c" \
        -Wl,--no-undefined -o "$tmp/hal.so" -lm -lpthread
    echo "ok real talkman_steps.c builds and links with the HAL and the probe"
    $cc $flags -Dfopen=test_fopen -c "$src/talkman_steps.c" -o "$tmp/ts_test.o"
    $cc $flags -DREAL_TS -DHAL_SRC="\"$src/sensors_hal.c\"" \
        "$dir/test_sensors_hal.c" "$tmp/ts_test.o" "$tmp/mag.o" -o "$tmp/real" -lm -lpthread
    for t in accel_first_real warm_reboot warm_reboot_accel restart_on restart_on_accel restart_off restart_low total_64bit total_text total_sign total_huge \
        preload no_reset_in_use verify_fails restart_settle stray_dmp; do
        "$tmp/real" "$t"
    done
else
    echo "SKIP: talkman_steps.c not present, real module not compiled"
fi
