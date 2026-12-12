#ifndef TALKMAN_AF_PDAF_H
#define TALKMAN_AF_PDAF_H

#include <stddef.h>
#include <stdint.h>
#include "../sensors/imx230_long_exposure/native_modes.h"
#include "af_lens_range.h"

enum {
    AF_PD_COLUMNS = 16,
    AF_PD_ROWS = 12,
    AF_PD_CELLS = AF_PD_COLUMNS * AF_PD_ROWS,
    AF_PD_PACKED_BYTES = 5 * (1 + AF_PD_CELLS),
    AF_PD_COMPACT_BYTES = 4 * (1 + AF_PD_CELLS),
    AF_PD_INFO_BYTES = 0x50 + AF_PD_COMPACT_BYTES,
    AF_PD_CLARK_SLOPES = 8 * 6,
    AF_PD_CLARK_CAL_BYTES = 2 * AF_PD_CLARK_SLOPES,
    AF_PD_CLARK_X0 = 112,
    /* PD window origin Y in the Clark mode tables (libmmcamera_mot_imx230.so,
     * regs 0x3152/0x3153): modes 0/1 (full frame 5344x4016) 0x0058 = 88,
     * modes 2/5 (16:9 WIDE 5344x3006, crop y=504) 0x00e0 = 224, modes 3/6
     * (0.875 scaled, pitch 280) 0x00c0 = 192. 504 + 224 = 728 = 88 + 2 * 320,
     * i.e. both lattices coincide on the 8x6 NVM knot grid (408 + 640 * r).
     * AF_PD_LAYOUT_LEGACY is the non-RDI ISP stats path, which the bridge only
     * accepts for WIDE frames (af_live_bridge.c pd_layout_ok), so it keeps 224.
     * AF_PD_CLARK_Y0 stays the historical (WIDE/LEGACY) value. */
    AF_PD_FULL_Y0 = 88,
    AF_PD_WIDE_Y0 = 224,
    AF_PD_CLARK_Y0 = AF_PD_WIDE_Y0,
    AF_PD_CLARK_PITCH = 320,
    AF_PD_WIDE_CROP_Y = 504,
    AF_PD_WIDE_HEIGHT = 3008,
    AF_PD_SENSOR_WIDTH = 5344,
    AF_PD_SENSOR_HEIGHT = 4016,
    /* Windows qccamcore:0x4f1dd4 checks (0xe5 < conf), i.e. conf >= 230, and
     * takes the MINIMUM defocus over those cells. persist.camera.talkman.pdafconf
     * (default off -> exact Windows behaviour) lowers the per-cell gate and
     * replaces "minimum over cells" by a robust consensus (see
     * af_pd_aggregate_vectors): a lower gate with the stock minimum picks the
     * most negative outlier and overshoots by +60..+80 DAC on real grids. */
    AF_PD_NIPS_MIN_CONFIDENCE = 230,
    AF_PD_OPTIN_MIN_CONFIDENCE = 120,
    AF_PD_MIN_CONF_FLOOR = 40,
    /* Consensus gate for pdafconf < 230: at least this many cells, and at least
     * AF_PD_AGG_SUPPORT_PCT percent of them within +-AF_PD_AGG_BAND defocus
     * units (~DAC) of the confidence-weighted median. */
    AF_PD_AGG_MIN_CELLS = 3,
    AF_PD_AGG_BAND = 60,
    AF_PD_AGG_SUPPORT_PCT = 50,
};

enum af_pd_layout {
    AF_PD_LAYOUT_LEGACY = 0,
    AF_PD_LAYOUT_FULL,
    AF_PD_LAYOUT_WIDE,
    AF_PD_LAYOUT_DCC2,
    AF_PD_LAYOUT_DCC3,
    AF_PD_LAYOUT_DCC11,
    AF_PD_LAYOUT_DCC12,
    /* Opt-in (pdafwin=1) full-frame Windows-geometry layouts carrying the real
     * 0x0344/0x0346 crop origin from windows_geometry.c: (0,136) for 5344x3744
     * (fullraw=1) and (176,136) for 4992x3744 (fullraw=0). */
    AF_PD_LAYOUT_FULL_WIN_5344,
    AF_PD_LAYOUT_FULL_WIN_4992,
    AF_PD_LAYOUT_MAX = AF_PD_LAYOUT_FULL_WIN_4992,
};

enum af_pd_orient_mode {
    AF_PD_ORIENT_DEFAULT = 0,
    AF_PD_ORIENT_HW_0101 = 1,   /* sensor writes 0x0101=0x03 (matches Windows); no SW flip */
    AF_PD_ORIENT_SW_FLIP180 = 2 /* sensor stays 0x0101=0x00; SW 180-deg + phase negation */
};

