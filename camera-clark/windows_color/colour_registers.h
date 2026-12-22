#ifndef TALKMAN_COLOUR_REGISTERS_H
#define TALKMAN_COLOUR_REGISTERS_H

#include <stdint.h>

enum talkman_colour_write {
    TALKMAN_COLOUR_LA_DMI,
    TALKMAN_COLOUR_LA_BANK,
    TALKMAN_COLOUR_WB,
    TALKMAN_COLOUR_CC,
    TALKMAN_COLOUR_SCE,
    TALKMAN_COLOUR_CE,
    TALKMAN_COLOUR_CS,
    TALKMAN_COLOUR_GAMMA_G,
    TALKMAN_COLOUR_GAMMA_B,
    TALKMAN_COLOUR_GAMMA_R,
    TALKMAN_COLOUR_GAMMA_BANK,
    TALKMAN_COLOUR_WRITE_COUNT,
};

/* Exact block packets from pinned Clark WB40, CC40, SCE40, CE40 and Gamma44. */
static inline enum talkman_colour_write talkman_colour_register(uint32_t offset,
                                                                uint32_t bytes)
{
    if (offset == 0x58c && bytes == 8)
        return TALKMAN_COLOUR_WB;
    if (offset == 0x5d0 && bytes == 0x34)
        return TALKMAN_COLOUR_CC;
    if (offset == 0x694 && bytes == 0x88)
        return TALKMAN_COLOUR_SCE;
    if (offset == 0x640 && bytes == 0x24)
        return TALKMAN_COLOUR_CE;
    if (offset == 0x638 && bytes == 4)
        return TALKMAN_COLOUR_GAMMA_BANK;
    return TALKMAN_COLOUR_WRITE_COUNT;
}

#endif
