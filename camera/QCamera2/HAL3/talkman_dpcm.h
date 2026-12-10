#ifndef TALKMAN_DPCM_H
#define TALKMAN_DPCM_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
/* Lumia 950 front Ducati (0x2140) DPCM sensor modes program SMIA
 * CSI_DATA_FORMAT 0x0112/0x0113 = 0x0A08. Their RDI RAW producer delivers the
 * undecoded 8-bit MIPI CSI-2 10-8-10 codes (predictor 1, first two pixels of a
 * line 8-bit PCM) at a 2600-byte line stride, each line padded with eight
 * copies of its last code. The existing converter treated those bytes as
 * MIPI RAW10 at 3240 bytes/line, producing non-image RAW16.
 *
 * Reconstruction constants (DPCM2 = 2k+32, DPCM3 = 4k+64+1, PCM = 8k+3 above /
 * +4 otherwise) are the MIPI 10-8-10 decoder and were confirmed on real RM-1104
 * producer frames (minimum line-streak energy, zero clamps). No black level,
 * scaling or tuning is applied here.
 *
 * The producer layout is not exposed to the HAL, so a frame is decoded only
 * when every line carries the producer padding signature, the frame is not a
 * single repeated byte (ambiguous with flat MIPI10) and decoding never leaves
 * [0,1023] by more than the one-count DPCM3 rounding. Otherwise the caller
 * keeps the MIPI10 path unchanged. */
#define TALKMAN_DPCM8_MAX_WIDTH 4096u
enum { TALKMAN_DPCM8_ABSENT = 0, TALKMAN_DPCM8_PRESENT = 1 };
enum {
    TALKMAN_DPCM8_REASON_NONE = 0,
    TALKMAN_DPCM8_REASON_GEOMETRY = 1,
    TALKMAN_DPCM8_REASON_CAPACITY = 2,
    TALKMAN_DPCM8_REASON_PADDING = 3,
    TALKMAN_DPCM8_REASON_CONSTANT = 4,
    TALKMAN_DPCM8_REASON_EXCURSION = 5,
};
struct talkman_dpcm8_report {
    uint32_t reason, line, stride, clamps, max_excursion;
};

/* Only the measured front full-resolution producer geometry is accepted. */
static inline uint32_t talkman_dpcm8_producer_stride(uint32_t width, uint32_t height)
{
    return (width == 2592u && height == 1944u) ? 2600u : 0u;
}

/* DPCM1/2/3 signed reconstruction deltas for codes 0x00..0x7f (MIPI 10-8-10). */
static const int16_t talkman_dpcm8_delta[128] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    0, -1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12, -13, -14, -15,
    -16, -17, -18, -19, -20, -21, -22, -23, -24, -25, -26, -27, -28, -29, -30, -31,
    32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62,
    -32, -34, -36, -38, -40, -42, -44, -46, -48, -50, -52, -54, -56, -58, -60, -62,
    65, 69, 73, 77, 81, 85, 89, 93, 97, 101, 105, 109, 113, 117, 121, 125,
    -65, -69, -73, -77, -81, -85, -89, -93, -97, -101, -105, -109, -113, -117, -121, -125
};

/* Decode one line. Returns clamped pixel count; *excursion = largest distance
 * outside [0,1023] before clamping. Same arithmetic as the reference branches,
 * table-driven: the 18Nov live burst test showed 145 ms/frame on the RAW
 * callback thread (detect+decode), longer than a 110 ms front frame. */
static inline uint32_t talkman_dpcm8_line(const uint8_t *code, uint16_t *out, uint32_t width,
        uint32_t *excursion)
{
    uint32_t clamps = 0, worst = 0;
    if (width < 2) return 0;
    int prev[2] = {(code[0] << 2) | 2, (code[1] << 2) | 2};
    out[0] = (uint16_t)prev[0];
    out[1] = (uint16_t)prev[1];
    for (uint32_t i = 2; i < width; ++i) {
        const int e = code[i];
        const int p = prev[i & 1];
        int v;
        if (e & 0x80) {
            v = (e & 0x7f) << 3;
            v += v > p ? 3 : 4;
        } else {
            v = p + talkman_dpcm8_delta[e];
        }
        if ((unsigned)v > 1023u) {
            const uint32_t x = (uint32_t)(v < 0 ? -v : v - 1023);
            if (x > worst) worst = x;
            ++clamps;
            v = v < 0 ? 0 : 1023;
        }
        prev[i & 1] = v;
        out[i] = (uint16_t)v;
    }
    if (excursion) *excursion = worst;
    return clamps;
}

