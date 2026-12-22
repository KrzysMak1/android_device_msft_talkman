/* Included by the pinned ARM32 ioctl observer. All accesses are serialized
 * with the module's native ioctl and close calls by temp_guard. */
#include "sensor_temperature.h"

enum {
    TEMP_STREAM_REG = 0x0100,
    TEMP_RESET_REG = 0x0103,
    TEMP_HOLD_REG = 0x0104,
    TEMP_ENABLE_REG = 0x0138,
    TEMP_READ_REG = 0x013a,
    TEMP_SENSOR_RELEASE = 0x5682,
    TEMP_SENSOR_SHUTDOWN = 0xc008569d,
};
struct temp_cfg {
    uint32_t type;
    void *setting;
    uint8_t padding[136];
};
struct temp_i2c_read {
    uint16_t slave, reg;
    uint32_t data_type;
    uint16_t data, padding;
};
#ifndef TALKMAN_TEMP_TEST
_Static_assert(sizeof(struct temp_cfg) == 144 &&
               __builtin_offsetof(struct temp_cfg, setting) == 4, "compat sensor ioctl");
#endif
_Static_assert(sizeof(struct temp_i2c_read) == 12 &&
               __builtin_offsetof(struct temp_i2c_read, data) == 8, "compat sensor read");

#define TEMP_WARMUP_US 120000u

static pthread_mutex_t temp_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t temp_changed = PTHREAD_COND_INITIALIZER;
static int temp_fd = -1, temp_record_fd = -1, temp_hold, temp_hold_reported;
static uint32_t temp_generation;
static uint64_t temp_last_read, temp_start_us, temp_ready_us;
static struct talkman_temp_record temp_record = {.magic = TALKMAN_TEMP_MAGIC};

#ifdef TALKMAN_TEMP_TEST
#define TEMP_LOG(...) ((void)0)
static struct temp_cfg *temp_test_argument;
static int is_temp_ioctl(const void *argument) { return argument == temp_test_argument; }
#else
#define TEMP_LOG(...) __android_log_print(4, "TalkmanSensorTemp", __VA_ARGS__)
#endif

static int temp_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(TALKMAN_TEMP_PROP, value);
    return !strcmp(value, "1");
}

static void temp_unpublish(void)
{
    if (temp_record_fd >= 0) {
        unlink(TALKMAN_TEMP_PATH);
        close(temp_record_fd);
        temp_record_fd = -1;
    }
}

static int temp_publish(void);

static void temp_update_record(void)
{
    if (temp_publish() == 0)
        return;
    TEMP_LOG("SENSOR_TEMP_IPC_ERROR generation=%u errno=%d", temp_generation, errno);
    temp_unpublish();
}

static void temp_stop(const char *reason)
{
    if (temp_fd < 0)
        return;
    uint64_t now = ack_now_us();
    TEMP_LOG("SENSOR_TEMP_STOP fd=%d generation=%u reason=%s time_us=%llu",
             temp_fd, temp_generation, reason, (unsigned long long)now);
    (void)reason;
    int changed = 0;
    for (unsigned i = 0; i < TALKMAN_TEMP_HISTORY_SIZE; ++i) {
        struct talkman_temp_sample *sample = &temp_record.samples[i];
        if (sample->generation != temp_generation)
            continue;
        sample->stop_us = now ? now : temp_start_us;
        changed = 1;
    }
    temp_fd = -1;
    temp_hold = 0;
    temp_hold_reported = 0;
    if (changed)
        temp_update_record();
    pthread_cond_signal(&temp_changed);
}

static void temp_disable(void)
{
    if (temp_fd >= 0)
        temp_stop("property-off");
    if (temp_record.count) {
        temp_unpublish();
        temp_record = (struct talkman_temp_record){.magic = TALKMAN_TEMP_MAGIC};
    }
}

static int temp_ioctl(int fd, uint32_t type, void *setting)
{
    struct temp_cfg cfg = {.type = type, .setting = setting};
#ifdef TALKMAN_TEMP_TEST
    temp_test_argument = &cfg;
#endif
    int result = ioctl(fd, (int)ACK_IOCTL_TEST, &cfg);
#ifdef TALKMAN_TEMP_TEST
    temp_test_argument = NULL;
#endif
    return result;
}

static int temp_worker_start(void);

