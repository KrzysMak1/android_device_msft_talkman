/* Original Windows ARC (Icaros) still processing for HAL3 JPEG captures.
 * persist.camera.talkman.windowsarc=1 enables it. The same-frame RAW comes
 * from the internal RAW dump channel that the HAL triggers with each BLOB
 * request; talkman-icarosd runs the unmodified original ARC on it. The JPEG
 * encoder then receives the ARC image instead of the ISP snapshot YUV.
 * Any unsupported case, missing RAW, timeout or service failure leaves the
 * native snapshot untouched.
 *
 * N5 extensions (opt-in, default 0):
 *  - persist.vendor.camera.talkman.re16.arcworker=1: open/close lifecycle
 *    notifications to talkman-icarosd for persistent warm Icaros engine.
 *  - persist.vendor.camera.talkman.re16.zsl=1|2: MaxHistoryFrames=8 RAW ring
 *    and Windows ZslFindNearestFrame selection feeding the same ARC/JPEG path. */
#ifndef TALKMAN_ARC_HAL_H
#define TALKMAN_ARC_HAL_H
#include <stddef.h>
#include <stdint.h>
#include "talkman_zsl.h"
#include "../util/talkman_photo.h"
namespace qcamera {
float talkmanRearArcZoom(int32_t x, int32_t y, int32_t w, int32_t h);
bool talkmanArcEnabled();
bool talkmanArcWorkerEnabled();
bool talkmanArcWin1to1Enabled();
int talkmanZslProp();
bool talkmanZslAppEnabled(uint32_t camera);
int32_t talkmanZslAppLag();
bool talkmanZslEnabled(uint32_t camera);
void talkmanArcHeartbeat(uint32_t camera);
void talkmanArcNotifyLifecycle(uint32_t camera, bool open);
void talkmanArcPublishFrame(uint32_t camera, int64_t timestampNs, uint32_t driverFrame,
        int64_t exposureNs, int32_t iso);
void talkmanArcPublishFrameV2(uint32_t camera, int64_t timestampNs, uint32_t driverFrame,
        int64_t exposureNs, int32_t iso, bool flashFired, uint32_t exifFlashMode,
        int8_t evSixths, uint8_t awbMode, uint8_t hasEvAwb);
bool talkmanArcHalLscEnabled(uint32_t camera);
void talkmanArcPublishLsc(uint32_t camera, int64_t timestampNs, uint32_t frame, const float *gains,
                          bool dngRggb);
/* Copies/decodes one RAW dump frame (MIPI10 or front DPCM10-8) into a
 * RAW16 packet kept for the matching JPEG. Only real full sensor geometries. */
void talkmanArcStoreRaw(uint32_t camera, uint32_t frameIdx, int64_t timestampNs,
        const uint8_t *buffer, size_t capacity, uint32_t width, uint32_t height,
        uint32_t strideBytes);
/* Stores packed MIPI10/DPCM10-8 RAW in the MaxHistoryFrames=8 ZSL ring without
 * per-frame unpack overhead; unpacks only the single chosen frame at capture. */
void talkmanZslStoreRaw(uint32_t camera, uint32_t frameIdx, int64_t timestampNs,
        const uint8_t *buffer, size_t capacity, uint32_t width, uint32_t height,
        uint32_t strideBytes);
void talkmanZslRecordMeta(uint32_t camera, uint32_t driverFrame, int64_t timestampNs,
        int64_t exposureNs, int64_t rollingShutterSkewNs, int32_t iso, bool flashFired,
        bool fullFieldOfView, uint32_t flashMode = 0, int32_t flashState = 0,
        bool hasFlashExif = false);
struct TalkmanZslCaptureInfo {
    uint32_t halFrameNumber;
    int64_t triggerNs;
    int triggerSource;
    struct talkman_zsl_request_flags flags;
    struct hill_window photo;
};
// NOT 1:1 with Windows. One asynchronous rear photo window.
void talkmanHillStart(uint32_t frame);
void talkmanHillCancel(int64_t frame);
void talkmanZslRegisterCapture(const TalkmanZslCaptureInfo &info);
struct TalkmanArcTarget {
    uint8_t *base;              /* snapshot buffer start */
    uint32_t width, height;     /* snapshot dimensions */
    uint32_t yStride, uvStride; /* bytes */
    uint32_t yOffset, uvOffset; /* plane offsets from base */
    int64_t requestFrame;       /* framework JPEG destination, -1 if unverified */
    uint32_t metadataFrame;     /* VFE sequence for this snapshot's metadata */
    bool flashFired;
    bool nv21;                  /* chroma order V,U */
    /* N6 (re16.arcwin1to1=1): optional EXIF/3A settings & ZSL EXIF feedback */
    uint32_t exifFlashMode;
    int8_t evSixths;
    uint8_t awbMode;
    uint8_t hasEvAwb;
    bool *outUsedZsl;
    int64_t *outZslExposureNs;
    int32_t *outZslIso;
    uint32_t *outZslFlashMode;
    int32_t *outZslFlashState;
    bool *outZslHasFlashExif;
    float rearZoom; // 0 disables the optional HAL zoom path
};
/* Returns 0 when the snapshot was replaced by the original ARC image. */
int talkmanArcApply(uint32_t camera, uint32_t frameIdx, int64_t exposureNs, int32_t iso,
        int64_t timestampNs, bool fullFieldOfView, const TalkmanArcTarget &target);
void talkmanArcDropAll();
}
#endif
