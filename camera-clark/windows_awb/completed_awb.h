#ifndef TALKMAN_COMPLETED_AWB_H
#define TALKMAN_COMPLETED_AWB_H
#include <string.h>
#include "awb_protocol.h"
#define TALKMAN_AWB_COMPACT_MAGIC 0x31434257u
/* Full128596-byte request: same mathematical inputs; complete148-byte reply. */
#define TALKMAN_AWB_FULL_REQUEST_MAGIC 0x31464257u
struct talkman_awb_compact_query {uint32_t magic,version,sequence,frame;};
struct talkman_awb_compact_reply {
 uint32_t magic,version,sequence,frame,status,profile,grid_fnv,output_bytes;
 uint8_t original_output[113],padding[3];
};
_Static_assert(sizeof(struct talkman_awb_compact_query)==16,"compact WB query v1");
_Static_assert(sizeof(struct talkman_awb_compact_reply)==148,"complete compact WB v1");
/* This is the original solver's completed mathematical result for its input
 * statistics. It is not proof of delivery to the ISP or a sensor image. */
struct talkman_completed_awb {struct talkman_awb_compact_reply reply;int valid;};
static inline void talkman_completed_awb_reset(struct talkman_completed_awb *c){memset(c,0,sizeof(*c));}
static inline int talkman_completed_awb_record(struct talkman_completed_awb *c,unsigned profile,
 const struct talkman_awb_request *q,const struct talkman_awb_reply *r,const uint8_t *native){
 talkman_completed_awb_reset(c);
 if(!q||!r||!native||profile>1||r->status||q->magic!=TALKMAN_AWB_MAGIC||
    (q->version!=2&&q->version!=3&&q->version!=TALKMAN_AWB_FACE_VERSION)||!q->frame||!q->sequence||r->magic!=q->magic||
    r->sequence!=q->sequence||r->frame!=q->frame||native[112]>1)return 1;
 c->reply=(struct talkman_awb_compact_reply){.magic=TALKMAN_AWB_COMPACT_MAGIC,.version=1,
  .sequence=q->sequence,.frame=q->frame,.profile=profile,.grid_fnv=r->grid_fnv,.output_bytes=113};
 /* Preserve the legacy reply's two canonicalized undefined Kelvin padding
  * bytes, then copy the REAL additional skip flag from the original adapter. */
 memcpy(c->reply.original_output,r->original_output,112);c->reply.original_output[112]=native[112];c->valid=1;return 0;
}
static inline int talkman_completed_awb_get(const struct talkman_completed_awb *c,
 const struct talkman_awb_compact_query *q,struct talkman_awb_compact_reply *out){
 if(!out)return 1;memset(out,0,sizeof(*out));
 if(q){out->magic=q->magic;out->version=1;out->sequence=q->sequence;out->frame=q->frame;}out->status=1;
 if(!c||!q||q->magic!=TALKMAN_AWB_COMPACT_MAGIC||q->version!=1||!q->sequence||!q->frame||
    !c->valid||q->sequence!=c->reply.sequence||q->frame!=c->reply.frame)return 1;
 *out=c->reply;return 0;
}
#endif
