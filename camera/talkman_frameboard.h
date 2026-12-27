/* NOT 1:1 with Windows. Talkman Android camera IPC, little-endian v1.
 * Only lock-free 32-bit words cross the ABI. Never memcpy a live slot. */
#ifndef TALKMAN_FRAMEBOARD_H
#define TALKMAN_FRAMEBOARD_H
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__ANDROID__) || defined(TALKMAN_FB_TEST)
#include <sys/system_properties.h>
#endif

#define FB_PROP "persist.vendor.camera.talkman.re16.frameboard"
#ifndef FB_DIR
#define FB_DIR "/dev/talkman-frameboard"
#endif
enum fb_type { FB_SOF, FB_AWB, FB_LSC, FB_STILL, FB_DNG, FB_FNF, FB_MICOPT, FB_TYPES };
enum fb_match { FB_LATEST, FB_FRAME, FB_TIME };
enum { FB_SLOTS = 32, FB_BYTES = 3592, FB_ARC_READER = 1, FB_DNG_READER = 2, FB_AEC_READER = 3 };
struct fb_slot {
    uint32_t seq, generation, frame, ns_lo, ns_hi, epoch, length;
    uint32_t payload[FB_BYTES / 4];
};
struct fb_ring {
    uint32_t head, owner;
    struct fb_slot slots[FB_SLOTS];
};
struct fb_camera {
    uint32_t epoch, hal, floor_lo, floor_hi, switch_serial;
    struct fb_ring ring[FB_TYPES];
};
struct fb_board { struct fb_camera cam[2]; };
typedef char fb_layout_check[sizeof(struct fb_slot) == 3620 &&
    sizeof(struct fb_board) == 1621912 && __GCC_ATOMIC_INT_LOCK_FREE == 2 ? 1 : -1];

#ifdef __ANDROID__
static inline void fb_property(void *cookie, const char *name, const char *value, uint32_t serial)
{
    (void)name;
    if (value[0] == '1' && !value[1]) *(uint32_t *)cookie = serial;
}
#endif

/* A disable/re-enable must not resurrect a mapping from a skipped configure. */
static inline uint32_t fb_enabled(void)
{
#ifdef __ANDROID__
    const prop_info *p = __system_property_find(FB_PROP);
    uint32_t serial = 0;
    if (p) __system_property_read_callback(p, fb_property, &serial);
    return serial;
#elif defined(TALKMAN_FB_TEST)
    char value[PROP_VALUE_MAX];
    return __system_property_get(FB_PROP, value) == 1 && value[0] == '1';
#else
    return 0;
#endif
}

#define FB_GET(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#define FB_SET(p,v) __atomic_store_n((p), (v), __ATOMIC_RELAXED)
#define FB_ACQUIRE(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define FB_RELEASE(p,v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)

/* Single serialized producer per ring. The first barrier orders the odd
 * marker BEFORE data stores, including after an interrupted odd write. */
static inline uint32_t fb_begin(struct fb_slot *s)
{
    uint32_t odd = FB_GET(&s->seq) | 1u;
    FB_SET(&s->seq, odd);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return odd;
}

static inline unsigned fb_mask(enum fb_type type)
{
    return type == FB_DNG ? 15u : FB_SLOTS - 1u;
}

static inline void fb_store(struct fb_ring *r, enum fb_type type, uint32_t epoch,
                            uint32_t frame, uint64_t ns, const void *data, size_t len)
{
    if (!epoch || !data || !len || len > FB_BYTES) return;
    uint32_t gen = FB_GET(&r->head) + 1u;
    struct fb_slot *s = &r->slots[(type == FB_SOF ? frame : gen) & fb_mask(type)];
    uint32_t odd = fb_begin(s);
    FB_SET(&s->generation, gen);
    FB_SET(&s->frame, frame);
    FB_SET(&s->ns_lo, (uint32_t)ns);
    FB_SET(&s->ns_hi, (uint32_t)(ns >> 32));
    FB_SET(&s->epoch, epoch);
    FB_SET(&s->length, (uint32_t)len);
    for (size_t i = 0; i < len; i += 4) {
        uint32_t w = 0;
        memcpy(&w, (const uint8_t *)data + i, len-i < 4 ? len-i : 4);
        FB_SET(&s->payload[i/4], w);
    }
    FB_RELEASE(&s->seq, odd + 1u);
    FB_RELEASE(&r->head, gen);
}