static inline enum af_pd_layout af_pd_rdi_layout(unsigned width, unsigned height)
{
    if (width == 5344) {
        if (height == 3744 || height == 4016)
            return AF_PD_LAYOUT_FULL;
        if (height == 3006 || height == 3008)
            return AF_PD_LAYOUT_WIDE;
    }
    return AF_PD_LAYOUT_LEGACY;
}

static inline enum af_pd_layout af_pd_rdi_layout_win(unsigned width, unsigned height)
{
    if (width == 5344) {
        if (height == 4016)
            return AF_PD_LAYOUT_FULL;
        if (height == 3744)
            return AF_PD_LAYOUT_FULL_WIN_5344;
        if (height == 3006 || height == 3008)
            return AF_PD_LAYOUT_WIDE;
    }
    if (width == 4992 && height == 3744)
        return AF_PD_LAYOUT_FULL_WIN_4992;
    return AF_PD_LAYOUT_LEGACY;
}

static inline enum af_pd_layout af_pd_native_rdi_layout(unsigned width, unsigned height)
{
    for (unsigned i = 0; i < TALKMAN_NATIVE_MODE_COUNT; ++i)
        if (talkman_native_modes[i].width == width && talkman_native_modes[i].height == height)
            return (enum af_pd_layout)(AF_PD_LAYOUT_DCC2 + i);
    return af_pd_rdi_layout(width, height);
}

struct af_pd_geometry {
    unsigned x0, y0, dx, dy;
};

/* Every PD window pitch the Clark tables program is a multiple of 8
 * (320 for the full-width modes, 280 for the 0.875 scaled modes), every
 * origin a multiple of 4 (112/88/224 and 92/192). DCC 12 with pitch 156
 * (RE14) returned only the invalid code 0x200 with confidence 0 in all
 * 192 cells (C27-pdaf-transport). Keep the pitch and origin on the
 * Clark grid alignment. */
enum { AF_PD_NATIVE_PITCH_ALIGN = 8, AF_PD_NATIVE_ORIGIN_ALIGN = 4 };

static inline unsigned af_pd_native_pitch(unsigned extent, unsigned cells, unsigned binning)
{
    const unsigned clark = AF_PD_CLARK_PITCH / binning;
    const unsigned fits = extent / cells;
    return (fits < clark ? fits : clark) & ~(AF_PD_NATIVE_PITCH_ALIGN - 1u);
}

/* Model a centered regular Clark grid in the DCC output coordinates.
 * Limit the physical pitch to the donor grid and fit all 16x12 cells.
 * The Windows callback supplies these four words separately from DCC. */
static inline struct af_pd_geometry af_pd_native_geometry(const struct talkman_native_mode *mode)
{
    unsigned dx = af_pd_native_pitch(mode->width, AF_PD_COLUMNS, mode->binning);
    unsigned dy = af_pd_native_pitch(mode->height, AF_PD_ROWS, mode->binning);
    return (struct af_pd_geometry){
        ((mode->width - AF_PD_COLUMNS * dx) / 2) & ~(AF_PD_NATIVE_ORIGIN_ALIGN - 1u),
        ((mode->height - AF_PD_ROWS * dy) / 2) & ~(AF_PD_NATIVE_ORIGIN_ALIGN - 1u),
        dx, dy
    };
}

static inline int af_pd_native_cell_valid(const struct talkman_native_mode *mode,
    struct af_pd_geometry g, unsigned col, unsigned row)
{
    const unsigned right = g.x0 + (col + 1) * g.dx;
    const unsigned bottom = g.y0 + (row + 1) * g.dy;
    return g.dx && g.dy && col < AF_PD_COLUMNS && row < AF_PD_ROWS &&
        right <= mode->width && bottom <= mode->height &&
        mode->x + right * mode->binning <= AF_PD_SENSOR_WIDTH &&
        mode->y + bottom * mode->binning <= AF_PD_SENSOR_HEIGHT;
}

static inline const struct talkman_native_mode *af_pd_layout_mode(enum af_pd_layout layout)
{
    if (layout < AF_PD_LAYOUT_DCC2 || layout > AF_PD_LAYOUT_DCC12)
        return NULL;
    return &talkman_native_modes[layout - AF_PD_LAYOUT_DCC2];
}

struct af_pd_cell {
    int16_t phase;
    uint8_t confidence;
    uint8_t opaque;
};

