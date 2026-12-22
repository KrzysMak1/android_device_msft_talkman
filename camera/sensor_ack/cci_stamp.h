#ifndef TALKMAN_CCI_STAMP_H
#define TALKMAN_CCI_STAMP_H
#include "sensor_ack.h"
#include <stdio.h>
#include <string.h>

/* W1 exposes the latest successful group release per sensor, not a frame ID.
 * Reject stamps outside this ioctl even when two sessions program identical gains. */
static inline uint64_t cci_match_us(const char *text, const struct talkman_sensor_ack *a,
                                    uint64_t start_us)
{
    if (!start_us || a->profile > 1 || a->register_count != (a->profile ? 16u : 17u))
        return 0;
    for (unsigned row = 0; row <= a->profile; ++row) {
        unsigned cam, valid, seq, ag, dg, lines, shift;
        unsigned long long ns;
        int n = 0;
        const char *end = strchr(text, '\n');
        if (!end || sscanf(text, "%u %u %u %llu %u %u %u %u%n",
                &cam, &valid, &seq, &ns, &ag, &dg, &lines, &shift, &n) != 8 ||
                text + n != end || cam != row)
            return 0;
        if (row == a->profile) {
            uint64_t us = ns / 1000;
            if (valid == 1 && seq && us > start_us && us <= a->monotonic_us &&
                ag == a->analog_code && dg == a->digital_code[0] &&
                lines == a->coarse_lines && shift == a->integration_shift)
                return us;
        }
        text = end + 1;
    }
    return 0;
}
#endif
