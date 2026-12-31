#ifndef TALKMAN_ORIGINAL_AEC_PROTOCOL_H
#define TALKMAN_ORIGINAL_AEC_PROTOCOL_H
#include "../windows_awb/awb_protocol.h"
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#define TALKMAN_AEC_MAGIC 0x31454157u
#define TALKMAN_AEC_VERSION 4u
#define TALKMAN_AEC_FACE_VERSION 5u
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
 /* NOT 1:1 with Windows. Split the old lock word without moving the grid. */
 uint8_t locked,video,winlock,awb_locked;
 /* Face requests use these eight bytes for four LE uint16 BG pixel edges. */
 uint32_t reserved[2];
 struct talkman_exposure_program program;
 struct talkman_awb_request statistics;
 uint32_t tail_reserved; /* optional front still cap in microseconds, otherwise zero */
};
struct talkman_aec_reply {
 uint32_t magic,sequence,frame,status,profile,generation;
 uint64_t epoch;
 uint8_t original_AE[116],original_WB[112];
 uint32_t grid_fnv,factory_base_iso,split_gain_q8[2];
 uint32_t reserved;
};
/* Optional RE16 live WinCore tone index packed into reply.reserved (keeps 280 B ABI). */
#define TALKMAN_AEC_TONE_VALID_BIT  0x80000000u
#define TALKMAN_AEC_TONE_INDEX_MASK 0x0000ffffu
#define TALKMAN_AEC_TONE_MAX_INDEX  10000u
static inline uint32_t talkman_aec_tone_pack(float delayed_index){
 if(!(delayed_index>=0.0f&&delayed_index<=(float)TALKMAN_AEC_TONE_MAX_INDEX))return 0u;
 uint32_t idx=(uint32_t)(delayed_index+0.5f);
 if(idx>TALKMAN_AEC_TONE_MAX_INDEX)idx=TALKMAN_AEC_TONE_MAX_INDEX;
 return TALKMAN_AEC_TONE_VALID_BIT|(idx&TALKMAN_AEC_TONE_INDEX_MASK);
}
static inline int talkman_aec_tone_reserved_valid(uint32_t reserved){
 if(!reserved)return 1;
 return (reserved&~TALKMAN_AEC_TONE_INDEX_MASK)==TALKMAN_AEC_TONE_VALID_BIT&&
        (reserved&TALKMAN_AEC_TONE_INDEX_MASK)<=TALKMAN_AEC_TONE_MAX_INDEX;
}
static inline int talkman_aec_tone_unpack(uint32_t reserved,int32_t *out_index){
 if((reserved&~TALKMAN_AEC_TONE_INDEX_MASK)!=TALKMAN_AEC_TONE_VALID_BIT)return 0;
 uint32_t idx=reserved&TALKMAN_AEC_TONE_INDEX_MASK;
 if(idx>TALKMAN_AEC_TONE_MAX_INDEX)return 0;
 if(out_index)*out_index=(int32_t)idx;
 return 1;
}
_Static_assert(sizeof(struct talkman_aec_limits)==48,"AEC actual limits v1");
_Static_assert(sizeof(struct talkman_aec_request)==128760,"AEC request v4/5");
_Static_assert(sizeof(struct talkman_aec_reply)==280,"AEC reply v1");
#endif