struct af_pd_grid {
    uint8_t header[4];
    struct af_pd_cell cells[AF_PD_CELLS];
};

static inline uint16_t af_pd_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (uint16_t)p[1] << 8);
}

static inline uint32_t af_pd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
        (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Windows EACA, packed layout, sensor VA 0x40ecc2. The caller must
 * already have selected the layout; the driver also has a direct-copy arm. */
static inline int af_pd_compact(uint8_t *compact, const uint8_t *packed, size_t bytes)
{
    if (!compact || !packed || bytes != AF_PD_PACKED_BYTES)
        return -1;
    for (unsigned i = 0; i <= AF_PD_CELLS; ++i)
        for (unsigned b = 0; b < 4; ++b)
            compact[4 * i + b] = packed[5 * i + b];
    return 0;
}

/* CID1/DT36 on the native Clark queue has one header group and then
 * confidence/phase groups. Validate the observed fixed bits before accepting
 * a plane whose producer does not supply bytesused.
 *
 * With CSI_DATA_FORMAT 0a0a (RAW10) every group is the MIPI RAW10 packing of
 * four words: 4 MSB bytes and one LSB byte (0x55). With 0a08 (DPCM 10->8,
 * native DCC 11/12 preview) the sensor sends the same DT 0x36 line as RAW8:
 * the four MSB bytes only, header 00 15 55 55 and groups such as the invalid
 * cell 00 80 15 55 (C27-pdaf-transport frames 3/4). The decoder reads bytes
 * 0..3 of a group only, so both strides compact to the same 4-byte cells. */
enum { AF_PD_RAW10_STRIDE = 5, AF_PD_RAW8_STRIDE = 4 };

static inline int af_pd_rdi_groups_valid_stride(const uint8_t *raw, size_t groups,
                                                unsigned stride)
{
    if (!raw || !groups || groups > 1 + AF_PD_CELLS ||
        (stride != AF_PD_RAW10_STRIDE && stride != AF_PD_RAW8_STRIDE) ||
        raw[0] != 0 || raw[1] != 0x15 || raw[2] != 0x55 || raw[3] != 0x55 ||
        (stride == AF_PD_RAW10_STRIDE && raw[4] != 0x55))
        return 0;
    for (size_t i = 1; i < groups; ++i) {
        const uint8_t *p = raw + stride * i;
        if ((p[2] & 0x3f) != 0x15 || p[3] != 0x55 ||
            (stride == AF_PD_RAW10_STRIDE && p[4] != 0x55))
            return 0;
    }
    return 1;
}

static inline int af_pd_rdi_groups_valid(const uint8_t *raw, size_t groups)
{
    return af_pd_rdi_groups_valid_stride(raw, groups, AF_PD_RAW10_STRIDE);
}

/* Returns the detected group stride (5 RAW10, 4 RAW8) or 0. RAW10 is tried
 * first; a RAW8 line fails it at raw[4] (first cell byte, not 0x55). A RAW10
 * line would have to match the RAW8 fixed bits in all 192 misaligned groups. */
static inline unsigned af_pd_rdi_compact_stride(uint8_t *compact, const uint8_t *raw,
                                                size_t bytes)
{
    static const unsigned strides[] = { AF_PD_RAW10_STRIDE, AF_PD_RAW8_STRIDE };
    if (!compact || !raw)
        return 0;
    for (unsigned s = 0; s < 2; ++s) {
        const unsigned stride = strides[s];
        if (bytes < (size_t)stride * (1 + AF_PD_CELLS) ||
            !af_pd_rdi_groups_valid_stride(raw, 1 + AF_PD_CELLS, stride))
            continue;
        for (unsigned i = 0; i <= AF_PD_CELLS; ++i)
            for (unsigned b = 0; b < 4; ++b)
                compact[4 * i + b] = raw[stride * i + b];
        return stride;
    }
    return 0;
}

static inline int af_pd_rdi_compact(uint8_t *compact, const uint8_t *raw, size_t bytes)
{
    return af_pd_rdi_compact_stride(compact, raw, bytes) != 0;
}

/* Parse persist.camera.talkman.pdafconf:
 *   "" / "0"   -> stock Windows threshold (230, default)
 *   "1"        -> calibrated DCC 12 opt-in threshold (120)
 *   "40".."230"-> explicit minimum confidence threshold
 * Any other value safely falls back to AF_PD_NIPS_MIN_CONFIDENCE (230). */
static inline unsigned af_pd_parse_min_confidence(const char *value)
{
    if (!value || !value[0] || (value[0] == '0' && !value[1]))
        return AF_PD_NIPS_MIN_CONFIDENCE;
    if (value[0] == '1' && !value[1])
        return AF_PD_OPTIN_MIN_CONFIDENCE;
    unsigned parsed = 0;
    for (unsigned i = 0; value[i]; ++i) {
        if (value[i] < '0' || value[i] > '9' || parsed > 1000u)
            return AF_PD_NIPS_MIN_CONFIDENCE;
        parsed = parsed * 10u + (unsigned)(value[i] - '0');
    }
    if (parsed < AF_PD_MIN_CONF_FLOOR || parsed > AF_PD_NIPS_MIN_CONFIDENCE)
        return AF_PD_NIPS_MIN_CONFIDENCE;
    return parsed;
}

/* Diagnostic: cells that carry a phase (not the invalid code -512) and
 * cells at or above min_conf, from compact bytes. */
static inline void af_pd_compact_census_min(const uint8_t *compact, unsigned min_conf,
                                            unsigned *phase_cells, unsigned *confident)
{
    unsigned phased = 0, strong = 0;
    for (unsigned i = 1; i <= AF_PD_CELLS; ++i) {
        const uint8_t *p = compact + 4 * i;
        const int code = (p[1] << 2) | (p[2] >> 6);
        phased += code != 512;
        strong += code != 512 && p[0] >= min_conf;
    }
    *phase_cells = phased;
    *confident = strong;
}

static inline void af_pd_compact_census(const uint8_t *compact, unsigned *phase_cells,
                                        unsigned *confident)
{
    af_pd_compact_census_min(compact, AF_PD_NIPS_MIN_CONFIDENCE, phase_cells, confident);
}

static inline struct af_pd_cell af_pd_decode_cell(const uint8_t *p)
{
    const int phase = (p[1] << 2) | (p[2] >> 6);
    return (struct af_pd_cell) {
        .phase = (int16_t)(phase >= 512 ? phase - 1024 : phase),
        .confidence = p[0],
        .opaque = p[3],
    };
}

/* Clark 0x1c22..0x1c34 on the groups retained by Windows. The -512
 * code can be surfaced for diagnosis; Sony treats it as invalid. */
static inline int af_pd_decode(struct af_pd_grid *grid, const uint8_t *compact, size_t bytes)
{
    if (!grid || !compact || bytes != AF_PD_COMPACT_BYTES)
        return -1;
    for (unsigned i = 0; i < 4; ++i)
        grid->header[i] = compact[i];
    for (unsigned i = 0; i < AF_PD_CELLS; ++i)
        grid->cells[i] = af_pd_decode_cell(compact + 4 * (1 + i));
    return 0;
}

/* Full Windows metadata. The producer pads short inputs to 772 bytes and
 * discards the original length. A caller must independently establish the
 * EACA 16x12 layout and complete payload before interpreting its cells. */
static inline const uint8_t *af_pd_info_payload(const uint8_t *packet, size_t bytes)
{
    if (!packet || bytes != AF_PD_INFO_BYTES ||
        af_pd_le32(packet) != AF_PD_INFO_BYTES || af_pd_le32(packet + 4) != 0x20000u ||
        af_pd_le32(packet + 0x4c) != AF_PD_COMPACT_BYTES)
        return NULL;
    return packet + 0x50;
}

/* Clark callback ABI, 0x19dc. Input is a standalone array of LE u16
 * slopes. This function does not search an OTP image for that array. */
static inline int af_pd_clark_slopes(uint16_t *slopes, const uint8_t *bytes, size_t length)
{
    if (!slopes || !bytes || length != AF_PD_CLARK_CAL_BYTES)
        return -1;
    int valid = 0;
    for (unsigned i = 0; i < AF_PD_CLARK_SLOPES; ++i) {
        uint16_t value = af_pd_le16(bytes + 2 * i);
        slopes[i] = value;
        valid |= value != 0 && value != UINT16_MAX;
    }
    return valid ? 0 : -1;
}
/* EACA parsed NVM binary directory from sensor VA 0x41a760.
 * Entry type 1 has 96 BE bytes on the owner's module. Decode as a
 * candidate Sony slope grid for offline/shadow comparison. */
static inline int af_pd_eaca_slopes(uint16_t *slopes, const uint8_t *nvm, size_t length)
{
    if (!slopes || !nvm || length < 0xb8)
        return -1;
    unsigned count = af_pd_le16(nvm + 0x80);
    size_t directory = af_pd_le16(nvm + 0xb6);
    if (!count || directory < 0xb8 || directory > length ||
        count > (length - directory) / 8)
        return -1;

    const uint8_t *grid = NULL;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *entry = nvm + directory + 8 * i;
        if (af_pd_le16(entry + 2) != 1)
            continue;
        size_t offset = af_pd_le16(entry);
        if (grid || af_pd_le16(entry + 4) != AF_PD_CLARK_CAL_BYTES ||
            offset < 8 * (count - i) || offset > length - (entry - nvm) ||
            AF_PD_CLARK_CAL_BYTES > length - (entry - nvm) - offset)
            return -1;
        grid = entry + offset;
    }
    if (!grid)
        return -1;
    for (unsigned i = 0; i < AF_PD_CLARK_SLOPES; ++i) {
        uint16_t slope = (uint16_t)((uint16_t)grid[2 * i] << 8 | grid[2 * i + 1]);
        if (!slope || slope == UINT16_MAX)
            return -1;
        slopes[i] = slope;
    }
    return 0;
}

