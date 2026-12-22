#ifndef TALKMAN_AF_RGB_CACHE_H
#define TALKMAN_AF_RGB_CACHE_H
#include <string.h>
#include "af_rgb_protocol.h"
#define AF_RGB_SLOTS 8u
struct af_rgb_cache {uint32_t session,next;struct af_rgb_payload frames[AF_RGB_SLOTS];};
static inline void af_rgb_clear(struct af_rgb_cache *s,uint32_t identity){
 memset(s,0,sizeof(*s));s->session=identity&0xffff0000u;
}
static inline int af_rgb_store(struct af_rgb_cache *s,uint32_t identity,uint32_t frame,
 const struct talkman_awb_grid *g,uint64_t time){
 if(!s||!s->session||s->session!=(identity&0xffff0000u)||!frame||!time||!af_rgb_grid_valid(g))return 1;
 struct af_rgb_payload *p=&s->frames[s->next];p->frame=0;p->identity=identity;p->received_us=time;
 memcpy(&p->grid,g,sizeof(*g));p->reserved=0;p->frame=frame;s->next=(s->next+1)%AF_RGB_SLOTS;return 0;
}
static inline const struct af_rgb_payload *af_rgb_find(const struct af_rgb_cache *s,uint32_t frame,uint64_t now){
 if(!s||!frame)return NULL;
 for(unsigned i=0;i<AF_RGB_SLOTS;i++){
  const struct af_rgb_payload *p=s->frames+i;
  if(p->frame==frame&&(p->identity&0xffff0000u)==s->session&&p->received_us&&
     now>=p->received_us&&now-p->received_us<=AF_RGB_MAX_AGE_US)return p;
 }
 return NULL;
}
#endif
