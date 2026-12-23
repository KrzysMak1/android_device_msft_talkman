/* W13 re16.diagpack: data collection only, never changes an image or a control.
 * persist.vendor.camera.talkman.re16.diagpack=1 appends binary records to
 * /data/vendor/camera/diag/<tag>-<slot>.tkdg. Each tag keeps a ring of files of
 * at most TKD_FILE_LIMIT bytes (TKD_SLOTS of them, or re16.diagmb megabytes per
 * tag); the oldest is overwritten. W13b: hooks only copy the record into a
 * bounded queue, one writer thread per tag does the file I/O, so no camera lock
 * is held across a write. Records that do not fit (queue full, disk nearly full,
 * open or write error) are counted and reported in TKD_DROPPED records.
 * With the property unset the only cost is one property lookup at each hook.
 * Reader: stage W13b tests/analiza/tkdg.py. */
#ifndef TALKMAN_DIAGPACK_H
#define TALKMAN_DIAGPACK_H
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/system_properties.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#define TKD_PROP "persist.vendor.camera.talkman.re16.diagpack"
#ifndef TKD_DIR
#define TKD_DIR "/data/vendor/camera/diag"
#endif
#ifndef TKD_FILE_LIMIT
#define TKD_FILE_LIMIT (16u << 20)
#endif
#define TKD_MB_PROP "persist.vendor.camera.talkman.re16.diagmb" /* per tag */
#ifndef TKD_SLOTS
#define TKD_SLOTS 16u
#endif
#define TKD_SLOTS_MAX 64u
#ifndef TKD_QUEUE_LIMIT
#define TKD_QUEUE_LIMIT (12u << 20)
#endif
#ifndef TKD_MIN_FREE
#define TKD_MIN_FREE (512ull << 20) /* stop writing below this much free space */
#endif
#define TKD_VERSION 1u
#define TKD_RECORD_MAGIC 0x52444b54u /* "TKDR" */
#define TKD_PAYLOAD_MAX (1u << 20)

enum tkd_type {
    TKD_HAL_RESULT = 1,  /* struct tkd_hal_result */
    TKD_HAL_STAGE = 2,   /* struct tkd_stage: still/JPEG path */
    TKD_AF_STATS = 10,   /* struct tkd_af_stats + BF grid */
    TKD_AF_REJECT = 11,  /* struct tkd_af_reject */
    TKD_AE_SUBMIT = 20,  /* struct tkd_ae_submit */
    TKD_AE_FULL = 21,    /* struct tkd_ae_full + 8 * rows * cols u32 */
    TKD_AEC_REQUEST = 22, /* struct tkd_aec_exchange + the WAE1 request sent to the Windows worker */
    TKD_AEC_REPLY = 23,   /* struct tkd_aec_exchange + the worker's reply */
    TKD_SENSOR_ACK = 30, /* struct tkd_sensor_ack */
    TKD_DROPPED = 40,    /* struct tkd_dropped, totals of this writer */
    TKD_GYRO = 50,       /* struct tkd_gyro */
    TKD_OIS = 51,        /* struct tkd_ois */
    TKD_ISP_LIST = 60,   /* struct tkd_isp_list [+ commands + data] */
    TKD_ISP_EVENT = 61,  /* struct tkd_isp_event */
    TKD_CPP = 70,        /* struct tkd_cpp [+ message words] */
};

struct tkd_file_header {
    char magic[4]; /* "TKDG" */
    uint16_t version, header_bytes;
    uint32_t pid, slot;
    uint64_t realtime_ns, mono_ns;
};
struct tkd_record {
    uint32_t magic;
    uint16_t type, version;
    uint32_t length, frame;
    uint64_t mono_ns; /* CLOCK_MONOTONIC, as the VFE SOF stamps */
};

