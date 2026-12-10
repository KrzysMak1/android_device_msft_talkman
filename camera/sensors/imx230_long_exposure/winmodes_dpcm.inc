/* Windows mode blocks in the owner's 0AEACA05.dcc. The hashes cover every
 * address/value pair. Keep the Clark init and all seven native modes. */
struct win_dpcm_mode {
    unsigned id, offset, hash, width, height, x, y, op_clock, fps, binning;
};

static const struct win_dpcm_mode win_dpcm_modes[] = {
    {10, 0x11a1, 0x255b44d7, 2672, 1504,    0, 504, 595200000, 60, 2},
    {11, 0x127f, 0xb70d7251, 2672, 1504,    0, 504, 379200000, 30, 2},
    {12, 0x135d, 0xc52ab928, 2496, 1872,  176, 136, 379200000, 30, 2},
    {13, 0x143b, 0x2757ae63, 2672, 1504, 1336,1256, 595200000, 30, 1},
};
static unsigned dpcm_video_mode;
static struct ducati_reg dpcm_regs[3][256];

static int merge_dpcm_mode(int fd, const struct win_dpcm_mode *spec,
                          struct ducati_setting *table)
{
    uint8_t bytes[222];
    if (pread(fd, bytes, sizeof(bytes), spec->offset) != (ssize_t)sizeof(bytes))
        return -1;
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < sizeof(bytes); ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    if (hash != spec->hash)
        return -1;

    for (unsigned off = 0; off < sizeof(bytes) - 3; off += 3) {
        const unsigned address = bytes[off] * 256u + bytes[off + 1];
        unsigned value = bytes[off + 2];
        /* These preview/video modes have no auxiliary PDAF channel. */
        if (address == 0x3123)
            value = 0;
        unsigned i = 0;
        for (; i < table->size && table->regs[i].address != address; ++i) {}
        if (i == table->size) {
            if (i == 256)
                return -1;
            table->regs[table->size++] = (struct ducati_reg){address, value, 0};
        } else {
            table->regs[i].value = value;
        }
    }
    const unsigned fll = win_fll(595200000, 6024, spec->height, spec->fps * 100, 86, 234);
    unsigned frame_bytes = 0;
    for (unsigned i = 0; i < table->size; ++i) {
        if (table->regs[i].address == 0x0340) {
            table->regs[i].value = fll >> 8;
            ++frame_bytes;
        } else if (table->regs[i].address == 0x0341) {
            table->regs[i].value = fll & 255;
            ++frame_bytes;
        }
    }
    return frame_bytes == 2 && word(table, 0x0340) == (int)fll &&
        word(table, 0x0112) == 0x0a08 && word(table, 0x0342) == 6024 &&
        word(table, 0x034c) == (int)spec->width && word(table, 0x034e) == (int)spec->height ?
        0 : -1;
}

static int install_dpcm_modes(struct ducati_sensor_lib *lib, unsigned video)
{
    const struct ducati_mode_info *base = &lib->modes.mode[2];
    const struct ducati_setting *base_table = &lib->resolutions.setting[2];
    if (strcmp(lib->slave.sensor, "mot_imx230") || base->width != 5344 ||
        base->height != 3008 || lib->pixel_array.height != 3744 ||
        lib->chromatix.count != 7 || base_table->size > 256)
        return -1;
    int fd = open("/vendor/etc/camera/windows-rear.dcc", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    const unsigned programs[] = {11, 12, video};
    struct ducati_setting tables[3];
    for (unsigned i = 0; i < 3; ++i) {
        tables[i] = *base_table;
        tables[i].regs = dpcm_regs[i];
        memcpy(tables[i].regs, base_table->regs, base_table->size * sizeof(dpcm_regs[i][0]));
        if (merge_dpcm_mode(fd, &win_dpcm_modes[programs[i] - 10], &tables[i])) {
            close(fd);
            return -1;
        }
    }
    close(fd);

    for (unsigned i = 0; i < 3; ++i) {
        const unsigned slot = 7 + i;
        const struct win_dpcm_mode *spec = &win_dpcm_modes[programs[i] - 10];
        lib->resolutions.setting[slot] = tables[i];
        lib->modes.mode[slot] = *base;
        struct ducati_mode_info *mode = &lib->modes.mode[slot];
        mode->width = spec->width;
        mode->height = spec->height;
        mode->x_offset = spec->x;
        mode->y_offset = spec->y - 136;
        mode->frame_length = word(&tables[i], 0x0340);
        mode->line_length = 6024;
        mode->vt_clock = 595200000;
        mode->output_clock = spec->op_clock;
        mode->max_fps = spec->fps;
        mode->binning = spec->binning;
        mode->pdaf = 0;
        /* Clark only sees these modes through the explicit picker override. */
        mode->mode = 0;

        lib->csi.mode[slot] = lib->csi.mode[2];
        struct ducati_csid_lut *lut = &lib->csi.mode[slot].csid.lut;
        memset(lut, 0, sizeof(*lut));
        lut->count = 1;
        /* Same transport convention as the existing front 10-8-10 modes. */
        lut->vc[0] = (struct ducati_vc){0, 0x30, 5};
        lib->crops.mode[slot] = (struct ducati_crop){0};
        lib->chromatix.mode[slot] = lib->chromatix.mode[2];
    }
    lib->resolutions.count = lib->modes.count = lib->csi.count =
        lib->crops.count = lib->chromatix.count = 10;
    return 0;
}
