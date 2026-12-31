/* Protocol v5 worker. Write the unmodified Clark or Ducati RAW16 plane. */
#define _GNU_SOURCE
#include <android/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include "../QCamera2/HAL3/talkman_dng_profile.h"
#include "talkman_arc_protocol.h"
#include "talkman_dng_meta.h"
#include "talkman_front_dng.h"
#include "talkman_arc_hal_lsc.h"
#include "../windows_lsc/front_owner_identity.h"

/* LUKA 28 (E5): with persist.vendor.camera.talkman.re16.dngwin=1 the header carries the Windows
 * metadata of the frame (dynamic BlackLevel, NoiseProfile, AsShotNeutral) when the HAL (record in
 * TALKMAN_DNG_META_PATH_REAR, matched by the packet's sensor timestamp) or at least the packet gains
 * provide them. Default 0: the header below is byte for byte the previous one. */
#define DNGWIN_PROP "persist.vendor.camera.talkman.re16.dngwin"

/* C15-C17: Windows writes the exposure of the frame, an explicit full crop and DNG version 1.3
 * (Icaros 0x101ac57a, 0x101ade88, 0x101ad37e). Rear only, default 0. The packet does not say
 * whether the flash fired, so the Flash tag is left out: NOT 1:1 with Windows. */
#define DNGCAPTURE_PROP "persist.vendor.camera.talkman.re16.dngcapture"

enum { BYTE = 1, ASCII = 2, SHORT = 3, LONG = 4, RATIONAL = 5, SRATIONAL = 10, DOUBLE = 12 };

struct dng_header {
    uint8_t bytes[1024];
    unsigned entry;
    unsigned entry_end;
    unsigned extra;
    bool failed;
};

/* Dynamic Windows metadata; NULL in build_header = the previous fixed header. */
struct dng_dyn {
    bool black, noise, neutral;
    unsigned black_dn[4];
    double noise_so[2];
    int32_t neutral_q[3][2];
};
/* Zero exposure = the previous header without these tags. */
static struct { uint32_t exposure_us, iso; } capture;
enum dng_meta_source { DNG_META_NONE, DNG_META_GAINS, DNG_META_HAL };
struct dng_meta_info {
    enum dng_meta_source source;
    bool matched, registers;
    unsigned packet_ag, packet_dg, hal_ag, hal_dg;
};

