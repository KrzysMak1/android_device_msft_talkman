#ifndef TALKMAN_WINSRGB_DIAG_H
#define TALKMAN_WINSRGB_DIAG_H

#include <sys/system_properties.h>

static inline int winsrgb_enabled(void)
{
    char value[PROP_VALUE_MAX];
    return __system_property_get("persist.camera.talkman.winsrgb", value) == 1 &&
           value[0] == '1';
}

#endif
