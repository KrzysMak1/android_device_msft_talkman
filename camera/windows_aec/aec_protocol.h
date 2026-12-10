#ifndef TALKMAN_ORIGINAL_AEC_PROTOCOL_H
#define TALKMAN_ORIGINAL_AEC_PROTOCOL_H
#include "../windows_awb/awb_protocol.h"
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#define TALKMAN_AEC_MAGIC 0x31454157u
#define TALKMAN_AEC_VERSION 1u
#define TALKMAN_AEC_FACE_VERSION 2u
/* Actual current mode/driver limits, not inferred from cropped dimensions.
 * ISO in the original controller uses its named DCC base80/110. Native ISO
 * conversion is performed only at the Android adapter boundary. */
struct talkman_aec_limits {
 uint32_t version,profile,line_length,vt_clock,nominal_fll,min_fps_q8,max_fps_q8;
 uint32_t min_exposure_us,max_exposure_us,max_analog_q8,max_digital_q8,max_total_q8;
};
struct talkman_aec_request {
 uint32_t magic,version,sequence,profile,session,generation;
 uint64_t epoch,start_us,queued_us;
 struct talkman_aec_limits limits;
 int32_t ev_sixths;
 uint32_t locked;
 /* Version 2 uses these eight bytes for four LE uint16 BG pixel edges. */
 uint32_t reserved[2];
 struct talkman_exposure_program program;
 struct talkman_awb_request statistics;
 uint32_t tail_reserved;
};
struct talkman_aec_reply {
 uint32_t magic,sequence,frame,status,profile,generation;
 uint64_t epoch;
 uint8_t original_AE[116],original_WB[112];
 uint32_t grid_fnv,factory_base_iso,split_gain_q8[2];
 uint32_t reserved;
};
_Static_assert(sizeof(struct talkman_aec_limits)==48,"AEC actual limits v1");
_Static_assert(sizeof(struct talkman_aec_request)==128760,"AEC request v1");
_Static_assert(sizeof(struct talkman_aec_reply)==280,"AEC reply v1");
#endif
