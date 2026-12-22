#ifndef TALKMAN_SENSOR_TEMPERATURE_H
#define TALKMAN_SENSOR_TEMPERATURE_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define TALKMAN_TEMP_PROP "persist.camera.talkman.sensortemp"
#ifndef TALKMAN_TEMP_PATH
#define TALKMAN_TEMP_PATH "/data/vendor/camera/imx230-temperature"
#endif
#define TALKMAN_TEMP_MAGIC 0x32504d54u
#define TALKMAN_TEMP_READ_INTERVAL_US 1000000u
#define TALKMAN_TEMP_MAX_AGE_US 2000000u
#define TALKMAN_TEMP_MAX_AFTER_US 1500000u
#define TALKMAN_TEMP_HISTORY_US 300000000u
#define TALKMAN_TEMP_HISTORY_SIZE 300
#define TALKMAN_TEMP_MAX_FRAMES 3

struct talkman_temp_sample {
    uint64_t time_us, start_us, stop_us;
    int32_t celsius;
    uint32_t generation;
};
struct talkman_temp_record {
    uint32_t magic, count, next, reserved;
    struct talkman_temp_sample samples[TALKMAN_TEMP_HISTORY_SIZE];
};
_Static_assert(sizeof(struct talkman_temp_record) == 9616, "temperature IPC ABI");

enum talkman_temp_status {
    TEMP_OK, TEMP_RAW_CLOCK, TEMP_RAW_TOO_OLD, TEMP_OPEN, TEMP_RECORD, TEMP_UNLOCKED,
    TEMP_NO_STREAM, TEMP_NO_NEAR_SAMPLE,
};

static inline enum talkman_temp_status talkman_temp_snapshot(struct talkman_temp_record *record)
{
    /* A reader can race rename and open the inode whose lock just expired. */
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        int fd = open(TALKMAN_TEMP_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0)
            return TEMP_OPEN;
        struct stat st;
        int valid = !fstat(fd, &st) && S_ISREG(st.st_mode) &&
                    st.st_size == sizeof(*record) &&
                    pread(fd, record, sizeof(*record), 0) == sizeof(*record);
        int live = flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK;
        close(fd);
        if (!valid || record->magic != TALKMAN_TEMP_MAGIC ||
            record->count > TALKMAN_TEMP_HISTORY_SIZE ||
            record->next >= TALKMAN_TEMP_HISTORY_SIZE)
            return TEMP_RECORD;
        if (live)
            return TEMP_OK;
    }
    return TEMP_UNLOCKED;
}

static inline enum talkman_temp_status talkman_temp_select(
    const struct talkman_temp_record *record, uint64_t now, uint64_t raw,
    struct talkman_temp_sample *sample)
{
    if (!raw || now < raw)
        return TEMP_RAW_CLOCK;
    if (now - raw >= TALKMAN_TEMP_HISTORY_US)
        return TEMP_RAW_TOO_OLD;
    int stream = 0;
    struct talkman_temp_sample after = {0};
    for (unsigned i = 0; i < record->count; ++i) {
        unsigned index = (record->next + TALKMAN_TEMP_HISTORY_SIZE - 1 - i) %
                         TALKMAN_TEMP_HISTORY_SIZE;
        struct talkman_temp_sample s = record->samples[index];
        if (!s.generation || !s.start_us || raw < s.start_us ||
            (s.stop_us && raw >= s.stop_us) || s.time_us < s.start_us ||
            (s.stop_us && s.time_us >= s.stop_us) || s.time_us > now ||
            s.celsius <= -128 || s.celsius > 127)
            continue;
        stream = 1;
        if (s.time_us <= raw) {
            if (raw - s.time_us <= TALKMAN_TEMP_MAX_AGE_US) {
                *sample = s;
                return TEMP_OK;
            }
        } else if (s.time_us - raw <= TALKMAN_TEMP_MAX_AFTER_US) {
            after = s;
        }
    }
    if (after.time_us) {
        *sample = after;
        return TEMP_OK;
    }
    return stream ? TEMP_NO_NEAR_SAMPLE : TEMP_NO_STREAM;
}

#endif
