#ifndef TALKMAN_TONE_DIAG_GATE_H
#define TALKMAN_TONE_DIAG_GATE_H

#include <sys/system_properties.h>

static inline int tone_diag_enabled(void)
{
    char value[PROP_VALUE_MAX];
    return __system_property_get("persist.camera.talkman.wintoneidx", value) == 1 &&
        value[0] == '1' &&
        __system_property_get("persist.camera.talkman.wintoneidxdiag", value) == 1 &&
        value[0] == '1';
}
#endif