/* Newest first. SOF retains the file's direct frame%32 replacement,
 * including its stable-current overwrite. Zero ns means unavailable. */
static inline int fb_find(const struct fb_ring *r, enum fb_type type, uint32_t epoch,
                         enum fb_match mode, uint64_t key, uint64_t tolerance,
                         void *out, size_t len)
{
    if (!epoch || !out || !len || len > FB_BYTES || (mode == FB_TIME && !key)) return 0;
    for (unsigned retry = 0; retry < 20; ++retry) {
        uint32_t head = FB_ACQUIRE(&r->head);
        unsigned mask = fb_mask(type);
        int found = 0, raced = 0;
        uint32_t best_age = 0;
        uint64_t best = tolerance;
        for (unsigned i = 0; i <= mask; ++i) {
            uint32_t gen = head - i;
            unsigned index = type == FB_SOF && mode == FB_FRAME ? (unsigned)key : gen;
            const struct fb_slot *s = &r->slots[index & mask];
            uint32_t seq = FB_ACQUIRE(&s->seq);
            if (seq & 1u) { raced = 1; break; }
            uint64_t ns = ((uint64_t)FB_GET(&s->ns_hi) << 32) | FB_GET(&s->ns_lo);
            uint64_t diff = ns > key ? ns-key : key-ns;
            uint32_t age = head - FB_GET(&s->generation);
            /* A DNG record is keyed by the exact sensor time of one RAW and may
             * be read long after its stream was closed or replaced. */
            uint32_t slot_epoch = FB_GET(&s->epoch);
            int match = (slot_epoch == epoch || (type == FB_DNG && slot_epoch)) &&
                FB_GET(&s->length) == len &&
                (type == FB_SOF || age == i) &&
                (mode != FB_FRAME || FB_GET(&s->frame) == key) &&
                (mode != FB_LATEST || !found || age < best_age) &&
                (mode != FB_TIME || (ns && diff <= best && (!found || diff < best || age < best_age)));
            if (match) {
                for (size_t j = 0; j < len; j += 4) {
                    uint32_t w = FB_GET(&s->payload[j/4]);
                    memcpy((uint8_t *)out + j, &w, len-j < 4 ? len-j : 4);
                }
                best = diff;
                best_age = age;
                found = 1;
            }
            /* Data loads must finish BEFORE the closing sequence load. */
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (seq != FB_GET(&s->seq)) { raced = 1; break; }
            if (type == FB_SOF ? mode == FB_FRAME :
                (mode == FB_LATEST || (found && (mode != FB_TIME || !best)))) break;
        }
        if (!raced && head == FB_ACQUIRE(&r->head)) return found;
    }
    return 0;
}

/* Process locks, not PID files. Closing ANY descriptor for an inode drops
 * POSIX locks, so keep successful opens for process lifetime (CLOEXEC).
 * ARC advertises on the directory even before the first HAL configure.
 * The board itself has one HAL lease and one producer lease per camera/type. */
struct fb_mapping { int dir, fd; struct fb_board *board; };
static inline struct fb_mapping *fb_mapping_for(int write_access, int create)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static struct fb_mapping maps[2] = {{-1,-1,NULL},{-1,-1,NULL}};
    struct fb_mapping *m = maps + write_access;
    if (__atomic_load_n(&m->board, __ATOMIC_ACQUIRE)) return m;
    pthread_mutex_lock(&lock);
    if (m->dir < 0) m->dir = open(FB_DIR, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (m->dir >= 0 && m->fd < 0)
        m->fd = openat(m->dir, "v1", (write_access ? O_RDWR : O_RDONLY) |
                       (create ? O_CREAT : 0) | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0660);
    struct stat st;
    if (m->fd >= 0 && !FB_GET(&m->board) && !fstat(m->fd, &st) && S_ISREG(st.st_mode)) {
        /* Access is restricted by the 0770 parent and a dedicated SELinux
         * type. cameraserver's primary group need not be camera. Never shrink. */
        if (create && !st.st_size && !fchmod(m->fd, 0666) &&
            !ftruncate(m->fd, sizeof(struct fb_board))) st.st_size = sizeof(struct fb_board);
        if (st.st_size == sizeof(struct fb_board)) {
            void *p = mmap(NULL, sizeof(struct fb_board), PROT_READ |
                           (write_access ? PROT_WRITE : 0), MAP_SHARED, m->fd, 0);
            if (p != MAP_FAILED) FB_RELEASE(&m->board, (struct fb_board *)p);
        }
    }
    pthread_mutex_unlock(&lock);
    return FB_ACQUIRE(&m->board) ? m : NULL;
}

