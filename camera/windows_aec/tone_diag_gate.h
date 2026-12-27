#ifndef TALKMAN_TONE_DIAG_GATE_H
#define TALKMAN_TONE_DIAG_GATE_H

#include "../preview_diagnostics.h"

#define TALKMAN_RE16_TONE_IDX_PROPERTY "persist.vendor.camera.talkman.re16.toneidx"

/* 1 preserves rear-only publication. 2 requires matched samples on both
 * cameras. Android frame binding is NOT 1:1 with Windows. */
static inline int tone_re16_mode(void)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get(TALKMAN_RE16_TONE_IDX_PROPERTY, value) == 1 &&
        (value[0] == '1' || value[0] == '2') ? value[0] - '0' : 0;
}

static inline int tone_re16_live_enabled(void)
{
    return tone_re16_mode() != 0;
}

static inline int tone_diag_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get("persist.camera.talkman.wintoneidx", value) == 1 &&
        value[0] == '1' &&
        __system_property_get("persist.camera.talkman.wintoneidxdiag", value) == 1 &&
        value[0] == '1' && !talkman_preview_quiet();
}
#endif
