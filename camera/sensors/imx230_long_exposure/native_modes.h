#ifndef TALKMAN_NATIVE_MODES_H
#define TALKMAN_NATIVE_MODES_H

#define TALKMAN_NATIVE_MODES_PROP "persist.camera.talkman.nativemodes"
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

static inline const struct talkman_native_mode *talkman_native_mode(unsigned dcc)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i)
        if (talkman_native_modes[i].dcc == dcc)
            return &talkman_native_modes[i];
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

#endif
