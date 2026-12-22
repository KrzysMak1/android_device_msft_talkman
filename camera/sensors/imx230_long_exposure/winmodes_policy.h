#ifndef TALKMAN_WINMODES_POLICY_H
#define TALKMAN_WINMODES_POLICY_H

#include <stdint.h>
#include "native_modes.h"

enum win_role { WIN_PREVIEW, WIN_STILL, WIN_VIDEO, WIN_RAW_BUNDLE };

/* The ordinary SMIA++ path in the owner's 8992 binary uses two
 * truncating divisions. Zero fps is a request for the sensor limit. */
static inline unsigned win_fll(unsigned vt_hz, unsigned line_length,
                               unsigned active, unsigned fps100,
                               unsigned min_blank, unsigned min_fll)
{
    if (!vt_hz || !line_length || !active)
        return 0;
    uint64_t lines = (uint64_t)active + min_blank;
    if (lines < min_fll)
        lines = min_fll;
    if (fps100) {
        uint64_t at_rate = (uint64_t)(vt_hz / fps100) * 100 / line_length;
        if (lines < at_rate)
            lines = at_rate;
    }
    return lines <= UINT16_MAX ? (unsigned)lines : 0;
}

/* Model of the relevant requests. HQ/HS classification is a hypothesis
 * for Android, where the sensor receives the merged stream dimensions. */
static inline unsigned win_candidate(enum win_role role, unsigned width,
                                     unsigned height, unsigned fps100)
{
    if (!width || !height || width > 5344 || height > 3744 || role == WIN_RAW_BUNDLE)
        return 0;
    const unsigned aspect = width * 100 / height;
    const int wide = aspect >= 170 && aspect <= 185;
    const int four_three = aspect >= 127 && aspect <= 139;
    if (role == WIN_STILL) {
        if (four_three && width <= 4992)
            return 3;
        if (wide && height <= 3008)
            return 2;
        return aspect >= 140 && aspect <= 150 ? 1 : 0;
    }
    if (!fps100 || fps100 > 6200)
        return 0;
    if (four_three && width <= 2496 && height <= 1872 && fps100 <= 5000)
        return 12;
    if (!wide || width > 2672 || height > 1504)
        return 0;
    if (role == WIN_VIDEO && fps100 > 3200)
        return 10;
    if (role == WIN_VIDEO && width >= 1920 && height >= 1080)
        return 13;
    return 11;
}

enum {
    WIN_STREAM_SNAPSHOT = 1u << 3,
    WIN_STREAM_VIDEO = 1u << 4,
    WIN_STREAM_RAW = 1u << 8,
};

/* Port the relevant Windows constraints: aspect difference <=7 on the
 * integer x100 ratios, operation role, dimensions and frame interval.
 * A snapshot still ignores interval. Video/HFR have their own policy. */
static inline unsigned win_native_dcc(unsigned mask, unsigned width, unsigned height,
                                      unsigned fps100, unsigned hfr)
{
    if (!width || !height || width > 5344 || height > 3744 ||
        hfr || (mask & (WIN_STREAM_RAW | WIN_STREAM_VIDEO)))
        return 0;
    const int still = (mask & WIN_STREAM_SNAPSHOT) != 0;
    if (!still && (!(mask & ((1u << 1) | (1u << 5) | (1u << 6))) ||
                   !fps100 || fps100 > 3000))
        return 0;

    const int aspect = (int)(width * 100 / height);
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i) {
        const struct talkman_native_mode *mode = &talkman_native_modes[i];
        if ((mode->binning == 1) != still || width > mode->width || height > mode->height)
            continue;
        const int difference = aspect - (int)(mode->width * 100 / mode->height);
        if (difference >= -7 && difference <= 7)
            return mode->dcc;
    }
    return 0;
}

/* N2 extended Windows mode policy (re16.nativemodes = 1|2|3), modeled on
 * qccamrearsensor_primarySMIApp8992.sys FindSensorMode (0x004049a4):
 *  - RAW bundle -> DCC 1 (0xFF00, 5344x3744 RAW10)
 *  - HFR 120fps -> DCC 14 (0xFF0D, 1284x724 4x4 bin)
 *  - level 2 (2x center-crop) -> DCC 16 (16:9 2672x1504 bin=1) / DCC 17 (4:3 2496x1872 bin=1)
 *  - level 3 (1.5x center-crop) -> DCC 15 (16:9 1792x1008 bin=2, up to 90fps)
 *  - HQ video (4K / >720p <=32fps 16:9) -> DCC 2 (5344x3008 RAW10, 30.1fps on 24 MHz PLL)
 *  - HS video (60fps 16:9) -> DCC 11 (2672x1504 bin=2, 60fps capable)
 *  - Still -> DCC 2 (16:9), DCC 3 (4:3), DCC 1 (native 5344x3744)
 *  - Normal preview -> DCC 11 (16:9), DCC 12 (4:3) */
