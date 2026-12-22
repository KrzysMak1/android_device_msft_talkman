#ifndef TALKMAN_WINDOWS_SRGB_SNAPSHOT_H
#define TALKMAN_WINDOWS_SRGB_SNAPSHOT_H

#include <stdint.h>

#define TALKMAN_RE16_SRGB_PROP "persist.vendor.camera.talkman.re16.srgb"
#define TALKMAN_RE16_SRGB_VERSION 1u

#define TALKMAN_VFE44_WB40_OFFSET 0x58cu
#define TALKMAN_VFE44_WB40_BYTES  8u
#define TALKMAN_VFE44_WB40_WORDS  2u

#define TALKMAN_VFE44_CC40_OFFSET 0x5d0u
#define TALKMAN_VFE44_CC40_BYTES  0x34u
#define TALKMAN_VFE44_CC40_WORDS  13u

/* Atomic WB40 + CC40 hardware snapshot published by libtalkman_windows_color.so
 * and consumed by libtalkman_windows_gamma.so inside talkman_isp_ioctl() when
 * persist.vendor.camera.talkman.re16.srgb=1. */
struct talkman_re16_srgb_snapshot {
    uint32_t version;
    uint32_t sensor;
    uint32_t session;
    uint32_t sequence;
    uint64_t mono_us;
    uint32_t wb40_words[TALKMAN_VFE44_WB40_WORDS];  /* 0x58c, 0x590 */
    uint32_t cc40_words[TALKMAN_VFE44_CC40_WORDS];  /* 0x5d0..0x600 */
    uint32_t q_code;      /* 2=Q9, 1=Q8, 0=Q7 */
    uint32_t used_full;   /* 1=full SRGBMatrix (coherent wb40_q8), 0=plain-safe */
    float wb_overflow;    /* >= 1.0f from 0x527e10 (>31.99x cap) */
    float extra_applied;  /* min(2.6f, extra * wb_overflow) from 0x52306c */
    float wb_rgb[3];      /* post-cap WB40 gains [R, G, B] */
};

_Static_assert(sizeof(struct talkman_re16_srgb_snapshot) == 112,
               "RE16 sRGB snapshot ABI v1");

#endif
