/* Host-only: feed register frames to the real HAL event path. No hardware I/O. */
#include <stdarg.h>
#include "../sensors_hal.c"

static unsigned char status1, frame[8];

int __wrap_ioctl(int fd, unsigned long op, ...)
{
    va_list ap;
    struct i2c_rdwr_ioctl_data *xfer;
    (void)fd;
    va_start(ap, op);
    xfer = va_arg(ap, struct i2c_rdwr_ioctl_data *);
    va_end(ap);
    if (op != I2C_RDWR || xfer->nmsgs != 2)
        abort();
    struct i2c_msg *p = xfer->msgs;
    if (p[0].addr != AK_ADDR || p[1].addr != AK_ADDR || p[0].len != 1 ||
        p[0].flags != 0 || p[1].flags != I2C_M_RD)
        abort();
    if (*p[0].buf == AK_ST1 && p[1].len == 1)
        *p[1].buf = status1;
    else if (*p[0].buf == AK_HXL && p[1].len == sizeof(frame))
        memcpy(p[1].buf, frame, sizeof(frame));
    else
        abort();
    return 0;
}

static int sample(int ready, int overflow, int16_t x, int16_t y, int16_t z,
                  int expected_event, int expected_status)
{
    sensors_event_t ev = {0};
    uint16_t axes[] = { (uint16_t)x, (uint16_t)y, (uint16_t)z };
    status1 = ready;
    for (size_t i = 0; i < 3; ++i) {
        frame[2*i] = axes[i] & 0xff;
        frame[2*i+1] = axes[i] >> 8;
    }
    frame[7] = overflow ? 0x08 : 0;
    int event = ak_read(&ev);
    if (event != expected_event)
        return 1;
    if (!expected_event)
        return 0;
    if (ev.type != SENSOR_TYPE_MAGNETIC_FIELD || ev.sensor != HANDLE_MAG ||
        ev.magnetic.x != x * AK_SCALE_UT || ev.magnetic.y != y * AK_SCALE_UT ||
        ev.magnetic.z != z * AK_SCALE_UT || ev.magnetic.status != expected_status) {
        fprintf(stderr, "sample %d,%d,%d: status %d, expected %d; expected original axes\n",
                x, y, z, ev.magnetic.status, expected_status);
        return 1;
    }
    return 0;
}

int main(void)
{
    int failures = 0;
    failures += sample(1, 0, 0, 0, 0, 1, SENSOR_STATUS_UNRELIABLE);
    failures += sample(1, 0, 0, -267, 0, 1, SENSOR_STATUS_ACCURACY_LOW);
    failures += sample(1, 0, 1, 0, 0, 1, SENSOR_STATUS_ACCURACY_LOW);
    failures += sample(1, 0, 0, 0, 1, 1, SENSOR_STATUS_ACCURACY_LOW);
    failures += sample(0, 0, 0, -267, 0, 0, 0);
    failures += sample(1, 1, 0, -267, 0, 0, 0);
    /* Nonfinite data cannot come from signed chip bytes; check policy in isolation. */
    failures += ak_raw_status(NAN, 1, 2) != SENSOR_STATUS_UNRELIABLE;
    failures += ak_raw_status(1, INFINITY, 2) != SENSOR_STATUS_UNRELIABLE;
    failures += ak_raw_status(1, 2, -INFINITY) != SENSOR_STATUS_UNRELIABLE;
    if (!failures)
        puts("PASS: AK09912 raw event values, confidence, ready and overflow gates");
    return failures != 0;
}