static void put16(uint8_t *p, unsigned value)
{
    p[0] = value;
    p[1] = value >> 8;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void tag(struct dng_header *dng, unsigned id, unsigned type, unsigned count,
                uint32_t value)
{
    if (dng->entry + 12 > dng->entry_end) {
        dng->failed = true;
        return;
    }
    uint8_t *entry = dng->bytes + dng->entry;
    put16(entry, id);
    put16(entry + 2, type);
    talkman_dng_put_u32(entry + 4, count);
    talkman_dng_put_u32(entry + 8, value);
    dng->entry += 12;
}

static void data_tag(struct dng_header *dng, unsigned id, unsigned type,
                     unsigned count, const void *data, size_t size)
{
    if (dng->extra + size > sizeof(dng->bytes)) {
        dng->failed = true;
        return;
    }
    tag(dng, id, type, count, dng->extra);
    memcpy(dng->bytes + dng->extra, data, size);
    dng->extra += (size + 1) & ~(size_t)1;
}

static uint32_t pair16(unsigned lo, unsigned hi)
{
    return lo | (uint32_t)hi << 16;
}

/* NOT 1:1 with Windows. Use only a matching full-array Camera2 residual
 * mesh, never a preview estimate or the front Analyzer's Kurre layout. */
enum { REAR_POINTS = TALKMAN_ARC_LSC_FLOATS / 4, REAR_OP_SIZE = 92 + 4 * REAR_POINTS,
       REAR_OP_BYTES = 4 + 4 * REAR_OP_SIZE };
_Static_assert((unsigned)REAR_OP_BYTES <= FRONT_OP_BYTES, "opcode scratch capacity");

static bool rear_opcodes(uint64_t ts, unsigned width, unsigned height, uint8_t *out)
{
    const char *path = getenv(TALKMAN_DNG_MAP_FD);
    if (!ts || !talkman_arc_lsc_geometry(0, width, height) || !path || !*path)
        return false;
    char *end;
    long fd = strtol(path, &end, 10);
    struct stat st;
    struct talkman_arc_hal_lsc map;
    if (*end || fd < 3 || fd >= INT32_MAX || fstat(fd, &st) || !S_ISREG(st.st_mode) ||
            st.st_size != sizeof(map) || pread(fd, &map, sizeof(map), 0) != sizeof(map) ||
            map.camera || map.raw_ns != ts || !talkman_arc_lsc_valid(&map))
        return false;
    front_be32(out, 4);
    for (unsigned c = 0; c < 4; ++c) {
        uint8_t *p = out + 4 + c * REAR_OP_SIZE;
        /* RGGB raster order is exactly R, green-even, green-odd, B.
         * Camera2 samples include both endpoints, unlike Icaros 101bfa08. */
        const uint32_t fields[] = {9, 0x01030000, 0, REAR_OP_SIZE - 16, c / 2, c % 2,
            height, width, 0, 1, 2, 2, TALKMAN_ARC_LSC_HEIGHT, TALKMAN_ARC_LSC_WIDTH};
        const double geometry[] = {1.0 / (TALKMAN_ARC_LSC_HEIGHT - 1),
                                   1.0 / (TALKMAN_ARC_LSC_WIDTH - 1), 0, 0};
        for (unsigned i = 0; i < 14; ++i) front_be32(p + 4 * i, fields[i]);
        for (unsigned i = 0; i < 4; ++i) {
            uint64_t bits;
            memcpy(&bits, geometry + i, 8);
            front_be32(p + 56 + 8 * i, bits >> 32);
            front_be32(p + 60 + 8 * i, bits);
        }
        front_be32(p + 88, 1);
        for (unsigned i = 0; i < REAR_POINTS; ++i) {
            uint32_t bits;
            memcpy(&bits, map.gains + 4 * i + c, 4);
            front_be32(p + 92 + 4 * i, bits);
        }
    }
    return true;
}

static bool build_header(struct dng_header *dng, unsigned width, unsigned height,
                         const struct talkman_dng_profile *profile, const struct dng_dyn *dyn, bool front, unsigned opcode)
{
    /* Classic TIFF, IFD0 is the single full-resolution CFA image. Tags are sorted.
     * Dynamic: + BlackLevelRepeatDim (50713) when BlackLevel carries four values, + NoiseProfile. */
    const bool shot = !front && capture.exposure_us;
    const unsigned TAG_COUNT = (front ? 26 : 30) + !!opcode + (shot ? 3 : 0) + (dyn && dyn->black ? 1 : 0) + (dyn && dyn->noise ? 1 : 0);
    uint8_t wire[TALKMAN_DNG_PROFILE_WIRE_SIZE];
    talkman_dng_encode_profile(profile, wire);
    memcpy(dng->bytes, "II\x2a\0\x08\0\0\0", 8);
    put16(dng->bytes + 8, TAG_COUNT);
    dng->entry = 10;
    dng->entry_end = 10 + TAG_COUNT * 12;
    dng->extra = 10 + TAG_COUNT * 12 + 4;
    tag(dng, 254, LONG, 1, 0);                           /* NewSubFileType */
    tag(dng, 256, LONG, 1, width);
    tag(dng, 257, LONG, 1, height);
    tag(dng, 258, SHORT, 1, 16);                         /* unpacked RAW10 */
    tag(dng, 259, SHORT, 1, 1);
    tag(dng, 262, SHORT, 1, 32803);                      /* CFA */
    data_tag(dng, 271, ASCII, 10, "Microsoft", 10);
    data_tag(dng, 272, ASCII, 10, "Lumia 950", 10);
    tag(dng, 273, LONG, 1, sizeof(dng->bytes) + opcode);
    tag(dng, 274, SHORT, 1, 1);
    tag(dng, 277, SHORT, 1, 1);
    tag(dng, 278, LONG, 1, height);
    tag(dng, 279, LONG, 1, width * height * 2);
    tag(dng, 284, SHORT, 1, 1);
    tag(dng, 33421, SHORT, 2, pair16(2, 2));
    tag(dng, 33422, BYTE, 4, front ? 0x01020001u : 0x02010100u); /* GRBG or RGGB */
    if (shot) {
        uint8_t ifd[2 + 3 * 12 + 4 + 16] = {0};
        const unsigned at = dng->extra, count = capture.iso ? 3 : 2, values = at + 2 + count * 12 + 4;
        const uint32_t entries[3][4] = {
            {33434, RATIONAL, 1, values}, {33437, RATIONAL, 1, values + 8}, {34855, SHORT, 1, capture.iso}};
        const uint32_t numbers[4] = {capture.exposure_us, 1000000, 190, 100};
        put16(ifd, count);
        for (unsigned i = 0; i < count; ++i) {
            put16(ifd + 2 + 12 * i, entries[i][0]);
            put16(ifd + 4 + 12 * i, entries[i][1]);
            talkman_dng_put_u32(ifd + 6 + 12 * i, entries[i][2]);
            talkman_dng_put_u32(ifd + 10 + 12 * i, entries[i][3]);
        }
        for (unsigned i = 0; i < 4; ++i)
            talkman_dng_put_u32(ifd + (values - at) + 4 * i, numbers[i]);
        data_tag(dng, 34665, LONG, 1, ifd, values - at + 16);  /* ExifIFD, offset = its place */
    }
    tag(dng, 50706, BYTE, 4, shot ? 0x00000301u : 0x00000401u); /* Windows 1.3.0.0, else 1.4.0.0 */
    /* A mandatory rear GainMap needs a 1.3 reader even without dngcapture. */
    tag(dng, 50707, BYTE, 4, shot || (!front && opcode) ? 0x00000301u : 0x00000101u);
    static const char model[] = "Microsoft Lumia 950";
    data_tag(dng, 50708, ASCII, sizeof(model), model, sizeof(model));
    tag(dng, 50710, BYTE, 3, 0x00020100u);
    tag(dng, 50711, SHORT, 1, 1);
    if (dyn && dyn->black) {
        /* Windows 0x44a4fc: one value per CFA site (here equal), DNG needs the 2x2 repeat dim. */
        uint8_t black[8];
        for (unsigned i = 0; i < 4; ++i)
            put16(black + 2 * i, dyn->black_dn[i]);
        tag(dng, 50713, SHORT, 2, pair16(2, 2));
        data_tag(dng, 50714, SHORT, 4, black, sizeof(black));
    } else {
        tag(dng, 50714, SHORT, 1, 64);                    /* measured v22 RAW pedestal */
    }
    tag(dng, 50717, LONG, 1, 1023);
    if (shot) {
        tag(dng, 50719, SHORT, 2, 0);
        tag(dng, 50720, SHORT, 2, pair16(width, height));
    }
    for (unsigned i = 0; i < (front ? 1u : 4u); ++i)
        data_tag(dng, 50721 + i, SRATIONAL, 9, wire + 16 + 72 * i, 72);
    /* v5 does not carry AWB. Use the neutral from the matching Windows profile
     * fixture as the default rendering white point. RAW samples remain intact. */
    uint8_t neutral[24];
    const unsigned numerator[] = {7619, 10000, 5192};
    for (unsigned i = 0; i < 3; ++i) {
        if (dyn && dyn->neutral) { /* neutral of this frame as reported by the HAL */
            talkman_dng_put_u32(neutral + 8 * i, (uint32_t)dyn->neutral_q[i][0]);
            talkman_dng_put_u32(neutral + 8 * i + 4, (uint32_t)dyn->neutral_q[i][1]);
        } else {
            talkman_dng_put_u32(neutral + 8 * i, numerator[i]);
            talkman_dng_put_u32(neutral + 8 * i + 4, 10000);
        }
    }
    data_tag(dng, 50728, RATIONAL, 3, neutral, sizeof(neutral));
    tag(dng, 50778, SHORT, 1, profile->illuminant[0]);
    if (!front) tag(dng, 50779, SHORT, 1, profile->illuminant[1]);
    if (opcode) tag(dng, 51009, 7 /* UNDEFINED */, opcode, sizeof(dng->bytes));
    if (dyn && dyn->noise) {
        /* Windows 0x4db9fc: one (S, O) pair shared by R, G and B, two TIFF DOUBLEs. */
        uint8_t noise[16];
        for (unsigned i = 0; i < 2; ++i) {
            uint64_t bits;
            memcpy(&bits, &dyn->noise_so[i], sizeof(bits));
            for (unsigned k = 0; k < 8; ++k)
                noise[8 * i + k] = (uint8_t)(bits >> (8 * k));
        }
        data_tag(dng, 51041, DOUBLE, 2, noise, sizeof(noise));
    }
    return !dng->failed && dng->entry == dng->entry_end;
}

/* Rear only: E5 packet fallback. Front requires a complete HAL record.
 * REGISTERS indicates K1. Legacy E5 records estimate gains from ISO. */
static enum dng_meta_source select_dyn(bool front, const uint8_t *header, const char *ring_path,
                                       struct dng_dyn *dyn, struct dng_meta_info *info)
{
    memset(dyn, 0, sizeof(*dyn));
    memset(info, 0, sizeof(*info));
    info->packet_ag = get32(header + 48);
    info->packet_dg = get32(header + 52);
    if (!front && info->packet_ag >= 256 && info->packet_ag <= 16384 &&
        info->packet_dg >= 256 && info->packet_dg <= 16384) {
        /* The service only accepts the rear packet here: Clark curves. */
        dyn->black = dyn->noise = true;
        for (unsigned i = 0; i < 4; ++i)
            dyn->black_dn[i] = talkman_dngm_black(false, info->packet_ag, info->packet_dg);
        talkman_dngm_noise(false, info->packet_ag, info->packet_dg, dyn->noise_so);
        info->source = DNG_META_GAINS;
    }
    struct talkman_dng_meta meta;
    uint64_t timestamp = (uint64_t)get32(header + 40) | (uint64_t)get32(header + 44) << 32;
    if (ring_path && talkman_dngm_load(ring_path, front, timestamp, &meta)) {
        const unsigned needed = TALKMAN_DNG_META_GAINS | TALKMAN_DNG_META_BLACK |
                TALKMAN_DNG_META_NOISE | TALKMAN_DNG_META_NEUTRAL;
        if (front && ((meta.flags & needed) != needed || meta.analog_q8 < 256 ||
                meta.analog_q8 > 2048 || meta.digital_q8 < 256 || meta.digital_q8 > 511))
            return DNG_META_NONE;
        info->registers = !!(meta.flags & TALKMAN_DNG_META_REGISTERS);
        info->matched = true;
        info->hal_ag = meta.analog_q8;
        info->hal_dg = meta.digital_q8;
        if (meta.flags & TALKMAN_DNG_META_BLACK) {
            dyn->black = true;
            for (unsigned i = 0; i < 4; ++i)
                dyn->black_dn[i] = meta.black[i];
        }
        if (meta.flags & TALKMAN_DNG_META_NOISE) {
            dyn->noise = true;
            dyn->noise_so[0] = meta.noise[0];
            dyn->noise_so[1] = meta.noise[1];
        }
        if (meta.flags & TALKMAN_DNG_META_NEUTRAL) {
            dyn->neutral = true;
            for (unsigned i = 0; i < 3; ++i) {
                dyn->neutral_q[i][0] = meta.neutral[i][0];
                dyn->neutral_q[i][1] = meta.neutral[i][1];
            }
        }
        info->source = DNG_META_HAL;
    }
    return info->source;
}

static bool dngwin_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(DNGWIN_PROP, value);
    return !strcmp(value, "1");
}