static inline int talkman_dpcm8_detect(const uint8_t *buffer, size_t capacity, uint32_t width,
        uint32_t height, struct talkman_dpcm8_report *report)
{
    struct talkman_dpcm8_report local;
    struct talkman_dpcm8_report *r = report ? report : &local;
    memset(r, 0, sizeof(*r));
    const uint32_t stride = talkman_dpcm8_producer_stride(width, height);
    if (!buffer || !stride || width > TALKMAN_DPCM8_MAX_WIDTH || stride - width < 1u) {
        r->reason = TALKMAN_DPCM8_REASON_GEOMETRY;
        return TALKMAN_DPCM8_ABSENT;
    }
    r->stride = stride;
    if (capacity < (size_t)stride * height) {
        r->reason = TALKMAN_DPCM8_REASON_CAPACITY;
        return TALKMAN_DPCM8_ABSENT;
    }
    /* Cheap producer signature first: real MIPI10 frames fail on line 0. */
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t *line = buffer + (size_t)y * stride;
        for (uint32_t x = width; x < stride; ++x) {
            if (line[x] != line[width - 1]) {
                r->reason = TALKMAN_DPCM8_REASON_PADDING;
                r->line = y;
                return TALKMAN_DPCM8_ABSENT;
            }
        }
    }
    int varied = 0;
    for (size_t i = 1; i < (size_t)stride * height && !varied; ++i) varied = buffer[i] != buffer[0];
    if (!varied) {
        r->reason = TALKMAN_DPCM8_REASON_CONSTANT;
        return TALKMAN_DPCM8_ABSENT;
    }
    /* Decode-consistency check on a sample of lines (every 32nd and the last):
     * a misread MIPI10 frame diverges within a few lines. Full-frame decoding
     * here cost about 63 ms per frame. */
    uint16_t tmp[TALKMAN_DPCM8_MAX_WIDTH];
    for (uint32_t y = 0; y < height; y = (y + 32u < height || y == height - 1u) ? y + 32u : height - 1u) {
        uint32_t excursion = 0;
        r->clamps += talkman_dpcm8_line(buffer + (size_t)y * stride, tmp, width, &excursion);
        if (excursion > r->max_excursion) r->max_excursion = excursion;
        if (excursion > 1u) {
            r->reason = TALKMAN_DPCM8_REASON_EXCURSION;
            r->line = y;
            return TALKMAN_DPCM8_ABSENT;
        }
    }
    return TALKMAN_DPCM8_PRESENT;
}

/* In-place expansion into the caller's RAW16 rows (same allocation as the
 * MIPI10 converter). Bottom-up: a decoded row y is written only over bytes of
 * rows >= y, and each source row is copied out before its own row is written. */
static inline void talkman_dpcm8_rows(uint8_t *buffer, uint32_t width, uint32_t height,
        uint32_t source_stride_bytes, uint32_t raw16_stride_pixels)
{
    if (!buffer || !width || !height || width > TALKMAN_DPCM8_MAX_WIDTH) return;
    uint16_t tmp[TALKMAN_DPCM8_MAX_WIDTH];
    uint16_t *out = (uint16_t *)buffer;
    for (int32_t y = (int32_t)height - 1; y >= 0; --y) {
        talkman_dpcm8_line(buffer + (size_t)y * source_stride_bytes, tmp, width, NULL);
        memcpy(out + (size_t)y * raw16_stride_pixels, tmp, (size_t)width * sizeof(uint16_t));
    }
}
#endif