struct tkd_hal_result {
    int64_t sensor_ns, exposure_ns, frame_duration_ns;
    int32_t iso, post_raw_boost;
    float awb_gains[4], ccm[9], focus_distance;
    int32_t crop[4];
    uint8_t af_mode, af_state, ae_state, awb_state;
    uint8_t flash_mode, flash_state, intent, blob;
    int32_t face_count, backend_face_count;
    int32_t faces[8][4];         /* framework (active array) rectangles */
    int32_t backend_faces[8][4]; /* as the backend reports them after PP: l,t,w,h */
};
struct tkd_stage {
    uint32_t stage;
    int32_t value;
};
enum tkd_stage_id {
    TKD_STAGE_REPROC_METADATA = 1, /* HWI queued still metadata */
    TKD_STAGE_PP_INPUT = 2,        /* snapshot frame reached the postprocessor */
    TKD_STAGE_PP_METADATA = 3,
    TKD_STAGE_PP_REPROCESS = 4,    /* frame + metadata sent to offline CPP */
    TKD_STAGE_PP_OUTPUT = 5,
    TKD_STAGE_ENCODE = 6,
    TKD_STAGE_JPEG = 7, /* value: 0 ok, else error */
};
struct tkd_af_stats {
    uint32_t stats_flags, phase, physical, config_id;
    uint32_t h, v, aec_exposure_us, aec_gain_q8;
    uint32_t aec_converged, caf, owned, reserved;
    /* followed by h*v tkd_bf_cell */
};
struct tkd_bf_cell {
    uint64_t sharp[4];
    uint32_t sum[4], count[4];
};
struct tkd_af_reject {
    int32_t exchange;
    uint32_t status, accepted, physical;
};
struct tkd_ae_submit {
    uint32_t profile, wb_mode, session, exposure_us;
    uint32_t requested_q8, analog_q8, sensor_digital_q8, isp_effective_bits;
    uint32_t isp_generation, isp_sequence, isp_missing, cols;
    uint32_t rows, reserved;
    uint64_t start_us, isp_submit_us, program_us;
    uint32_t hist[4][256];
    /* 16x12 block means of the BG grid, per channel: sum and count */
    uint64_t sum[4][192], count[4][192];
};
struct tkd_sensor_ack {
    uint32_t profile, generation, sequence, register_count;
    uint32_t frame_length, coarse_lines, integration_shift, analog_code;
    uint32_t digital_code[4];
    uint64_t done_us; /* completion of the CCI write (CLOCK_MONOTONIC) */
};

struct tkd_ae_full {
    uint32_t profile, session, cols, rows;
    uint32_t still_window, reserved; /* 1: kept or forced because of a still request */
};
struct tkd_aec_exchange {
    uint32_t profile, error, still, index; /* index counts exchanges since the engine started */
};
struct tkd_dropped {
    uint64_t records, bytes;
};
struct tkd_gyro {
    uint64_t sensor_ns, boot_minus_mono_ns; /* sensor stamp is CLOCK_BOOTTIME */
    float rate[3];                          /* rad/s */
    uint32_t reserved;
};
struct tkd_ois {
    uint32_t runmode, re16;
    int32_t result;
};
struct tkd_isp_list { /* one node of a reg_cfg ioctl, as sent to the VFE driver */
    uint32_t sequence, fd, node, num_cfg;
    uint32_t cmd_len, hash, full, unreadable;
};
struct tkd_isp_event {
    uint32_t kind, kernel_frame, source, queue_sequence; /* kind 2 REG_UPDATE, 3 EPOCH0 */
    uint64_t kernel_mono_us;
};
struct tkd_cpp {
    int32_t frame_id;
    uint32_t identity, inst_id, client_id;
    uint32_t frame_type, num_strips, feature_mask, msg_len;
    uint32_t hash, full;
};

struct tkd_node {
    struct tkd_node *next;
    uint32_t bytes, reserved; /* record header and payload follow */
};
struct tkd_writer {
    const char *tag;
    pthread_mutex_t lock;
    pthread_cond_t wake, idle;
    struct tkd_node *head, *tail;
    uint64_t queued, dropped, dropped_bytes, reported;
    int busy, started;
    uint32_t pid, epoch; /* epoch changes with every new file */
    /* owned by the writer thread */
    int fd;
    uint32_t slot;
    uint64_t bytes;
};
#define TKD_WRITER(name, tag_text)                                                       \
    static struct tkd_writer name = {tag_text,   PTHREAD_MUTEX_INITIALIZER,              \
                                     PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, \
                                     NULL,       NULL,                                   \
                                     0,          0,                                      \
                                     0,          0,                                      \
                                     0,          0,                                      \
                                     0,          0,                                      \
                                     -1,         0,                                      \
                                     0}

