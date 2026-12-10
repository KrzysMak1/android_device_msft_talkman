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
