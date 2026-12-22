#ifndef TALKMAN_NATIVE_MODES_H
#define TALKMAN_NATIVE_MODES_H

#define TALKMAN_NATIVE_MODES_PROP "persist.camera.talkman.nativemodes"
/* N2 extended Windows IMX230 native modes (default 0):
 *   0 = off (legacy persist.camera.talkman.nativemodes applies if set)
 *   1 = full 10-slot Windows DCC table (DCC 1/2/3/11/12/14/15/16/17 + Clark iHDR slot 5),
 *       1x full-FOV VF/still/HQ-video/60fps-video/120fps-HFR
 *   2 = as 1, selecting Windows 2x center-crop (DCC 16/6 16:9, DCC 17/7 4:3) for VF/vid/crop-still
 *   3 = as 1, selecting Windows 1.5x center-crop + 2x2 bin (DCC 15 1792x1008) for 16:9 VF/vid */
#define TALKMAN_RE16_NATIVE_MODES_PROP "persist.vendor.camera.talkman.re16.nativemodes"
#define TALKMAN_NATIVE_READY_FILE "/data/vendor/camera/talkman-native-modes.lock"
#define TALKMAN_NATIVE_PDAF_PROP "persist.camera.talkman.nativepdaf"
/* Binned preview variant: dpcm (default), dpcm_clark, raw10 or off. */
#define TALKMAN_NATIVE_PREVIEW_PROP "persist.camera.talkman.nativepreview"
#define TALKMAN_NATIVE_PREVIEW_PENDING "/data/vendor/camera/talkman-native-preview.pending"
#define TALKMAN_NATIVE_PREVIEW_FAILED "/data/vendor/camera/talkman-native-preview.failed"

enum {
    TALKMAN_NATIVE_LL = 6024,
    /* Fail-safe window after a binned preview was picked (native_guard.h). */
    TALKMAN_NATIVE_PREVIEW_GRACE_MS = 15000,
    /* DPCM output point of the Windows DCC 11/12 (OP 379.2 MHz) on the 24 MHz
     * INCK: OP VCO = 24 MHz / 12 * 380 = 760 Mbit/s per lane, OPPXCK_DIV 8
     * gives 4 * 760 / 8 = 380 Mpixel/s. Clark RAW10 runs 1420 Mbit/s per lane. */
    TALKMAN_NATIVE_OP_MPY_DPCM = 380,
    TALKMAN_NATIVE_LINK_MBPS_DPCM = 4 * TALKMAN_NATIVE_OP_MPY_DPCM * 2,
};

struct talkman_native_mode {
    unsigned dcc, slot, offset, hash, width, height, x, y, binning, windows_vt, windows_op;
    /* Binned previews only: the Windows block with the same window and
     * binning in plain RAW10 (DCC 4 for 11, DCC 5 for 12), else zero. */
    unsigned raw_dcc, raw_offset, raw_hash;
};

/* The hashes pin the local 0AEACA05.dcc revision. The clock columns
 * describe the Windows 9.6 MHz profile. Android uses the Clark 24 MHz PLL
 * program and matching timing descriptor. FLL is absent from the DCC. */
static const struct talkman_native_mode talkman_native_modes[] = {
    { 2, 2, 0x0ab1, 0x0394964f, 5344, 3008,   0, 504, 1, 476160000, 476160000, 0, 0, 0},
    { 3, 9, 0x0b8f, 0xb27e732f, 4992, 3744, 176, 136, 1, 476160000, 476160000, 0, 0, 0},
    {11, 7, 0x127f, 0xb70d7251, 2672, 1504,   0, 504, 2, 595200000, 379200000,
      4, 0x0c6d, 0x15ebcae9},
    {12, 8, 0x135d, 0xc52ab928, 2496, 1872, 176, 136, 2, 595200000, 379200000,
      5, 0x0d4b, 0xbea8c9e0},
};
enum { TALKMAN_NATIVE_MODE_COUNT = sizeof(talkman_native_modes) / sizeof(talkman_native_modes[0]) };

