/* Original Windows ARC (Icaros) still processing for HAL3 JPEG captures.
 * persist.camera.talkman.windowsarc=1 enables it. The same-frame RAW comes
 * from the internal RAW dump channel that the HAL triggers with each BLOB
 * request; talkman-icarosd runs the unmodified original ARC on it. The JPEG
 * encoder then receives the ARC image instead of the ISP snapshot YUV.
 * Any unsupported case, missing RAW, timeout or service failure leaves the
 * native snapshot untouched. */
#ifndef TALKMAN_ARC_HAL_H
#define TALKMAN_ARC_HAL_H
#include <stddef.h>
#include <stdint.h>
namespace qcamera {
bool talkmanArcEnabled();
bool talkmanArcHalLscEnabled(uint32_t camera);
void talkmanArcPublishLsc(uint32_t camera, int64_t timestampNs, uint32_t frame, const float *gains);
/* Copies/decodes one RAW dump frame (MIPI10 or front DPCM10-8) into a
 * RAW16 packet kept for the matching JPEG. Only real full sensor geometries. */
void talkmanArcStoreRaw(uint32_t camera, uint32_t frameIdx, int64_t timestampNs,
        const uint8_t *buffer, size_t capacity, uint32_t width, uint32_t height,
        uint32_t strideBytes);
struct TalkmanArcTarget {
    uint8_t *base;              /* snapshot buffer start */
    uint32_t width, height;     /* snapshot dimensions */
    uint32_t yStride, uvStride; /* bytes */
    uint32_t yOffset, uvOffset; /* plane offsets from base */
    bool nv21;                  /* chroma order V,U */
};
/* Returns 0 when the snapshot was replaced by the original ARC image. */
int talkmanArcApply(uint32_t camera, uint32_t frameIdx, int64_t exposureNs, int32_t iso,
        int64_t timestampNs, bool fullFieldOfView, const TalkmanArcTarget &target);
void talkmanArcDropAll();
}
#endif
