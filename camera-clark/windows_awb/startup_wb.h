#ifndef TALKMAN_STARTUP_WB_H
#define TALKMAN_STARTUP_WB_H
#include "awb_protocol.h"

/* In the startup traces these profile-specific RGB values persist across
 * different CCT estimates while BG is still dark. A bright BHIST with the
 * same gains is allowed. Time out so native WB remains only a short fallback
 * even in very dark scenes. */
static inline int talkman_start_wb_defer(unsigned profile, const struct talkman_awb_request *q,
        const uint32_t rgb[3], uint64_t elapsed_us)
{
    if (q->windows_mode || elapsed_us >= 500000u)
        return 0;
    if (profile == 0 ? (rgb[0] != 383 || rgb[1] != 256 || rgb[2] != 493) :
                      (rgb[0] != 256 || rgb[1] != 275 || rgb[2] != 400))
        return 0;

    uint64_t sum = 0, count = 0;
    /* Clark BHIST order is R/B/Gr/Gb. */
    for (unsigned c = 2; c < 4; ++c) {
        for (unsigned i = 0; i < 256; ++i) {
            const uint32_t n = q->histogram[c][i];
            sum += (uint64_t)i * n;
            count += n;
        }
    }
    return count && sum < 8u * count;
}

/* The startup property only owns the first startup window. Inside it AWB runs
 * without frame skipping (control0=1, control1=1). Afterwards the controls
 * return to the ones set by persist.vendor.camera.talkman.re16.awb or to the
 * stock {preview_control,0}. Latching control1=1 for the whole session
 * (rounds 1-3) removed the stock skipping of 2-20 frames and made the rear
 * AWB result change on ~70% of the frames instead of ~25% (rear-start4). */
static inline void talkman_awb_start_controls(int startup_window, uint32_t controls[4])
{
    if (startup_window) {
        controls[0] = 1;
        controls[1] = 1;
    }
}
#endif
