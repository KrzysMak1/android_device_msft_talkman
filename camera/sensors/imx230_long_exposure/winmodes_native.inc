/* Native geometry, using the validated Clark 24 MHz input clock program.
 * Keep the complete Clark CSI LUT, including the separate DT 0x36 path.
 * Only the image datatype/decode changes for DCC 11 and 12.
 *
 * Binned preview variants (persist.camera.talkman.nativepreview):
 *   dpcm        DCC 11/12 as Windows: 0112=0a08 and the output-pixel divider
 *               0309=8, OP PLL moved to the Windows OP point (760 Mbit/s/lane)
 *   dpcm_clark  as dpcm, Clark PLL kept (1420 Mbit/s/lane, OP 710 Mpixel/s)
 *   raw10       Windows DCC 4/5: the same window and binning in plain RAW10
 *   off         no binned preview slot (placeholder copies of slot 2)
 * The first test of DCC 12 (v26) wrote 0112=0a08 but kept the RAW10 divider
 * 0309=0a of the Clark program. All 18 Windows blocks have 0309 == output
 * bits per pixel; DPCM blocks differ from their RAW10 twins in 0113, 0309 and
 * the clock plan only. */
#include "../../windows_af/af_pdaf.h"
#include "native_guard.h"
#include "native_ready.h"
#include "pdaf_sensor_regs.h"

static struct ducati_reg native_regs[TALKMAN_NATIVE_MODE_COUNT][256];
static struct ducati_reg native_ext_regs[TALKMAN_NATIVE_EXT_MODE_COUNT][256];
static int native_modes_installed;
static int native_pdaf_installed;
static int re16_native_level;

enum native_preview { NATIVE_PREVIEW_DPCM, NATIVE_PREVIEW_DPCM_CLARK, NATIVE_PREVIEW_RAW10,
                      NATIVE_PREVIEW_OFF };
/* Fixed-width strings, not a pointer table (and not a switch the compiler may
 * turn into one): the replay harness loads the image without applying
 * R_ARM_RELATIVE relocations. */
static const char native_preview_text[4][11] = { "dpcm", "dpcm_clark", "raw10", "off" };
static const char *native_preview_name(unsigned variant)
{
    return native_preview_text[variant < 4 ? variant : NATIVE_PREVIEW_OFF];
}
static int native_preview_active;
static unsigned native_preview_variant = NATIVE_PREVIEW_OFF;

static unsigned native_preview_parse(const char *name)
{
    for (unsigned i = 0; i < NATIVE_PREVIEW_OFF; ++i)
        if (!strcmp(name, native_preview_name(i)))
            return i;
    return NATIVE_PREVIEW_OFF;
}

/* A binned preview slot was picked: remember it until the session proved
 * itself (native_guard.h). */
static void native_preview_arm(void)
{
    if (talkman_native_guard_arm(TALKMAN_NATIVE_PREVIEW_PENDING,
            native_preview_name(native_preview_variant), TALKMAN_NATIVE_PREVIEW_GRACE_MS))
        __android_log_print(ANDROID_LOG_WARN, TAG,
            "NATIVEMODES_GUARD unarmed variant=%s", native_preview_name(native_preview_variant));
}

__attribute__((visibility("default")))
int talkman_sensor_native_modes_v1(void)
{
    return __atomic_load_n(&native_modes_installed, __ATOMIC_ACQUIRE);
}

__attribute__((visibility("default")))
int talkman_sensor_native_pdaf_v1(void)
{
    return __atomic_load_n(&native_pdaf_installed, __ATOMIC_ACQUIRE);
}

__attribute__((visibility("default")))
int talkman_sensor_re16_nativemodes_v1(void)
{
    return __atomic_load_n(&re16_native_level, __ATOMIC_ACQUIRE);
}

static int byte_value(const struct ducati_setting *table, unsigned address)
{
    for (unsigned i = 0; i < table->size; ++i)
        if (table->regs[i].address == address)
            return table->regs[i].value;
    return -1;
}