static inline int tkd_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get(TKD_PROP, value) == 1 && value[0] == '1';
}
static inline uint64_t tkd_clock(clockid_t clock)
{
    struct timespec t = {0, 0};
    clock_gettime(clock, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static inline uint32_t tkd_slots(void)
{
    char value[PROP_VALUE_MAX] = {0};
    if (__system_property_get(TKD_MB_PROP, value) > 0) {
        const unsigned long mb = strtoul(value, NULL, 10);
        if (mb >= 64)
            return mb / 16 > TKD_SLOTS_MAX ? TKD_SLOTS_MAX : (uint32_t)(mb / 16);
    }
    return TKD_SLOTS;
}
/* First file of a process: a missing slot, else the least recently written one. */
static inline uint32_t tkd_first_slot(const char *tag, uint32_t slots)
{
    uint32_t best = 0;
    uint64_t oldest = ~0ull;
    for (uint32_t i = 0; i < slots; i++) {
        char path[160];
        struct stat st;
        snprintf(path, sizeof(path), TKD_DIR "/%s-%u.tkdg", tag, i);
        if (stat(path, &st))
            return i;
        const uint64_t at = (uint64_t)st.st_mtim.tv_sec * 1000000000ull + (uint64_t)st.st_mtim.tv_nsec;
        if (at < oldest) {
            oldest = at;
            best = i;
        }
    }
    return best;
}
/* Writer thread only. */
static inline int tkd_open_file(struct tkd_writer *w, uint32_t slot)
{
    char path[160];
    if (w->fd >= 0)
        close(w->fd);
    w->fd = -1;
    mkdir(TKD_DIR, 0770);
    struct statvfs fs;
    const volatile uint64_t min_free = TKD_MIN_FREE;
    /* a denied statfs must not stop the recording: only a measured shortage does */
    if (!statvfs(TKD_DIR, &fs) && (uint64_t)fs.f_bavail * fs.f_frsize < min_free)
        return -1;
    snprintf(path, sizeof(path), TKD_DIR "/%s-%u.tkdg", w->tag, slot);
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0640);
    if (fd < 0)
        return -1;
    const struct tkd_file_header h = {{'T', 'K', 'D', 'G'}, TKD_VERSION, sizeof(h),
                                      (uint32_t)getpid(), slot,
                                      tkd_clock(CLOCK_REALTIME), tkd_clock(CLOCK_MONOTONIC)};
    if (write(fd, &h, sizeof(h)) != (ssize_t)sizeof(h)) {
        close(fd);
        return -1;
    }
    w->fd = fd;
    w->slot = slot;
    w->bytes = sizeof(h);
    __atomic_add_fetch(&w->epoch, 1u, __ATOMIC_RELAXED);
    return 0;
}
/* Writer thread only; 0 when the record reached the file. */
static inline int tkd_put(struct tkd_writer *w, const void *record, uint32_t bytes)
{
    const uint32_t slots = tkd_slots();
    int ready = w->fd >= 0;
    if (!ready)
        ready = !tkd_open_file(w, tkd_first_slot(w->tag, slots));
    else if (w->bytes + bytes > TKD_FILE_LIMIT)
        ready = !tkd_open_file(w, (w->slot + 1u) % slots);
    if (!ready)
        return -1;
    if (write(w->fd, record, bytes) != (ssize_t)bytes) {
        close(w->fd); /* disk full or similar: start a new file at the next record */
        w->fd = -1;
        return -1;
    }
    w->bytes += bytes;
    return 0;
}
static inline void *tkd_thread(void *arg)
{
    struct tkd_writer *w = (struct tkd_writer *)arg;
    pthread_mutex_lock(&w->lock);
    for (;;) {
        while (!w->head) {
            w->busy = 0;
            pthread_cond_broadcast(&w->idle);
            pthread_cond_wait(&w->wake, &w->lock);
        }
        struct tkd_node *node = w->head;
        w->head = node->next;
        if (!w->head)
            w->tail = NULL;
        w->queued -= node->bytes;
        w->busy = 1;
        pthread_mutex_unlock(&w->lock);
        const int failed = tkd_put(w, node + 1, node->bytes);
        pthread_mutex_lock(&w->lock);
        if (failed) {
            w->dropped++;
            w->dropped_bytes += node->bytes;
            __atomic_add_fetch(&w->epoch, 1u, __ATOMIC_RELAXED);
        }
        free(node);
        if (!failed && w->dropped != w->reported) {
            struct {
                struct tkd_record r;
                struct tkd_dropped d;
            } __attribute__((packed)) out = {{TKD_RECORD_MAGIC, TKD_DROPPED, TKD_VERSION,
                                              sizeof(struct tkd_dropped), 0, tkd_clock(CLOCK_MONOTONIC)},
                                             {w->dropped, w->dropped_bytes}};
            const uint64_t total = w->dropped;
            pthread_mutex_unlock(&w->lock);
            const int again = tkd_put(w, &out, sizeof(out));
            pthread_mutex_lock(&w->lock);
            if (!again)
                w->reported = total;
        }
    }
    return NULL; /* not reached */
}
/* Caller holds w->lock. */
static inline int tkd_start_locked(struct tkd_writer *w)
{
    if (w->started && w->pid == (uint32_t)getpid())
        return 0;
    w->head = w->tail = NULL;
    w->queued = 0;
    w->busy = 0;
    w->fd = -1;
    /* the thread runs this library's code: never let it be unloaded */
    Dl_info info;
    if (dladdr((const void *)w, &info) && info.dli_fname)
        dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    const int failed = pthread_create(&thread, &attr, tkd_thread, w);
    pthread_attr_destroy(&attr);
    if (failed)
        return -1;
    w->started = 1;
    w->pid = (uint32_t)getpid();
    return 0;
}
/* Appends one record made of several parts. Never blocks on I/O, never fails the caller. */
static inline void tkd_write_v(struct tkd_writer *w, uint16_t type, uint32_t frame,
                               const struct iovec *part, unsigned parts)
{
    uint64_t length = 0;
    for (unsigned i = 0; i < parts; i++)
        length += part[i].iov_len;
    if (length > TKD_PAYLOAD_MAX)
        return;
    const int saved = errno;
    const struct tkd_record r = {TKD_RECORD_MAGIC, type, TKD_VERSION, (uint32_t)length,
                                 frame, tkd_clock(CLOCK_MONOTONIC)};
    const uint32_t bytes = (uint32_t)(sizeof(r) + length);
    struct tkd_node *node = (struct tkd_node *)malloc(sizeof(*node) + bytes);
    if (node) {
        node->next = NULL;
        node->bytes = bytes;
        uint8_t *at = (uint8_t *)(node + 1);
        memcpy(at, &r, sizeof(r));
        at += sizeof(r);
        for (unsigned i = 0; i < parts; i++) {
            if (part[i].iov_len)
                memcpy(at, part[i].iov_base, part[i].iov_len);
            at += part[i].iov_len;
        }
    }
    pthread_mutex_lock(&w->lock);
    if (node && !tkd_start_locked(w) && w->queued + bytes <= TKD_QUEUE_LIMIT) {
        if (w->tail)
            w->tail->next = node;
        else
            w->head = node;
        w->tail = node;
        w->queued += bytes;
        node = NULL;
        pthread_cond_signal(&w->wake);
    } else {
        w->dropped++;
        w->dropped_bytes += bytes;
        /* a lost record may carry content that tkd_first_seen marked as stored */
        __atomic_add_fetch(&w->epoch, 1u, __ATOMIC_RELAXED);
    }
    pthread_mutex_unlock(&w->lock);
    free(node);
    errno = saved;
}
static inline void tkd_write(struct tkd_writer *w, uint16_t type, uint32_t frame,
                             const void *data, uint32_t length, const void *tail, uint32_t tail_length)
{
    if (length > TKD_PAYLOAD_MAX || tail_length > TKD_PAYLOAD_MAX - length)
        return;
    const struct iovec v[2] = {{(void *)data, length}, {(void *)tail, tail_length}};
    tkd_write_v(w, type, frame, v, 2);
}
/* Wait until everything queued so far is on disk (tests and orderly shutdown). */
__attribute__((unused)) static inline void tkd_flush(struct tkd_writer *w)
{
    pthread_mutex_lock(&w->lock);
    while (w->started && w->pid == (uint32_t)getpid() && (w->head || w->busy))
        pthread_cond_wait(&w->idle, &w->lock);
    pthread_mutex_unlock(&w->lock);
}
static inline uint32_t tkd_epoch(struct tkd_writer *w)
{
    return __atomic_load_n(&w->epoch, __ATOMIC_RELAXED);
}
/* The HAL marks every still request by touching diag/still; the daemon keeps
 * full statistics for a short window around it. */
__attribute__((unused)) static inline void tkd_still_mark(void)
{
    const int saved = errno;
    const int fd = open(TKD_DIR "/still", O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0660);
    if (fd >= 0) {
        futimens(fd, NULL);
        close(fd);
    }
    errno = saved;
}
__attribute__((unused)) static inline int tkd_still_recent(uint32_t window_ms)
{
    const int saved = errno;
    struct stat st;
    int recent = 0;
    if (!stat(TKD_DIR "/still", &st)) {
        const uint64_t at = (uint64_t)st.st_mtim.tv_sec * 1000000000ull + (uint64_t)st.st_mtim.tv_nsec;
        const uint64_t now = tkd_clock(CLOCK_REALTIME);
        /* coarse file stamps may be a few ms ahead of the fine clock */
        recent = now + 20000000ull >= at && now <= at + (uint64_t)window_ms * 1000000ull;
    }
    errno = saved;
    return recent;
}
/* Remembers payloads already stored in the current file generation, so an
 * unchanged register list or CPP message is logged by its hash only. */
struct tkd_seen {
    uint32_t epoch;
    uint32_t hash[1024];
};
static inline uint32_t tkd_fnv(uint32_t h, const void *data, size_t length)
{
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < length; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}
static inline int tkd_first_seen(struct tkd_seen *s, struct tkd_writer *w, uint32_t hash)
{
    const uint32_t epoch = tkd_epoch(w);
    if (s->epoch != epoch) {
        memset(s->hash, 0, sizeof(s->hash));
        s->epoch = epoch;
    }
    uint32_t *slot = &s->hash[hash % 1024u];
    if (*slot == hash)
        return 0;
    *slot = hash;
    return 1;
}
#endif