/* The header of this frame: dynamic Windows metadata (dngwin) or the previous fixed header.
 * Any problem with the dynamic one falls back to the fixed one. false only if even that fails. */
static bool make_header(struct dng_header *dng, unsigned width, unsigned height,
                        const struct talkman_dng_profile *profile, const uint8_t *packet_header,
                        bool dngwin, const char *ring_path, struct dng_meta_info *info, unsigned opcode)
{
    struct dng_dyn dyn = {0};
    memset(info, 0, sizeof(*info));
    memset(dng, 0, sizeof(*dng));
    if (dngwin && select_dyn(false, packet_header, ring_path, &dyn, info) != DNG_META_NONE &&
        !build_header(dng, width, height, profile, &dyn, false, opcode)) {
        /* Never spoil the file: fall back to the previous header. */
        memset(dng, 0, sizeof(*dng));
        info->source = DNG_META_NONE;
    }
    if (info->source == DNG_META_NONE && !build_header(dng, width, height, profile, NULL, false, opcode))
        return false;
    if (dngwin)
        __android_log_print(ANDROID_LOG_INFO, "TalkmanDng",
                            "DNGWIN_META match=%d source=%s packet_ag=%u packet_dg=%u black=%s noise=%s neutral=%s hal_ag=%u hal_dg=%u registers=%d",
                            info->matched,
                            info->source == DNG_META_HAL ? "hal" :
                            info->source == DNG_META_GAINS ? "gains" : "none",
                            info->packet_ag, info->packet_dg,
                            info->source != DNG_META_NONE && dyn.black ? "win" : "fixed",
                            info->source != DNG_META_NONE && dyn.noise ? "win" : "none",
                            info->source != DNG_META_NONE && dyn.neutral ? "frame" : "fixed",
                            info->hal_ag, info->hal_dg, info->registers);
    return true;
}

