/* B01: main face of a still, app -> talkman-icarosd (protocol v11) -> original
 * Windows ARC. Pure logic only (host tested): packet validation, frame match
 * and the TALKMAN_ARC_FACE_ROI text form. */
#ifndef TALKMAN_ARC_FACE_H
#define TALKMAN_ARC_FACE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define TALKMAN_ARC_FACE_PROP     "persist.vendor.camera.talkman.re16.arcface"
#define TALKMAN_ARC_FACE_ENV      "TALKMAN_ARC_FACE_ROI"
#define TALKMAN_ARC_FACE_VERSION  11u          /* talkman_arc_request.version */
#define TALKMAN_ARC_FACE_MAGIC    0x494f5246u  /* "FROI" */
#define TALKMAN_ARC_FACE_TOL      1e-4f

/* Content of the v11 memfd, little endian. The box is a fraction of the full
 * RAW frame of the packet header, before rotation and mirroring. */
struct talkman_arc_face_hint {
    uint32_t magic, version, camera, count;
    uint64_t raw_ns;
    float left, top, width, height;
};
typedef char talkman_arc_face_size_check[sizeof(struct talkman_arc_face_hint) == 40 ? 1 : -1];

/* Comparisons are written so that NaN and infinity fail them. */
static inline int talkman_arc_face_box_valid(float l, float t, float w, float h)
{
    const float lo = -TALKMAN_ARC_FACE_TOL, hi = 1.0f + TALKMAN_ARC_FACE_TOL;
    return l >= lo && l <= hi && t >= lo && t <= hi && w > 0.0f && w <= hi && h > 0.0f && h <= hi &&
           l + w <= hi && t + h <= hi;
}

/* A hint with count 0 is valid and means "no face". */
static inline int talkman_arc_face_hint_valid(const struct talkman_arc_face_hint *f, uint32_t camera)
{
    if (!f || f->magic != TALKMAN_ARC_FACE_MAGIC || f->version != 1u || f->camera > 1u ||
        f->camera != camera || f->count > 1u)
        return 0;
    return !f->count || talkman_arc_face_box_valid(f->left, f->top, f->width, f->height);
}

/* The hint applies only to the frame it was measured for. */
static inline int talkman_arc_face_match(const struct talkman_arc_face_hint *f, uint32_t camera,
                                         uint64_t raw_ns)
{
    return talkman_arc_face_hint_valid(f, camera) && f->count == 1u && raw_ns && f->raw_ns == raw_ns;
}

static inline int talkman_arc_face_format(const float box[4], char *out, size_t size)
{
    int n = snprintf(out, size, "%.6f,%.6f,%.6f,%.6f",
                     (double)box[0], (double)box[1], (double)box[2], (double)box[3]);
    return n > 0 && (size_t)n < size;
}

/* Exactly four comma separated numbers forming a valid box, nothing else. */
static inline int talkman_arc_face_parse(const char *text, float box[4])
{
    float v[4];
    if (!text)
        return 0;
    for (unsigned i = 0; i < 4; ++i) {
        char *end = NULL;
        v[i] = strtof(text, &end);
        if (end == text || *end != (i < 3 ? ',' : '\0'))
            return 0;
        text = end + 1;
    }
    if (!talkman_arc_face_box_valid(v[0], v[1], v[2], v[3]))
        return 0;
    for (unsigned i = 0; i < 4; ++i)
        box[i] = v[i];
    return 1;
}
#endif
