#ifndef TALKMAN_GAMMA_PROTOCOL_H
#define TALKMAN_GAMMA_PROTOCOL_H
#include <stdint.h>
#define TALKMAN_GAMMA_MAGIC 0x314d4757u
#define TALKMAN_GAMMA_AEC_VERSION 2u
/* Query the SAME authenticated connection's latest valid original-WB stats.
 * No implicit cross-camera/session cache. Ordinary original control0 and
 * default gamma exposure-adjustment0 only; unsupported modes keep native ISP.
 * A full128596-byte talkman_awb_request with this magic opens independent
 * protocol4: identical original normalizers, no AWB process/control call.
 * It returns this gamma reply directly and remains independent of AWB lock.
 */
/* Version 2 queries the current AE sequence and statistics frame on protocol 2. */
struct talkman_gamma_query {uint32_t magic,version,sequence,frame;};
struct talkman_gamma_reply {
    uint32_t magic,version,sequence,frame,status;
    uint32_t analog_q8,digital_q8,normalized_flag,temporal_control;
    float exposure_adjustment;
    uint8_t byte_curve[256];
    uint16_t rgb_vfe[768];
};
_Static_assert(sizeof(struct talkman_gamma_query)==16,"gamma query v1");
_Static_assert(sizeof(struct talkman_gamma_reply)==1832,"gamma reply v1");
#endif
