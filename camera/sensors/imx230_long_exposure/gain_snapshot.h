#ifndef TALKMAN_GAIN_SNAPSHOT_H
#define TALKMAN_GAIN_SNAPSHOT_H
#include <stdint.h>
#include "../../sensor_ack/register_table.h"
/* Latest successful register PROGRAM construction, not an I2C acknowledgement
 * or an exposure-applied frame tag. Quantized component gains retain the exact
 * calculator request they came from, rather than reconstructing that request
 * by multiplying rounded sensor components.
 */
struct talkman_gain_snapshot {
 uint32_t version,requested_q8,analog_q8,digital_q8,lines,reserved;
 uint64_t monotonic_us;
};
_Static_assert(sizeof(struct talkman_gain_snapshot)==32,"gain snapshot v1");
/* Optional register PROGRAM detail. V1 remains byte-for-byte stable.
 * Values come from the actual constructed0202/0340/3028 register list, not
 * from the unrounded long-integration request. Front uses shift0. Still not
 * an I2C/frame ACK. */
struct talkman_exposure_program {
 uint32_t version,coarse_lines,integration_shift,frame_length;
 struct talkman_gain_snapshot gain;
};
_Static_assert(sizeof(struct talkman_exposure_program)==48,"exposure program v2");
/* Bounded history of the actual returned tables. Existing V1/V2 are stable.
 * History index0 is latest. A PROGRAM remains distinct from a driver ACK. */
struct talkman_exposure_program_v3 {
 uint32_t version,register_count;
 struct talkman_exposure_program program;
 struct talkman_register_write registers[TALKMAN_REGISTER_COUNT_MAX];
};
_Static_assert(sizeof(struct talkman_exposure_program_v3)==192,"exposure program v3");
#endif
