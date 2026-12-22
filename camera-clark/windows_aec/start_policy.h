#ifndef TALKMAN_START_POLICY_H
#define TALKMAN_START_POLICY_H
#include <string.h>
#include "front_start.h"
#include "rear_start.h"

/* Match libcutils property_get_bool(..., false) in both sensor libraries.
 * A sensor reload is required when changing winstartdrop (pthread_once).
 * Never combine the Windows counter with the legacy time windows. */
static inline int talkman_legacy_start(int front)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("persist.vendor.camera.talkman.re16.winstartdrop", value);
    if (!strcmp(value, "1") || !strcmp(value, "y") || !strcmp(value, "yes") ||
        !strcmp(value, "true") || !strcmp(value, "on"))
        return 0;
    return __system_property_get(front ? TALKMAN_FRONT_START_PROPERTY :
                                 TALKMAN_REAR_START_PROPERTY, value) == 1 && value[0] == '1';
}
#endif