static inline int32_t af_pd_interpolate(int a, int b, int position)
{
    if (position <= 0)
        return a;
    if (position >= 640)
        return b;
    return (int32_t)(a + ((double)(b - a) * position) / 640.0);
}

/* Sony 0xc10/0x1410, with the Clark 0x1b1e..0x1bb8 setup:
 * slope only, zero affine offsets and scale 2304 / 2304.
 * Coordinates are centers in the Sony grid domain. Output is library units. */
static inline int32_t af_pd_clark_defocus(const uint16_t slopes[AF_PD_CLARK_SLOPES],
                                          int phase, int x, int y)
{
    int dx = x - 432, dy = y - 408;
    int column = dx <= 0 ? 0 : dx >= 4480 ? 6 : dx / 640;
    int row = dy <= 0 ? 0 : dy >= 3200 ? 4 : dy / 640;
    int index = row * 8 + column;
    dx -= column * 640;
    dy -= row * 640;
    int top = af_pd_interpolate(slopes[index] * phase, slopes[index + 1] * phase, dx);
    int bottom = af_pd_interpolate(slopes[index + 8] * phase, slopes[index + 9] * phase, dx);
    return af_pd_interpolate(top, bottom, dy);
}
static inline int32_t af_pd_mft_defocus(int32_t raw)
{
    return raw / 8192 - (raw < 0 && raw % 8192 != 0);
}

