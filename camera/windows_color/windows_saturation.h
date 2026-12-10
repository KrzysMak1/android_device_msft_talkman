#ifndef TALKMAN_WINDOWS_SATURATION_H
#define TALKMAN_WINDOWS_SATURATION_H

/* DCC 0006. Dark, mid and bright rows coincide for each of these modules.
 * Interpret the neutral value 128 as unity for this linear CCM experiment. */
static inline float windows_sat_gain(unsigned sensor, unsigned total_q8)
{
    static const unsigned rear_x[] = {256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
    static const unsigned rear_y[] = {128, 128, 128, 128, 128, 128, 108, 88};
    static const unsigned front_x[] = {256, 512, 1024, 2048, 3072, 4096};
    static const unsigned front_y[] = {128, 128, 128, 128, 118, 108};
    const unsigned *x = sensor ? front_x : rear_x;
    const unsigned *y = sensor ? front_y : rear_y;
    unsigned n = sensor ? 6 : 8;
    if (total_q8 <= x[0])
        return 1;
    for (unsigned i = 1; i < n; ++i) {
        if (total_q8 <= x[i]) {
            float t = (float)(total_q8 - x[i - 1]) / (x[i] - x[i - 1]);
            return ((1 - t) * y[i - 1] + t * y[i]) / 128.f;
        }
    }
    return y[n - 1] / 128.f;
}

/* Post-multiply each output pixel by Y + scale * (RGB - Y).
 * Composing this with the original matrix keeps the same nominal luminance. */
static inline void windows_sat_matrix(float rgb[9], float scale)
{
    for (unsigned c = 0; c < 3; ++c) {
        float luma = .299f * rgb[c] + .587f * rgb[3 + c] + .114f * rgb[6 + c];
        for (unsigned row = 0; row < 3; ++row)
            rgb[3 * row + c] = luma + scale * (rgb[3 * row + c] - luma);
    }
}
#endif
