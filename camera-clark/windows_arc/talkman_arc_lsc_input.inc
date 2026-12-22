/* Windows frame LSC writer: Icaros 0x101e12c0. The source layout is
 * R/G-even/G-odd/B per site from Camera2. The rear CFA is GBRG, so even
 * green is Gb and odd green is Gr. Front GRBG has Gr on even rows.
 * Keep the four planes alive through Feed. */
#include <stddef.h>

enum { ARC_LSC_WIDTH = 17, ARC_LSC_HEIGHT = 13, ARC_LSC_POINTS = ARC_LSC_WIDTH * ARC_LSC_HEIGHT };

struct arc_lsc_grid {
    uint32_t reserved[3], width, height;
    uint8_t valid, unused[23];
    const float *red, *green_red, *blue, *green_blue;
};

#if UINTPTR_MAX == UINT32_MAX
_Static_assert(offsetof(struct arc_lsc_grid, red) == 0x2c &&
               offsetof(struct arc_lsc_grid, green_blue) == 0x38, "Windows LSC input ABI");
#endif

static int arc_read_lsc(int fd, float planes[4][ARC_LSC_POINTS])
{
    float map[ARC_LSC_POINTS][4];
    if (pread(fd, map, sizeof(map), 0) != sizeof(map))
        return 0;
    for (unsigned i = 0; i < ARC_LSC_POINTS; ++i) {
        for (unsigned c = 0; c < 4; ++c) {
            if (!(map[i][c] >= 1.0f && map[i][c] <= 16.0f))
                return 0;
            planes[c][i] = map[i][c];
        }
    }
    return 1;
}
