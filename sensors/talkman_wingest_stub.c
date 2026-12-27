/*
 * Stub of talkman_wingest.h, built when talkman_wingest.c is not present.
 *
 * NOT 1:1 with Windows: it recognises no gesture. The Windows algorithm is
 * not part of this repository, see README.md.
 */
#include "talkman_wingest.h"

#include <string.h>

void wg_init(struct wg_state *g, uint32_t mask)
{
    (void)mask;
    memset(g, 0, sizeof(*g));
}

uint32_t wg_push(struct wg_state *g, uint32_t t_ms, float x, float y, float z)
{
    (void)g; (void)t_ms; (void)x; (void)y; (void)z;
    return 0;
}
