#ifndef TALKMAN_KELVIN_RANGE_H
#define TALKMAN_KELVIN_RANGE_H
/* Manual white-balance colour temperature range of the original Windows
 * driver (qccamcore8992.sys, CPropertiesEA vtable slot 75
 * GetKelvinWhiteBalanceRange: min 0x8FC, max 0x1D4C; SetKelvinWhiteBalance
 * rejects (k - 2300) > 5200 with 0xE). The original Kelvin gain math is
 * only defined inside this range. */
#define TALKMAN_KELVIN_MIN 2300
#define TALKMAN_KELVIN_MAX 7500
#endif
