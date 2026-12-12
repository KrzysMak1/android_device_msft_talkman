/* Optional, default-OFF IMX230 PDAF register/orientation overrides derived from
 * Windows 0AEACA05.dcc (block 0x0000 / 0xff00..0xff11) and qccamrearsensor
 * (0x408528 -> 0x411064) vs Clark libmmcamera_mot_imx230.so (RE16 v2).
 *
 * Keep plain value tables without pointer relocations so this header remains
 * safe in both Android shared objects and -nostdlib ARM32 replay probes.
 */
#ifndef TALKMAN_PDAF_SENSOR_REGS_H
#define TALKMAN_PDAF_SENSOR_REGS_H

#include <stddef.h>
#include <stdint.h>
#include "clark_sensor_abi.h"

#define TALKMAN_PDAF_ORIENT_PROP      "persist.camera.talkman.pdaforient"
#define TALKMAN_PDAF_DCCREGS_PROP     "persist.camera.talkman.pdafdccregs"
#define TALKMAN_PDAF_NOCLARKREGS_PROP "persist.camera.talkman.pdafnoclarkregs"

enum {
    TALKMAN_PDAF_ORIENT_OFF = 0,
    TALKMAN_PDAF_ORIENT_HW  = 1, /* write 0x0101=0x03 + output.bayer=0 (BGGR) */
    TALKMAN_PDAF_ORIENT_SW  = 2, /* sensor unchanged (0x00 RGGB); SW flip/negate in AF */
};

/* Proven from libmmcamera2_sensor_modules.so:sensor_util_get_fourcc_format (0x6d24):
 * 0=BGGR (BA81/BG10/bBA8), 1=GBRG, 2=GRBG, 3=RGGB (RGGB/RG10/bRA8). */
enum {
    TALKMAN_IMX230_BAYER_BGGR = 0,
    TALKMAN_IMX230_BAYER_RGGB = 3,
};

struct talkman_pdaf_reg_kv {
    uint16_t address;
    uint16_t value;
};

/* talkman_pdaf_dcc_block0_regs[] and talkman_pdaf_dcc_mode_regs[]: register values read out of
 * your own Windows 0AEACA05.dcc (block 0x0000) by extract/wintables.py (pdaf_dcc_regs_h);
 * not stored in the repository, see docs/EXTRACT.md. */
#include "pdaf_dcc_regs.h"
enum {
    TALKMAN_PDAF_DCC_BLOCK0_COUNT =
        sizeof(talkman_pdaf_dcc_block0_regs) / sizeof(talkman_pdaf_dcc_block0_regs[0])
};

enum {
    TALKMAN_PDAF_DCC_MODE_COUNT =
        sizeof(talkman_pdaf_dcc_mode_regs) / sizeof(talkman_pdaf_dcc_mode_regs[0])
};

static inline int talkman_pdaf_parse_orient(const char *value)
{
    if (!value || value[1] != '\0')
        return TALKMAN_PDAF_ORIENT_OFF;
    if (value[0] == '1')
        return TALKMAN_PDAF_ORIENT_HW;
    if (value[0] == '2')
        return TALKMAN_PDAF_ORIENT_SW;
    return TALKMAN_PDAF_ORIENT_OFF;
}

/* Seven Clark-only registers in init[1] (0x31a4..0x31a7, 0x31ac..0x31ae) that
 * never appear in Windows 0AEACA05.dcc or qccamrearsensor_primarySMIApp8992. */
static inline int talkman_pdaf_is_clark_only_reg(uint16_t address)
{
    return (address >= 0x31a4 && address <= 0x31a7) ||
           (address >= 0x31ac && address <= 0x31ae);
}

static inline int talkman_pdaf_find_reg(const struct ducati_setting *table, uint16_t address)
{
    if (!table || !table->regs)
        return -1;
    for (unsigned i = 0; i < table->size; ++i)
        if (table->regs[i].address == address)
            return table->regs[i].value;
    return -1;
}

static inline int talkman_pdaf_set_reg(struct ducati_setting *table, uint16_t max_entries,
                                       uint16_t address, uint16_t value)
{
    if (!table || !table->regs)
        return -1;
    for (unsigned i = 0; i < table->size; ++i) {
        if (table->regs[i].address == address) {
            table->regs[i].value = value;
            return 0;
        }
    }
    if (table->size >= max_entries)
        return -1;
    table->regs[table->size++] = (struct ducati_reg){address, value, 0};
    return 0;
}

static inline int talkman_pdaf_mode_already_patched(const struct ducati_setting *table,
                                                    int dcc_regs, int orient_hw)
{
    if (dcc_regs) {
        for (unsigned i = 0; i < TALKMAN_PDAF_DCC_MODE_COUNT; ++i)
            if (talkman_pdaf_find_reg(table, talkman_pdaf_dcc_mode_regs[i].address) !=
                (int)talkman_pdaf_dcc_mode_regs[i].value)
                return 0;
    }
    if (orient_hw && talkman_pdaf_find_reg(table, 0x0101) != 0x03)
        return 0;
    return 1;
}

static inline int talkman_pdaf_apply_mode_regs(struct ducati_setting *table, uint16_t max_entries,
                                               int dcc_regs, int orient_hw)
{
    if (dcc_regs) {
        for (unsigned i = 0; i < TALKMAN_PDAF_DCC_MODE_COUNT; ++i)
            if (talkman_pdaf_set_reg(table, max_entries,
                    talkman_pdaf_dcc_mode_regs[i].address,
                    talkman_pdaf_dcc_mode_regs[i].value))
                return -1;
    }
    if (orient_hw) {
        if (talkman_pdaf_set_reg(table, max_entries, 0x0101, 0x03))
            return -1;
    }
    return 0;
}

static inline int talkman_pdaf_apply_init0(struct ducati_setting *table, uint16_t max_entries,
                                           int dcc_regs, int orient_hw, unsigned *dcc_written)
{
    if (dcc_written)
        *dcc_written = 0;
    if (dcc_regs) {
        for (unsigned i = 0; i < TALKMAN_PDAF_DCC_BLOCK0_COUNT; ++i)
            if (talkman_pdaf_set_reg(table, max_entries,
                    talkman_pdaf_dcc_block0_regs[i].address,
                    talkman_pdaf_dcc_block0_regs[i].value))
                return -1;
        if (dcc_written)
            *dcc_written = TALKMAN_PDAF_DCC_BLOCK0_COUNT;
    }
    if (orient_hw) {
        if (talkman_pdaf_set_reg(table, max_entries, 0x0101, 0x03))
            return -1;
    }
    return 0;
}

static inline int talkman_pdaf_filter_init1(struct ducati_reg *dst, uint16_t max_entries,
                                            const struct ducati_setting *src,
                                            uint16_t *out_size, unsigned *skipped)
{
    if (!dst || !src || !src->regs || !out_size)
        return -1;
    uint16_t count = 0;
    unsigned dropped = 0;
    for (unsigned i = 0; i < src->size; ++i) {
        if (talkman_pdaf_is_clark_only_reg(src->regs[i].address)) {
            ++dropped;
            continue;
        }
        if (count >= max_entries)
            return -1;
        dst[count++] = src->regs[i];
    }
    *out_size = count;
    if (skipped)
        *skipped = dropped;
    return 0;
}

#endif