static int native_byte(struct ducati_setting *table, unsigned address, unsigned value)
{
    for (unsigned i = 0; i < table->size; ++i) {
        if (table->regs[i].address == address) {
            table->regs[i].value = value;
            return 0;
        }
    }
    if (table->size == 256)
        return -1;
    table->regs[table->size++] = (struct ducati_reg){address, value, 0};
    return 0;
}

static int native_word(struct ducati_setting *table, unsigned address, unsigned value)
{
    return native_byte(table, address, value >> 8) ||
           native_byte(table, address + 1, value & 255);
}

/* Safe subset of the DCC mode program. The DCC PLL and MIPI rate use a
 * different INCK from the voted clock in the Talkman device tree, so
 * 0300-0308 and 030a-030f stay with Clark. 0309 (OPPXCK_DIV) is not a clock
 * plan: it is the number of bits per pixel on the CSI link (10 RAW10, 8 DPCM,
 * 14 RAW14 in every Windows block) and has to follow 0112. */
static int native_dcc_register(unsigned address)
{
    return (address >= 0x0111 && address <= 0x0113) ||
           address == 0x0309 ||
           (address >= 0x0344 && address <= 0x034f) ||
           (address >= 0x0381 && address <= 0x0387) ||
           (address >= 0x0400 && address <= 0x040f) ||
           (address >= 0x0900 && address <= 0x0902) ||
           (address >= 0x3a21 && address <= 0x3a39) ||
           address == 0x3013;
}

static int merge_native_mode(int fd, const struct talkman_native_mode *mode,
                             struct ducati_setting *table, int phase, unsigned variant,
                             unsigned target_fll)
{
    const int dpcm_cap = talkman_native_is_dpcm_mode(mode);
    const int use_raw_twin = dpcm_cap && variant == NATIVE_PREVIEW_RAW10 && mode->raw_dcc != 0;
    const int synth_raw10 = dpcm_cap && variant == NATIVE_PREVIEW_RAW10 && mode->raw_dcc == 0;
    const int dpcm = dpcm_cap && variant != NATIVE_PREVIEW_RAW10;
    uint8_t bytes[222];
    if (pread(fd, bytes, sizeof(bytes), use_raw_twin ? mode->raw_offset : mode->offset) !=
            (ssize_t)sizeof(bytes))
        return -1;
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < sizeof(bytes); ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    if (hash != (use_raw_twin ? mode->raw_hash : mode->hash))
        return -1;

    for (unsigned i = 0; i < sizeof(bytes) - 3; i += 3) {
        unsigned address = bytes[i] * 256u + bytes[i + 1];
        if (native_dcc_register(address) && native_byte(table, address, bytes[i + 2]))
            return -1;
    }
    if (synth_raw10) {
        /* DCC 14 (0xFF0D) and DCC 15 (0xFF0E) exist only as DPCM in 0AEACA05.dcc.
         * When nativepreview=raw10 is requested, adapt CSI format to RAW10 on
         * Clark's validated 600 MHz RAW10 PLL (NOT 1:1 with Windows). */
        if (native_word(table, 0x0112, 0x0a0a) || native_byte(table, 0x0309, 10))
            return -1;
    }
    if (target_fll && native_word(table, 0x0340, target_fll))
        return -1;
    if (word(table, 0x0112) != (dpcm ? 0x0a08 : 0x0a0a) ||
        byte_value(table, 0x0309) != (dpcm ? 8 : 10) ||
        word(table, 0x0342) != TALKMAN_NATIVE_LL ||
        word(table, 0x0344) != (int)mode->x || word(table, 0x0346) != (int)mode->y ||
        word(table, 0x0348) != (int)(mode->x + mode->width * mode->binning - 1) ||
        word(table, 0x034a) != (int)(mode->y + mode->height * mode->binning - 1) ||
        word(table, 0x034c) != (int)mode->width || word(table, 0x034e) != (int)mode->height ||
        word(table, 0x040c) != (int)mode->width || word(table, 0x040e) != (int)mode->height ||
        word(table, 0x0408) != 0 || word(table, 0x040a) != 0 ||
        native_byte(table, 0x3123, phase))
        return -1;

    if (dpcm && variant == NATIVE_PREVIEW_DPCM) {
        /* Windows OP point on the 24 MHz INCK. The donor must be the known
         * Clark plan: OP pre-divider 12 (2 MHz) and OPSYCK_DIV 1. */
        if (byte_value(table, 0x030d) != 12 || byte_value(table, 0x030b) != 1 ||
            native_word(table, 0x030e, TALKMAN_NATIVE_OP_MPY_DPCM) ||
            native_word(table, 0x0820, TALKMAN_NATIVE_LINK_MBPS_DPCM))
            return -1;
    }

    if (phase) {
        const struct af_pd_geometry g = af_pd_native_geometry(mode);
        /* 31B0=0 and the word addresses come from Windows 0x417064.
         * The grid extent follows the output geometry of this mode. */
        if (native_byte(table, 0x3121, 1) || native_byte(table, 0x31b0, 0) || native_word(table, 0x3150, g.x0) ||
            native_word(table, 0x3152, g.y0) || native_word(table, 0x3154, g.dx) ||
            native_word(table, 0x3156, g.dy))
            return -1;
    }
    const int dcc_regs = property_get_bool(TALKMAN_PDAF_DCCREGS_PROP, 0);
    char orient_val[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_PDAF_ORIENT_PROP, orient_val, "0");
    const int orient_hw = talkman_pdaf_parse_orient(orient_val) == TALKMAN_PDAF_ORIENT_HW;
    if ((dcc_regs || orient_hw) &&
        talkman_pdaf_apply_mode_regs(table, 256, dcc_regs, orient_hw))
        return -1;
    return 0;
}