/* 3152/3153 in the Clark resolution tables (see AF_PD_FULL_Y0): the full-frame
 * layouts use y0=88, the WIDE mode and the legacy (WIDE-only) path y0=224. */
static inline int af_pd_window_y0(enum af_pd_layout layout)
{
    return (layout == AF_PD_LAYOUT_FULL ||
            layout == AF_PD_LAYOUT_FULL_WIN_5344 ||
            layout == AF_PD_LAYOUT_FULL_WIN_4992) ? AF_PD_FULL_Y0 : AF_PD_WIDE_Y0;
}

static inline int af_pd_window_valid(int col, int row, enum af_pd_layout layout)
{
    const struct talkman_native_mode *mode = af_pd_layout_mode(layout);
    if (mode)
        return af_pd_native_cell_valid(mode, af_pd_native_geometry(mode), col, row);
    if (col < 0 || col >= AF_PD_COLUMNS || row < 0 || row >= AF_PD_ROWS)
        return 0;
    if (layout == AF_PD_LAYOUT_WIDE)
        return af_pd_window_y0(layout) + (row + 1) * AF_PD_CLARK_PITCH <= AF_PD_WIDE_HEIGHT;
    if (layout == AF_PD_LAYOUT_FULL_WIN_5344)
        return af_pd_window_y0(layout) + (row + 1) * AF_PD_CLARK_PITCH <= 3744;
    if (layout == AF_PD_LAYOUT_FULL_WIN_4992)
        return AF_PD_CLARK_X0 + (col + 1) * AF_PD_CLARK_PITCH <= 4992 &&
               af_pd_window_y0(layout) + (row + 1) * AF_PD_CLARK_PITCH <= 3744;
    return af_pd_window_y0(layout) + (row + 1) * AF_PD_CLARK_PITCH <= AF_PD_SENSOR_HEIGHT;
}

