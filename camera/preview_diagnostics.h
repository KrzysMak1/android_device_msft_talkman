#ifndef TALKMAN_PREVIEW_DIAGNOSTICS_H
#define TALKMAN_PREVIEW_DIAGNOSTICS_H

#include <sys/system_properties.h>

static inline int talkman_preview_quiet(void)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get("persist.vendor.camera.talkman.re16.quietpreview", value) == 1
        && value[0] == '1';
}

#endif
