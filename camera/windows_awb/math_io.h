#ifndef TALKMAN_MATH_IO_H
#define TALKMAN_MATH_IO_H

/* NOT 1:1 with Windows. The poll loop owns one channel per client and a
 * single private scratch buffer. Never wait for a frame after a hello. */
#include "../talkman_3a_io.h"
#include "../windows_aec/touch_roi.h"
#include "../windows_aec/micopt_frame.h"
#include "../windows_aec/fnf_stats.h"
#include "../windows_gamma/gamma_protocol.h"
#include "completed_awb.h"

union math_request {
 struct talkman_awb_request wb;
 struct talkman_aec_request ae;
 struct talkman_aec_touch_request touch;
 struct talkman_kelvin_request kelvin;
 struct talkman_gamma_query gamma;
 struct talkman_awb_compact_query compact;
 struct talkman_fnf_query fnf;
};
_Static_assert(sizeof(union math_request)==TALKMAN_3A_CAPACITY,"math slot ABI");

/* NOT 1:1 with Windows. Validate before normalizing touch into base/face,
 * for both raw seqpackets and shared slots. Never reinterpret v1..3. */
static inline int math_ae_packet(const union math_request *q,ssize_t n){
 return ((n==sizeof(q->ae)&&(q->ae.version==TALKMAN_AEC_VERSION||
                             q->ae.version==TALKMAN_AEC_FACE_VERSION))||
         (n==sizeof(q->touch)&&q->ae.version==TALKMAN_AEC_TOUCH_VERSION))&&
        (q->ae.magic==TALKMAN_AEC_MAGIC||q->ae.magic==TALKMAN_AEC_FRAME_MAGIC);
}

static inline ssize_t receive_math(struct talkman_shm *channel,int fd,union math_request *q){
 if(!channel->slot)return talkman_shm_receive(channel,fd,q,sizeof(*q));
 union {struct talkman_shm_msg msg;struct talkman_gamma_query query;} wire;
 ssize_t n=recv(fd,&wire,sizeof(wire),MSG_TRUNC);
 if(n<=0)return n;
 /* Follow-ups use the last solved sequence and never write the slot. */
 if(n==sizeof(wire.query)&&channel->sequence&&talkman_shm_match(channel,wire.query.sequence)&&
    (wire.query.magic==TALKMAN_GAMMA_MAGIC||wire.query.magic==TALKMAN_FNF_QUERY_MAGIC||
     wire.query.magic==TALKMAN_AWB_COMPACT_MAGIC)){
  memcpy(q,&wire.query,sizeof(wire.query));return n;
 }
 if(n!=sizeof(wire.msg)||!wire.msg.sequence||
    (channel->sequence&&(int32_t)(wire.msg.sequence-channel->sequence)<=0))return -1;
 n=talkman_shm_snapshot(channel,wire.msg,q,sizeof(*q));
 if(n==sizeof(q->wb)&&q->wb.sequence==channel->sequence&&
    (q->wb.magic==TALKMAN_AWB_MAGIC||q->wb.magic==TALKMAN_AWB_FULL_REQUEST_MAGIC||
     q->wb.magic==TALKMAN_GAMMA_MAGIC))return n;
 if(math_ae_packet(q,n)&&
    q->ae.sequence==channel->sequence&&q->ae.statistics.sequence==channel->sequence)return n;
 return -1;
}
static inline ssize_t send_math(struct talkman_shm *channel,int fd,uint32_t sequence,
 const void *reply,size_t bytes){
 if(channel->slot&&!talkman_shm_match(channel,sequence))return -1;
 return send(fd,reply,bytes,MSG_NOSIGNAL);
}
#endif
