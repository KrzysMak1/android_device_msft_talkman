/* See talkman_arc_hal.h. Original Windows ARC still path for HAL3 JPEG. */
#define LOG_TAG "TalkmanWindowsARC"
#include "talkman_arc_hal.h"
#include <errno.h>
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
#include "../../windows_arc/talkman_arc_protocol.h"
#include "../../windows_arc/talkman_arc_hal_lsc.h"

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
pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t gCond = PTHREAD_COND_INITIALIZER;
Slot gSlot[kSlots] = {{-1,0,0,0,0,0,0,0,false},{-1,0,0,0,0,0,0,0,false}};
uint32_t gNext, gSequence;

uint64_t nowMs() {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
/* memfd_create is filtered (ENOSYS) in the cameraserver process; fall back
 * to an immediately unlinked file in the camera-group data directory. */
int makeMemfd(const char *name, size_t bytes) {
    int fd = (int)syscall(__NR_memfd_create, name, 1u /* MFD_CLOEXEC */);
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
}  // namespace

bool talkmanArcEnabled() {
    char v[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.windowsarc", v, "0");
    return !strcmp(v, "1");
}

bool talkmanArcHalLscEnabled(uint32_t camera) {
    return camera <= 1 && property_get_bool(camera == 1 ?
            "persist.vendor.camera.talkman.re16.frontcolor" : TALKMAN_ARC_HAL_LSC_PROP, false);
}

void talkmanArcPublishLsc(uint32_t camera, int64_t timestampNs, uint32_t frame, const float *gains) {
    if (timestampNs <= 0)
        return;
    talkman_arc_hal_lsc sample = {};
    sample.raw_ns = timestampNs;
    sample.camera = camera;
    memcpy(sample.gains, gains, sizeof(sample.gains));
    if (!talkman_arc_lsc_valid(&sample))
        return;

    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return;
    struct sockaddr_un address;
    const socklen_t addressSize = talkman_arc_lsc_address(&address);
    const ssize_t bytes = talkman_arc_lsc_size(camera);
    const ssize_t sent = sendto(fd, &sample, bytes, MSG_DONTWAIT,
                               reinterpret_cast<struct sockaddr *>(&address), addressSize);
    const int error = sent == bytes ? 0 : errno;
    close(fd);
    ALOGI("RE16_ARC_HAL_LSC frame=%u raw_ns=%lld sent=%d errno=%d camera=%u",
          frame, (long long)timestampNs, sent == bytes, error, camera);
}

void talkmanArcDropAll() {
    pthread_mutex_lock(&gLock);
    for (uint32_t i = 0; i < kSlots; i++) {
        if (gSlot[i].fd >= 0) close(gSlot[i].fd);
        gSlot[i] = Slot{-1,0,0,0,0,0,0,0,false};
    }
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
    const uint32_t rowBytes = width * 2u;
    const size_t plane = (size_t)rowBytes * height;
    const size_t total = plane + TALKMAN_ARC_PACKET_HEADER;
    struct talkman_dpcm8_report dpcm;
    memset(&dpcm, 0, sizeof(dpcm));
    const bool isDpcm = camera == 1 &&
            talkman_dpcm8_detect(buffer, capacity, width, height, &dpcm) == TALKMAN_DPCM8_PRESENT;
    if (!isDpcm && ((size_t)strideBytes * height > capacity || strideBytes < width * 5u / 4u)) {
        ALOGE("ARC_RAW_REJECTED frame=%u stride=%u capacity=%zu", frameIdx, strideBytes, capacity);
        return;
    }
    int fd = makeMemfd("talkman-arc-raw", total);
    if (fd < 0) { ALOGE("ARC_RAW memfd failed: %s", strerror(errno)); return; }
    uint8_t *map = (uint8_t *)mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { close(fd); ALOGE("ARC_RAW mmap failed"); return; }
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
    pthread_mutex_lock(&gLock);
    Slot &s = gSlot[gNext++ % kSlots];
    if (s.fd >= 0) close(s.fd);
    s = Slot{fd, (uint32_t)total, (uint32_t)camera, frameIdx, width, height, nowMs(), timestampNs, true};
    pthread_cond_broadcast(&gCond);
    pthread_mutex_unlock(&gLock);
    ALOGI("ARC_RAW_STORED frame=%u ts=%lld camera=%d format=%s size=%ux%u convert_ms=%u",
            frameIdx, (long long)timestampNs, camera, isDpcm ? "DPCM10_8" : "MIPI10", width, height, (unsigned)(nowMs() - start));
}

namespace {
/* Bilinear resample of the FOV rect of an NV12 image into the target. */
void resample(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t rx, uint32_t ry, uint32_t rw,
        uint32_t rh, const TalkmanArcTarget &t) {
    const uint8_t *sy = src, *suv = src + (size_t)sw * sh;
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
int callService(uint32_t camera, int packet, uint32_t bytes, int output, struct talkman_arc_reply &r) {
    int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (s < 0) return 1;
    struct sockaddr_un a; memset(&a, 0, sizeof(a)); a.sun_family = AF_UNIX;
    strncpy(a.sun_path, TALKMAN_ARC_SOCKET, sizeof(a.sun_path) - 1);
    struct timeval tv = {40, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (connect(s, (struct sockaddr *)&a, sizeof(a))) { close(s); return 2; }
    struct talkman_arc_request q = {TALKMAN_ARC_MAGIC, TALKMAN_ARC_VERSION, camera, bytes, 0};
    pthread_mutex_lock(&gLock); q.sequence = ++gSequence; pthread_mutex_unlock(&gLock);
    char control[CMSG_SPACE(2 * sizeof(int))]; memset(control, 0, sizeof(control));
    struct iovec iov = {&q, sizeof(q)};
    struct msghdr m; memset(&m, 0, sizeof(m));
    m.msg_iov = &iov; m.msg_iovlen = 1; m.msg_control = control; m.msg_controllen = sizeof(control);
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(2 * sizeof(int));
    int fds[2] = {packet, output}; memcpy(CMSG_DATA(c), fds, sizeof(fds));
    if (sendmsg(s, &m, MSG_NOSIGNAL) != (ssize_t)sizeof(q)) { close(s); return 3; }
    memset(&r, 0, sizeof(r));
    ssize_t n = recv(s, &r, sizeof(r), 0);
    close(s);
    if (n != (ssize_t)sizeof(r) || r.magic != TALKMAN_ARC_MAGIC || r.sequence != q.sequence) return 4;
    return r.status ? 5 : 0;
}
}  // namespace

int talkmanArcApply(uint32_t /*camera*/, uint32_t frameIdx, int64_t exposureNs, int32_t iso,
        int64_t timestampNs, bool fullFieldOfView, const TalkmanArcTarget &t) {
    const uint64_t start = nowMs();
    if (!t.base || t.width < 16 || t.height < 16 || (t.width & 1) || (t.height & 1)) return -EINVAL;
    if (exposureNs <= 0 || iso <= 0) { ALOGW("ARC_FALLBACK frame=%u no exposure/ISO", frameIdx); return -EINVAL; }
    /* Wait for the RAW of this exact frame (RAW callback may arrive later). */
    Slot slot = Slot{-1,0,0,0,0,0,0,0,false};
    pthread_mutex_lock(&gLock);
    for (;;) {
        for (uint32_t i = 0; i < kSlots; i++)
            /* Same exposure: RAW and snapshot write masters of one frame
             * complete within ~0.3 ms (measured), frames are >=33 ms apart;
             * per-stream frame indices are not aligned. */
            if (gSlot[i].valid && (timestampNs > 0
                    ? llabs(gSlot[i].timestampNs - timestampNs) < 20000000LL
                    : gSlot[i].frameIdx == frameIdx)) {
                slot = gSlot[i]; gSlot[i] = Slot{-1,0,0,0,0,0,0,0,false}; break;
            }
        if (slot.valid || nowMs() - start > 1500) break;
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
    if (!slot.valid) {
        ALOGW("ARC_FALLBACK frame=%u ts=%lld no same-frame RAW (have %d/%lld, %d/%lld)", frameIdx,
                (long long)timestampNs, (int)have[0], haveTs[0], (int)have[1], haveTs[1]);
        return -ENOENT;
    }
    /* 16:9 or other aspect / zoomed requests keep the native JPEG until their
     * Windows crops are characterised. */
    uint32_t rx = 0, ry = 0, rw = 0, rh = 0;
    if (!fullFieldOfView || !fovRect(slot.camera, t.width, t.height, rx, ry, rw, rh)) {
        ALOGI("ARC_FALLBACK frame=%u target=%ux%u zoomed or no Windows window for this aspect",
                frameIdx, t.width, t.height);
        close(slot.fd); return -ENOTSUP;
    }
    uint32_t hd[5];
    hd[0] = (uint32_t)((exposureNs + 500) / 1000); if (!hd[0]) hd[0] = 1;
    hd[1] = (uint32_t)iso;
    memcpy(&hd[2], &timestampNs, 8);
    /* [12],[13] = 0: talkman-icarosd derives the PROGRAM analog/digital split
     * with the original sensor library calculate(); never Android ISO directly. */
    hd[4] = 0;
    if (pwrite(slot.fd, &hd[0], 8, 7 * 4) != 8 || pwrite(slot.fd, &hd[2], 8, 10 * 4) != 8) {
        close(slot.fd); return -EIO;
    }
    uint32_t zero[2] = {0, 0};
    if (pwrite(slot.fd, zero, 8, 12 * 4) != 8) { close(slot.fd); return -EIO; }
    const size_t outBytes = (size_t)slot.width * slot.height * 3 / 2;
    int out = makeMemfd("talkman-arc-nv12", 0);
    if (out < 0) { close(slot.fd); return -ENOMEM; }
    struct talkman_arc_reply r;
    const uint64_t callStart = nowMs();
    int rc = callService(slot.camera, slot.fd, slot.bytes, out, r);
    close(slot.fd);
    if (rc || r.output_bytes != outBytes || r.width != slot.width || r.height != slot.height) {
        ALOGE("ARC_FALLBACK frame=%u service rc=%d status=%u elapsed_ms=%u", frameIdx, rc, r.status, r.elapsed_ms);
        close(out); return -EIO;
    }
    uint8_t *img = (uint8_t *)mmap(NULL, outBytes, PROT_READ, MAP_SHARED, out, 0);
    close(out);
    if (img == MAP_FAILED) return -ENOMEM;
    resample(img, slot.width, slot.height, rx, ry, rw, rh, t);
    munmap(img, outBytes);
    ALOGI("ARC_APPLIED frame=%u camera=%u exposure_us=%u iso=%d target=%ux%u window=%u,%u,%ux%u %s arc_ms=%u service_ms=%u total_ms=%u",
            frameIdx, slot.camera, hd[0], iso, t.width, t.height, rx, ry, rw, rh, t.nv21 ? "NV21" : "NV12",
            r.elapsed_ms, (unsigned)(nowMs() - callStart), (unsigned)(nowMs() - start));
    return 0;
}
}  // namespace qcamera