static inline int fb_lock(int fd, unsigned byte, short type, int query)
{
    struct flock l;
    memset(&l, 0, sizeof(l));
    l.l_type = type;
    l.l_whence = SEEK_SET;
    l.l_start = byte;
    l.l_len = 1;
    if (fcntl(fd, query ? F_GETLK : F_SETLK, &l)) return 0;
    return query ? (l.l_type != F_UNLCK ? l.l_pid : 0) : 1;
}

static inline int fb_advertise(unsigned role)
{
    static int dir = -1;
    if (dir < 0) dir = open(FB_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    return dir >= 0 && fb_lock(dir, role, F_RDLCK, 0);
}

static inline unsigned fb_lease(unsigned camera, unsigned role)
{
    return camera * (FB_TYPES + 1u) + role;
}

/* Called under the HAL stream mutex before starting channels. Clearing hal
 * fences a close. Keep a monotonically advancing serial even across close. */
static inline void fb_stream(unsigned camera, uint64_t floor_us)
{
    if (camera > 1 || !fb_enabled()) return;
    struct fb_mapping *m = fb_mapping_for(1, 1);
    if (!m || !fb_lock(m->fd, fb_lease(camera, FB_TYPES), F_WRLCK, 0)) return;
    struct fb_camera *c = &m->board->cam[camera];
    uint32_t next = (FB_GET(&c->epoch) | 1u) + 1u;
    FB_SET(&c->epoch, next - 1u);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    FB_SET(&c->hal, floor_us ? (uint32_t)getpid() : 0u);
    FB_SET(&c->floor_lo, (uint32_t)floor_us);
    FB_SET(&c->floor_hi, (uint32_t)(floor_us >> 32));
    FB_SET(&c->switch_serial, fb_enabled());
    FB_RELEASE(&c->epoch, next ? next : 2u);
}

static inline uint32_t fb_epoch(struct fb_mapping *m, unsigned camera, uint64_t *floor_us)
{
    struct fb_camera *c = &m->board->cam[camera];
    uint32_t epoch = FB_ACQUIRE(&c->epoch), hal = FB_GET(&c->hal);
    if (!epoch || (epoch & 1u) || !hal || FB_GET(&c->switch_serial) != fb_enabled() ||
        (hal != (uint32_t)getpid() &&
        hal != (uint32_t)fb_lock(m->fd, fb_lease(camera, FB_TYPES), F_RDLCK, 1))) return 0;
    *floor_us = ((uint64_t)FB_GET(&c->floor_hi) << 32) | FB_GET(&c->floor_lo);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return epoch == FB_GET(&c->epoch) ? epoch : 0;
}

/* A missing lease can mean either a legacy producer or a dead one. Apply
 * the current HAL stream floor also to old-format monotonic samples. */
static inline int fb_legacy_current(unsigned camera, uint64_t source_us)
{
    if (camera > 1 || !fb_enabled()) return 1;
    struct fb_mapping *m = fb_mapping_for(0, 0);
    uint64_t floor_us;
    return !m || !fb_epoch(m, camera, &floor_us) || source_us >= floor_us;
}

/* Returns true only if the legacy write can be skipped. Source times are
 * CLOCK_MONOTONIC us, never substituted for an unknown sensor timestamp. */
static inline int fb_publish(unsigned camera, enum fb_type type, uint32_t frame,
                            uint64_t ns, uint64_t source_us, const void *data, size_t len)
{
    if (camera > 1 || !fb_enabled() || !data || !len || len > FB_BYTES) return 0;
    struct fb_mapping *m = fb_mapping_for(1, 0);
    uint64_t floor_us;
    uint32_t epoch = m ? fb_epoch(m, camera, &floor_us) : 0;
    if (!epoch) return 0;
    if (source_us && source_us < floor_us) return 1;
    struct fb_ring *r = &m->board->cam[camera].ring[type];
    unsigned lease = fb_lease(camera, type);
    if (!fb_lock(m->fd, lease, F_WRLCK, 0)) return 0;
    static uint32_t claimed[2][FB_TYPES];
    if (claimed[camera][type] != (uint32_t)getpid()) {
        /* A predecessor may have died halfway through any slot. */
        FB_RELEASE(&r->owner, 0);
        for (unsigned i = 0; i < FB_SLOTS; ++i) {
            uint32_t odd = fb_begin(&r->slots[i]);
            FB_SET(&r->slots[i].epoch, 0);
            FB_RELEASE(&r->slots[i].seq, odd + 1u);
        }
        FB_RELEASE(&r->owner, (uint32_t)getpid());
        claimed[camera][type] = (uint32_t)getpid();
    }
    fb_store(r, type, epoch, frame, ns, data, len);
    if (type == FB_STILL || type == FB_SOF) return 1; /* HAL owns this epoch */
    unsigned role = type == FB_DNG ? FB_DNG_READER :
                    type == FB_MICOPT ? FB_AEC_READER : FB_ARC_READER;
    if (fb_lock(m->dir, role, F_WRLCK, 1) > 0) return 1;
#ifdef __ANDROID__
    /* A stopped service has no legacy consumer. An enabled but unregistered
     * service may be the stock executable or an older supervisor/helper. */
    if (role != FB_AEC_READER) {
        char value[PROP_VALUE_MAX];
        return __system_property_get("persist.camera.talkman.windowsarc", value) != 1 ||
               value[0] != '1';
    }
#endif
    return 0;
}

/* -1 means no board peer, use the old file. A miss in a live ring must
 * NEVER retry a file left by a previous stream or an earlier boot. */
static inline int fb_read(unsigned camera, enum fb_type type, enum fb_match mode,
                         uint64_t key, uint64_t tolerance, void *out, size_t len)
{
    if (camera > 1 || !fb_enabled()) return -1;
    struct fb_mapping *m = fb_mapping_for(0, 0);
    uint64_t floor_us;
    uint32_t epoch = m ? fb_epoch(m, camera, &floor_us) : 0;
    uint32_t live = epoch;
    if (!epoch) {
        if (!m) return -1;
        /* The camera was closed in a normal way and its HAL is alive. A photo
         * still in the render queue keeps the data of the stream just closed:
         * with files it was readable until its own age limit, and the callers
         * still apply that limit. Predictions for a next exposure are not kept. */
        live = FB_ACQUIRE(&m->board->cam[camera].epoch);
        if (!live || (live & 1u) || FB_GET(&m->board->cam[camera].hal) ||
            !fb_lock(m->fd, fb_lease(camera, FB_TYPES), F_RDLCK, 1)) return -1;
        if (type != FB_AWB && type != FB_LSC && type != FB_FNF && type != FB_DNG) return 0;
        epoch = live - 2u;
        if (!epoch) return 0;
    }
    const struct fb_camera *c = &m->board->cam[camera];
    const struct fb_ring *r = &c->ring[type];
    int owner = fb_lock(m->fd, fb_lease(camera, type), F_RDLCK, 1);
    if (!owner) return -1;
    if ((uint32_t)owner != FB_ACQUIRE(&r->owner)) return 0;
    int ok = fb_find(r, type, epoch, mode, key, tolerance, out, len);
    return ok && (type == FB_DNG || live == FB_ACQUIRE(&c->epoch)) &&
           owner == fb_lock(m->fd, fb_lease(camera, type), F_RDLCK, 1);
}
#endif
