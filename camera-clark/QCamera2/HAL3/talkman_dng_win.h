#ifndef TALKMAN_DNG_WIN_H
#define TALKMAN_DNG_WIN_H

#include <cmath>
#include <cstdint>

// Reconstruct the sensor-domain gains from this result's Clark sensitivity.
// This is an estimate: ISO is not an applied-register or sensor-frame ACK.
static inline bool talkman_dng_win_gains(bool front, int iso, bool windowsSplit,
        unsigned *analogQ8, unsigned *digitalQ8)
{
    if (iso <= 0) return false;
    const float gain = std::fmax(1.0f, iso / 50.0f);
    const float analogRequest = std::fmin(gain, 8.0f);
    if (!front) {
        // Original Clark exposure calculator (Thumb 0x10e8).
        const unsigned code = static_cast<unsigned>(512.0 - 512.0 / analogRequest);
        const float analog = static_cast<float>(512.0 / (512 - code));
        *analogQ8 = static_cast<unsigned>(std::lround(analog * 256.0f));
        *digitalQ8 = windowsSplit ? 256u :
                static_cast<unsigned>(std::fmin(gain / analog, 15.84765625f) * 256.0f);
        return true;
    }

    // Ducati's 16-code SMIA steps can require sensor DG below ISO400.
    if (windowsSplit && gain <= 16.0f) {
        const unsigned totalQ8 = static_cast<unsigned>(gain * 256.0f);
        const unsigned requestQ8 = static_cast<unsigned>(analogRequest * 256.0f);
        const unsigned code = ((requestQ8 - 256u) * 256u / requestQ8) & ~15u;
        const unsigned actualQ8 = 65536u / (256u - code);
        *analogQ8 = static_cast<unsigned>(std::lround(65536.0 / (256u - code)));
        const unsigned dg = requestQ8 * (totalQ8 * 256u / requestQ8) / actualQ8;
        *digitalQ8 = dg > 511u ? 511u : (dg < 256u ? 256u : dg);
    } else {
        const unsigned code = static_cast<unsigned>(256.0f - 256.0f / analogRequest) & ~15u;
        const float analog = 256.0f / (256u - code);
        *analogQ8 = static_cast<unsigned>(std::lround(analog * 256.0f));
        *digitalQ8 = static_cast<unsigned>(std::fmax(256.0f,
                std::fmin(gain / analog * 256.0f, 511.0f)));
    }
    return true;
}

static inline void talkman_dng_win_noise(bool front, unsigned analogQ8, unsigned digitalQ8,
        double (&profile)[2])
{
    // DCC 0AEACA05 / 0A214000, CMCD basic RAW model. Each sensor has
    // identical coefficients at 20, 40 and 60 C.
    static constexpr int coefficients[2][5] = {
        {317694, 5658697, 8006, -165709, -292488},
        {393098, 2102786, 16789, -180933, -210798},
    };
    const int *c = coefficients[front];
    const int64_t gain = (static_cast<int64_t>(analogQ8) * digitalQ8) >> 8;
    const int64_t p1 = ((c[0] * gain) >> 4) + c[1];
    const int64_t p2 = ((((c[2] * gain) >> 10) * gain) >> 7) + ((c[3] * gain) >> 7) + c[4];
    // 0x459be6/0x459bea store low 32 bits. 0x4db9fc reads signed s32.
    const int32_t a = static_cast<int32_t>(static_cast<uint32_t>(p1));
    const int32_t b = static_cast<int32_t>(static_cast<uint32_t>(p2));
    constexpr double scale = 1.0 / 34359738368.0; // 2^-35
    profile[0] = a > 0 ? a * scale : 0.0;
    profile[1] = a > 0 ? std::fabs(b * scale) : 0.0;
}

static inline unsigned talkman_dng_win_black(bool front, unsigned analogQ8, unsigned digitalQ8)
{
    // All four curves per sensor are the same in these DCCs. DG curves
    // are constant. On the AG curves the only changing segment is 4x–8x.
    if (digitalQ8 > 256u) return front ? 64u : 65u;
    if (front) return analogQ8 <= 1536u ? 66u : 65u;
    return analogQ8 >= 1536u ? 65u : 64u;
}

static inline bool talkman_dng_win_neutral(float red, float greenEven, float greenOdd,
        float blue, int32_t (&neutral)[3])
{
    if (!(red > 0 && greenEven > 0 && greenOdd > 0 && blue > 0) ||
            !std::isfinite(red) || !std::isfinite(greenEven) ||
            !std::isfinite(greenOdd) || !std::isfinite(blue)) {
        return false;
    }
    const double green = (static_cast<double>(greenEven) + greenOdd) / 2.0;
    const double r = 10000.0 * green / red;
    const double b = 10000.0 * green / blue;
    if (r < 0.5 || b < 0.5 || r > INT32_MAX || b > INT32_MAX) return false;
    neutral[0] = static_cast<int32_t>(std::lround(r));
    neutral[1] = 10000;
    neutral[2] = static_cast<int32_t>(std::lround(b));
    return true;
}

#endif