static inline unsigned win_native_dcc_ext(unsigned mask, unsigned width, unsigned height,
                                          unsigned fps100, unsigned hfr, int re16_level)
{
    if (re16_level <= 0 || !width || !height || width > 5344 || height > 3744)
        return 0;
    if (mask & WIN_STREAM_RAW)
        return 1;

    const int aspect = (int)(width * 100 / height);
    const int wide = aspect >= 170 && aspect <= 185;
    const int four_three = aspect >= 126 && aspect <= 140;
    const int still = (mask & WIN_STREAM_SNAPSHOT) != 0;
    const int video = (mask & WIN_STREAM_VIDEO) != 0;
    const int preview = (mask & ((1u << 1) | (1u << 5) | (1u << 6))) != 0;

    /* High-speed / HFR (>62fps or explicit HFR flag): DCC 14 (1284x724 120fps) or DCC 15 (90fps) */
    if (hfr || fps100 > 6200) {
        if (wide && width <= 1284 && height <= 724)
            return 14;
        if (!hfr && wide && width <= 1792 && height <= 1008 && fps100 <= 9000)
            return 15;
        return 0;
    }

    /* Level 2: 2x center-crop (DCC 16 16:9, DCC 17 4:3) when requested size fits crop readout */
    if (re16_level == 2 && (preview || video || still)) {
        if (wide && width <= 2672 && height <= 1504 && (still || (fps100 && fps100 <= 6200)))
            return 16;
        if (four_three && width <= 2496 && height <= 1872 && (still || (fps100 && fps100 <= 3200)))
            return 17;
    }

    /* Level 3: 1.5x center-crop + 2x2 bin (DCC 15 1792x1008, upscaled for 1080p as in 0x4049a4) */
    if (re16_level == 3 && (preview || video) && !still && wide &&
        width <= 1920 && height <= 1080 && fps100 && fps100 <= 9000)
        return 15;

    if (video) {
        if (!fps100)
            return 0;
        if (fps100 > 3200) {
            if (wide && width <= 2672 && height <= 1504)
                return 11;
            if (four_three && width <= 2496 && height <= 1872 && fps100 <= 5000)
                return 12;
            return 0;
        }
        /* HQ video (>720p 16:9 <=32fps, matching 0x4049a4): full 5344x3008 readout (DCC 2) */
        if (wide && height > 720)
            return 2;
        if (wide && width <= 2672 && height <= 1504)
            return 11;
        if (four_three && width <= 2496 && height <= 1872)
            return 12;
        return 0;
    }

    if (still) {
        if (wide && width <= 5344 && height <= 3008)
            return 2;
        if (four_three && width <= 4992 && height <= 3744)
            return 3;
        if (aspect >= 136 && aspect <= 150 && width <= 5344 && height <= 3744)
            return 1;
        return 0;
    }

    if (preview && fps100 && fps100 <= 3200) {
        if (wide && width <= 2672 && height <= 1504)
            return 11;
        if (four_three && width <= 2496 && height <= 1872)
            return 12;
    }
    return 0;
}

/* Slot 9 is selectable at sensor load time. Clark exposes ten slots total. */
static inline int win_dpcm_slot(unsigned mask, unsigned width, unsigned height,
                                unsigned dcc, unsigned fps100, unsigned hfr,
                                unsigned video_slot_dcc)
{
    if ((mask & WIN_STREAM_RAW) || (hfr && dcc != 10))
        return -1;
    if ((mask & WIN_STREAM_SNAPSHOT) && !(mask & WIN_STREAM_VIDEO))
        return -1;
    if (!fps100 || width > 2672 || height > 1872)
        return -1;
    if (dcc == 11 && height <= 1504 && fps100 <= 3000)
        return 7;
    if (dcc == 12 && width <= 2496 && fps100 <= 3000)
        return 8;
    if (dcc == video_slot_dcc && (mask & WIN_STREAM_VIDEO) && height <= 1504 &&
        (dcc == 13 ? fps100 <= 3000 : dcc == 10 && fps100 <= 6000))
        return 9;
    return -1;
}

static inline int win_exact_still(unsigned mask, unsigned width, unsigned height,
                                  unsigned dcc, unsigned hfr, unsigned fps100)
{
    if (!(mask & WIN_STREAM_SNAPSHOT) || (mask & (WIN_STREAM_VIDEO | WIN_STREAM_RAW)) ||
            hfr || !fps100 || fps100 > 3000)
        return -1;
    if (dcc == 2 && width == 5344 && height == 3008)
        return 2;
    if (dcc == 3 && width == 4992 && height == 3744)
        return 0;
    return -1;
}

#endif