static inline void af_pd_window_center(int col, int row, enum af_pd_layout layout,
                                       int *out_x, int *out_y)
{
    const struct talkman_native_mode *mode = af_pd_layout_mode(layout);
    if (mode) {
        const struct af_pd_geometry g = af_pd_native_geometry(mode);
        *out_x = (int)(mode->x + (g.x0 + col * g.dx + g.dx / 2) * mode->binning);
        *out_y = (int)(mode->y + (g.y0 + row * g.dy + g.dy / 2) * mode->binning);
        return;
    }
    const int crop_x = layout == AF_PD_LAYOUT_FULL_WIN_4992 ? 176 : 0;
    const int crop_y = layout == AF_PD_LAYOUT_WIDE ? AF_PD_WIDE_CROP_Y :
                       (layout == AF_PD_LAYOUT_FULL_WIN_5344 ||
                        layout == AF_PD_LAYOUT_FULL_WIN_4992) ? 136 : 0;
    *out_x = crop_x + AF_PD_CLARK_X0 + col * AF_PD_CLARK_PITCH + AF_PD_CLARK_PITCH / 2;
    *out_y = crop_y + af_pd_window_y0(layout) + row * AF_PD_CLARK_PITCH + AF_PD_CLARK_PITCH / 2;
}

static inline int32_t af_pd_window_defocus_q14(const uint16_t *slopes, int phase,
    int col, int row, enum af_pd_layout layout)
{
    int x, y;
    af_pd_window_center(col, row, layout, &x, &y);
    return af_pd_clark_defocus(slopes, phase, x, y);
}

static inline int32_t af_pd_window_defocus_q14_orient(const uint16_t *slopes, int phase,
    int src_col, int src_row, enum af_pd_layout layout, int sw_flip180)
{
    int x, y;
    af_pd_window_center(src_col, src_row, layout, &x, &y);
    if (sw_flip180) {
        x = AF_PD_SENSOR_WIDTH - x;
        y = AF_PD_SENSOR_HEIGHT - y;
        phase = -phase;
    }
    return af_pd_clark_defocus(slopes, phase, x, y);
}

static inline int32_t af_pd_window_defocus(const uint16_t *slopes, int phase,
    int col, int row, enum af_pd_layout layout)
{
    return af_pd_mft_defocus(af_pd_window_defocus_q14(slopes, phase, col, row, layout));
}

struct af_pd_vectors {
    int32_t defocus[AF_PD_CELLS];
    uint32_t confidence[AF_PD_CELLS];
};

/* LumiaDeviceMFT 0x10032514. The metadata is row-major and the MFT
 * exports column-major. Its shift is arithmetic, including on negatives.
 * When sw_flip180 != 0 (pdaforient=2, sensor at 0x0101=0x00), rotate the
 * 16x12 grid and sensor coordinates 180 deg into Windows' 0x0101=0x03 frame
 * and negate horizontal phase disparity (preserving sentinel -512). */
static inline void af_pd_windows_vectors_orient(struct af_pd_vectors *out,
    const struct af_pd_grid *grid, const uint16_t slopes[AF_PD_CLARK_SLOPES],
    enum af_pd_layout layout, int sw_flip180)
{
    for (int col = 0; col < AF_PD_COLUMNS; ++col) {
        for (int row = 0; row < AF_PD_ROWS; ++row) {
            const int src_col = sw_flip180 ? (AF_PD_COLUMNS - 1 - col) : col;
            const int src_row = sw_flip180 ? (AF_PD_ROWS - 1 - row) : row;
            const struct af_pd_cell *cell = grid->cells + src_row * AF_PD_COLUMNS + src_col;
            unsigned i = col * AF_PD_ROWS + row;
            out->confidence[i] = cell->confidence;
            out->defocus[i] = 0;
            if (af_pd_window_valid(src_col, src_row, layout) &&
                cell->phase != -512) {
                out->defocus[i] = af_pd_mft_defocus(
                    af_pd_window_defocus_q14_orient(slopes, cell->phase, src_col, src_row,
                                                    layout, sw_flip180));
            }
        }
    }
}

static inline void af_pd_windows_vectors_at(struct af_pd_vectors *out,
    const struct af_pd_grid *grid, const uint16_t slopes[AF_PD_CLARK_SLOPES],
    enum af_pd_layout layout)
{
    af_pd_windows_vectors_orient(out, grid, slopes, layout, 0);
}

static inline void af_pd_windows_vectors(struct af_pd_vectors *out,
    const struct af_pd_grid *grid, const uint16_t slopes[AF_PD_CLARK_SLOPES])
{
    af_pd_windows_vectors_at(out, grid, slopes, AF_PD_LAYOUT_LEGACY);
}

struct af_pd_rep {
    unsigned col, row;
    unsigned src_col, src_row;
    int phase, raw_phase;
    uint8_t confidence;
    unsigned tier; /* 1=central 4x4, 2=central 8x6, 3=full 16x12, 0=none */
};

