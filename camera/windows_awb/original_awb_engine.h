#ifndef TALKMAN_ORIGINAL_AWB_ENGINE_H
#define TALKMAN_ORIGINAL_AWB_ENGINE_H
#include <sys/system_properties.h>
#include "awb_protocol.h"
#include "wb_cap.h"
#include "flash_input.h"
#include "startup_wb.h"
#include "../windows_aec/front_face.h"
#include "../windows_lsc/talkman_nvm_check.h"
/* Unmodified original AWB adapter/normalizers with actual owner NVM. Scope is
 * fixed64x48 Bayer8 AUTO, original preset modes1..5 and protocol3
 * Kelvin mode6, ordinary preview controls. E7 flash uses a separate paired AUTO request. No arbitrary sensor profile
 * or applied-frame claim.
 */
struct original_awb_engine {uintptr_t tuning,adapter,statistics,settings;int re16_controls, startup_no_iir, standalone_face, facemap, exposure_flag;struct flash_reference *flash;};
typedef uintptr_t (*awb_f8)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
/* Face weight maps, default on; "0" restores the earlier port behaviour. Read once per session. */
static int original_facemap_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.facemap",value);
 return !(value[0]=='0'&&!value[1]);
}
/* C25: Windows CStatistics::Set 0x4923f0 compares each frame's exposure with the previous one (0x492a50)
 * and clears the change flag when nothing moved, so AWB skips more frames once AE settles. Without this
 * the flag keeps its constructor value 1. Off by default. Read once per session. */
