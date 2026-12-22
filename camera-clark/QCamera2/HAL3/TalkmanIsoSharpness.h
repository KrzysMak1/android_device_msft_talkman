#ifndef TALKMAN_ISO_SHARPNESS_H
#define TALKMAN_ISO_SHARPNESS_H

#include <stdint.h>

static inline int talkmanWindowsStillPower(int iso)
{
    static const int sensitivity[] = {50, 100, 200, 400, 1600, 3200};
    static const int power[] = {90, 80, 70, 70, 60, 50};
    for (unsigned i = 1; i < sizeof(sensitivity) / sizeof(sensitivity[0]); ++i) {
        if (iso <= sensitivity[i]) {
            if (iso <= sensitivity[0])
                return power[0];
            const int span = sensitivity[i] - sensitivity[i - 1];
            const int drop = (power[i - 1] - power[i]) * (iso - sensitivity[i - 1]);
            return power[i - 1] - (drop + span / 2) / span;
        }
    }
    return power[5];
}

static inline int talkmanIsoEdgeStrength(int iso, int strength, int minimum,
                                        int maximum, int step)
{
    if (iso <= 0 || minimum < 0 || maximum < minimum || maximum > 255 ||
            step < 1 || step > 255 || strength < minimum || strength > maximum)
        return strength;
    const int power = talkmanWindowsStillPower(iso);
    if (power == 90)
        return strength;
    const int denominator = 90 * step;
    const int slots = ((strength - minimum) * power + denominator / 2) / denominator;
    const int value = minimum + slots * step;
    return value > strength ? strength : value;
}
#endif
