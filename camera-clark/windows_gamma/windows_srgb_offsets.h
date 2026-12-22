#ifndef TALKMAN_WINDOWS_SRGB_OFFSETS_H
#define TALKMAN_WINDOWS_SRGB_OFFSETS_H

#include <stdint.h>

/* E5: re16.srgb replaced the whole CC40 block (0x5d0, 13 words) and wrote ZERO
 * offsets into words 9..11. The native Clark block carries the pedestal
 * compensation there (scene 13.12: 0x7bf = -65, early frames 0x7d0 = -48, equal
 * for G/B/R). Dropping it lifted the black level by ~6% (preview p5 luma 38.7 ->
 * 51.2 in R05 vs R00) and made the preview paler/brighter.
 * In Windows the offsets are not zero either: 0x46e674 reads them from the CCM
 * struct (+0x10/+0x14/+0x18) and 0x5234fc stores them negated in swizzled order.
 * Clark's chromatix equivalent is the native block, so keep its words 9..11
 * (11-bit register format, already in G,B,R order and already negated). */
#define TALKMAN_CC40_WORDS 13u
#define TALKMAN_CC40_OFF_FIRST 9u
#define TALKMAN_CC40_OFF_COUNT 3u

/* Copy native offset words into the packed Windows block. Returns 1 when applied. */
static inline int windows_srgb_keep_native_offsets(uint32_t packed[TALKMAN_CC40_WORDS],
                                                   const uint32_t native[TALKMAN_CC40_WORDS])
{
    if (!packed || !native)
        return 0;
    for (unsigned i = 0; i < TALKMAN_CC40_OFF_COUNT; ++i)
        packed[TALKMAN_CC40_OFF_FIRST + i] = native[TALKMAN_CC40_OFF_FIRST + i] & 0x7ffu;
    return 1;
}

/* Sanity for a native CC40 block before trusting its offsets: coefficients are
 * 12-bit, q factor 0..2, offsets 11-bit. */
static inline int windows_srgb_native_block_plausible(const uint32_t native[TALKMAN_CC40_WORDS])
{
    for (unsigned i = 0; i < 9u; ++i)
        if (native[i] > 0xfffu)
            return 0;
    for (unsigned i = TALKMAN_CC40_OFF_FIRST; i < TALKMAN_CC40_OFF_FIRST + TALKMAN_CC40_OFF_COUNT; ++i)
        if (native[i] > 0x7ffu)
            return 0;
    return native[12] <= 2u;
}

#endif
