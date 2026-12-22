#include "talkman_wineis_warp.h"

#include <math.h>
#include <string.h>

bool wineis_warp_geometry(const wineis_geometry *mode)
{
    return (mode->width == 1920 && mode->height == 1080 &&
            mode->input_width == 2112 &&
            (mode->input_height == 1188 || mode->input_height == 1216)) ||
           (mode->width == 1280 && mode->height == 720 &&
            mode->input_width == 1408 &&
            (mode->input_height == 792 || mode->input_height == 800));
}

bool wineis_c2d_matrix(const wineis_geometry *mode, const float win[9], float c2d[9])
{
    if (!wineis_warp_geometry(mode)) {
        return false;
    }
    for (unsigned i = 0; i < 9; ++i) {
        if (!isfinite(win[i])) {
            return false;
        }
    }

    /* A homography whose denominator stays positive maps the output rectangle
     * into the convex hull of its four projected corners. Keep one pixel
     * clear of the active source edge for filtering and coordinate rounding. */
    for (unsigned corner = 0; corner < 4; ++corner) {
        const double x = (corner & 1 ? .5 : -.5) * mode->width;
        const double y = (corner & 2 ? .5 : -.5) * mode->height;
        const double z = win[6]*x + win[7]*y + win[8];
        if (z < .5 || z > 2.) {
            return false;
        }
        const double sx = (win[0]*x + win[1]*y + win[2]) / z;
        const double sy = (win[3]*x + win[4]*y + win[5]) / z;
        if (fabs(sx) > mode->input_width * .5 - 1 ||
            fabs(sy) > mode->input_height * .5 - 1) {
            return false;
        }
    }
    /* The zero-origin lens object adds its centre after the divide.
     * libC2D2's perspective branch uses 0.5/H in the X cross term. */
    memmove(c2d, win, 9 * sizeof(float));
    c2d[2] += c2d[1] * .5 * ((double)mode->width / mode->height - 1.);
    return true;
}

bool wineis_warp_fresh(uint32_t stream, uint32_t frame, uint64_t published_ns,
                       uint32_t expected_stream, uint32_t expected_frame, uint64_t now_ns)
{
    return stream != 0 && stream == expected_stream && frame == expected_frame &&
           published_ns != 0 && now_ns >= published_ns && now_ns - published_ns <= 50000000;
}

bool wineis_warp_window(const wineis_sample *samples, uint32_t count,
                        uint64_t start, uint64_t end, wineis_window *window)
{
    if (count < 2 || start >= end || samples[0].ns > start || samples[count-1].ns < end) {
        return false;
    }
    uint32_t first = 0;
    while (first + 1 < count && samples[first+1].ns <= start) {
        ++first;
    }
    uint32_t last = first;
    while (last + 1 < count && samples[last].ns < end) {
        if (samples[last+1].ns <= samples[last].ns ||
            samples[last+1].ns - samples[last].ns > 12000000) {
            return false;
        }
        ++last;
    }
    if (last == first || last - first >= WINEIS_MAX_SAMPLES) {
        return false;
    }
    window->start_ns = start;
    window->end_ns = end;
    window->count = last - first + 1;
    memcpy(window->samples, samples + first, window->count * sizeof(*samples));
    return true;
}
