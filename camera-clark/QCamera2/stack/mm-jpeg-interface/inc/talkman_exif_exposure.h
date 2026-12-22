/* Preserve measured exposure durations, including exposures longer than 1 s. */
#ifndef TALKMAN_EXIF_EXPOSURE_H
#define TALKMAN_EXIF_EXPOSURE_H

#include <math.h>
#include <stdint.h>

static inline int talkman_exif_exposure_rational(double seconds,
                                                uint32_t *num, uint32_t *denom)
{
    uint32_t scale = 1000000;
    uint32_t a, b, numerator;
    if (!num || !denom || !isfinite(seconds) || seconds <= 0.0 ||
            seconds > (double)UINT32_MAX)
        return 0;
    while (seconds * scale > (double)UINT32_MAX - 0.5 && scale > 1)
        scale /= 10;
    if (seconds * scale > (double)UINT32_MAX - 0.5)
        return 0;
    numerator = (uint32_t)floor(seconds * scale + 0.5);
    if (!numerator)
        return 0;
    a = numerator;
    b = scale;
    while (b) {
        uint32_t remainder = a % b;
        a = b;
        b = remainder;
    }
    *num = numerator / a;
    *denom = scale / a;
    return 1;
}
#endif
