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
    AF_PD_CLARK_Y0 = 224,
    AF_PD_CLARK_PITCH = 320,
    AF_PD_SENSOR_WIDTH = 5344,
    AF_PD_SENSOR_HEIGHT = 4016,
    AF_PD_NIPS_MIN_CONFIDENCE = 230,
};

enum af_pd_layout {
    AF_PD_LAYOUT_LEGACY = 0,
    AF_PD_LAYOUT_FULL,
    AF_PD_LAYOUT_WIDE,
    AF_PD_LAYOUT_DCC2,
    AF_PD_LAYOUT_DCC3,
    AF_PD_LAYOUT_DCC11,
    AF_PD_LAYOUT_DCC12,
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

/* Diagnostic: cells that carry a phase (not the invalid code -512) and
 * cells at or above the NIPS confidence threshold, from compact bytes. */
static inline void af_pd_compact_census(const uint8_t *compact, unsigned *phase_cells,
                                        unsigned *confident)
{
    unsigned phased = 0, strong = 0;
    for (unsigned i = 1; i <= AF_PD_CELLS; ++i) {
        const uint8_t *p = compact + 4 * i;
        const int code = (p[1] << 2) | (p[2] >> 6);
        phased += code != 512;
        strong += code != 512 && p[0] >= AF_PD_NIPS_MIN_CONFIDENCE;
    }
    *phase_cells = phased;
    *confident = strong;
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

/* 3152/3153 in the Clark resolution tables. Wide uses the existing
 * Clark calibration coordinates. Full uses the full-readout ROI origin. */
static inline int af_pd_window_y0(enum af_pd_layout layout)
{
    return layout == AF_PD_LAYOUT_FULL ? 88 : AF_PD_CLARK_Y0;
}

static inline int af_pd_window_valid(int col, int row, enum af_pd_layout layout)
{
    const struct talkman_native_mode *mode = af_pd_layout_mode(layout);
    if (mode)
        return af_pd_native_cell_valid(mode, af_pd_native_geometry(mode), col, row);
    return af_pd_window_y0(layout) + (row + 1) * AF_PD_CLARK_PITCH <= AF_PD_SENSOR_HEIGHT;
}

static inline int32_t af_pd_window_defocus_q14(const uint16_t *slopes, int phase,
    int col, int row, enum af_pd_layout layout)
{
    const struct talkman_native_mode *mode = af_pd_layout_mode(layout);
    if (mode) {
        const struct af_pd_geometry g = af_pd_native_geometry(mode);
        const int x = mode->x + (g.x0 + col * g.dx + g.dx / 2) * mode->binning;
        const int y = mode->y + (g.y0 + row * g.dy + g.dy / 2) * mode->binning;
        return af_pd_clark_defocus(slopes, phase, x, y);
    }
    const int x = AF_PD_CLARK_X0 + col * AF_PD_CLARK_PITCH + AF_PD_CLARK_PITCH / 2;
    const int y = af_pd_window_y0(layout) + row * AF_PD_CLARK_PITCH + AF_PD_CLARK_PITCH / 2;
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
 * exports column-major. Its shift is arithmetic, including on negatives. */
static inline void af_pd_windows_vectors_at(struct af_pd_vectors *out,
    const struct af_pd_grid *grid, const uint16_t slopes[AF_PD_CLARK_SLOPES],
    enum af_pd_layout layout)
{
    for (int col = 0; col < AF_PD_COLUMNS; ++col) {
        for (int row = 0; row < AF_PD_ROWS; ++row) {
            const struct af_pd_cell *cell = grid->cells + row * AF_PD_COLUMNS + col;
            unsigned i = col * AF_PD_ROWS + row;
            out->confidence[i] = cell->confidence;
            out->defocus[i] = 0;
            if (af_pd_window_valid(col, row, layout) &&
                cell->phase != -512)
                out->defocus[i] = af_pd_window_defocus(slopes, cell->phase, col, row, layout);
        }
    }
}

static inline void af_pd_windows_vectors(struct af_pd_vectors *out,
    const struct af_pd_grid *grid, const uint16_t slopes[AF_PD_CLARK_SLOPES])
{
    af_pd_windows_vectors_at(out, grid, slopes, AF_PD_LAYOUT_LEGACY);
}

/* Keep NIPS selection, filtering invalid cells and unreachable DAC targets. */
static inline unsigned af_pd_limit_vectors_at(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical, enum af_pd_layout layout)
{
    unsigned usable = 0;
    for (int col = 0; col < AF_PD_COLUMNS; ++col) {
        for (int row = 0; row < AF_PD_ROWS; ++row) {
            unsigned i = col * AF_PD_ROWS + row;
            int target = (int)physical - vectors->defocus[i];
            if (grid->cells[row * AF_PD_COLUMNS + col].phase == -512 ||
                !af_pd_window_valid(col, row, layout) ||
                target < (int)talkman_af_lens_min() || target > (int)talkman_af_lens_max())
                vectors->confidence[i] = 0;
            usable += vectors->confidence[i] >= AF_PD_NIPS_MIN_CONFIDENCE;
        }
    }
    return usable;
}

static inline unsigned af_pd_limit_vectors(struct af_pd_vectors *vectors,
    const struct af_pd_grid *grid, uint32_t physical)
{
    return af_pd_limit_vectors_at(vectors, grid, physical, AF_PD_LAYOUT_LEGACY);
}
#endif