/* Icaros 101ad2de/101add94: reduced RGB IFD0, single-plane CFA SubIFD.
 * NOT 1:1 with Windows. A 16x16 box filter, frame pedestal/neutral and
 * square-root transfer give a bounded browsing preview, not a color proof. */
enum { PREVIEW_W = 5344 / 16, SUBIFD_BYTES = 384 };
struct dng_preview {
    uint8_t rgb[PREVIEW_W * (3744 / 16) * 3];
    unsigned sum[PREVIEW_W][4], black[4];
    double gain[3];
    uint8_t curve[1024];
    struct dng_header raw;
};

static unsigned get16(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static bool preview_header(struct dng_header *dng, struct dng_preview *p,
                           unsigned height, unsigned opcode)
{
    /* Keep all original out-of-line data at its absolute offset. Split
     * only directory entries. Both next-IFD pointers stay zero. */
    const unsigned rows = height / 16, base = sizeof(dng->bytes);
    const unsigned tags = get16(dng->bytes + 8);
    const unsigned raw_offset = base + SUBIFD_BYTES + opcode;
    struct dng_header root = *dng;
    memset(root.bytes + 10, 0, 12 * tags + 4);
    root.entry = 10;
    p->raw.entry = 2;
    p->raw.entry_end = SUBIFD_BYTES - 4;
    for (unsigned i = 0; i < 4; ++i) p->black[i] = 64;
    for (unsigned i = 0, v = 0; i < 1024; ++i) {
        while (v < 255 && (v + 1) * (v + 1) * 1023 <= i * 65025) ++v;
        p->curve[i] = v;
    }
    tag(&root, 254, LONG, 1, 1);
    tag(&root, 256, LONG, 1, PREVIEW_W);
    tag(&root, 257, LONG, 1, rows);
    const uint8_t bits[] = {8, 0, 8, 0, 8, 0};
    data_tag(&root, 258, SHORT, 3, bits, sizeof(bits));
    tag(&root, 259, SHORT, 1, 1);
    tag(&root, 262, SHORT, 1, 2);
    for (unsigned i = 0; i < tags; ++i) {
        const uint8_t *entry = dng->bytes + 10 + 12 * i;
        unsigned id = get16(entry), type = get16(entry + 2);
        unsigned count = get32(entry + 4), value = get32(entry + 8);
        if (id == 273) {
            tag(&root, 273, LONG, 1, raw_offset + 5344 * height * 2);
            tag(&root, 274, SHORT, 1, 1);
            tag(&root, 277, SHORT, 1, 3);
            tag(&root, 278, LONG, 1, rows);
            tag(&root, 279, LONG, 1, PREVIEW_W * rows * 3);
            tag(&root, 284, SHORT, 1, 1);
            tag(&root, 330, LONG, 1, base);
            value = raw_offset;
        }
        if (id == 51009) value = base + SUBIFD_BYTES;
        if (id == 50714 && count == 4)
            for (unsigned c = 0; c < 4; ++c) p->black[c] = get16(dng->bytes + value + 2 * c);
        if (id == 50728) {
            for (unsigned c = 0; c < 3; ++c) {
                const uint8_t *q = dng->bytes + value + 8 * c;
                if (!get32(q)) return false;
                p->gain[c] = (double)get32(q + 4) / get32(q);
            }
        }
        const bool global = id == 271 || id == 272 || id == 34665 ||
                (id >= 50706 && id <= 50708) || (id >= 50721 && id <= 50779);
        tag(global ? &root : &p->raw, id, type, count, value);
    }
    if (root.failed || p->raw.failed) return false;
    put16(root.bytes + 8, (root.entry - 10) / 12);
    put16(p->raw.bytes, (p->raw.entry - 2) / 12);
    *dng = root;
    return true;
}

static void preview_row(struct dng_preview *p, const uint8_t *row, unsigned y)
{
    for (unsigned x = 0; x < PREVIEW_W; ++x) {
        unsigned *sum = p->sum[x];
        for (unsigned j = 0; j < 16; ++j, row += 2)
            sum[2 * (y & 1) + (j & 1)] += get16(row);
        if ((y & 15) != 15) continue;
        double site[4];
        for (unsigned i = 0; i < 4; ++i) {
            double v = sum[i] / 64.0 - p->black[i];
            site[i] = v > 0 && p->black[i] < 1023 ? v / (1023 - p->black[i]) : 0;
            sum[i] = 0;
        }
        double rgb[] = {site[0], (site[1] + site[2]) / 2, site[3]};
        for (unsigned i = 0; i < 3; ++i) {
            double v = rgb[i] * p->gain[i];
            p->rgb[3 * (y / 16 * PREVIEW_W + x) + i] =
                    p->curve[v >= 1 ? 1023 : (unsigned)(v * 1023 + 0.5)];
        }
    }
}

int main(int argc, char **argv)
{
    /* NOT 1:1 with Windows. Old helpers return EX_USAGE (64) for this probe. */
    if (argc == 2 && !strcmp(argv[1], "--frameboard-v1") && fb_enabled()) return 0;
    /* Icaros launcher ABI: image, CRT, DCC, NVM, output dir, factory, packet. */
    if (argc != 8)
        return 64;
    FILE *raw = fopen(argv[7], "rb");
    if (!raw)
        return 65;
    uint8_t header[TALKMAN_ARC_PACKET_HEADER];
    struct stat input;
    if (fread(header, sizeof(header), 1, raw) != 1 || fstat(fileno(raw), &input))
        return 66;
    unsigned width = get32(header + 8), height = get32(header + 12);
    unsigned stride = get32(header + 16), size = get32(header + 36);
    char value[PROP_VALUE_MAX] = {0};
    const bool front = width == 2592 && height == 1944 && get32(header + 24) == 1;
    const bool rear = width == 5344 && (height == 3744 || height == 3008) && get32(header + 24) == 2;
    if (front && (!dngwin_enabled() || __system_property_get(FRONT_DNG_PROP, value) != 1 ||
            value[0] != '1')) return 67;
    if (get32(header) != TALKMAN_ARC_PACKET_MAGIC || get32(header + 4) != 2 ||
        (!front && !rear) ||
        stride < width * 2 || stride > 32768 || stride % 2 ||
        get32(header + 20) != 10 ||
        (uint64_t)stride * height != size ||
        input.st_size != (off_t)sizeof(header) + size)
        return 67;
    struct talkman_dng_profile profile;
    if (front) {
        if (!talkman_dng_file_fingerprint(argv[3], FRONT_DCC_SIZE, FRONT_DCC_FNV) ||
                !talkman_nvm_file_valid(argv[4], 1)) return 68;
        /* Original front Analyzer DNG fixture: only CM1 (identity),
         * CalibrationIlluminant1 unknown. No rear matrices or rear neutral. */
        memset(&profile, 0, sizeof(profile));
        for (unsigned i = 0; i < 9; i++)
            profile.color[0][i] = (struct talkman_dng_rational){i % 4 == 0, 1};
    } else if (!talkman_load_owner_dng_profile(0, 1, argv[3], argv[4], &profile)) {
        __android_log_print(ANDROID_LOG_WARN, "TalkmanDng", "DNG_PROFILE_MISMATCH");
        return 68;
    }

    struct dng_header dng = {0};
    struct dng_meta_info info = {0};
    uint8_t opcodes[FRONT_OP_BYTES];
    unsigned opcode = 0;
    if (front) {
        struct dng_dyn dyn;
        struct front_lsc map;
        uint64_t ts = talkman_dngm_get64(header + 40);
        if (select_dyn(true, header, TALKMAN_DNG_META_PATH_FRONT, &dyn, &info) != DNG_META_HAL)
            return 74;
        if (front_lsc_load(ts, &map)) opcode = FRONT_OP_BYTES;
        if (opcode) front_opcodes(&map, width, height, opcodes);
        if (!build_header(&dng, width, height, &profile, &dyn, true, opcode)) return 73;
        __android_log_print(ANDROID_LOG_INFO, "TalkmanDng",
                "DNGWIN_META match=1 source=hal camera=1 raw_ns=%llu ag=%u dg=%u registers=%d black=%u opcode=%d",
                (unsigned long long)ts, info.hal_ag, info.hal_dg, info.registers, dyn.black_dn[0], !!opcode);
    } else {
        if (__system_property_get(TALKMAN_DNG_SHADING_PROP, value) == 1 && value[0] == '1' &&
                rear_opcodes(talkman_dngm_get64(header + 40), width, height, opcodes))
            opcode = REAR_OP_BYTES;
        if (__system_property_get(DNGCAPTURE_PROP, value) == 1 && value[0] == '1' && get32(header + 28)) {
            const uint32_t iso = TALKMAN_ARC_W8_ISO(get32(header + 32));
            capture.exposure_us = get32(header + 28);
            capture.iso = iso <= 65535 ? iso : 0;
        }
        if (!make_header(&dng, width, height, &profile, header, dngwin_enabled(),
                         TALKMAN_DNG_META_PATH_REAR, &info, opcode)) {
            if (!capture.exposure_us)
                return 73;
            capture.exposure_us = 0; /* keep the photo with the previous header */
            if (!make_header(&dng, width, height, &profile, header, dngwin_enabled(),
                             TALKMAN_DNG_META_PATH_REAR, &info, opcode))
                return 73;
        }
    }
    char path[160];
    int length = snprintf(path, sizeof(path), "%s/frame0-output0.bin", argv[5]);
    if (length < 0 || (size_t)length >= sizeof(path))
        return 69;
    uint8_t *row = malloc(stride);
    if (!row)
        return 70;
    FILE *out = fopen(path, "wbx");
    if (!out)
        return 71;
    struct dng_preview *preview = NULL;
    if (rear && __system_property_get(TALKMAN_DNG_PREVIEW_PROP, value) == 1 && value[0] == '1') {
        preview = calloc(1, sizeof(*preview));
        if (preview && !preview_header(&dng, preview, height, opcode)) {
            free(preview);
            preview = NULL;
        }
    }
    bool ok = fwrite(dng.bytes, sizeof(dng.bytes), 1, out) == 1;
    if (ok && preview) ok = fwrite(preview->raw.bytes, SUBIFD_BYTES, 1, out) == 1;
    if (ok && opcode) ok = fwrite(opcodes, opcode, 1, out) == 1;
    for (unsigned y = 0; ok && y < height; ++y) {
        ok = fread(row, stride, 1, raw) == 1 && fwrite(row, width * 2, 1, out) == 1;
        if (ok && preview) preview_row(preview, row, y);
    }
    if (ok && preview) ok = fwrite(preview->rgb, PREVIEW_W * (height / 16) * 3, 1, out) == 1;
    free(preview);
    if (fclose(out))
        ok = false;
    free(row);
    fclose(raw);
    if (!ok) {
        unlink(path);
        return 72;
    }
    __android_log_print(ANDROID_LOG_INFO, "TalkmanDng",
                        "DNG_WRITTEN size=%ux%u profile=owner raw=RAW16", width, height);
    return 0;
}