/* Select a representative valid cell for PDAF_SHADOW diagnostics instead of
 * reading only cell (8,6), which returns hardware invalid -512 whenever that
 * single patch falls on a smooth surface. Prefers central 4x4 (c=6..9,r=4..7),
 * then central 8x6 (c=4..11,r=3..8), then full valid 16x12, maximizing
 * confidence (tie-breaking on proximity to (8,6)). */
static inline int af_pd_select_representative(const struct af_pd_grid *grid,
    enum af_pd_layout layout, int sw_flip180, struct af_pd_rep *out)
{
    static const int bounds[3][4] = {
        { 6, 9, 4, 7 },
        { 4, 11, 3, 8 },
        { 0, AF_PD_COLUMNS - 1, 0, AF_PD_ROWS - 1 },
    };
    const unsigned def_col = 8, def_row = 6;
    const unsigned def_sc = sw_flip180 ? (AF_PD_COLUMNS - 1 - def_col) : def_col;
    const unsigned def_sr = sw_flip180 ? (AF_PD_ROWS - 1 - def_row) : def_row;
    *out = (struct af_pd_rep){
        .col = def_col, .row = def_row, .src_col = def_sc, .src_row = def_sr,
        .phase = -512, .raw_phase = -512, .confidence = 0, .tier = 0
    };
    if (!grid)
        return 0;
    for (unsigned t = 0; t < 3; ++t) {
        int found = 0;
        unsigned best_conf = 0, best_dist = 999u;
        struct af_pd_rep best = *out;
        for (int row = bounds[t][2]; row <= bounds[t][3]; ++row) {
            for (int col = bounds[t][0]; col <= bounds[t][1]; ++col) {
                const int sc = sw_flip180 ? (AF_PD_COLUMNS - 1 - col) : col;
                const int sr = sw_flip180 ? (AF_PD_ROWS - 1 - row) : row;
                if (!af_pd_window_valid(sc, sr, layout))
                    continue;
                const struct af_pd_cell *cell = grid->cells + sr * AF_PD_COLUMNS + sc;
                if (cell->phase == -512)
                    continue;
                const unsigned dist = (unsigned)(col >= 8 ? col - 8 : 8 - col) +
                                      (unsigned)(row >= 6 ? row - 6 : 6 - row);
                if (!found || cell->confidence > best_conf ||
                    (cell->confidence == best_conf && dist < best_dist)) {
                    found = 1;
                    best_conf = cell->confidence;
                    best_dist = dist;
                    best = (struct af_pd_rep){
                        .col = (unsigned)col, .row = (unsigned)row,
                        .src_col = (unsigned)sc, .src_row = (unsigned)sr,
                        .phase = sw_flip180 ? -cell->phase : cell->phase,
                        .raw_phase = cell->phase,
                        .confidence = cell->confidence,
                        .tier = t + 1u,
                    };
                }
            }
        }
        if (found) {
            *out = best;
            return 1;
        }
    }
    return 0;
}

struct af_pd_agg {
    unsigned cells;   /* candidate cells (valid window, conf >= min_conf) */
    unsigned support; /* candidates within AF_PD_AGG_BAND of the median */
    int32_t median;   /* confidence-weighted median defocus (valid if accepted) */
    int accepted;
};

/* Cell filter shared by the stock and the consensus path: invalid phase code,
 * window outside the sensor readout, or (unless win_unclamped) a target that
 * leaves [lens_min, lens_max]. */
static inline int af_pd_cell_excluded(const struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout,
    int sw_flip180, int win_unclamped, int col, int row)
{
    const int src_col = sw_flip180 ? (AF_PD_COLUMNS - 1 - col) : col;
    const int src_row = sw_flip180 ? (AF_PD_ROWS - 1 - row) : row;
    const unsigned i = col * AF_PD_ROWS + row;
    const int target = (int)physical - vectors->defocus[i];
    const int out_of_range = !win_unclamped &&
        (target < (int)talkman_af_lens_min() || target > (int)talkman_af_lens_max());
    return grid->cells[src_row * AF_PD_COLUMNS + src_col].phase == -512 ||
           !af_pd_window_valid(src_col, src_row, layout) || out_of_range;
}

/* pdafconf < 230: reduce the cells with conf >= min_conf to ONE consensus cell
 * that the unmodified Windows consumer (0x4f1dd4, minimum over conf > 0xe5) then
 * picks. Real S6/S7/V0 grids: the per-cell target error shrinks monotonically
 * with the confidence byte (conf >= 230: IQR +-25 DAC, 100..229: +-45, < 100:
 * +-60 with +-200 tails), so the minimum over many mid-confidence cells is a
 * biased outlier while their weighted median is not. Returns 1 (usable) or 0. */
