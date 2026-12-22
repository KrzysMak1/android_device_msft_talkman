/* Included by the pinned temp2 ARC harness after its function typedefs. */
static int shared_hdr_request(uintptr_t pool, uintptr_t request)
{
    if (FN(f3, 0x100bfe80)(request, (uintptr_t)"FrameCount", 2) ||
        FN(f3, 0x100c034c)(request, (uintptr_t)"Frame[0].Name", (uintptr_t)"HDR.Natural") ||
        FN(f3, 0x100c034c)(request, (uintptr_t)"Frame[0].Config", (uintptr_t)"Natural") ||
        FN(f3, 0x100c034c)(request, (uintptr_t)"Frame[1].Name", (uintptr_t)"HDR.Artistic") ||
        FN(f3, 0x100c034c)(request, (uintptr_t)"Frame[1].Config", (uintptr_t)"Artistic"))
        return -1;

    const char *output_paths[] = {"Arc.Outputs[HDR.Natural]", "Arc.Outputs[HDR.Artistic]"};
    for (unsigned i = 0; i < 2; ++i) {
        uintptr_t output = 0;
        if (FN(f3, 0x100bba90)(pool, (uintptr_t)output_paths[i], (uintptr_t)&output) ||
            !output || FN(f3, 0x100bfdb8)(output, (uintptr_t)"SaveOutput", 1))
            return -1;
    }
    return 0;
}

static int shared_hdr_output(const char *dir, unsigned frame, unsigned index,
                             unsigned already_written, const uint32_t *descriptor,
                             unsigned width, unsigned height, const void *data, size_t bytes)
{
    /* Accept the two descriptors in the requested order. Reject a layout
     * other than both final outputs with identical dimensions and NV12 size. */
    if (frame != 2 || index >= 2 || index != already_written ||
        descriptor[1] != 23 || descriptor[3] != width || descriptor[4] != height ||
        bytes != (size_t)width * height * 3 / 2)
        return -1;

    const char *render = index ? "artistic" : "natural";
    char path[220];
    int length = snprintf(path, sizeof(path), "%s/hdr-%s.nv12", dir, render);
    if (length < 0 || (size_t)length >= sizeof(path))
        return -1;
    FILE *out = fopen(path, "wbx");
    if (!out)
        return -1;
    int ok = fwrite(data, bytes, 1, out) == 1;
    if (fclose(out) || !ok) {
        unlink(path);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, "TalkmanHdrPair",
                        "HDR_PAIR_OUTPUT index=%u render=%s fmt=%u bytes=%zu",
                        index, render, descriptor[1], bytes);
    return 0;
}