/* N2 extended Windows 0AEACA05.dcc modes mapped to the remaining Clark ABI slots
 * (0, 1, 3, 4, 6; slot 5 keeps Clark RAW10 iHDR because Windows 0xFF11 RAW14 iHDR
 * is skipped by qccamrearsensor 0x4122f4/0x4073f8 and unsupported by MSM8992 VFE44).
 * Kept in a separate array so legacy TALKMAN_NATIVE_MODE_COUNT (4) and af_pd_layout
 * enum indices remain 100% ABI-compatible. */
static const struct talkman_native_mode talkman_native_ext_modes[] = {
    { 1, 0, 0x09d3, 0xfe2a021a, 5344, 3744,    0,  136, 1, 476160000, 476160000, 0, 0, 0},
    {16, 1, 0x16d5, 0xa2597c34, 2672, 1504, 1336, 1256, 1, 379200000, 379200000,
      6, 0x0e29, 0xc141f281},
    {17, 3, 0x17b3, 0xe9d12f4d, 2496, 1872, 1424, 1072, 1, 379200000, 379200000,
      7, 0x0f07, 0x2219eb5c},
    {14, 4, 0x1519, 0x99f90403, 1284,  724,  104,  560, 4, 595200000, 595200000, 0, 0, 0},
    {15, 6, 0x15f7, 0x90a12425, 1792, 1008,  880, 1000, 2, 595200000, 595200000, 0, 0, 0},
};
enum {
    TALKMAN_NATIVE_EXT_MODE_COUNT =
        sizeof(talkman_native_ext_modes) / sizeof(talkman_native_ext_modes[0]),
};

static inline int talkman_re16_nativemodes_parse(const char *value)
{
    if (!value || value[1] != '\0')
        return 0;
    if (value[0] >= '1' && value[0] <= '3')
        return value[0] - '0';
    return 0;
}

static inline int talkman_native_is_dpcm_mode(const struct talkman_native_mode *mode)
{
    return mode && (mode->dcc == 11 || mode->dcc == 12 || mode->dcc == 14 ||
                    mode->dcc == 15 || mode->dcc == 16 || mode->dcc == 17);
}

static inline const struct talkman_native_mode *talkman_native_mode(unsigned dcc)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i)
        if (talkman_native_modes[i].dcc == dcc)
            return &talkman_native_modes[i];
    return 0;
}

static inline const struct talkman_native_mode *talkman_native_ext_mode(unsigned dcc)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i)
        if (talkman_native_ext_modes[i].dcc == dcc)
            return &talkman_native_ext_modes[i];
    return 0;
}

static inline const struct talkman_native_mode *talkman_native_any_mode(unsigned dcc)
{
    const struct talkman_native_mode *mode = talkman_native_mode(dcc);
    return mode ? mode : talkman_native_ext_mode(dcc);
}

static inline const struct talkman_native_mode *talkman_native_mode_by_slot(unsigned slot)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i)
        if (talkman_native_modes[i].slot == slot)
            return &talkman_native_modes[i];
    for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i)
        if (talkman_native_ext_modes[i].slot == slot)
            return &talkman_native_ext_modes[i];
    return 0;
}

static inline const struct talkman_native_mode *talkman_native_readout(unsigned width,
                                                                       unsigned height)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i)
        if (talkman_native_modes[i].width == width && talkman_native_modes[i].height == height)
            return &talkman_native_modes[i];
    return 0;
}

static inline const struct talkman_native_mode *talkman_native_readout_for_level(
        unsigned width, unsigned height, int re16_level)
{
    if (re16_level == 2) {
        for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i)
            if ((talkman_native_ext_modes[i].dcc == 16 ||
                 talkman_native_ext_modes[i].dcc == 17) &&
                talkman_native_ext_modes[i].width == width &&
                talkman_native_ext_modes[i].height == height)
                return &talkman_native_ext_modes[i];
    } else if (re16_level == 3) {
        const struct talkman_native_mode *m15 = talkman_native_ext_mode(15);
        if (m15 && m15->width == width && m15->height == height)
            return m15;
    }
    const struct talkman_native_mode *base = talkman_native_readout(width, height);
    if (base || re16_level <= 0)
        return base;
    for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i)
        if (talkman_native_ext_modes[i].width == width &&
            talkman_native_ext_modes[i].height == height)
            return &talkman_native_ext_modes[i];
    return 0;
}

#endif