static int original_exposure_flag_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.vendor.camera.talkman.re16.winawbskip",value)==1&&value[0]=='1';
}
static void original_awb_exposure_change(uintptr_t s,uint32_t us,uint32_t analog,uint32_t digital){
 /* The new record starts 4 bytes in. Fields this port does not supply stay as they were. */
 uint32_t next[12]={0};
 memcpy(next+1,(const void *)(s+0x48),0x28);
 next[1]=us;next[2]=analog;next[3]=digital;
 FN(f4,0x492a50)(s,s+0x48,(uintptr_t)next,s+0x9c8);
 uint32_t *steady=(uint32_t *)(s+0xa18);
 *steady=*(uint8_t *)(s+0x9c8)?0:*steady+1;
}
static int original_awb_reset(struct original_awb_engine *e){
 /* Tuning can survive a failed construct without settings or statistics. */
 if(!e->tuning||!e->settings||!e->statistics)return 1;
 if(e->adapter){FN(f1,0x497354)(e->adapter);pool_free((void *)e->adapter);e->adapter=0;}
 uint32_t cfg[16]={0};((uint16_t *)cfg)[6]=64;((uint16_t *)cfg)[7]=48;uintptr_t t=e->tuning;
 e->adapter=FN(f6,0x497048)(t+0x9c,t+0x2f4,t+0x30c,t+0x4f8,t+0x500,(uintptr_t)cfg);
 e->standalone_face=0;
 memset((void *)e->settings,0,0x3ac);FN(f1,0x48c71c)(e->settings);
 /* The statistics object outlives the session: an empty ROI list frees its face state. */
 FN(f4,0x494d84)(e->statistics,0,0,e->settings+0x334);
 e->facemap=original_facemap_enabled();
 e->exposure_flag=original_exposure_flag_enabled();
 if(e->exposure_flag)*(uint32_t *)(e->statistics+0x48)=0; /* the first frame of a session is a change */
 else *(uint8_t *)(e->statistics+0x9c8)=1;
 return e->adapter?0:1;
}
static int original_awb_construct(struct original_awb_engine *e){
 size_t n=0,dn=front_mode?FRONT_DCC_SIZE:DCC_SIZE;
 /* This phone's own NVM: structural validation (talkman_nvm_check.h). */
 void *nvm=talkman_nvm_load(front_mode?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":"/data/vendor/camera/windows-owner-parsed-nvm.bin",front_mode,&n,NULL,NULL);
 void *dcc=read_file(front_mode?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc",dn);
 if(!nvm||!dcc||fnv(dcc,dn)!=(front_mode?FRONT_DCC_FNV:DCC_FNV))return 1;
 uintptr_t w=FN(f0,0x456c88)();if(!w)return 2;uintptr_t parser=*(uintptr_t *)(w+4);
 if(FN(f4,0x49b348)(parser,(uintptr_t)dcc,dn,0))return 3;
 uintptr_t t=FN(f5,0x482848)(get_block(parser,6),get_block(parser,0x21),(uintptr_t)nvm,0,0);if(!t)return 4;
 uint32_t cfg[16]={0};((uint16_t *)cfg)[6]=64;((uint16_t *)cfg)[7]=48;
 e->tuning=t;e->adapter=FN(f6,0x497048)(t+0x9c,t+0x2f4,t+0x30c,t+0x4f8,t+0x500,(uintptr_t)cfg);
 e->statistics=FN(f0,0x490ab4)();e->settings=(uintptr_t)calloc(1,0x3ac);
 if(!e->adapter||!e->statistics||!e->settings)return 5;
 FN(f1,0x48c71c)(e->settings);e->facemap=original_facemap_enabled();
 e->exposure_flag=original_exposure_flag_enabled();return 0;
}
static int original_awb_statistics(struct original_awb_engine *e,const struct talkman_awb_request *q){
 const struct talkman_awb_grid *g=&q->grid;
 struct talkman_windows_face_roi face={0};
 const int face_request=q->version==TALKMAN_AWB_FACE_VERSION;
 if(q->magic!=TALKMAN_AWB_MAGIC||!q->frame||q->windows_mode>6||
   (face_request?!talkman_awb_face_input(q,&face):q->reserved||
      (q->windows_mode==6?(q->version!=3||q->kelvin<2000||q->kelvin>10000):
                           (q->version!=TALKMAN_AWB_VERSION||q->kelvin!=0)))||
   !q->exposure_us||q->exposure_us>32000000u||q->analog_q8<256||q->analog_q8>(front_mode?4096u:2048u)||q->digital_q8<256||q->digital_q8>65535||
   q->preview_control>1||!talkman_wb_cap_valid(q->gain_cap_q8))return 1;
 uint64_t effective=(uint64_t)q->exposure_us*q->analog_q8*q->digital_q8/65536u;if(!effective||effective>0x7fffffffu)return 2;
 if(g->h!=64||g->v!=48||g->region_h<2||g->region_h>256||g->region_w<2||g->region_w>256||
    (g->region_h&1)||(g->region_w&1)||g->pixels!=g->region_h*g->region_w)return 3;
 for(unsigned c=0;c<4;++c){
  if(!g->maximum[c]||g->maximum[c]>255)return 4;
  uint64_t hist_sum=0;
  for(unsigned i=0;i<256;++i){if(q->histogram[c][i]>0xfffffeu)return 5;hist_sum+=q->histogram[c][i];}
  if(!hist_sum||hist_sum>5344u*3744u)return 6;
  for(unsigned i=0;i<g->h*g->v;++i)if(g->count[c][i]>g->pixels/4||g->sum[c][i]>g->count[c][i]*255u)return 7;
 }
 uint32_t descriptor[0xc0/4]={0};descriptor[8/4]=1;descriptor[0x38/4]=1;descriptor[0x3c/4]=8;
 descriptor[0x68/4]=1;descriptor[0x6c/4]=2;
 uint16_t *dimensions=(void *)((uint8_t *)descriptor+0x70);dimensions[0]=g->h;dimensions[1]=g->v;dimensions[2]=g->region_w;dimensions[3]=g->region_h;
 const unsigned slots[4]={0x40,0x50,0x48,0x4c},hist_slots[4]={0x9c,0xac,0xa4,0xa8};
 for(unsigned c=0;c<4;++c){descriptor[slots[c]/4]=(uintptr_t)g->sum[c];descriptor[(slots[c]+20)/4]=(uintptr_t)g->count[c];descriptor[hist_slots[c]/4]=(uintptr_t)q->histogram[c];}
 descriptor[0x94/4]=1;descriptor[0x98/4]=256;descriptor[0xb0/4]=1;
 uintptr_t s=e->statistics;
 FN(f3,0x493368)(s,(uintptr_t)descriptor,0); /* void; r0 is scratch */
 if(FN(f3,0x493a2c)(s,(uintptr_t)descriptor,0)!=1)return 8;
 if(e->exposure_flag)original_awb_exposure_change(s,q->exposure_us,q->analog_q8,q->digital_q8);
 *(uint32_t *)(s+0x48)=q->exposure_us;*(uint32_t *)(s+0x4c)=q->analog_q8;*(uint32_t *)(s+0x50)=q->digital_q8;
 return 0;
}
/* Statistics must have been validated and normalized before solving. */
static int original_awb_solve(struct original_awb_engine *e,const struct talkman_awb_request *q,struct talkman_awb_reply *r,uintptr_t run_controls){
 const struct talkman_awb_grid *g=&q->grid;uintptr_t s=e->statistics;
 /* 0x4977b8 reads only exposure[0]. A zero selects the aperture table
  * installed by 0x497af0 from the profile's tuning, with 2.2 as fallback.
  * Mode 1 disables skipping without relying on the unbound skip/reset
  * metadata at input+0x13c/+0x140. During front AUTO startup, let the
  * first useful BG replace the dark startup estimate immediately. */
 uint32_t exposure[2]={0,0},controls[4]={q->preview_control,0,0,0};
 if(e->re16_controls){controls[0]=0;controls[1]=1;}
 talkman_awb_start_controls(e->startup_no_iir,controls);
 struct talkman_windows_face_roi face={0};
 const int face_active=talkman_awb_face_input(q,&face);
 if(face_active||e->standalone_face){
  /* 0x4977b8 calls 0x499478 with TRoi pointer/count at mode+8/+12. */
  *(uintptr_t *)(e->settings+0xb4)=face_active?(uintptr_t)&face:0;
  *(uint32_t *)(e->settings+0xb8)=face_active;
  if(!face_active)FN(f3,0x499478)(e->adapter,UINT32_MAX,0);
 }
 /* CNips3A::Run3A 0x452100 calls this on every frame, before the AWB (0x4942ac)
  * and AEC (0x494104) input builders: face weight maps and per-face means from
  * the AWB ROI list, mapped through the settings margins TRoi at +0x334. The
  * statistics object copies the ROI values; it keeps no pointer to the list. */
 if(e->facemap)FN(f4,0x494d84)(s,*(uint32_t *)(e->settings+0xb4),*(uint32_t *)(e->settings+0xb8),e->settings+0x334);
 uintptr_t input=FN(f1,0x4942ac)(s);
 /* Original settings ABI: AWB mode at+ac, Kelvin at+b0. Modes1..5
  * execute the original factory preset responses. Mode6 original
  * Kelvin interpolation uses protocol3; only proven padding is canonicalized.
  * AUTO0 remains identical to protocol1. */
 *(uint32_t *)(e->settings+0xac)=q->windows_mode;*(uint32_t *)(e->settings+0xb0)=q->windows_mode==6?q->kelvin:0;
 /* Isolate the borrowed no-flash buffers from CStatistics ownership. */
 uint32_t paired[0x148/4];
 if(e->flash){
  memcpy(paired,(void *)input,sizeof(paired));
  flash_bind(e->flash,paired,(void *)e->adapter,e->flash->mix);
  input=(uintptr_t)paired;
  controls[0]=1;controls[1]=1; /* independent decision, no IIR or skip */
 }
 if(q->gain_cap_q8==TALKMAN_WB_MSM8992_Q8){
  static unsigned reports;
  if(reports++<12||reports%240==0)
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAWB",
    "RE16_WB_CAP profile=%d frame=%u platform=msm8992 capQ8=%u flash=%d",
    front_mode,q->frame,q->gain_cap_q8,e->flash!=NULL);
 }
 FN(awb_f8,0x4977b8)(e->adapter,input,e->settings+0xac,(uintptr_t)exposure,run_controls?run_controls:(uintptr_t)controls,e->tuning+0x9c,e->tuning+0x2f4,q->gain_cap_q8);
 if(face_active){
  *(uintptr_t *)(e->settings+0xb4)=0;
  *(uint32_t *)(e->settings+0xb8)=0;
 }
 e->standalone_face=face_active;
 memcpy(r->original_output,(const void *)(e->adapter+8),sizeof(r->original_output));
 /* Original496768 leaves local result5a/5b as padding;499524 copies it
  * to reply94/95. Do not export unrelated stack bytes for mode6. All110
  * defined bytes are independently compared with the original PE. */
 if(q->windows_mode==6){r->original_output[94]=0;r->original_output[95]=0;}
 uint32_t hash=2166136261u;
 for(unsigned c=0;c<4;++c){unsigned off=c==3?0x138:0x110+c*4;const uint8_t *p=*(const uint8_t **)(s+off);for(unsigned i=0;i<g->h*g->v;++i)hash=(hash^p[i])*16777619u;}
 r->grid_fnv=hash;return 0;
}
static int original_awb_frame(struct original_awb_engine *e,const struct talkman_awb_request *q,struct talkman_awb_reply *r){
 int status=original_awb_statistics(e,q);
 return status?status:original_awb_solve(e,q,r,0);
}
#endif
