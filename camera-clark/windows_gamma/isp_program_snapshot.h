#ifndef TALKMAN_ISP_PROGRAM_SNAPSHOT_H
#define TALKMAN_ISP_PROGRAM_SNAPSHOT_H
#include <stdint.h>
/* Diagnostic native PROGRAM only. mct_word12 has no proven relation to RAW SOF.
 * This transport MUST NOT be interpreted as hardware/sensor-applied metadata. */
#define TALKMAN_ISP_PROGRAM_VERSION 1u
#define TALKMAN_ISP_QUEUE_MATCH 1u
#define TALKMAN_ISP_QUEUE_NEW 2u
#define TALKMAN_ISP_DIAGNOSTIC_ONLY 4u
#define TALKMAN_ISP_FRAME_UNBOUND 8u
struct talkman_isp_program_snapshot {
 uint32_t version,size,profile,identity,mct_word12,flags,sequence,generation;
 uint64_t observed_us,last_submit_us;
 uint32_t requested_bits,effective_bits,residual_bits,factory_bits;
 uint32_t balance_bits[4],applied_bits[4],registers[7],reserved;
};
_Static_assert(sizeof(struct talkman_isp_program_snapshot)==128,"ISP PROGRAM v1 ABI");
#endif
