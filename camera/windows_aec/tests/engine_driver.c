/* Host (Unicorn) driver: the real original_aec_engine.h built for ARM32. Only used by antiband_unicorn.py. */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <android/log.h>
#include "../../windows_lsc/win_image.h"
#include "../../windows_lsc/front_owner_identity.h"
static int front_mode;
static uintptr_t tuning_iq;
void *pool_alloc(uint32_t type,uint32_t n,uint32_t tag);
void pool_free(void *p);
void *read_file(const char *path,size_t expected);
uint32_t fnv(const void *p,size_t n);
typedef uintptr_t (*f0)(void);
typedef uintptr_t (*f1)(uintptr_t);
typedef uintptr_t (*f3)(uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f4)(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f5)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f6)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
#define FN(t,a) ((t)((uintptr_t)(a)|1u))
static uintptr_t get_block(uintptr_t parser,uint32_t id){
 uintptr_t out=0,dict=*(uint32_t *)(parser+0x10);
 if(FN(f3,0x446b4c)(dict,id,(uintptr_t)&out))return 0;return out;
}
#ifdef TEST_TONE
#include "../original_tone_shadow.h"
static struct tone_shadow *shadow;
int drv_init(int front){front_mode=front;return 0;}
#else
#include "../../windows_awb/original_awb_engine.h"
#include "../original_aec_engine.h"

static struct original_aec_engine engine;

int drv_init(int front){
 front_mode=front;
 void *dcc=read_file(front?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc",front?1388471u:DCC_SIZE);
 uintptr_t wrapper=FN(f0,0x456c88)();if(!wrapper)return 1;
 uintptr_t parser=*(uint32_t *)(wrapper+4);
 if(FN(f4,0x49b348)(parser,(uintptr_t)dcc,front?1388471u:DCC_SIZE,0))return 2;
 tuning_iq=get_block(parser,6);return tuning_iq?0:3;
}

#endif
static struct talkman_aec_request request;
struct talkman_aec_reply reply_out;

/* Uniform scene: every BG cell mean `level`, BHIST single bin level/4 (same as the analysis probes). */
static void scene(struct talkman_awb_request *q,unsigned level10,unsigned us,unsigned ag,unsigned dg){
 struct talkman_awb_grid *g=&q->grid;
 g->h=64;g->v=48;g->region_w=64;g->region_h=64;g->pixels=4096;
 for(unsigned c=0;c<4;++c){g->maximum[c]=255;
  unsigned v=level10>255u?255u:level10;
  for(unsigned i=0;i<64*48;++i){g->count[c][i]=1000;g->sum[c][i]=1000u*v;}
  for(unsigned i=0;i<256;++i)q->histogram[c][i]=0;
  unsigned bin=(level10+2)/4;if(bin>255)bin=255;q->histogram[c][bin]=4672512;
 }
 q->exposure_us=us;q->analog_q8=ag;q->digital_q8=dg;
}

#ifndef TEST_TONE
/* stage 0: ordinary preview; still_limit!=0: still solver packet. Returns original_aec_frame status. */
int drv_frame(const struct talkman_aec_limits *limits,unsigned seq,unsigned level,unsigned us,unsigned ag,unsigned dg,
 unsigned locked,unsigned still_limit){
 struct talkman_aec_request *q=&request;
 memset(q,0,sizeof(*q));
 q->magic=TALKMAN_AEC_MAGIC;q->version=TALKMAN_AEC_VERSION;q->sequence=seq;q->profile=front_mode;
 q->epoch=1;q->start_us=1;q->queued_us=seq+1;q->limits=*limits;
 q->locked=locked&1;q->winlock=(locked>>1)&1;q->awb_locked=(locked>>2)&1;q->video=(locked>>3)&1;
 if(still_limit){q->limits.max_exposure_us=still_limit;q->tail_reserved=still_limit;}
 q->statistics.magic=TALKMAN_AWB_MAGIC;q->statistics.version=TALKMAN_AWB_VERSION;q->statistics.sequence=seq;
 q->statistics.frame=seq;q->statistics.preview_control=1;q->statistics.gain_cap_q8=talkman_wb_cap(1);
 scene(&q->statistics,level,us,ag,dg);
 memset(&reply_out,0,sizeof(reply_out));
 return original_aec_frame(&engine,q,&reply_out,0,0,0);
}
uintptr_t drv_settings(void){return engine.wb.settings;}
uintptr_t drv_config(void){return engine.config;}

#else
unsigned drv_tone(unsigned frame,unsigned level,unsigned row,unsigned version){
 struct talkman_aec_request *q=&request;
 memset(q,0,sizeof(*q));
 q->profile=front_mode;q->session=0x10000;q->epoch=1;q->version=version;
 q->program.version=2;q->program.coarse_lines=tone_axis[row].lines;
 q->statistics.frame=frame;
 scene(&q->statistics,level,10000,tone_axis[row].gain_q8,256);
 memset(&reply_out,0,sizeof(reply_out));
 original_tone_shadow_frame(&shadow,q,&reply_out);
 return reply_out.reserved;
}
uintptr_t drv_shadow(void){return (uintptr_t)shadow;}
#endif
