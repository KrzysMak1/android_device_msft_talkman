/* B01: the face keys Windows puts on the "Image" stash of every still frame
 * (IcarosStashWriter::Write_InternalSettings3A_ROIs, Icaros 0x101e0e84).
 * ARC moves AWB.FaceROI[0].* to FaceROI[0].* (0x101957c0) and Run3AAndLSCA
 * (0x10102c3c) uses it as the AWB and AEC face region.
 * Coordinates must be Real32 (CKurreStash::SetValue_Real32, 0x100bfebc,
 * aapcs-vfp): the reader ignores Int32 values. The count is Int32
 * (0x100bfe0c) and is written last, so a failed write leaves no face. */
#include <stdint.h>
#include "talkman_arc_face.h"

typedef uintptr_t (*arc_face_set_i32)(uintptr_t stash, uintptr_t key, uintptr_t value);
#if defined(__arm__)
typedef uintptr_t __attribute__((pcs("aapcs-vfp")))
    (*arc_face_set_r32)(uintptr_t stash, uintptr_t key, float value);
#else
typedef uintptr_t (*arc_face_set_r32)(uintptr_t stash, uintptr_t key, float value);
#endif

/* box = left, top, width, height. Returns 0, or nonzero if a setter refused.
 * ROIWeight is 0: LumiaDeviceMFT 0x1002b150 leaves the TROI default. */
static inline int arc_face_apply(uintptr_t image, const float box[4],
                                 arc_face_set_i32 set_i32, arc_face_set_r32 set_r32)
{
    if (set_r32(image, (uintptr_t)"AWB.FaceROI[0].Top", box[1]) ||
        set_r32(image, (uintptr_t)"AWB.FaceROI[0].Left", box[0]) ||
        set_r32(image, (uintptr_t)"AWB.FaceROI[0].Width", box[2]) ||
        set_r32(image, (uintptr_t)"AWB.FaceROI[0].Height", box[3]) ||
        set_r32(image, (uintptr_t)"AWB.FaceROI[0].ROIWeight", 0.0f) ||
        set_r32(image, (uintptr_t)"AWB.FaceROI[0].AreaPct", box[2] * box[3]) ||
        set_i32(image, (uintptr_t)"AWB.FaceROI.Count", 1u))
        return 1;
    return 0;
}
