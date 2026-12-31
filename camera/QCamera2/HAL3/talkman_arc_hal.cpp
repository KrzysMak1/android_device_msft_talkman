/* See talkman_arc_hal.h. Original Windows ARC still path + N5 persistent worker
 * lifecycle & ZSL history ring for HAL3 JPEG. */
#define LOG_TAG "TalkmanWindowsARC"
#include "talkman_arc_hal.h"
#include <system/camera_metadata.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <cutils/properties.h>
#include <log/log.h>
#include "talkman_raw10.h"
#include "talkman_dpcm.h"
#include "talkman_dng_win.h"
#include "../../sensor_ack/dng_frame.h"
#include "../../windows_arc/arc_frame.h"
#include "../../windows_arc/talkman_arc_protocol.h"
#include "../../windows_arc/talkman_arc_hal_lsc.h"
#include "../../windows_arc/talkman_arc_worker_protocol.h"
#include "../../windows_arc/talkman_arc_win1to1.h"

namespace qcamera {
namespace {
const uint32_t kSlots = 2;
struct Slot {
    int fd;               /* memfd: 56-byte header + RAW16 */
    uint32_t bytes, camera, frameIdx, width, height;
    uint64_t storedMs;
    int64_t timestampNs;
    bool valid;
};

struct ZslRawSlot {
    uint8_t *packed;      /* preallocated/reusable packed MIPI10 or DPCM10_8 buffer */
    size_t capacity;      /* allocated buffer capacity in bytes (0 if unallocated) */
    size_t packedBytes;   /* valid payload bytes in current frame */
    uint32_t camera, frameIdx, width, height, strideBytes;
    int64_t timestampNs;
    uint64_t seq;
    bool valid, writing;
};

const uint32_t kCaptureQueueSlots = 4;
struct ZslCaptureEntry {
    TalkmanZslCaptureInfo info;
    uint64_t seq, rawSeq;
    uint32_t lagMs, histCount, pick, slot;
    uint64_t target, diff;
    talkman_zsl_meta_entry meta;
    int reason;
    bool valid;
};

pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t gCond = PTHREAD_COND_INITIALIZER;
Slot gSlot[kSlots] = {{-1,0,0,0,0,0,0,0,false},{-1,0,0,0,0,0,0,0,false}};
uint32_t gNext, gSequence;

ZslRawSlot gZslRaw[TALKMAN_ZSL_MAX_HISTORY_FRAMES];
uint64_t gZslRawSeq;
uint64_t gZslEpoch;
uint32_t gZslMemDropLogs;
struct talkman_zsl_meta_entry gZslMeta[TALKMAN_ZSL_META_SLOTS];
uint32_t gZslMetaNext;
ZslCaptureEntry gZslCaptures[kCaptureQueueSlots];
uint64_t gZslCaptureSeq;

// NOT 1:1 with Windows. One rear shot. Keep metadata by value so even
// metadata-before-RAW and a complete metadata ring wrap are harmless.
struct HillHistory {
    ZslCaptureEntry *owner;
    long long deadline;
    int triggerTag;
    uint64_t raw[3];
    talkman_zsl_meta_entry meta[4];
    hill_sample samples[4];
    int64_t beforeNs;
    const char *failure;
};
HillHistory gHill;
bool gHillWorker;

static bool hillGreen(const ZslRawSlot &r, hill_sample &s)
{
    if (!r.packed || r.width < 256 || r.width % 4 || r.height < HILL_BANDS * 8 ||
            r.strideBytes < (uint64_t)r.width / 4 * 5 ||
            (uint64_t)r.strideBytes * r.height > r.packedBytes || r.packedBytes > r.capacity)
        return false;
    for (unsigned b = 0; b < HILL_BANDS; ++b) {
        unsigned sum = 0;
        for (unsigned j = 0; j < 8; ++j) {
            unsigned y = (uint64_t)(b * 8 + j) * (r.height - 1) / (8 * HILL_BANDS - 1);
            const uint8_t *row = r.packed + (size_t)y * r.strideBytes;
            for (unsigned x = 0; x < 64; ++x) {
                uint16_t px[4];
                talkman_mipi10_group(row + ((uint64_t)x * r.width / 256) * 5, px);
                // Rear RGGB (arc_raw_stats.h), nominal 10-bit black 64.
                sum += px[1 - (y & 1)] + px[3 - (y & 1)];
            }
        }
        double mean = sum / 1024.0;
        s.band[b] = mean > 64 ? mean - 64 : 0;
    }
    return true;
}

static void hillFinishLocked(const char *failure, ZslCaptureEntry *out = nullptr)
{
    auto &entry = *gHill.owner;
    char line[2048];
    hill_window summary = entry.info.photo;
    if (gHill.triggerTag) summary.tag = gHill.triggerTag;
    int pick = hill_decide(&summary, gHill.samples, 0,
            failure ? failure : gHill.failure, line, sizeof(line));
    ALOGI("TALKMAN_HILL_PHOTO ARC %s", line);
    if (out && pick >= 0) {
        out->rawSeq = gHill.raw[pick];
        out->meta = gHill.meta[pick];
        for (unsigned i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; ++i) {
            if (gZslRaw[i].seq != out->rawSeq) continue;
            out->slot = i;
            out->reason = TALKMAN_ZSL_OK;
            break;
        }
    }
    entry.valid = false;
    gHill = {};
    pthread_cond_broadcast(&gCond);
}

static void hillExpireLocked()
{
    if (gHill.owner && hill_clock_ns() >= gHill.deadline)
        hillFinishLocked("timeout");
}

static void hillRawLocked(const ZslRawSlot &r)
{
    if (!gHill.owner || !r.valid || r.camera) return;
    const auto &w = gHill.owner->info.photo;
    if (!w.tag || !hill_current(&w, r.frameIdx, r.timestampNs)) return;
    int k = hill_index(&w, r.frameIdx);
    if (k < 0) return;
    if (gHill.samples[k].valid) {
        gHill.failure = "duplicate";
        return;
    }
    if (k == 3) gHill.beforeNs = r.timestampNs;
    else gHill.raw[k] = r.seq;
    gHill.samples[k].valid = hillGreen(r, gHill.samples[k]);
    if (!gHill.samples[k].valid) gHill.failure = "buffer";
}

static void hillMetaLocked(const talkman_zsl_meta_entry &m)
{
    if (!gHill.owner || !m.valid || m.camera || !gHill.owner->info.photo.tag) return;
    int k = hill_index(&gHill.owner->info.photo, m.driver_frame);
    if (k < 0) return;
    if (gHill.meta[k].valid) gHill.failure = "duplicate";
    gHill.meta[k] = m;
    auto &s = gHill.samples[k];
    s.exposure = m.exposure_ns;
    s.iso = m.iso;
    s.skew = m.skew_ns;
    s.fired = m.has_flash_exif && m.flash_state == ANDROID_FLASH_STATE_FIRED;
    s.partial = m.has_flash_exif && m.flash_state == ANDROID_FLASH_STATE_PARTIAL;
}

// Reservations are references, not extra 24 MiB allocations. Never evict
// a reserved slot or one being filled outside gLock.
bool zslPinnedLocked(uint64_t seq) {
    if (seq && gHill.owner)
        for (auto pinned : gHill.raw)
            if (pinned == seq) return true;
    for (const auto &entry : gZslCaptures)
        if (entry.valid && entry.rawSeq && entry.rawSeq == seq) return true;
    return false;
}

int zslWritableSlotLocked() {
    hillExpireLocked();
    int oldest = -1;
    for (uint32_t i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; ++i) {
        const auto &slot = gZslRaw[i];
        if (slot.writing || zslPinnedLocked(slot.seq)) continue;
        // NOT 1:1 with Windows. A failed fifth allocation must not starve
        // a four-slot photo ring. Reuse backed slots throughout the shot.
        if (gHill.owner && !slot.packed) continue;
        if (!slot.valid) return (int)i;
        if (oldest < 0 || slot.seq < gZslRaw[oldest].seq) oldest = (int)i;
    }
    return oldest;
}

uint64_t nowMs() {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
uint64_t nowUs() {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
/* N5b #2: fail-closed /proc/meminfo guard; open/read/parse failure rejects ZSL. */
bool zslMemAvailableOk(uint64_t *outAvailKb, int *outErrno) {
    if (outAvailKb) *outAvailKb = 0;
    if (outErrno) *outErrno = 0;
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (outErrno) *outErrno = errno;
        return false;
    }
    char buf[2048];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    int err = (n <= 0) ? (n < 0 ? errno : EIO) : 0;
    close(fd);
    if (n <= 0) {
        if (outErrno) *outErrno = err;
        return false;
    }
    buf[n] = '\0';
    uint64_t kb = 0;
    /* W2: kernel 3.10 has no MemAvailable -> 3.14-style estimate from meminfo (log once). */
    static bool estLogged = false;
    int estimated = 0;
    if (!arc_meminfo_available_kb(buf, &kb, &estimated)) {
        if (outErrno) *outErrno = EINVAL;
        return false;
    }
    if (estimated && !estLogged) {
        estLogged = true;
        ALOGI("RE16_MEMAVAIL source=estimated-3.10 who=hal avail_kb=%llu", (unsigned long long)kb);
    }
    if (outAvailKb) *outAvailKb = kb;
    return talkman_zsl_mem_allow(1, kb) != 0;
}
/* memfd_create is filtered (ENOSYS) in the cameraserver process; fall back
 * to an immediately unlinked file in the camera-group data directory. */
int makeMemfd(const char *name, size_t bytes) {
    const bool sealable = !strcmp(name,"talkman-arc-raw") &&
        property_get_int32("persist.vendor.camera.talkman.re16.rawfd",0)==1;
    int fd = (int)syscall(__NR_memfd_create, name, sealable ? 3u : 1u);
    if (fd < 0 && sealable) fd = (int)syscall(__NR_memfd_create, name, 1u);
    if (fd < 0) {
        char path[] = "/data/vendor/camera/.talkman-arc-XXXXXX";
        fd = mkstemp(path);
        if (fd < 0) return -1;
        unlink(path);
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        /* The ARC child (camera UID) reopens it via /proc/self/fd; the file
         * is unlinked, so it is reachable only through the passed fd. */
        fchmod(fd, 0666);
    }
    if (ftruncate(fd, (off_t)bytes)) { close(fd); return -1; }
    return fd;
}
/* Only the two real full-sensor geometries with owner calibrations. */
int cameraForGeometry(uint32_t w, uint32_t h) {
    if (w == 5344 && h == 3744) return 0;
    if (w == 2592 && h == 1944) return 1;
    return -1;
}
/* Shared RAW10/DPCM10-8 -> 56-byte header + RAW16 packet decoder used by both
 * non-ZSL talkmanArcStoreRaw and ZSL frame selection for bit-identical packets. */
int unpackRawToPacketMemfd(int camera, const uint8_t *buffer, size_t capacity,
        uint32_t width, uint32_t height, uint32_t strideBytes,
        uint32_t *outTotalBytes, bool *outIsDpcm) {
    const uint32_t rowBytes = width * 2u;
    const size_t plane = (size_t)rowBytes * height;
    const size_t total = plane + TALKMAN_ARC_PACKET_HEADER;
    struct talkman_dpcm8_report dpcm;
    memset(&dpcm, 0, sizeof(dpcm));
    const bool isDpcm = camera == 1 &&
            talkman_dpcm8_detect(buffer, capacity, width, height, &dpcm) == TALKMAN_DPCM8_PRESENT;
    if (!isDpcm && ((size_t)strideBytes * height > capacity || strideBytes < width * 5u / 4u)) {
        return -EINVAL;
    }
    int fd = makeMemfd("talkman-arc-raw", total);
    if (fd < 0) return -ENOMEM;
    uint8_t *map = (uint8_t *)mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { close(fd); return -ENOMEM; }
    uint32_t *hd = (uint32_t *)map;
    memset(hd, 0, TALKMAN_ARC_PACKET_HEADER);
    hd[0] = TALKMAN_ARC_PACKET_MAGIC; hd[1] = 2; hd[2] = width; hd[3] = height;
    hd[4] = rowBytes; hd[5] = 10; hd[6] = camera == 0 ? 2u : 1u; hd[9] = (uint32_t)plane;
    uint16_t *out = (uint16_t *)(map + TALKMAN_ARC_PACKET_HEADER);
    for (uint32_t y = 0; y < height; y++) {
        uint16_t *row = out + (size_t)y * width;
        if (isDpcm) {
            talkman_dpcm8_line(buffer + (size_t)y * dpcm.stride, row, width, NULL);
        } else {
            const uint8_t *src = buffer + (size_t)y * strideBytes;
            for (uint32_t x = 0; x < width; x += 4) {
                uint16_t px[4]; talkman_mipi10_group(src + x / 4 * 5, px);
                for (uint32_t i = 0; i < 4 && x + i < width; i++) row[x + i] = px[i];
            }
        }
    }
    munmap(map, total);
    if (outTotalBytes) *outTotalBytes = (uint32_t)total;
    if (outIsDpcm) *outIsDpcm = isDpcm;
    return fd;
}
/* Windows still windows inside the ARC output. Rear 4:3 = 4992x3744 at x176
 * (Windows 4:3 still); rear 16:9 = 5344x3008, the Windows 16:9 readout rows
 * 504..3511 of the array = rows 368..3375 of the 3744-row full mode. Front:
 * full 4:3 array, 16:9 centred 2592x1458. Other aspects: no window (native). */
bool fovRect(uint32_t camera, uint32_t tw, uint32_t th, uint32_t &x, uint32_t &y,
        uint32_t &w, uint32_t &h) {
    const bool r43 = (uint64_t)tw * 3 == (uint64_t)th * 4;
    const bool r169 = (uint64_t)tw * 9 == (uint64_t)th * 16 ||
            (camera == 0 && tw * 3008u == th * 5344u) || (camera == 1 && tw * 1458u == th * 2592u);
    if (camera == 0) {
        if (r43) { x = 176; y = 0; w = 4992; h = 3744; return true; }
        if (r169) { x = 0; y = 368; w = 5344; h = 3008; return true; }
    } else {
        if (r43) { x = 0; y = 0; w = 2592; h = 1944; return true; }
        if (r169) { x = 0; y = 243; w = 2592; h = 1458; return true; }
    }
    return false;
}
// Same even centre window as W1 LumiaWindowsArc.zoomWindow. Do not
// reinterpret a panned crop as a centred photo or accept invalid metadata.
float rearArcZoom(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w <= 0 || w > 5344 || h <= 0 || h > 3744 ||
            x < 0 || x > 5344 - w || y < 0 || y > 3744 - h ||
            abs(2*x + w - 5344) > 4 || abs(2*y + h - 3744) > 4) return 0.f;
    // A single full-length side is not sufficient. Accept the active
    // array or a known still aspect, with up to two pixels of rounding.
    if (abs(w*3744 - h*5344) > 2*5344 && abs(w*3 - h*4) > 2*4 &&
            abs(w*9 - h*16) > 2*16 && abs(w*3008 - h*5344) > 2*5344)
        return 0.f;
    float zx = 5344.f / w, zy = 3744.f / h;
    float z = zx < zy ? zx : zy;
    return z > 4.005f ? 0.f : z <= 1.005f ? 1.f : z;
}

bool zoomArcRect(float zoom, uint32_t &x, uint32_t &y, uint32_t &w, uint32_t &h) {
    if (!(zoom >= 1.f && zoom <= 4.005f)) return false;
    uint32_t dw = (uint32_t)(w / zoom + .5f) & ~1u;
    uint32_t dh = (uint32_t)(h / zoom + .5f) & ~1u;
    x = (x + (w - dw) / 2) & ~1u;
    y = (y + (h - dh) / 2) & ~1u;
    w = dw;
    h = dh;
    return true;
}

void dropZslLocked() {
    if (gHill.owner) hillFinishLocked("drop");
    gZslEpoch++;
    for (uint32_t i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; i++) {
        free(gZslRaw[i].packed);
        memset(&gZslRaw[i], 0, sizeof(gZslRaw[i]));
    }
    memset(gZslMeta, 0, sizeof(gZslMeta));
    gZslMetaNext = 0;
    memset(gZslCaptures, 0, sizeof(gZslCaptures));
}
/* Returns a detached preallocated ZSL buffer back into an empty ring slot when
 * the session epoch is unchanged, avoiding per-capture malloc/free churn (N5b #7). */
void recycleZslBuffer(uint8_t *buf, size_t capacity, uint64_t epoch) {
    if (!buf)
        return;
    pthread_mutex_lock(&gLock);
    if (epoch == gZslEpoch && capacity > 0) {
        for (uint32_t i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; i++) {
            if (!gZslRaw[i].valid && !gZslRaw[i].writing && gZslRaw[i].packed == nullptr) {
                gZslRaw[i].packed = buf;
                gZslRaw[i].capacity = capacity;
                pthread_mutex_unlock(&gLock);
                return;
            }
        }
    }
    pthread_mutex_unlock(&gLock);
    free(buf);
}
}  // namespace

float talkmanRearArcZoom(int32_t x, int32_t y, int32_t w, int32_t h) {
    return rearArcZoom(x, y, w, h);
}

bool talkmanArcEnabled() {
    char v[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.windowsarc", v, "0");
    return !strcmp(v, "1");
}

bool talkmanArcWorkerEnabled() {
    return property_get_int32(ARC_WORKER_PROP, 0) == 1;
}

bool talkmanArcWin1to1Enabled() {
    return property_get_int32(ARC_WIN1TO1_PROP, 0) == 1;
}

int talkmanZslProp() {
    return property_get_int32(TALKMAN_ZSL_PROP, 0);
}

bool talkmanZslEnabled(uint32_t camera) {
    const int mode = talkmanZslProp();
    if (mode <= 0) return false;
    if (camera == 0) return mode >= 1;
    if (camera == 1) return mode >= 2;
    return false;
}

bool talkmanZslAppEnabled(uint32_t camera) {
    return talkmanZslEnabled(camera) && talkmanArcWin1to1Enabled() &&
            property_get_int32("persist.vendor.camera.talkman.re16.zslapp", 0) == 1;
}

int32_t talkmanZslAppLag() {
    // NIE 1:1 z Windows. W2 memory floor for app sampling only. Do not
    // reuse this cached preview hint when allocating a HAL RAW slot.
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t checked;
    static bool valid, allowed;
    pthread_mutex_lock(&lock);
    const uint64_t now = nowMs();
    if (!valid || now < checked || now - checked >= 1000) {
        checked = now;
        allowed = zslMemAvailableOk(nullptr, nullptr);
        valid = true;
    }
    const bool ok = allowed;
    pthread_mutex_unlock(&lock);
    if (!ok) return -1;
    return talkman_zsl_clamp_lag_ms(property_get_int32(TALKMAN_ZSL_LAG_PROP, 0));
}

bool talkmanArcHalLscEnabled(uint32_t camera) {
    if (camera > 1) return false;
    if (!camera && property_get_int32(TALKMAN_DNG_SHADING_PROP, 0) == 1) return true;
    if (talkmanArcWin1to1Enabled()) return true;
    return property_get_bool(camera == 1 ?
            "persist.vendor.camera.talkman.re16.frontcolor" : TALKMAN_ARC_HAL_LSC_PROP, false);
}

static int publishSample(const void *sample, ssize_t bytes) {
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return errno;
    struct sockaddr_un address;
    const socklen_t addressSize = talkman_arc_lsc_address(&address);
    const ssize_t sent = sendto(fd, sample, bytes, MSG_DONTWAIT,
                               reinterpret_cast<struct sockaddr *>(&address), addressSize);
    const int error = sent == bytes ? 0 : (sent < 0 ? errno : EIO);
    close(fd);
    return error;
}

// Preview metadata drives the heartbeat. No timer/thread or socket when disabled.
static uint64_t gNextBeatUs[2];
void talkmanArcHeartbeat(uint32_t camera) {
    if (camera > 1 || !talkmanArcWorkerEnabled()) return;
    const uint64_t now = nowUs();
    pthread_mutex_lock(&gLock);
    const bool due = gNextBeatUs[camera] && now >= gNextBeatUs[camera];
    if (due) gNextBeatUs[camera] = now + ARC_WORKER_HEARTBEAT_US;
    pthread_mutex_unlock(&gLock);
    if (!due) return;
    const arc_lifecycle_msg msg = {ARC_LIFECYCLE_MAGIC, ARC_LIFECYCLE_HEARTBEAT, camera, 0, now};
    const int err = publishSample(&msg, sizeof(msg));
    ALOGI("RE16_ARC_WORKER_HEARTBEAT camera=%u sent=%d errno=%d", camera, !err, err);
}

void talkmanArcNotifyLifecycle(uint32_t camera, bool open) {
    if (camera > 1 || !talkmanArcWorkerEnabled())
        return;
    struct arc_lifecycle_msg msg = {};
    msg.magic = ARC_LIFECYCLE_MAGIC;
    msg.event = open ? ARC_LIFECYCLE_OPEN : ARC_LIFECYCLE_CLOSE;
    msg.camera = camera;
    msg.flags = 0;
    msg.time_us = nowUs();
    pthread_mutex_lock(&gLock);
    const bool preview = open && property_get_int32(ARC_PREWARM_PROP, 0) == 1;
    gNextBeatUs[camera] = open ? msg.time_us + (preview ? 0 : ARC_WORKER_HEARTBEAT_US) : 0;
    pthread_mutex_unlock(&gLock);
    const int err = publishSample(&msg, sizeof(msg));
    ALOGI("RE16_ARC_WORKER_LIFECYCLE camera=%u event=%s sent=%d errno=%d",
          camera, open ? "open" : "close", !err, err);
}

void talkmanArcPublishFrame(uint32_t camera, int64_t timestampNs, uint32_t driverFrame,
        int64_t exposureNs, int32_t iso) {
    if (camera > 1 || timestampNs <= 0 || !driverFrame || exposureNs <= 0 || iso < 50 || iso > 51200)
        return;
    arc_frame sample = {};
    sample.magic = ARC_FRAME_MAGIC;
    sample.camera = camera;
    sample.frame = driverFrame;
    sample.raw_ns = timestampNs;
    sample.exposure_ns = exposureNs;
    sample.iso = iso;
    if (property_get_int32(DNG_FRAME_PROP, 0) == 1 &&
            property_get_int32("persist.vendor.camera.talkman.re16.dngwin", 0) == 1)
        sample.registers = dng_read_frame(camera, driverFrame, timestampNs, exposureNs,
                                          &sample.ag, &sample.dg);
    if (!sample.registers) {
        const bool split = property_get_bool(camera ? "persist.camera.talkman.winfrontgain" :
                                               "persist.camera.talkman.wingainsplit", false);
        if (!talkman_dng_win_gains(camera, iso, split, &sample.ag, &sample.dg))
            return;
    }
    if (!arc_frame_valid(&sample))
        return;
    const int error = publishSample(&sample, sizeof(sample));
    ALOGI("RE16_ARC_HAL_FRAME camera=%u frame=%u raw_ns=%lld et_ns=%lld iso=%d "
          "source=%s ag=%u dg=%u sent=%d errno=%d", camera, driverFrame, (long long)timestampNs,
          (long long)exposureNs, iso, sample.registers ? "registers-pix" : "iso",
          sample.ag, sample.dg, !error, error);
}

void talkmanArcPublishFrameV2(uint32_t camera, int64_t timestampNs, uint32_t driverFrame,
        int64_t exposureNs, int32_t iso, bool flashFired, uint32_t exifFlashMode,
        int8_t evSixths, uint8_t awbMode, uint8_t hasEvAwb) {
    if (!talkmanArcWin1to1Enabled())
        return;
    if (camera > 1 || timestampNs <= 0 || !driverFrame || exposureNs <= 0 || iso < 50 || iso > 51200)
        return;
    arc_frame_v2 sample = {};
    sample.magic = ARC_FRAME_V2_MAGIC;
    sample.camera = camera;
    sample.frame = driverFrame;
    sample.raw_ns = (uint64_t)timestampNs;
    sample.exposure_ns = (uint64_t)exposureNs;
    sample.iso = (uint32_t)iso;
    sample.flash_power = flashFired ? 100u : 0u;
    sample.exif_flash_mode = exifFlashMode;
    sample.ev_sixths = evSixths;
    sample.awb_mode = awbMode <= 9u ? awbMode : 0u;
    sample.has_ev_awb = hasEvAwb | 4u; /* flash valid */
    sample.orient_flip = 0u;
    sample.orient_mirror = 0u;

    unsigned ag = 0, dg = 0;
    if (arc_sof_ack_read(camera, driverFrame, (uint64_t)timestampNs, (uint64_t)exposureNs, &ag, &dg)) {
        sample.ag = ag;
        sample.dg = dg;
        sample.source = ARC_F2_SRC_SOF_ACK;
    } else if (dng_read_frame(camera, driverFrame, (uint64_t)timestampNs, (uint64_t)exposureNs, &ag, &dg)) {
        sample.ag = ag;
        sample.dg = dg;
        sample.source = ARC_F2_SRC_F3_PIX4;
    } else {
        uint32_t sag = 256u, sdg = 256u, sidg = 256u;
        if (!talkman_arc_win_gain_split(camera, (uint32_t)iso, flashFired ? 1 : 0, &sag, &sdg, &sidg))
            return;
        sample.ag = sag;
        sample.dg = sdg;
        sample.isp_dg = sidg;
        sample.source = ARC_F2_SRC_ISO_SPLIT;
    }
    if (!arc_frame_v2_valid(&sample))
        return;
    const int error = publishSample(&sample, sizeof(sample));
    static const char *const srcNames[3] = {"iso-split", "f3-pix4", "sof-ack"};
    ALOGI("RE16_ARC_WIN1TO1_HAL_FRAME camera=%u frame=%u raw_ns=%lld et_ns=%lld iso=%d "
          "source=%s ag=%u dg=%u isp=%u flash=%u sent=%d errno=%d",
          camera, driverFrame, (long long)timestampNs, (long long)exposureNs, iso,
          srcNames[sample.source], sample.ag, sample.dg, sample.isp_dg,
          sample.flash_power, !error, error);
}

void talkmanArcPublishLsc(uint32_t camera, int64_t timestampNs, uint32_t frame, const float *gains,
                          bool dngRggb) {
    if (timestampNs <= 0)
        return;
    talkman_arc_hal_lsc sample = {};
    sample.raw_ns = timestampNs;
    sample.camera = camera;
    memcpy(sample.gains, gains, sizeof(sample.gains));
    if (!talkman_arc_lsc_valid(&sample))
        return;

    const int error = publishSample(&sample, dngRggb ? sizeof(sample) : talkman_arc_lsc_size(camera));
    ALOGI("RE16_ARC_HAL_LSC frame=%u raw_ns=%lld sent=%d errno=%d camera=%u",
          frame, (long long)timestampNs, !error, error, camera);
}

void talkmanArcDropAll() {
    pthread_mutex_lock(&gLock);
    for (uint32_t i = 0; i < kSlots; i++) {
        if (gSlot[i].fd >= 0) close(gSlot[i].fd);
        gSlot[i] = Slot{-1,0,0,0,0,0,0,0,false};
    }
    dropZslLocked();
    pthread_cond_broadcast(&gCond);
    pthread_mutex_unlock(&gLock);
}

void talkmanArcStoreRaw(uint32_t /*camera*/, uint32_t frameIdx, int64_t timestampNs,
        const uint8_t *buffer, size_t capacity, uint32_t width, uint32_t height,
        uint32_t strideBytes) {
    const int camera = cameraForGeometry(width, height);
    if (camera < 0 || !buffer) {
        ALOGW("ARC_RAW_SKIPPED frame=%u size=%ux%u (not a full sensor geometry)", frameIdx, width, height);
        return;
    }
    const uint64_t start = nowMs();
    uint32_t total = 0;
    bool isDpcm = false;
    int fd = unpackRawToPacketMemfd(camera, buffer, capacity, width, height, strideBytes,
            &total, &isDpcm);
    if (fd < 0) {
        ALOGE("ARC_RAW_REJECTED frame=%u stride=%u capacity=%zu rc=%d", frameIdx, strideBytes, capacity, fd);
        return;
    }
    pthread_mutex_lock(&gLock);
    Slot &s = gSlot[gNext++ % kSlots];
    if (s.fd >= 0) close(s.fd);
    s = Slot{fd, total, (uint32_t)camera, frameIdx, width, height, nowMs(), timestampNs, true};
    pthread_cond_broadcast(&gCond);
    pthread_mutex_unlock(&gLock);
    ALOGI("ARC_RAW_STORED frame=%u ts=%lld camera=%d format=%s size=%ux%u convert_ms=%u",
            frameIdx, (long long)timestampNs, camera, isDpcm ? "DPCM10_8" : "MIPI10", width, height, (unsigned)(nowMs() - start));
}

// NOT 1:1 with Windows. A delayed sysfs writer can still be asleep while
// completed RAWs arrive. The kernel publishes a spinlocked progress snapshot.
// Only reserve these IDs. Selection always requires the final validated reply.
static int hillProgress(int tag, uint32_t frame, int64_t timestamp)
{
    char buf[192];
    int fd = open("/sys/module/msm_flash/parameters/hill_photo_result", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    hill_window w = {};
    if (sscanf(buf, "%d %d %d %d %u %lld %u %lld %u %lld",
            &w.tag, &w.rc, &w.status, &w.count, &w.frame[0], &w.ns[0],
            &w.frame[1], &w.ns[1], &w.frame[2], &w.ns[2]) != 10 ||
            w.tag != tag || w.count < 1 || w.count > 3 ||
            !hill_buffer_current(&w, frame, timestamp)) return -1;
    int k = hill_index(&w, frame);
    return k < w.count ? k : -1;
}

void talkmanZslStoreRaw(uint32_t /*camera*/, uint32_t frameIdx, int64_t timestampNs,
        const uint8_t *buffer, size_t capacity, uint32_t width, uint32_t height,
        uint32_t strideBytes) {
    const int camera = cameraForGeometry(width, height);
    if (camera < 0 || !buffer || !capacity || timestampNs <= 0)
        return;
    if (!talkmanZslEnabled((uint32_t)camera)) {
        talkmanArcStoreRaw((uint32_t)camera, frameIdx, timestampNs, buffer, capacity,
                width, height, strideBytes);
        return;
    }
    uint64_t availKb = 0;
    int memErr = 0;
    if (!zslMemAvailableOk(&availKb, &memErr)) {
        uint32_t logCount = 0;
        pthread_mutex_lock(&gLock);
        dropZslLocked();
        logCount = gZslMemDropLogs++;
        pthread_mutex_unlock(&gLock);
        if (logCount < 4 || (logCount % 120) == 0) {
            ALOGW("RE16_ZSL_MEM_DROP camera=%d reason=%s avail_kb=%llu limit_kb=%llu errno=%d",
                  camera, memErr ? "meminfo-unreadable" : "low-memory",
                  (unsigned long long)availKb, (unsigned long long)TALKMAN_ZSL_MIN_AVAIL_MEM_KB,
                  memErr);
        }
        return;
    }
    /* Copy only the packed MIPI10/DPCM10_8 bytes needed for this frame. */
    size_t copyBytes = capacity;
    if (camera == 0 && (size_t)strideBytes * height <= capacity && strideBytes >= width * 5u / 4u)
        copyBytes = (size_t)strideBytes * height;
    if (copyBytes == 0 || copyBytes > 40u * 1024 * 1024)
        return;

    /* N5b #7: Preallocate and reuse the 8 ring slot buffers once instead of
     * malloc/free on every preview callback frame. Detach under gLock so memcpy
     * runs lock-free; guard against concurrent close/reconfigure via gZslEpoch. */
    pthread_mutex_lock(&gLock);
    const uint64_t epoch = gZslEpoch;
    const int idx = zslWritableSlotLocked();
    if (idx < 0) {
        pthread_mutex_unlock(&gLock);
        return;
    }
    gZslRaw[idx].writing = true;
    uint8_t *buf = gZslRaw[idx].packed;
    size_t bufCap = gZslRaw[idx].capacity;
    gZslRaw[idx].packed = nullptr;
    gZslRaw[idx].capacity = 0;
    gZslRaw[idx].valid = false;
    const int pendingTag = gHill.owner && !gHill.owner->info.photo.tag && !camera ?
            gHill.triggerTag : 0;
    pthread_mutex_unlock(&gLock);

    if (!buf || bufCap < copyBytes || bufCap > copyBytes * 2u) {
        free(buf);
        buf = (uint8_t *)malloc(copyBytes);
        bufCap = buf ? copyBytes : 0;
        if (!buf) {
            pthread_mutex_lock(&gLock);
            if (epoch == gZslEpoch) gZslRaw[idx].writing = false;
            pthread_mutex_unlock(&gLock);
            return;
        }
    }
    memcpy(buf, buffer, copyBytes);
    int progress = pendingTag ? hillProgress(pendingTag, frameIdx, timestampNs) : -1;

    pthread_mutex_lock(&gLock);
    if (epoch != gZslEpoch) {
        pthread_mutex_unlock(&gLock);
        free(buf);
        return;
    }
    if (gZslRaw[idx].packed)
        free(gZslRaw[idx].packed);
    gZslRaw[idx] = ZslRawSlot{buf, bufCap, copyBytes, (uint32_t)camera, frameIdx,
                              width, height, strideBytes, timestampNs, ++gZslRawSeq, true, false};
    if (progress >= 0 && gHill.owner && !gHill.owner->info.photo.tag &&
            gHill.triggerTag == pendingTag && !gHill.raw[progress])
        gHill.raw[progress] = gZslRaw[idx].seq;
    hillRawLocked(gZslRaw[idx]);
    pthread_cond_broadcast(&gCond);
    pthread_mutex_unlock(&gLock);
}

void talkmanZslRecordMeta(uint32_t camera, uint32_t driverFrame, int64_t timestampNs,
        int64_t exposureNs, int64_t rollingShutterSkewNs, int32_t iso, bool flashFired,
        bool fullFieldOfView, uint32_t flashMode, int32_t flashState, bool hasFlashExif) {
    if (camera > 1 || timestampNs <= 0 || exposureNs <= 0 || iso <= 0)
        return;
    pthread_mutex_lock(&gLock);
    struct talkman_zsl_meta_entry &m = gZslMeta[gZslMetaNext++ % TALKMAN_ZSL_META_SLOTS];
    m.camera = camera;
    m.driver_frame = driverFrame;
    m.timestamp_ns = timestampNs;
    m.exposure_ns = exposureNs;
    m.skew_ns = rollingShutterSkewNs > 0 ? rollingShutterSkewNs : 0;
    m.iso = iso;
    m.flash_fired = flashFired ? 1 : 0;
    m.full_fov = fullFieldOfView;
    m.flash_mode = flashMode;
    m.flash_state = flashState;
    m.has_flash_exif = hasFlashExif ? 1 : 0;
    m.valid = 1;
    if (gHill.owner) {
        hillMetaLocked(m);
        pthread_cond_broadcast(&gCond);
    }
    // The RAW callback can precede its metadata. Save the exact partner
    // before the 16-entry metadata ring wraps during a long JPEG queue.
    for (auto &entry : gZslCaptures) {
        if (!entry.valid || !entry.rawSeq || entry.meta.valid) continue;
        const auto &slot = gZslRaw[entry.slot];
        if (slot.valid && slot.seq == entry.rawSeq &&
                talkman_zsl_match_meta(&m, 1, slot.camera, slot.frameIdx,
                        slot.timestampNs, nullptr) == 0)
            entry.meta = m;
    }
    pthread_mutex_unlock(&gLock);
}

static int reserveZslLocked(ZslCaptureEntry &entry) {
    if (gHill.owner) return TALKMAN_ZSL_SKIP_FLASH;
    const auto &cap = entry.info;
    const uint32_t camera = cap.flags.camera;
    int reason = talkman_zsl_check_eligibility(&cap.flags);
    if (reason != TALKMAN_ZSL_OK) return reason;
    if (cap.triggerNs <= 0) return TALKMAN_ZSL_SKIP_NO_REQUEST;
    /* Collect valid history frames for this camera in chronological order. */
    uint32_t order[TALKMAN_ZSL_MAX_HISTORY_FRAMES];
    uint32_t count = 0;
    for (uint32_t i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; i++) {
        if (gZslRaw[i].valid && gZslRaw[i].packed && gZslRaw[i].camera == camera)
            order[count++] = i;
    }
    entry.histCount = count;
    if (!count) return TALKMAN_ZSL_SKIP_NO_HISTORY;

    /* Insertion sort by sequence (chronological order, <= 8 entries). */
    for (uint32_t i = 1; i < count; i++) {
        uint32_t key = order[i];
        int j = (int)i - 1;
        while (j >= 0 && gZslRaw[order[j]].seq > gZslRaw[key].seq) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }

    uint64_t ts100[TALKMAN_ZSL_MAX_HISTORY_FRAMES];
    for (uint32_t i = 0; i < count; i++)
        ts100[i] = (uint64_t)gZslRaw[order[i]].timestampNs / 100ULL;

    entry.target = talkman_zsl_target_100ns(cap.triggerNs, entry.lagMs);
    const int pick = talkman_zsl_find_nearest_100ns(ts100, count, entry.target, &entry.diff);
    if (pick < 0 || entry.diff > TALKMAN_ZSL_MAX_AGE_100NS)
        return TALKMAN_ZSL_SKIP_NO_HISTORY;
    entry.pick = (uint32_t)pick;
    entry.slot = order[pick];
    const auto &raw = gZslRaw[entry.slot];
    // Do not silently substitute a different exposure during a rapid burst.
    if (zslPinnedLocked(raw.seq)) return TALKMAN_ZSL_SKIP_NO_HISTORY;
    if (!raw.frameIdx) return TALKMAN_ZSL_SKIP_NO_META;
    entry.rawSeq = raw.seq;
    const int mi = talkman_zsl_match_meta(gZslMeta, TALKMAN_ZSL_META_SLOTS,
            camera, raw.frameIdx, raw.timestampNs, nullptr);
    if (mi >= 0) entry.meta = gZslMeta[mi];
    return TALKMAN_ZSL_OK;
}

void talkmanZslRegisterCapture(const TalkmanZslCaptureInfo &info) {
    if (!talkmanZslEnabled(info.flags.camera)) return;
    const uint32_t lag = talkman_zsl_clamp_lag_ms(
            property_get_int32(TALKMAN_ZSL_LAG_PROP, TALKMAN_ZSL_DEFAULT_LAG_MS));
    pthread_mutex_lock(&gLock);
    hillExpireLocked();
    ZslCaptureEntry *dest = nullptr;
    for (auto &entry : gZslCaptures) {
        if (&entry == gHill.owner) continue;
        if (entry.valid && entry.info.flags.camera == info.flags.camera &&
                entry.info.halFrameNumber == info.halFrameNumber) {
            dest = &entry;
            break;
        }
        if (!dest || !entry.valid || (dest->valid && entry.seq < dest->seq)) dest = &entry;
    }
    // A fifth outstanding request evicts the oldest key. Its eventual
    // callback can only fall back to the current frame, never another key.
    *dest = {};
    dest->info = info;
    dest->seq = ++gZslCaptureSeq;
    dest->lagMs = lag;
    dest->reason = reserveZslLocked(*dest);
    dest->valid = true;
    pthread_mutex_unlock(&gLock);
}

/* NOT 1:1 with Windows. The write waits for future preview requests.
 * Neither the HAL request thread nor any callback may wait for that write.
 * No HWI, stream or request pointers escape to this worker. */
static void hillWaitLocked()
{
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_nsec += 10000000;
    if (until.tv_nsec >= 1000000000) {
        ++until.tv_sec;
        until.tv_nsec -= 1000000000;
    }
#ifdef __ANDROID__
    pthread_cond_timedwait_monotonic_np(&gCond, &gLock, &until);
#else
    pthread_cond_clockwait(&gCond, &gLock, CLOCK_MONOTONIC, &until);
#endif
}

static int hillCommit(int tag)
{
    // Check once more after sysfs preflight, immediately before the single write.
    pthread_mutex_lock(&gLock);
    hillExpireLocked();
    bool active = gHill.owner != nullptr;
    if (active) gHill.triggerTag = tag;
    pthread_mutex_unlock(&gLock);
    return active;
}

static void *hillWorker(void *)
{
    pthread_mutex_lock(&gLock);
    if (gHill.owner) {
        pthread_mutex_unlock(&gLock);
        hill_window w = {};
        bool ok = hill_photo_shoot_if(&w, hillCommit);
        pthread_mutex_lock(&gLock);
        // Flush may have removed the owner. gHillWorker prevents reuse.
        if (gHill.owner) {
            gHill.owner->info.photo = w;
            if (!ok) {
                hillFinishLocked("window");
            } else {
                memset(gHill.raw, 0, sizeof(gHill.raw));
                for (const auto &raw : gZslRaw) hillRawLocked(raw);
                for (const auto &m : gZslMeta) hillMetaLocked(m);
                pthread_cond_broadcast(&gCond);
            }
        }
        while (gHill.owner) {
            hillExpireLocked();
            if (gHill.owner) hillWaitLocked();
        }
    }
    gHillWorker = false;
    pthread_mutex_unlock(&gLock);
    return nullptr;
}

void talkmanHillStart(uint32_t frame)
{
    pthread_mutex_lock(&gLock);
    hillExpireLocked();
    unsigned slots = 0;
    for (const auto &r : gZslRaw)
        if (!r.camera && r.valid && r.packed && r.capacity && !r.writing &&
                !zslPinnedLocked(r.seq)) ++slots;
    // Reserve room for all three plus at least one continuously writable
    // slot. Count actual populated allocations, not the array bound.
    if (!gHillWorker && slots >= 4) {
        for (auto &entry : gZslCaptures) {
            if (!entry.valid || entry.info.flags.camera || entry.info.halFrameNumber != frame ||
                    entry.rawSeq || !entry.info.flags.flash_active) continue;
            entry.reason = TALKMAN_ZSL_SKIP_FLASH;
            gHill.owner = &entry;
            gHill.deadline = hill_clock_ns() + 1500000000LL;
            pthread_t thread;
            gHillWorker = pthread_create(&thread, nullptr, hillWorker, nullptr) == 0;
            if (gHillWorker) pthread_detach(thread);
            else hillFinishLocked("worker");
            pthread_mutex_unlock(&gLock);
            return;
        }
    }
    ALOGI("TALKMAN_HILL_PHOTO ARC request=%u decision=%s writable=%u need=4",
            frame, gHillWorker ? "busy" : slots < 4 ? "slots" : "no-request", slots);
    pthread_mutex_unlock(&gLock);
}

void talkmanHillCancel(int64_t frame)
{
    pthread_mutex_lock(&gLock);
    if (gHill.owner && (frame < 0 || gHill.owner->info.halFrameNumber == frame))
        hillFinishLocked("cancel");
    pthread_mutex_unlock(&gLock);
}

namespace {
/* Bilinear resample of the FOV rect of an NV12 image into the target. */
void resample(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t rx, uint32_t ry, uint32_t rw,
        uint32_t rh, const TalkmanArcTarget &t) {
    const uint8_t *sy = src, *suv = src + (size_t)sw * sh;
    // Match the E8 input window byte-for-byte, including the last row.
    if (sw==5344 && sh==3744 && rw==4992 && rh==3744 && rx==176 && !ry &&
        t.width==rw && t.height==rh &&
        property_get_int32("persist.vendor.camera.talkman.re16.arcjpegonce",0)==1) {
        for (uint32_t y=0;y<rh;++y)
            memcpy(t.base+t.yOffset+(size_t)y*t.yStride, sy+(size_t)y*sw+rx, rw);
        for (uint32_t y=0;y<rh/2;++y) {
            uint8_t *row=t.base+t.uvOffset+(size_t)y*t.uvStride;
            const uint8_t *uv=suv+(size_t)y*sw+rx;
            if (!t.nv21) memcpy(row,uv,rw);
            else for (uint32_t x=0;x<rw;++x) row[x]=uv[x^1u];
        }
        return;
    }
    const uint32_t fx = (uint32_t)(((uint64_t)rw << 16) / t.width);
    const uint32_t fy = (uint32_t)(((uint64_t)rh << 16) / t.height);
    for (uint32_t y = 0; y < t.height; y++) {
        uint32_t py = ry * 65536u + y * fy + fy / 2u; py = py > 32768u ? py - 32768u : 0;
        uint32_t y0 = py >> 16, wy = (py >> 8) & 255; if (y0 >= sh - 1) { y0 = sh - 2; wy = 255; }
        const uint8_t *r0 = sy + (size_t)y0 * sw, *r1 = r0 + sw;
        uint8_t *d = t.base + t.yOffset + (size_t)y * t.yStride;
        for (uint32_t x = 0; x < t.width; x++) {
            uint32_t px = rx * 65536u + x * fx + fx / 2u; px = px > 32768u ? px - 32768u : 0;
            uint32_t x0 = px >> 16, wx = (px >> 8) & 255; if (x0 >= sw - 1) { x0 = sw - 2; wx = 255; }
            uint32_t a = r0[x0] * (256 - wx) + r0[x0 + 1] * wx, b = r1[x0] * (256 - wx) + r1[x0 + 1] * wx;
            d[x] = (uint8_t)((a * (256 - wy) + b * wy + 32768u) >> 16);
        }
    }
    const uint32_t cw = sw / 2, ch = sh / 2, tw = t.width / 2, th = t.height / 2;
    const uint32_t cfx = (uint32_t)(((uint64_t)(rw / 2) << 16) / tw), cfy = (uint32_t)(((uint64_t)(rh / 2) << 16) / th);
    for (uint32_t y = 0; y < th; y++) {
        uint32_t py = (ry / 2) * 65536u + y * cfy + cfy / 2u; py = py > 32768u ? py - 32768u : 0;
        uint32_t y0 = py >> 16, wy = (py >> 8) & 255; if (y0 >= ch - 1) { y0 = ch - 2; wy = 255; }
        const uint8_t *r0 = suv + (size_t)y0 * sw, *r1 = r0 + sw;
        uint8_t *d = t.base + t.uvOffset + (size_t)y * t.uvStride;
        for (uint32_t x = 0; x < tw; x++) {
            uint32_t px = (rx / 2) * 65536u + x * cfx + cfx / 2u; px = px > 32768u ? px - 32768u : 0;
            uint32_t x0 = px >> 16, wx = (px >> 8) & 255; if (x0 >= cw - 1) { x0 = cw - 2; wx = 255; }
            for (uint32_t c = 0; c < 2; c++) {
                uint32_t a = r0[2 * x0 + c] * (256 - wx) + r0[2 * x0 + 2 + c] * wx;
                uint32_t b = r1[2 * x0 + c] * (256 - wx) + r1[2 * x0 + 2 + c] * wx;
                /* ARC output is NV12 (U,V); NV21 targets swap. */
                d[2 * x + (t.nv21 ? 1 - c : c)] = (uint8_t)((a * (256 - wy) + b * wy + 32768u) >> 16);
            }
        }
    }
}
// R17 v4 delegates the zoom and the final NV12 dimensions to Icaros.
// Keep the v1 path for the newer metadata and worker protocols: the
// daemon does not pass their additional inputs on v4.
bool useWindowsScaler(const TalkmanArcTarget &t, bool win1to1) {
    return property_get_int32("persist.vendor.camera.talkman.re16.arcwinscale", 0) == 1 &&
           !win1to1 && !talkmanArcWorkerEnabled() &&
           !property_get_int32("persist.vendor.camera.talkman.re16.arcwin3a", 0) &&
           !(t.width & 1) && !(t.height & 1) &&
           t.width >= 64 && t.height >= 64 && t.width <= 5344 && t.height <= 3744;
}

// W9: v4 stretches the entire zoom rectangle to LowRes. For 16:9
// retain sensor proportions, rounding the centered offset to even Y rows.
// NIE 1:1 z Windows. Other aspect ratios keep W8 geometry.
uint32_t scalerHeight(const TalkmanArcTarget &t) {
    if (t.width * 9 != t.height * 16 && t.width * 3008 != t.height * 5344)
        return t.height;
    const uint32_t extra = t.width * 3744 - t.height * 5344;
    return t.height + 4 * ((extra + 2 * 5344) / (4 * 5344));
}

void copyScaled(const uint8_t *src, const TalkmanArcTarget &t) {
    const size_t top = (scalerHeight(t) - t.height) / 2;
    src += top * t.width;
    for (uint32_t y = 0; y < t.height; ++y, src += t.width)
        memcpy(t.base + t.yOffset + (size_t)y * t.yStride, src, t.width);
    src += (top + top / 2) * t.width;
    for (uint32_t y = 0; y < t.height / 2; ++y, src += t.width) {
        uint8_t *dst = t.base + t.uvOffset + (size_t)y * t.uvStride;
        if (!t.nv21) memcpy(dst, src, t.width);
        else for (uint32_t x = 0; x < t.width; x += 2) {
            dst[x] = src[x + 1];
            dst[x + 1] = src[x];
        }
    }
}

int callService(uint32_t camera, int packet, uint32_t bytes, int output,
        int scaler, struct talkman_arc_reply &r) {
    int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (s < 0) return 1;
    struct sockaddr_un a; memset(&a, 0, sizeof(a)); a.sun_family = AF_UNIX;
    strncpy(a.sun_path, TALKMAN_ARC_SOCKET, sizeof(a.sun_path) - 1);
    struct timeval tv = {40, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (connect(s, (struct sockaddr *)&a, sizeof(a))) { close(s); return 2; }
    struct talkman_arc_request q = {TALKMAN_ARC_MAGIC, TALKMAN_ARC_VERSION, camera, bytes, 0};
    pthread_mutex_lock(&gLock); q.sequence = ++gSequence; pthread_mutex_unlock(&gLock);
    const size_t fdBytes = (scaler >= 0 ? 3 : 2) * sizeof(int);
    if (scaler >= 0) q.version = 4;
    alignas(struct cmsghdr) char control[CMSG_SPACE(3 * sizeof(int))] = {};
    struct iovec iov = {&q, sizeof(q)};
    struct msghdr m; memset(&m, 0, sizeof(m));
    m.msg_iov = &iov; m.msg_iovlen = 1; m.msg_control = control; m.msg_controllen = CMSG_SPACE(fdBytes);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(fdBytes);
    int fds[3] = {packet, output, scaler}; memcpy(CMSG_DATA(c), fds, fdBytes);
    if (sendmsg(s, &m, MSG_NOSIGNAL) != (ssize_t)sizeof(q)) { close(s); return 3; }
    memset(&r, 0, sizeof(r));
    ssize_t n = recv(s, &r, sizeof(r), 0);
    close(s);
    if (n != (ssize_t)sizeof(r) || r.magic != TALKMAN_ARC_MAGIC || r.sequence != q.sequence) return 4;
    return r.status ? 5 : 0;
}

// NOT 1:1 with Windows. Join only at JPEG consumption, releasing gLock
// while the worker, RAW callback and metadata callback fill the window.
static int hillArcSelect(ZslCaptureEntry &entry, ZslCaptureEntry *out, bool fullFov)
{
    const uint64_t seq = entry.seq;
    const long long until = hill_clock_ns() + 650000000LL;
    while (&entry == gHill.owner && seq == entry.seq) {
        const auto &w = entry.info.photo;
        if (hill_clock_ns() >= gHill.deadline || hill_clock_ns() >= until) {
            hillFinishLocked("timeout");
            break;
        }
        bool ready = w.tag != 0;
        for (int k = 0; ready && k < 4; ++k) {
            if (k == 3 && !gHill.beforeNs) continue;
            const auto &m = gHill.meta[k];
            const ZslRawSlot *raw = nullptr;
            if (k < 3)
                for (const auto &r : gZslRaw)
                    if (r.valid && r.seq == gHill.raw[k]) raw = &r;
            if (!m.valid || (k < 3 && !raw)) {
                ready = false;
                break;
            }
            if (talkman_zsl_match_meta(&m, 1, 0, k == 3 ? w.frame[0] - 1 : w.frame[k],
                    raw ? raw->timestampNs : gHill.beforeNs, nullptr) < 0)
                gHill.failure = "metadata";
            if (!m.full_fov) gHill.failure = "zoom";
        }
        if (ready || gHill.failure || !fullFov) {
            *out = entry;
            hillFinishLocked(fullFov ? nullptr : "zoom", out);
            return out->reason;
        }
        hillWaitLocked();
    }
    return TALKMAN_ZSL_SKIP_FLASH;
}

int takeZslLocked(uint32_t camera, const TalkmanArcTarget &target, bool fullFieldOfView,
        ZslCaptureEntry *out, ZslRawSlot *raw, uint64_t *epoch) {
    for (auto &entry : gZslCaptures) {
        if (!entry.valid || entry.info.flags.camera != camera ||
                entry.info.halFrameNumber != target.requestFrame) continue;
        if (&entry == gHill.owner) {
            int rc = hillArcSelect(entry, out, fullFieldOfView);
            if (rc != TALKMAN_ZSL_OK) return rc;
        } else {
            *out = entry;
            entry.valid = false;
        }
        if (out->reason != TALKMAN_ZSL_OK) return out->reason;
        auto &slot = gZslRaw[out->slot];
        if (!slot.valid || !slot.packed || slot.camera != camera || slot.seq != out->rawSeq)
            return TALKMAN_ZSL_SKIP_NO_HISTORY;
        if (talkman_zsl_match_meta(&out->meta, 1, camera, slot.frameIdx,
                slot.timestampNs, nullptr) < 0) return TALKMAN_ZSL_SKIP_NO_META;
        if (!out->info.photo.tag && (target.flashFired || out->meta.flash_fired))
            return TALKMAN_ZSL_SKIP_FLASH;
        if (!fullFieldOfView || !out->meta.full_fov) return TALKMAN_ZSL_SKIP_ZOOM;
        *raw = slot;
        slot = {};
        *epoch = gZslEpoch;
        return TALKMAN_ZSL_OK;
    }
    return TALKMAN_ZSL_SKIP_NO_REQUEST;
}

/* For ZSL fallback the snapshot's metadata carries its own VFE sequence.
 * The snapshot stream's independent index is not a substitution for it. */
bool detachMatchingZslRawLocked(uint32_t camera, uint32_t metadataFrame,
        ZslRawSlot *outRaw, uint64_t *outEpoch) {
    if (!metadataFrame || gHill.owner) return false;
    for (uint32_t i = 0; i < TALKMAN_ZSL_MAX_HISTORY_FRAMES; i++) {
        const auto &slot = gZslRaw[i];
        if (slot.valid && slot.packed && slot.camera == camera &&
                slot.frameIdx == metadataFrame && !zslPinnedLocked(slot.seq)) {
            *outRaw = gZslRaw[i];
            memset(&gZslRaw[i], 0, sizeof(gZslRaw[i]));
            if (outEpoch) *outEpoch = gZslEpoch;
            return true;
        }
    }
    return false;
}
}  // namespace

int talkmanArcApply(uint32_t reqCamera, uint32_t frameIdx, int64_t exposureNs, int32_t iso,
        int64_t timestampNs, bool fullFieldOfView, const TalkmanArcTarget &t) {
    const uint64_t start = nowMs();
    if (!t.base || t.width < 16 || t.height < 16 || (t.width & 1) || (t.height & 1)) return -EINVAL;

    Slot slot = Slot{-1,0,0,0,0,0,0,0,false};
    int64_t useExposureNs = exposureNs;
    int32_t useIso = iso;
    int64_t useTimestampNs = timestampNs;
    uint32_t useDriverFrame = t.metadataFrame;
    uint32_t useZslFlashMode = 0;
    int32_t useZslFlashState = 0;
    bool useZslHasFlashExif = false;
    bool usedZsl = false;
    bool usedPhoto = false;

    /* N5 (pkt 25 / A1): When re16.zsl is enabled, attempt ZSL history selection first. */
    const bool zslEnabled = talkmanZslEnabled(reqCamera);
    if (zslEnabled) {
        uint64_t availKb = 0;
        int memErr = 0;
        if (!zslMemAvailableOk(&availKb, &memErr)) {
            pthread_mutex_lock(&gLock);
            dropZslLocked();
            pthread_mutex_unlock(&gLock);
            ALOGW("RE16_ZSL_SKIP camera=%u reason=%s mem_err=%d avail_kb=%llu",
                  reqCamera, memErr ? "meminfo-unreadable" : "low-memory", memErr, (unsigned long long)availKb);
        } else {
            ZslRawSlot pickedRaw = {};
            ZslCaptureEntry picked = {};
            uint64_t pickedEpoch = 0;
            pthread_mutex_lock(&gLock);
            const bool photoRequest = gHill.owner && !reqCamera &&
                    gHill.owner->info.halFrameNumber == t.requestFrame;
            const int zrc = takeZslLocked(reqCamera, t, fullFieldOfView, &picked,
                    &pickedRaw, &pickedEpoch);
            pthread_mutex_unlock(&gLock);

            // NOT 1:1 with Windows. Keep native YUV on an optical veto or
            // flush. Never wait again for a RAW that might itself be partial.
            if (photoRequest && zrc != TALKMAN_ZSL_OK) return -ENOENT;
            if (zrc == TALKMAN_ZSL_OK) {
                uint32_t totalBytes = 0;
                bool isDpcm = false;
                int fd = unpackRawToPacketMemfd((int)pickedRaw.camera, pickedRaw.packed,
                        pickedRaw.packedBytes, pickedRaw.width, pickedRaw.height,
                        pickedRaw.strideBytes, &totalBytes, &isDpcm);
                recycleZslBuffer(pickedRaw.packed, pickedRaw.capacity, pickedEpoch);
                if (fd >= 0) {
                    slot = Slot{fd, totalBytes, pickedRaw.camera, pickedRaw.frameIdx,
                                pickedRaw.width, pickedRaw.height, nowMs(),
                                pickedRaw.timestampNs, true};
                    useExposureNs = picked.meta.exposure_ns;
                    useIso = picked.meta.iso;
                    useTimestampNs = pickedRaw.timestampNs;
                    useDriverFrame = picked.meta.driver_frame;
                    useZslFlashMode = picked.meta.flash_mode;
                    useZslFlashState = picked.meta.flash_state;
                    useZslHasFlashExif = picked.meta.has_flash_exif != 0;
                    usedZsl = true;
                    usedPhoto = picked.info.photo.tag != 0;
                    ALOGI("RE16_ZSL_SELECTED camera=%u trigger_src=%s trigger_ns=%lld lag_ms=%u "
                          "target_100ns=%llu picked_idx=%u picked_frame=%u picked_ts=%lld "
                          "diff_us=%llu hist_count=%u exp_ns=%lld iso=%d meta_match=%s format=%s request=%lld",
                          pickedRaw.camera, talkman_zsl_trigger_source_name(picked.info.triggerSource),
                          (long long)picked.info.triggerNs, picked.lagMs, (unsigned long long)picked.target,
                          picked.pick, pickedRaw.frameIdx, (long long)pickedRaw.timestampNs,
                          (unsigned long long)(picked.diff / 10ULL), picked.histCount,
                          (long long)useExposureNs, useIso,
                          talkman_zsl_meta_match_name(TALKMAN_ZSL_META_FRAME_IDX),
                          isDpcm ? "DPCM10_8" : "MIPI10", (long long)t.requestFrame);
                } else {
                    ALOGW("RE16_ZSL_SKIP camera=%u reason=unpack-error rc=%d", reqCamera, fd);
                }
            } else {
                ALOGI("RE16_ZSL_SKIP camera=%u reason=%s trigger_src=%s hist_count=%u lag_ms=%u",
                      reqCamera, talkman_zsl_skip_name(zrc),
                      talkman_zsl_trigger_source_name(picked.info.triggerSource), picked.histCount, picked.lagMs);
            }
        }
    }

    if (!usedZsl) {
        if (useExposureNs <= 0 || useIso <= 0) {
            ALOGW("ARC_FALLBACK frame=%u no exposure/ISO", frameIdx);
            return -EINVAL;
        }
        if (zslEnabled && (!t.metadataFrame || t.requestFrame < 0)) return -ENOENT;
        /* Wait for the RAW of this exact frame (RAW callback may arrive later). */
        ZslRawSlot fallbackPacked;
        uint64_t fallbackEpoch = 0;
        memset(&fallbackPacked, 0, sizeof(fallbackPacked));
        bool haveFallbackPacked = false;
        pthread_mutex_lock(&gLock);
        for (;;) {
            for (uint32_t i = 0; !zslEnabled && i < kSlots; i++)
                /* Same exposure: RAW and snapshot write masters of one frame
                 * complete within ~0.3 ms (measured), frames are >=33 ms apart;
                 * per-stream frame indices are not aligned. */
                if (gSlot[i].valid && gSlot[i].camera == reqCamera && (timestampNs > 0
                        ? llabs(gSlot[i].timestampNs - timestampNs) < 20000000LL
                        : gSlot[i].frameIdx == frameIdx)) {
                    slot = gSlot[i]; gSlot[i] = Slot{-1,0,0,0,0,0,0,0,false}; break;
                }
            if (zslEnabled) {
                haveFallbackPacked = detachMatchingZslRawLocked(
                        reqCamera, t.metadataFrame, &fallbackPacked, &fallbackEpoch);
            }
            if (slot.valid || haveFallbackPacked || nowMs() - start > 1500) break;
            struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
            until.tv_nsec += 50 * 1000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&gCond, &gLock, &until);
        }
        uint32_t have[kSlots]; long long haveTs[kSlots];
        for (uint32_t i = 0; i < kSlots; i++) {
            have[i] = gSlot[i].valid ? gSlot[i].frameIdx : 0xffffffffu;
            haveTs[i] = gSlot[i].valid ? (long long)gSlot[i].timestampNs : -1;
        }
        pthread_mutex_unlock(&gLock);
        if (haveFallbackPacked) {
            uint32_t totalBytes = 0;
            bool isDpcm = false;
            int fd = unpackRawToPacketMemfd((int)fallbackPacked.camera, fallbackPacked.packed,
                    fallbackPacked.packedBytes, fallbackPacked.width, fallbackPacked.height,
                    fallbackPacked.strideBytes, &totalBytes, &isDpcm);
            recycleZslBuffer(fallbackPacked.packed, fallbackPacked.capacity, fallbackEpoch);
            if (fd >= 0) {
                slot = Slot{fd, totalBytes, fallbackPacked.camera, fallbackPacked.frameIdx,
                            fallbackPacked.width, fallbackPacked.height, nowMs(),
                            fallbackPacked.timestampNs, true};
            }
        }
        if (!slot.valid) {
            ALOGW("ARC_FALLBACK frame=%u ts=%lld no same-frame RAW (have %d/%lld, %d/%lld)", frameIdx,
                    (long long)timestampNs, (int)have[0], haveTs[0], (int)have[1], haveTs[1]);
            return -ENOENT;
        }
    }

    if (useExposureNs <= 0 || useIso <= 0) {
        ALOGW("ARC_FALLBACK frame=%u no exposure/ISO", frameIdx);
        close(slot.fd);
        return -EINVAL;
    }

    // Zoom is allowed only on a same-frame full-resolution rear RAW.
    uint32_t rx = 0, ry = 0, rw = 0, rh = 0;
    if (!fovRect(slot.camera, t.width, t.height, rx, ry, rw, rh) ||
            (!fullFieldOfView && (usedZsl || slot.camera || slot.width != 5344 ||
             slot.height != 3744 || !(t.rearZoom > 1.f) ||
             !zoomArcRect(t.rearZoom, rx, ry, rw, rh)))) {
        ALOGI("ARC_FALLBACK frame=%u target=%ux%u zoomed or no Windows window for this aspect",
                frameIdx, t.width, t.height);
        close(slot.fd); return -ENOTSUP;
    }
    if (!fullFieldOfView)
        ALOGI("RE16_HAL_ARC_ZOOM frame=%u window=%u,%u %ux%u", frameIdx, rx, ry, rw, rh);
    uint32_t hd[5];
    hd[0] = (uint32_t)((useExposureNs + 500) / 1000); if (!hd[0]) hd[0] = 1;
    hd[1] = (uint32_t)useIso;
    const bool win1to1 = talkmanArcWin1to1Enabled();
    if (win1to1) {
        if ((t.hasEvAwb & 3u) && useIso > 0 && useIso < 0x1000) {
            const bool hasAwb = (t.hasEvAwb & 2u) && t.awbMode >= 1 && t.awbMode <= 9;
            const int8_t ev = (t.hasEvAwb & 1u) ? t.evSixths : 0;
            if (ev != 0 || hasAwb) {
                uint32_t w8 = (0xE5u << 24) | (((uint32_t)(uint8_t)ev) << 16) |
                              ((uint32_t)useIso & (hasAwb ? 0xfffu : 0xffffu));
                if (hasAwb) w8 |= ((uint32_t)(t.awbMode + 1u) << 12);
                hd[1] = w8;
            }
        }
        const uint32_t vfeFrame = talkman_arc_select_vfe_frame(useDriverFrame, slot.frameIdx, frameIdx);
        uint32_t pubExifFlash = t.exifFlashMode;
        if (usedZsl) {
            pubExifFlash = 0x10u;
            if (useZslHasFlashExif) {
                if (useZslFlashMode == 1u) pubExifFlash = 0x18u;       /* CAM_FLASH_MODE_AUTO */
                else if (useZslFlashMode == 2u || useZslFlashMode == 4u) pubExifFlash = 0x08u; /* ON/SINGLE */
            }
        }
        talkmanArcPublishFrameV2(slot.camera, useTimestampNs, vfeFrame,
                useExposureNs, useIso, usedZsl ? usedPhoto : t.flashFired,
                pubExifFlash, t.evSixths, t.awbMode, t.hasEvAwb);
    }
    memcpy(&hd[2], &useTimestampNs, 8);
    /* [12],[13] = 0: talkman-icarosd derives the PROGRAM analog/digital split
     * with the original sensor library calculate(); never Android ISO directly. */
    hd[4] = 0;
    if (pwrite(slot.fd, &hd[0], 8, 7 * 4) != 8 || pwrite(slot.fd, &hd[2], 8, 10 * 4) != 8) {
        close(slot.fd); return -EIO;
    }
    uint32_t zero[2] = {0, 0};
    if (pwrite(slot.fd, zero, 8, 12 * 4) != 8) { close(slot.fd); return -EIO; }
    const bool scaled = !fullFieldOfView && useWindowsScaler(t, win1to1);
    const uint32_t ow = scaled ? t.width : slot.width;
    const uint32_t oh = scaled ? scalerHeight(t) : slot.height;
    const size_t outBytes = (size_t)ow * oh * 3 / 2;
    int out = makeMemfd("talkman-arc-nv12", 0);
    if (out < 0) { close(slot.fd); return -ENOMEM; }
    int scaler = -1;
    if (scaled) {
        struct { float zoom; uint32_t width, height, flags; } cfg = {t.rearZoom, ow, oh, 0};
        static_assert(sizeof(cfg) == 16, "ARC v4 scaler layout");
        scaler = makeMemfd("talkman-arc-scale", sizeof(cfg));
        if (scaler < 0 || pwrite(scaler, &cfg, sizeof(cfg), 0) != (ssize_t)sizeof(cfg)) {
            if (scaler >= 0) close(scaler);
            close(out); close(slot.fd); return -EIO;
        }
    }
    struct talkman_arc_reply r = {};
    const uint64_t callStart = nowMs();
    int rc = callService(slot.camera, slot.fd, slot.bytes, out, scaler, r);
    if (scaler >= 0) close(scaler);
    close(slot.fd);
    struct stat st;
    if (rc || r.output_bytes != outBytes || r.width != ow || r.height != oh ||
            ((scaled || property_get_int32("persist.vendor.camera.talkman.re16.arcjpegonce",0)==1)
                        && (r.version != TALKMAN_ARC_VERSION || fstat(out, &st) ||
                        st.st_size != (off_t)outBytes))) {
        ALOGE("ARC_FALLBACK frame=%u service rc=%d status=%u elapsed_ms=%u", frameIdx, rc, r.status, r.elapsed_ms);
        close(out); return -EIO;
    }
    uint8_t *img = (uint8_t *)mmap(NULL, outBytes, PROT_READ, MAP_SHARED, out, 0);
    close(out);
    if (img == MAP_FAILED) return -ENOMEM;
    if (scaled) {
        copyScaled(img, t);
        ALOGI("RE16_ARC_WINSCALE frame=%u zoom=%.6f LowRes=%ux%u", frameIdx, t.rearZoom, ow, oh);
    } else resample(img, slot.width, slot.height, rx, ry, rw, rh, t);
    munmap(img, outBytes);
    if (t.outUsedZsl) *t.outUsedZsl = usedZsl;
    if (usedZsl) {
        if (t.outZslExposureNs) *t.outZslExposureNs = useExposureNs;
        if (t.outZslIso) *t.outZslIso = useIso;
        if (t.outZslFlashMode) *t.outZslFlashMode = useZslFlashMode;
        if (t.outZslFlashState) *t.outZslFlashState = useZslFlashState;
        if (t.outZslHasFlashExif) *t.outZslHasFlashExif = useZslHasFlashExif;
    }
    char geometry[80];
    if (scaled)
        snprintf(geometry, sizeof(geometry), "LowRes=%ux%u crop_top=%u", ow, oh, (oh-t.height)/2);
    else
        snprintf(geometry, sizeof(geometry), "window=%u,%u,%ux%u", rx, ry, rw, rh);
    ALOGI("ARC_APPLIED frame=%u camera=%u zsl=%d exposure_us=%u iso=%d target=%ux%u %s %s arc_ms=%u service_ms=%u total_ms=%u",
            frameIdx, slot.camera, usedZsl ? 1 : 0, hd[0], useIso, t.width, t.height, geometry, t.nv21 ? "NV21" : "NV12",
            r.elapsed_ms, (unsigned)(nowMs() - callStart), (unsigned)(nowMs() - start));
    return 0;
}
}  // namespace qcamera