static void temp_start(int fd)
{
    temp_stop("restart");
    uint64_t now = ack_now_us();
    if (!now || temp_worker_start())
        return;
    struct ack_reg reg = {TEMP_ENABLE_REG, 1, 0};
    struct ack_setting setting = {.regs = &reg, .size = 1, .addr_type = 2, .data_type = 1};
    int result = temp_ioctl(fd, 2, &setting);
    TEMP_LOG("SENSOR_TEMP_ENABLE fd=%d rc=%d errno=%d time_us=%llu", fd, result,
             result ? errno : 0, (unsigned long long)now);
    if (result)
        return;
    if (!++temp_generation)
        ++temp_generation;
    temp_fd = fd;
    temp_start_us = now;
    temp_ready_us = ack_now_us() + TEMP_WARMUP_US;
    pthread_cond_signal(&temp_changed);
    TEMP_LOG("SENSOR_TEMP_START fd=%d generation=%u mode=periodic time_us=%llu",
             fd, temp_generation, (unsigned long long)now);
}

static int temp_publish(void)
{
    /* Replace the record atomically while the new inode is already locked. */
    const char *path = TALKMAN_TEMP_PATH ".new";
    int fd = open(path, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 && errno == EEXIST && !unlink(path))
        fd = open(path, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0)
        return -1;
    int ok = !flock(fd, LOCK_EX | LOCK_NB);
    if (ok) {
        ssize_t size = write(fd, &temp_record, sizeof(temp_record));
        ok = size == sizeof(temp_record);
        if (!ok && size >= 0)
            errno = EIO;
    }
    if (!ok || rename(path, TALKMAN_TEMP_PATH)) {
        int saved = errno;
        close(fd);
        unlink(path);
        errno = saved;
        return -1;
    }
    if (temp_record_fd >= 0)
        close(temp_record_fd);
    temp_record_fd = fd;
    return 0;
}

static void temp_sample(int fd, uint64_t start)
{
    struct temp_i2c_read payload = {.slave = 0x20, .reg = TEMP_READ_REG, .data_type = 1};
    int result = temp_ioctl(fd, 1, &payload);
    int error = result ? errno : 0;
    uint64_t end = ack_now_us();
    temp_last_read = end ? end : start;
    int celsius = (int8_t)(uint8_t)payload.data;
    const char *status = "invalid";
    if (!result && payload.data <= 255 && celsius != -128 && end) {
        temp_record.samples[temp_record.next] = (struct talkman_temp_sample){
            .time_us = end, .start_us = temp_start_us, .celsius = celsius,
            .generation = temp_generation,
        };
        temp_record.next = (temp_record.next + 1) % TALKMAN_TEMP_HISTORY_SIZE;
        if (temp_record.count < TALKMAN_TEMP_HISTORY_SIZE)
            ++temp_record.count;
        temp_update_record();
        status = temp_record_fd >= 0 ? "ok" : "ipc_error";
    }
    TEMP_LOG("SENSOR_TEMP_READ fd=%d generation=%u rc=%d errno=%d c=%d status=%s start_us=%llu time_us=%llu",
             fd, temp_generation, result, error, celsius, status,
             (unsigned long long)start, (unsigned long long)end);
    (void)error;
    (void)status;
    if (error == EHOSTDOWN || error == EBUSY)
        temp_stop("kernel-rejected-read");
}

struct temp_controls {
    int stream, hold;
    int disrupt;
};

static void temp_register(struct temp_controls *c, uint16_t address, uint16_t value)
{
    if (address == TEMP_STREAM_REG)
        c->stream = value;
    if (address == TEMP_HOLD_REG)
        c->hold = value;
    if (address == TEMP_RESET_REG || address == TEMP_ENABLE_REG)
        c->disrupt = 1;
}

static int temp_controls(const struct ack_cfg *cfg, struct temp_controls *c)
{
    if (cfg->type == 2) {
        const struct ack_setting *s = cfg->value.setting;
        if (!s || !s->regs || !s->size || s->addr_type != 2 || s->data_type != 1)
            return 0;
        for (unsigned i = 0; i < s->size; ++i)
            temp_register(c, s->regs[i].address, s->regs[i].value);
    } else {
        const struct ack_seq_setting *s = (const void *)cfg->value.setting;
        if (!s || !s->regs || !s->size || s->addr_type != 2)
            return 0;
        for (unsigned i = 0; i < s->size; ++i) {
            const struct ack_seq_reg *r = s->regs + i;
            if (!r->size || r->size > sizeof(r->data) || r->address + r->size > 65536)
                return 0;
            for (unsigned j = 0; j < r->size; ++j)
                temp_register(c, r->address + j, r->data[j]);
        }
    }
    return 1;
}