static inline unsigned af_pd_aggregate_vectors(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout,
    int sw_flip180, int win_unclamped, unsigned min_conf, struct af_pd_agg *info)
{
    unsigned idx[AF_PD_CELLS], n = 0;
    struct af_pd_agg local = {0, 0, 0, 0};
    for (int col = 0; col < AF_PD_COLUMNS; ++col)
        for (int row = 0; row < AF_PD_ROWS; ++row) {
            const unsigned i = col * AF_PD_ROWS + row;
            if (!af_pd_cell_excluded(vectors, grid, physical, layout, sw_flip180,
                                     win_unclamped, col, row) &&
                vectors->confidence[i] >= min_conf)
                idx[n++] = i;
        }
    local.cells = n;
    /* insertion sort by defocus (n <= 192) */
    for (unsigned a = 1; a < n; ++a) {
        const unsigned v = idx[a];
        unsigned b = a;
        while (b && vectors->defocus[idx[b - 1]] > vectors->defocus[v]) {
            idx[b] = idx[b - 1];
            --b;
        }
        idx[b] = v;
    }
    unsigned chosen = 0, total = 0, acc = 0;
    for (unsigned a = 0; a < n; ++a)
        total += vectors->confidence[idx[a]];
    for (unsigned a = 0; a < n; ++a) {
        acc += vectors->confidence[idx[a]];
        if (2 * acc >= total) {
            chosen = idx[a];
            break;
        }
    }
    if (n >= AF_PD_AGG_MIN_CELLS) {
        local.median = vectors->defocus[chosen];
        for (unsigned a = 0; a < n; ++a) {
            const int32_t d = vectors->defocus[idx[a]] - local.median;
            local.support += (d < 0 ? -d : d) <= AF_PD_AGG_BAND;
        }
        local.accepted = local.support >= AF_PD_AGG_MIN_CELLS &&
            local.support * 100u >= n * AF_PD_AGG_SUPPORT_PCT;
    }
    for (unsigned i = 0; i < AF_PD_CELLS; ++i)
        vectors->confidence[i] = 0;
    if (local.accepted)
        vectors->confidence[chosen] = AF_PD_NIPS_MIN_CONFIDENCE;
    if (info)
        *info = local;
    return local.accepted;
}

/* Keep NIPS selection, filtering invalid cells. When win_unclamped != 0
 * (pdafwin=1), do not drop cells whose target = physical - defocus overshoots
 * [lens_min, lens_max]: Windows MFT 0x10032514 and NIPS 0x4f1dd4 pass all
 * valid cells and let 0x4e5f48 clamp the final jump target to [far, near].
 * min_conf == 230 (default) is the unmodified Windows selection; a lower
 * min_conf (opt-in pdafconf) switches to af_pd_aggregate_vectors(). */
static inline unsigned af_pd_limit_vectors_conf(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout,
    int sw_flip180, int win_unclamped, unsigned min_conf)
{
    if (min_conf < AF_PD_MIN_CONF_FLOOR || min_conf > AF_PD_NIPS_MIN_CONFIDENCE)
        min_conf = AF_PD_NIPS_MIN_CONFIDENCE;
    if (min_conf < AF_PD_NIPS_MIN_CONFIDENCE)
        return af_pd_aggregate_vectors(vectors, grid, physical, layout, sw_flip180,
                                       win_unclamped, min_conf, NULL);
    unsigned usable = 0;
    for (int col = 0; col < AF_PD_COLUMNS; ++col) {
        for (int row = 0; row < AF_PD_ROWS; ++row) {
            const unsigned i = col * AF_PD_ROWS + row;
            if (af_pd_cell_excluded(vectors, grid, physical, layout, sw_flip180,
                                    win_unclamped, col, row))
                vectors->confidence[i] = 0;
            usable += vectors->confidence[i] >= AF_PD_NIPS_MIN_CONFIDENCE;
        }
    }
    return usable;
}

static inline unsigned af_pd_limit_vectors_ex(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout,
    int sw_flip180, int win_unclamped)
{
    return af_pd_limit_vectors_conf(vectors, grid, physical, layout, sw_flip180,
                                    win_unclamped, AF_PD_NIPS_MIN_CONFIDENCE);
}

static inline unsigned af_pd_limit_vectors_at(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout)
{
    return af_pd_limit_vectors_ex(vectors, grid, physical, layout, 0, 0);
}

static inline unsigned af_pd_limit_vectors(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical)
{
    return af_pd_limit_vectors_at(vectors, grid, physical, AF_PD_LAYOUT_LEGACY);
}
#endif
