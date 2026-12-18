#ifndef TALKMAN_WINDOWS_VIBRANCE_SNAPSHOT_H
#define TALKMAN_WINDOWS_VIBRANCE_SNAPSHOT_H

#include <stdint.h>

#define TALKMAN_RE16_VIBRANCE_PROP "persist.vendor.camera.talkman.re16.vibrance"
#define TALKMAN_RE16_VIBRANCE_VERSION 1u

struct talkman_re16_vibrance_snapshot {
    uint32_t version;
    uint32_t sensor;      /* 0 = rear IMX230, 1 = front Ducati */
    uint32_t session;     /* upper 16 bits of MCT identity */
    uint32_t total_q8;    /* (ag_q8 * dg_q8) >> 8, matching Icaros:0x100cf1e8 */
    uint32_t sequence;
    uint64_t mono_us;
    float vib_strength;   /* [0.0 .. 1.0], DCC 0006/0f iColorVibranceStrength / 100 */
    float skin_strength;  /* [0.0 .. 1.0], DCC 0006/0f iColorSkinVibranceStrength / 100 */
    float yboost_sat;     /* [0.0 .. 1.0], DCC 0006/0f iYBoost*SatTable / 128 */
};

#endif