static int temp_is_rear(int fd, uint32_t generation)
{
    pthread_mutex_lock(&ack_guard);
    struct ack_owner *owner = ack_find(fd);
    int rear = owner && owner->profile == 0 && owner->generation == generation;
    pthread_mutex_unlock(&ack_guard);
    return rear;
}

/* Run under temp_guard. A deadline of zero means the worker can sleep
 * until a stream transition or release of group hold. */
static uint64_t temp_poll(void)
{
    if (temp_fd < 0)
        return 0;
    if (!temp_enabled()) {
        temp_disable();
        return 0;
    }
    uint64_t due = temp_last_read + TALKMAN_TEMP_READ_INTERVAL_US;
    if (!temp_last_read || due < temp_ready_us)
        due = temp_ready_us;
    uint64_t now = ack_now_us();
    if (!now || now < due)
        return due;
    if (temp_hold) {
        if (!temp_hold_reported) {
            TEMP_LOG("SENSOR_TEMP_PAUSE fd=%d generation=%u reason=group-hold time_us=%llu",
                     temp_fd, temp_generation, (unsigned long long)now);
            temp_hold_reported = 1;
        }
        return 0;
    }
    if (!temp_is_rear(temp_fd, ack_prepare(temp_fd))) {
        temp_stop("worker-fd-changed");
        return 0;
    }
    temp_sample(temp_fd, now);
    return temp_fd < 0 ? 0 : temp_last_read + TALKMAN_TEMP_READ_INTERVAL_US;
}

#ifndef TALKMAN_TEMP_TEST_MANUAL
static void *temp_worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&temp_guard);
    for (;;) {
        uint64_t due = temp_poll();
        if (!due) {
            pthread_cond_wait(&temp_changed, &temp_guard);
            continue;
        }
        struct timespec deadline = {due / 1000000u, (due % 1000000u) * 1000u};
        pthread_cond_clockwait(&temp_changed, &temp_guard, CLOCK_MONOTONIC, &deadline);
    }
    return NULL;
}
#endif

static int temp_worker_start(void)
{
#ifndef TALKMAN_TEMP_TEST_MANUAL
    static int started;
    if (!started) {
        pthread_t thread;
        int rc = pthread_create(&thread, NULL, temp_worker, NULL);
        if (rc) {
            TEMP_LOG("SENSOR_TEMP_WORKER_ERROR errno=%d", rc);
            return rc;
        }
        pthread_detach(thread);
        started = 1;
    }
#else
    (void)temp_poll;
#endif
    return 0;
}

static void temp_observe(int fd, unsigned long request, const struct ack_cfg *cfg,
                         int result, int rear)
{
    if (temp_fd >= 0 && ((fd == temp_fd && (!rear || result || !cfg ||
        request != ACK_IOCTL_TEST)) || (rear && fd != temp_fd)))
        temp_stop("fd-or-native-error");
    if (!rear || request != ACK_IOCTL_TEST || result || !cfg)
        return;
    if (cfg->type != 2 && cfg->type != 4) {
        /* Native revision read, stop-table registration and init-param query
         * leave the active stream unchanged. Other operations revoke it. */
        if (fd == temp_fd && cfg->type != 1 && cfg->type != 7 && cfg->type != 9)
            temp_stop("sensor-config");
        return;
    }
    struct temp_controls c = {.stream = -1, .hold = -1};
    if (!temp_controls(cfg, &c) || c.disrupt || (c.stream != -1 && c.stream != 1)) {
        if (fd == temp_fd)
            temp_stop("stream-off-or-unknown-table");
        return;
    }
    if (c.stream == 1) {
        if (c.hold == 0 || (c.hold == -1 && !temp_hold))
            temp_start(fd);
        else if (fd == temp_fd)
            temp_stop("held-stream-on");
        return;
    }
    if (fd != temp_fd)
        return;
    if (c.hold != -1 && temp_hold != (c.hold != 0)) {
        temp_hold = c.hold != 0;
        if (!temp_hold && temp_hold_reported) {
            TEMP_LOG("SENSOR_TEMP_RESUME fd=%d generation=%u reason=group-hold-released time_us=%llu",
                     temp_fd, temp_generation, (unsigned long long)ack_now_us());
            temp_hold_reported = 0;
        }
        pthread_cond_signal(&temp_changed);
    }
}