static unsigned ext_target_fll(unsigned dcc, int ext_level)
{
    if (ext_level <= 0)
        return 0;
    if (dcc == 11 || dcc == 16)
        return win_fll(600000000u, TALKMAN_NATIVE_LL, 1504u, 6000u, 86u, 234u); /* 1660 -> 60 fps */
    if (dcc == 14)
        return win_fll(600000000u, TALKMAN_NATIVE_LL, 724u, 12000u, 86u, 234u); /* 830 -> 120 fps */
    if (dcc == 15)
        return win_fll(600000000u, TALKMAN_NATIVE_LL, 1008u, 9000u, 86u, 234u); /* 1106 -> 90 fps */
    return 0;
}

static int install_native_modes(struct ducati_sensor_lib *lib, int ext_level)
{
    const struct ducati_stream *stream = &lib->streams.stream[0];
    const struct ducati_csid_lut *lut = &lib->csi.mode[2].csid.lut;
    if (strcmp(lib->slave.sensor, "mot_imx230") ||
        lib->pixel_array.width != 5344 || lib->pixel_array.height != 3744 ||
        lib->chromatix.count != 7 || lib->modes.mode[2].vt_clock != 600000000 ||
        lut->count != 3 || lut->vc[0].cid != 0 || lut->vc[0].dt != 0x2b ||
        lut->vc[0].decode != 2 || lut->vc[1].cid != 1 || lut->vc[1].dt != 0x36 ||
        lut->vc[1].decode != 2 || stream->vc_count != 2 ||
        stream->vc[1].cid != 1 || stream->vc[1].dt != 0x36 || stream->vc[1].decode != 2 || stream->format[1] != 2) {
        __android_log_print(ANDROID_LOG_WARN, TAG, "NATIVEMODES_REJECT sensor ABI");
        return -1;
    }

    const int request_phase = property_get_bool(TALKMAN_NATIVE_PDAF_PROP, 0);
    /* Legacy modes can report the same CAMIF dimensions as native modes.
     * Keep only the native slots as RDI producers when testing their grid. */
    const int legacy_phase = property_get_bool("persist.camera.talkman.pdafall", 0) ||
        property_get_bool("persist.camera.talkman.pdafbottom", 0);
    const int phase = request_phase && !legacy_phase &&
        property_get_bool("persist.camera.talkman.pdaf", 0) &&
        property_get_bool("persist.camera.talkman.pdafrdi", 0);
    if (request_phase && !phase)
        __android_log_print(ANDROID_LOG_WARN, TAG,
            "NATIVEMODES_PDAF_DISABLED legacy_bottom=%d; requires pdaf=1 pdafrdi=1",
            legacy_phase);
    char variant_name[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_NATIVE_PREVIEW_PROP, variant_name, "dpcm");
    const unsigned variant = native_preview_parse(variant_name);
    if (strcmp(variant_name, native_preview_name(variant)))
        __android_log_print(ANDROID_LOG_WARN, TAG,
            "NATIVEMODES_PREVIEW unknown variant '%s', binned preview off", variant_name);
    /* A previous daemon that died inside the guard window blames its variant
     * (native_guard.h). Only a variant that was asked for can be tripped. */
    int crashed = 0, tripped = 0;
    if (variant != NATIVE_PREVIEW_OFF)
        tripped = talkman_native_guard_begin(TALKMAN_NATIVE_PREVIEW_PENDING,
            TALKMAN_NATIVE_PREVIEW_FAILED, native_preview_name(variant), &crashed);
    const int preview = variant != NATIVE_PREVIEW_OFF && !tripped;
    __android_log_print(preview ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, TAG,
        "NATIVEMODES_PREVIEW variant=%s active=%d tripped=%d previous_crash=%d",
        native_preview_name(variant), preview, tripped, crashed);

    int fd = open("/vendor/etc/camera/windows-rear.dcc", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    struct ducati_setting tables[TALKMAN_NATIVE_MODE_COUNT];
    struct ducati_setting ext_tables[TALKMAN_NATIVE_EXT_MODE_COUNT];
    const struct ducati_mode_info still43 = lib->modes.mode[0], wide = lib->modes.mode[2];
    const struct ducati_mode_info hfr120 = lib->modes.mode[4];
    const struct ducati_csi wide_csi = lib->csi.mode[2], hfr_csi = lib->csi.mode[4];
    const struct ducati_crop still0_crop = lib->crops.mode[0];
    const struct ducati_chromatix chrom0 = lib->chromatix.mode[0];
    const struct ducati_chromatix chrom2 = lib->chromatix.mode[2];
    const struct ducati_chromatix chrom4 = lib->chromatix.mode[4];

    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i) {
        const struct talkman_native_mode *mode = &talkman_native_modes[i];
        if (mode->binning == 2 && !preview)
            continue; /* placeholder copy of slot 2 below */
        unsigned donor = mode->dcc == 3 ? 0 : 2;
        const unsigned tfll = ext_target_fll(mode->dcc, ext_level);
        tables[i] = lib->resolutions.setting[donor];
        if (!tables[i].regs || !tables[i].size ||
            tables[i].size > sizeof(native_regs[i]) / sizeof(native_regs[i][0]) ||
            tables[i].addr_type != 2 || tables[i].data_type != 1) {
            __android_log_print(ANDROID_LOG_WARN, TAG, "NATIVEMODES_REJECT donor=%u", donor);
            close(fd);
            return -1;
        }
        memcpy(native_regs[i], tables[i].regs, tables[i].size * sizeof(native_regs[i][0]));
        tables[i].regs = native_regs[i];
        const int expected_fll = tfll ? (int)tfll : (int)lib->modes.mode[donor].frame_length;
        if (merge_native_mode(fd, mode, &tables[i], phase, variant, tfll) ||
            word(&tables[i], 0x0340) != expected_fll) {
            __android_log_print(ANDROID_LOG_WARN, TAG, "NATIVEMODES_REJECT dcc=%u table", mode->dcc);
            close(fd);
            return -1;
        }
    }
    if (ext_level > 0) {
        for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i) {
            const struct talkman_native_mode *mode = &talkman_native_ext_modes[i];
            if (talkman_native_is_dpcm_mode(mode) && !preview)
                continue;
            const unsigned donor = mode->dcc == 1 ? 0 : mode->dcc == 14 ? 4 : 2;
            const int mode_phase = mode->dcc == 14 ? 0 : phase;
            const unsigned tfll = ext_target_fll(mode->dcc, ext_level);
            ext_tables[i] = lib->resolutions.setting[donor];
            if (!ext_tables[i].regs || !ext_tables[i].size ||
                ext_tables[i].size > sizeof(native_ext_regs[i]) / sizeof(native_ext_regs[i][0]) ||
                ext_tables[i].addr_type != 2 || ext_tables[i].data_type != 1) {
                __android_log_print(ANDROID_LOG_WARN, TAG,
                    "RE16_NATIVEMODES_REJECT ext donor=%u dcc=%u", donor, mode->dcc);
                close(fd);
                return -1;
            }
            memcpy(native_ext_regs[i], ext_tables[i].regs,
                   ext_tables[i].size * sizeof(native_ext_regs[i][0]));
            ext_tables[i].regs = native_ext_regs[i];
            const int expected_fll = tfll ? (int)tfll : (int)lib->modes.mode[donor].frame_length;
            if (merge_native_mode(fd, mode, &ext_tables[i], mode_phase, variant, tfll) ||
                word(&ext_tables[i], 0x0340) != expected_fll) {
                __android_log_print(ANDROID_LOG_WARN, TAG,
                    "RE16_NATIVEMODES_REJECT ext dcc=%u table", mode->dcc);
                close(fd);
                return -1;
            }
        }
    }
    close(fd);

    /* The HAL configures streams after sensor_open_lib returns and trusts
     * only this lock (native_ready.h). Take it before the first write to the
     * Clark tables: the loop below cannot fail, a failed lock changes nothing. */
    if (talkman_native_ready_publish(TALKMAN_NATIVE_READY_FILE)) {
        __android_log_print(ANDROID_LOG_WARN, TAG, "NATIVEMODES_REJECT readiness lock");
        return -1;
    }

    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i) {
        const struct talkman_native_mode *spec = &talkman_native_modes[i];
        unsigned slot = spec->slot;
        const int dpcm = spec->binning == 2 && variant != NATIVE_PREVIEW_RAW10;
        if (spec->binning == 2 && !preview) {
            /* Slots 7 and 8 stay in the ten-entry ABI as inert duplicates of
             * the native DCC 2 entry (slot 2 is installed first): Clark never
             * picks them (mode 0) and neither does the callback. */
            lib->resolutions.setting[slot] = lib->resolutions.setting[2];
            lib->modes.mode[slot] = lib->modes.mode[2];
            lib->modes.mode[slot].mode = 0;
            lib->csi.mode[slot] = lib->csi.mode[2];
            lib->crops.mode[slot] = lib->crops.mode[2];
            lib->chromatix.mode[slot] = lib->chromatix.mode[2];
            __android_log_print(ANDROID_LOG_INFO, TAG,
                "NATIVEMODES_TABLE dcc=%u slot=%u placeholder=2 variant=%s", spec->dcc, slot,
                native_preview_name(variant));
            continue;
        }
        lib->resolutions.setting[slot] = tables[i];
        lib->modes.mode[slot] = spec->dcc == 3 ? still43 : wide;
        struct ducati_mode_info *mode = &lib->modes.mode[slot];
        mode->width = spec->width;
        mode->height = spec->height;
        mode->x_offset = spec->x;
        mode->y_offset = spec->y - 136;
        mode->binning = spec->binning;
        mode->pdaf = phase;
        const unsigned tfll = ext_target_fll(spec->dcc, ext_level);
        if (tfll) {
            mode->frame_length = tfll;
            mode->max_fps = 60.0f;
        }
        /* Additional slots are selected by our callback, never by Clark. */
        if (slot >= 7)
            mode->mode = 0;
        lib->csi.mode[slot] = wide_csi;
        if (dpcm)
            lib->csi.mode[slot].csid.lut.vc[0] = (struct ducati_vc){0, 0x30, 5};
        lib->crops.mode[slot] = (struct ducati_crop){0};
        lib->chromatix.mode[slot] = spec->dcc == 3 ? chrom0 : chrom2;
        const struct af_pd_geometry g = af_pd_native_geometry(spec);
        unsigned outside = 0;
        for (unsigned row = 0; row < AF_PD_ROWS; ++row)
            for (unsigned col = 0; col < AF_PD_COLUMNS; ++col)
                outside += !af_pd_native_cell_valid(spec, g, col, row);
        __android_log_print(ANDROID_LOG_INFO, TAG,
            "NATIVEMODES_PD_GRID dcc=%u modeled=%u outside=%u", spec->dcc, AF_PD_CELLS, outside);
        __android_log_print(ANDROID_LOG_INFO, TAG,
            "NATIVEMODES_TABLE dcc=%u slot=%u output=%ux%u bin=%u vt=%u op=%u ll=%u fll=%u "
            "pix_dt=0x%x phase=%d phase_dt=0x36 active_last_line=%u pd_roi=%u/%u/%u/%u",
            spec->dcc, slot, mode->width, mode->height, mode->binning, mode->vt_clock,
            mode->output_clock, mode->line_length, mode->frame_length,
            lib->csi.mode[slot].csid.lut.vc[0].dt, phase, mode->height - 1,
            g.x0, g.y0, g.dx, g.dy);
        /* What the sensor is told: format, output bits per pixel (0309), OP
         * PLL (030d..030f) and requested link rate (0820), against the CSID
         * decode the ISP side is given. */
        __android_log_print(ANDROID_LOG_INFO, TAG,
            "NATIVEMODES_SENSOR dcc=%u slot=%u fmt=0x%04x oppxck=%d op_pre=%d op_mpy=%d "
            "opsy=%d vt_mpy=%d link=%d csid_df=%u variant=%s",
            spec->dcc, slot, word(&tables[i], 0x0112), byte_value(&tables[i], 0x0309),
            byte_value(&tables[i], 0x030d), word(&tables[i], 0x030e),
            byte_value(&tables[i], 0x030b), word(&tables[i], 0x0306),
            word(&tables[i], 0x0820), lib->csi.mode[slot].csid.lut.vc[0].decode,
            spec->binning == 2 ? native_preview_name(variant) : "still");
    }

    if (ext_level > 0) {
        for (unsigned i = 0; i < TALKMAN_NATIVE_EXT_MODE_COUNT; ++i) {
            const struct talkman_native_mode *spec = &talkman_native_ext_modes[i];
            const unsigned slot = spec->slot;
            const int is_dpcm_cap = talkman_native_is_dpcm_mode(spec);
            const int dpcm = is_dpcm_cap && variant != NATIVE_PREVIEW_RAW10;
            if (is_dpcm_cap && !preview) {
                if (spec->dcc == 14) {
                    /* Keep Clark HFR RAW10 slot 4 when preview/DPCM guard is tripped. */
                    __android_log_print(ANDROID_LOG_INFO, TAG,
                        "RE16_NATIVEMODES_TABLE dcc=14 slot=4 fallback=clark_hfr variant=%s",
                        native_preview_name(variant));
                    continue;
                }
                lib->resolutions.setting[slot] = lib->resolutions.setting[2];
                lib->modes.mode[slot] = lib->modes.mode[2];
                lib->modes.mode[slot].mode = 0;
                lib->csi.mode[slot] = lib->csi.mode[2];
                lib->crops.mode[slot] = (struct ducati_crop){0};
                lib->chromatix.mode[slot] = chrom2;
                __android_log_print(ANDROID_LOG_INFO, TAG,
                    "RE16_NATIVEMODES_TABLE dcc=%u slot=%u placeholder=2 variant=%s",
                    spec->dcc, slot, native_preview_name(variant));
                continue;
            }
            lib->resolutions.setting[slot] = ext_tables[i];
            lib->modes.mode[slot] = spec->dcc == 1 ? still43 : spec->dcc == 14 ? hfr120 : wide;
            struct ducati_mode_info *mode = &lib->modes.mode[slot];
            mode->width = spec->width;
            mode->height = spec->height;
            mode->x_offset = spec->x;
            mode->y_offset = spec->y - 136;
            mode->binning = spec->binning;
            mode->pdaf = spec->dcc == 14 ? 0 : phase;
            const unsigned tfll = ext_target_fll(spec->dcc, ext_level);
            if (tfll) {
                mode->frame_length = tfll;
                if (spec->dcc == 14) {
                    mode->min_fps = 120.0f;
                    mode->max_fps = 120.0f;
                } else if (spec->dcc == 15) {
                    mode->max_fps = 90.0f;
                } else if (spec->dcc == 16) {
                    mode->max_fps = 60.0f;
                }
            }
            if (spec->dcc == 1)
                mode->mode = 1;
            else if (spec->dcc == 14)
                mode->mode = 2; /* HFR */
            else
                mode->mode = 0; /* Explicit picker only (2x/1.5x center-crop) */
            lib->csi.mode[slot] = spec->dcc == 14 ? hfr_csi : wide_csi;
            if (dpcm)
                lib->csi.mode[slot].csid.lut.vc[0] = (struct ducati_vc){0, 0x30, 5};
            lib->crops.mode[slot] = spec->dcc == 1 ? still0_crop : (struct ducati_crop){0};
            lib->chromatix.mode[slot] = spec->dcc == 1 ? chrom0 :
                                        spec->dcc == 14 ? chrom4 : chrom2;
            __android_log_print(ANDROID_LOG_INFO, TAG,
                "RE16_NATIVEMODES_TABLE dcc=%u slot=%u output=%ux%u crop=%u/%u bin=%u "
                "ll=%u fll=%u fps=%.1f fmt=0x%04x oppxck=%d pix_dt=0x%x csid_df=%u variant=%s",
                spec->dcc, slot, mode->width, mode->height, spec->x, spec->y, mode->binning,
                mode->line_length, mode->frame_length, (double)mode->max_fps,
                word(&ext_tables[i], 0x0112), byte_value(&ext_tables[i], 0x0309),
                lib->csi.mode[slot].csid.lut.vc[0].dt,
                lib->csi.mode[slot].csid.lut.vc[0].decode,
                is_dpcm_cap ? native_preview_name(variant) : "still");
        }
        __android_log_print(ANDROID_LOG_INFO, TAG,
            "RE16_NATIVEMODES_IHDR dcc=18 block=0xff11 fmt=raw14_0e0e skipped=1 "
            "reason=win_and_vfe44_unsupported fallback_slot=5");
    }

    native_preview_variant = variant;
    __atomic_store_n(&native_preview_active, preview, __ATOMIC_RELEASE);
    lib->resolutions.count = lib->modes.count = lib->csi.count =
        lib->crops.count = lib->chromatix.count = 10;
    __atomic_store_n(&native_pdaf_installed, phase, __ATOMIC_RELEASE);
    __atomic_store_n(&re16_native_level, ext_level, __ATOMIC_RELEASE);
    return 0;
}
