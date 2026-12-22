#ifndef TALKMAN_AF_MEASURE_CACHE_H
#define TALKMAN_AF_MEASURE_CACHE_H
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "original_histogram_protocol.h"
#define AF_MEASURE_SLOTS 8
struct af_measure_frame {
 uint32_t frame,identity;uint64_t received;
 struct original_histogram_request histogram;
};
struct af_measure_cache {
 uint32_t session,red,blue;uint64_t wb_received;
 unsigned next;
 struct af_measure_frame frames[AF_MEASURE_SLOTS];
};
static void af_measure_clear(struct af_measure_cache *s,uint32_t identity) {
 memset(s,0,sizeof(*s));s->session=identity&0xffff0000u;
}
static int af_measure_wb(struct af_measure_cache *s,uint32_t identity,const float gains[3],uint64_t time) {
 if(!s->session||s->session!=(identity&0xffff0000u)||!time)return 1;
 for(unsigned i=0;i<3;++i)if(!isfinite(gains[i])||gains[i]<.0625f||gains[i]>32.f)return 2;
 float red=256.f*gains[1]/gains[0],blue=256.f*gains[1]/gains[2];
 if(red<31.5f||red>=512.5f||blue<31.5f||blue>=512.5f)return 3;
 s->red=(unsigned)(red+.5f);s->blue=(unsigned)(blue+.5f);s->wb_received=time;return 0;
}
static int af_measure_hist(struct af_measure_cache *s,uint32_t identity,uint32_t frame,const void *parsed,uint32_t bytes,uint64_t time) {
 if(!s->session||s->session!=(identity&0xffff0000u)||!frame||!parsed||bytes!=0x10008u||
    !s->wb_received||time<s->wb_received||time-s->wb_received>500000u)return 1;
 uint32_t bins;memcpy(&bins,(const uint8_t *)parsed+0x10000,4);if(bins!=256)return 2;
 for(unsigned c=0;c<4;++c){
  uint64_t sum=0;const uint32_t *p=(const uint32_t *)((const uint8_t *)parsed+c*0x4000);
  for(unsigned i=0;i<256;++i){if(p[i]>0xfffffeu)return 3;sum+=p[i];}
  if(!sum||sum>5344u*3744u)return 4;
 }
 struct af_measure_frame *f=s->frames+s->next;
 f->frame=0;f->identity=identity;f->received=time;
 f->histogram.response_red=s->red;f->histogram.response_blue=s->blue;
 for(unsigned c=0;c<4;++c)memcpy(f->histogram.bins[c],(const uint8_t *)parsed+c*0x4000,1024);
 f->frame=frame;s->next=(s->next+1)%AF_MEASURE_SLOTS;return 0;
}
static const struct af_measure_frame *af_measure_find(const struct af_measure_cache *s,uint32_t frame,uint64_t time) {
 for(unsigned i=0;i<AF_MEASURE_SLOTS;++i){const struct af_measure_frame *f=s->frames+i;
  if(f->frame==frame&&(f->identity&0xffff0000u)==s->session&&f->received<=time&&time-f->received<=200000u)return f;
 }return NULL;
}
#endif
