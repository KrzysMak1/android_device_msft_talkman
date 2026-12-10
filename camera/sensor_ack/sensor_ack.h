#ifndef TALKMAN_SENSOR_ACK_H
#define TALKMAN_SENSOR_ACK_H
#include <stdint.h>
#include "register_table.h"
/* Confirmation of a completed native driver call. Neither electrical sensor
 * readback nor a sensor-applied-frame tag. Do not report PROGRAM as ACK. */
struct talkman_sensor_ack {
 uint32_t version,profile,generation,sequence,register_count;
 uint32_t frame_length,coarse_lines,integration_shift,analog_code;
 uint32_t digital_code[4],register_fnv,reserved[2];
 uint64_t monotonic_us;
};
_Static_assert(sizeof(struct talkman_sensor_ack)==72,"sensor ACK v1 ABI");
int talkman_sensor_ack_latest_v1(unsigned profile,uint64_t start_us,uint64_t now_us,
 uint64_t max_age_us,struct talkman_sensor_ack *out);
/* Full copy of the completed native write. V1 is unchanged. No fabricated TTL
 * refresh: original completion time remains valid only in the live session. */
struct talkman_sensor_ack_registers {
 uint32_t version,reserved;
 struct talkman_sensor_ack ack;
 struct talkman_register_write registers[TALKMAN_REGISTER_COUNT_MAX];
};
_Static_assert(sizeof(struct talkman_sensor_ack_registers)==216,"register ACK v2 ABI");
int talkman_sensor_ack_registers_v2(unsigned profile,uint64_t start_us,uint64_t now_us,
 struct talkman_sensor_ack_registers *out);
int tlio0(int fd,unsigned long request,void *argument);
#endif
