#ifndef TALKMAN_AF_BF_HPF_H
#define TALKMAN_AF_BF_HPF_H

#include <stdint.h>
#include <string.h>

/* ARM qccamcore8992.sys 0x4749d8 / 0x474d34. ISP44 transports each signed
 * coefficient as a 32-bit value. Keep the two native stats channels enabled
 * and retain the donor FV thresholds for the first isolated filter trial. */
static inline void af_bf_windows_hpf(uint8_t config[0xf8])
{
    static const int32_t coefficients[22] = {
        0, 0, 0, 1, 2, 3, 5, 8, 0, 0, 0,
        0, 0, 0, -8, -5, -3, -2, -1, 0, 0, 0,
    };
    memcpy(config + 0x10, coefficients, sizeof(coefficients));
    if (config[4] & 2)
        memcpy(config + 0x80, coefficients, sizeof(coefficients));
}

#endif
