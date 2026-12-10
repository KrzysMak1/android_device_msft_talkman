/* Protocol v5 worker. Write the Clark RAW16 plane with the owner's Lumia profile. */
#define _GNU_SOURCE
#include <android/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "../QCamera2/HAL3/talkman_dng_profile.h"
#include "talkman_arc_protocol.h"

enum { BYTE = 1, ASCII = 2, SHORT = 3, LONG = 4, RATIONAL = 5, SRATIONAL = 10 };

struct dng_header {
    uint8_t bytes[1024];
    unsigned entry;
    unsigned extra;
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
    tag(dng, id, type, count, dng->extra);
    memcpy(dng->bytes + dng->extra, data, size);
    dng->extra += (size + 1) & ~(size_t)1;
}

static uint32_t pair16(unsigned lo, unsigned hi)
{
    return lo | (uint32_t)hi << 16;
}

static void build_header(struct dng_header *dng, unsigned width, unsigned height,
                         const struct talkman_dng_profile *profile)
{
    /* Classic TIFF, IFD0 is the single full-resolution CFA image. Tags are sorted. */
    enum { TAG_COUNT = 30 };
    uint8_t wire[TALKMAN_DNG_PROFILE_WIRE_SIZE];
    talkman_dng_encode_profile(profile, wire);
    memcpy(dng->bytes, "II\x2a\0\x08\0\0\0", 8);
    put16(dng->bytes + 8, TAG_COUNT);
    dng->entry = 10;
    dng->extra = 10 + TAG_COUNT * 12 + 4;
    tag(dng, 254, LONG, 1, 0);                           /* NewSubFileType */
    tag(dng, 256, LONG, 1, width);
    tag(dng, 257, LONG, 1, height);
    tag(dng, 258, SHORT, 1, 16);                         /* unpacked RAW10 */
    tag(dng, 259, SHORT, 1, 1);
    tag(dng, 262, SHORT, 1, 32803);                      /* CFA */
    data_tag(dng, 271, ASCII, 10, "Microsoft", 10);
    data_tag(dng, 272, ASCII, 10, "Lumia 950", 10);
    tag(dng, 273, LONG, 1, sizeof(dng->bytes));
    tag(dng, 274, SHORT, 1, 1);
    tag(dng, 277, SHORT, 1, 1);
    tag(dng, 278, LONG, 1, height);
    tag(dng, 279, LONG, 1, width * height * 2);
    tag(dng, 284, SHORT, 1, 1);
    tag(dng, 33421, SHORT, 2, pair16(2, 2));
    tag(dng, 33422, BYTE, 4, 0x02010100u);               /* RGGB in Clark RAW_SENSOR */
    tag(dng, 50706, BYTE, 4, 0x00000401u);               /* DNG 1.4.0.0 */
    tag(dng, 50707, BYTE, 4, 0x00000101u);
    static const char model[] = "Microsoft Lumia 950";
    data_tag(dng, 50708, ASCII, sizeof(model), model, sizeof(model));
    tag(dng, 50710, BYTE, 3, 0x00020100u);
    tag(dng, 50711, SHORT, 1, 1);
    tag(dng, 50714, SHORT, 1, 64);                        /* measured v22 RAW pedestal */
    tag(dng, 50717, LONG, 1, 1023);
    for (unsigned i = 0; i < 4; ++i)
        data_tag(dng, 50721 + i, SRATIONAL, 9, wire + 16 + 72 * i, 72);
    /* v5 does not carry AWB. Use the neutral from the matching Windows profile
     * fixture as the default rendering white point. RAW samples remain intact. */
    uint8_t neutral[24];
    const unsigned numerator[] = {7619, 10000, 5192};
    for (unsigned i = 0; i < 3; ++i) {
        talkman_dng_put_u32(neutral + 8 * i, numerator[i]);
        talkman_dng_put_u32(neutral + 8 * i + 4, 10000);
    }
    data_tag(dng, 50728, RATIONAL, 3, neutral, sizeof(neutral));
    tag(dng, 50778, SHORT, 1, profile->illuminant[0]);
    tag(dng, 50779, SHORT, 1, profile->illuminant[1]);
}

int main(int argc, char **argv)
{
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
    if (get32(header) != TALKMAN_ARC_PACKET_MAGIC || get32(header + 4) != 2 ||
        width != 5344 || (height != 3744 && height != 3008) ||
        stride < width * 2 || stride > 32768 || stride % 2 ||
        get32(header + 20) != 10 || get32(header + 24) != 2 ||
        (uint64_t)stride * height != size ||
        input.st_size != (off_t)sizeof(header) + size)
        return 67;
    struct talkman_dng_profile profile;
    if (!talkman_load_owner_dng_profile(0, 1, argv[3], argv[4], &profile)) {
        __android_log_print(ANDROID_LOG_WARN, "TalkmanDng", "DNG_PROFILE_MISMATCH");
        return 68;
    }

    struct dng_header dng = {0};
    build_header(&dng, width, height, &profile);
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
    bool ok = fwrite(dng.bytes, sizeof(dng.bytes), 1, out) == 1;
    for (unsigned y = 0; ok && y < height; ++y)
        ok = fread(row, stride, 1, raw) == 1 && fwrite(row, width * 2, 1, out) == 1;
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
