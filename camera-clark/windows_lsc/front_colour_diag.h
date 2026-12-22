#ifndef TALKMAN_FRONT_COLOUR_DIAG_H
#define TALKMAN_FRONT_COLOUR_DIAG_H

#include <sys/system_properties.h>

static inline int front_colour_diag_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("persist.camera.talkman.winfrontcolour", value);
    return value[0] == '1' && value[1] == '\0';
}

#define FRONT_COLOUR_MATRIX_FMT "%d/%d/%d/%d/%d/%d/%d/%d/%d"
#define FRONT_COLOUR_MATRIX_ARGS(matrix) \
    (matrix)[0], (matrix)[1], (matrix)[2], (matrix)[3], (matrix)[4], \
    (matrix)[5], (matrix)[6], (matrix)[7], (matrix)[8]

#endif
