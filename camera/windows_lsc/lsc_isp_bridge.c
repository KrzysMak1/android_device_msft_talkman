#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include "../windows_aec/start_policy.h"
#include <android/log.h>
#include "lsc_client.h"
#include "lsc_live_pair.h"
#include "lsc_patch_layout.h"
#include "../windows_aec/front_start.h"
#include "../windows_aec/rear_start.h"
#include "../windows_awb/applied_wb.h"
#include "../windows_arc/talkman_arc_win1to1.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsLSC",__VA_ARGS__)
typedef int (*update_fn)(void *,void *);
typedef void (*pack_fn)(const float *,void *);
typedef void (*scale_fn)(const float *,float *,int,int,int,int,int,int,int);
struct state {
 const void *context;void *private_state;
 uint32_t fingerprint;
 float awb_gains[3];
 int awb_valid,original_cct_valid;uint32_t original_cct;float original_lux;
 uint64_t original_lux_source_us,startup_registered_us;
 uint32_t original_lux_gain_q8,original_lux_frame,awb_result_mode;
 uint64_t temporal_stream;
 uint64_t wb_epoch;
 int schedule;
 int programmed_lux;
 unsigned reports;
 uint32_t last_programmed_gain;
 int metadata_valid;
 unsigned metadata_reports;
 uint32_t metadata_cct,metadata_gain;
 float metadata[4*221];
};
static struct state slots[8];
static uint64_t last_temporal_stream;
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
static int prop(const char *name) {
 char value[PROP_VALUE_MAX]={0};__system_property_get(name,value);
 return value[0]=='1'&&!value[1];
}
static uint64_t monotonic_us(void) {
 struct timespec time;
 if(clock_gettime(CLOCK_MONOTONIC,&time))return 0;
 return (uint64_t)time.tv_sec*1000000u+(uint64_t)time.tv_nsec/1000u;
}
static int live_lux(const struct state *s) {
 return s->original_cct_valid&&talkman_lsc_pair_fresh(
     prop("persist.vendor.camera.talkman.re16.lsclux"),s->original_lux_gain_q8,
     s->original_lux_source_us,monotonic_us());
}
static uint32_t measured_gain_q8(unsigned sensor,int *windows_used) {
 if(windows_used)*windows_used=0;
 void *handle=dlopen(sensor?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!handle)return 0;
 if(prop("persist.camera.talkman.winlscgain")) {
  uint64_t (*components)(void)=dlsym(handle,sensor?"talkman_ducati_components_q8":"talkman_sensor_components_q8");
  uint64_t pair=components?components():0;
  uint32_t analog=pair>>32,digital=(uint32_t)pair;
  if(analog>=256&&analog<=2048&&digital>=256&&digital<=(sensor?511u:UINT16_MAX)) {
   /* Windows LSC adapter 0x49f978 multiplies the integer Q8 components. */
   uint32_t gain=(analog*digital)>>8;
   if(gain<=255*256) {
    if(windows_used)*windows_used=1;
    dlclose(handle);
    return gain;
   }
  }
 }
 uint32_t (*get)(void)=dlsym(handle,sensor?"talkman_ducati_gain_q8":"talkman_sensor_gain_q8");
 uint32_t gain=get?get():0;dlclose(handle);return gain;
}
static uint32_t fnv(const void *data,unsigned length) {
 const uint8_t *p=data;uint32_t h=2166136261u;
 for(unsigned i=0;i<length;++i)h=(h^p[i])*16777619u;
 return h;
}
static struct state *find_context(const void *ctx) {
 for(unsigned i=0;i<8;++i)if(slots[i].context==ctx)return slots+i;
 return NULL;
}
__attribute__((visibility("default")))
void talkman_lsc_register(void *ctx,const void *chromatix_ptr) {
 if(ctx&&chromatix_ptr) {
  const uint8_t *chromatix=chromatix_ptr;
  if(chromatix) {
   uint32_t fingerprint=fnv(chromatix+0x4080,0x104);
   pthread_mutex_lock(&guard);
   struct state *s=find_context(ctx);
   if(!s)for(unsigned i=0;i<8;++i)if(!slots[i].context){s=slots+i;break;}
   if(s) {
    memset(s,0,sizeof(*s));
    s->context=ctx;s->private_state=*(void **)((uint8_t *)ctx+0x312c);
    const uint64_t observed=monotonic_us();
    if(observed>last_temporal_stream)last_temporal_stream=observed-1;
    s->temporal_stream=++last_temporal_stream;
    s->schedule=prop("persist.vendor.camera.talkman.re16.lscsched");
    s->fingerprint=fingerprint;s->awb_valid=0;s->reports=0;
    const int front=fingerprint==0xcb872a85||fingerprint==0xa0973fbe;
    if(talkman_legacy_start(front))
     s->startup_registered_us=monotonic_us();
   }
   pthread_mutex_unlock(&guard);
  }
 }
}
__attribute__((visibility("default")))
int talkman_lsc_chromatix(void *ctx,void *data,update_fn original) {
 if(ctx&&data)talkman_lsc_register(ctx,*(const void *const *)data);
 return original(ctx,data);
}
__attribute__((visibility("default")))
int talkman_lsc_awb(void *ctx,void *data,update_fn original) {
 int result=original(ctx,data);
 if(result&&ctx&&data) {
  float gains[3];memcpy(gains,(uint8_t *)data+8,sizeof(gains));
  int valid=1;for(unsigned i=0;i<3;++i)if(!isfinite(gains[i])||gains[i]<.0625f||gains[i]>32.f)valid=0;
  pthread_mutex_lock(&guard);struct state *s=find_context(ctx);uint32_t fp=s?s->fingerprint:0;uint64_t stream=s?s->temporal_stream:0;pthread_mutex_unlock(&guard);
  unsigned front=fp==0xcb872a85||fp==0xa0973fbe;uint32_t cct;memcpy(&cct,(uint8_t *)data+20,4);
  struct talkman_applied_wb applied={0};int direct=valid&&!talkman_awb_applied_lookup(front,0,gains,cct,&applied)&&applied.version==1&&cct>=1000&&cct<=20000;
  float applied_lux=-1.0f;uint64_t lux_source_us=0,wb_epoch=0;uint32_t lux_gain_q8=0,lux_frame=0,awb_result_mode=0;
  if(direct&&prop("persist.vendor.camera.talkman.re16.lsclux")){
   struct talkman_applied_wb_full full;
   /* Require the completed, unskipped AWB result in the current epoch.
    * The native event supplies RGB/CCT, so the join is still by those values. */
   if(!talkman_awb_applied_full_lookup(front,applied.session,applied.frame,gains,cct,&full)&&
      !memcmp(full.original_output,applied.original_output,sizeof(applied.original_output))&&
      full.original_output[112]==0&&full.lsc_gain_q8){
    memcpy(&applied_lux,full.original_output+0x48,sizeof(applied_lux));
    if(isfinite(applied_lux)&&applied_lux>=0.0f){
     lux_source_us=full.source_us;lux_gain_q8=full.lsc_gain_q8;lux_frame=full.frame;
     memcpy(&awb_result_mode,full.original_output+0x40,sizeof(awb_result_mode));
     if(!full.windows_mode)wb_epoch=full.epoch;
    }
   }
  }
  pthread_mutex_lock(&guard);s=find_context(ctx);
  int supported=0;
  if(s&&stream&&s->temporal_stream==stream)s->wb_epoch=wb_epoch;
  /* Some manual-AE updates contain no AWB measurement (three zeroes).
   * Preserve the last measured WB until a new valid measurement arrives.
   * Chromatix registration resets the cache for a new sensor session.
   */
  if(s&&stream&&s->temporal_stream==stream){if(valid){memcpy(s->awb_gains,gains,sizeof(gains));s->awb_valid=1;s->original_cct_valid=direct;s->original_cct=direct?cct:0;s->original_lux_source_us=lux_source_us;s->original_lux=applied_lux;s->original_lux_gain_q8=lux_gain_q8;s->original_lux_frame=lux_frame;s->awb_result_mode=awb_result_mode;}supported=s->fingerprint==0x352a339e||s->fingerprint==0x519d04c0||((s->fingerprint==0xcb872a85||s->fingerprint==0xa0973fbe)&&prop("persist.camera.talkman.winfrontlsc"));}
  pthread_mutex_unlock(&guard);
  if(supported&&valid&&prop("persist.camera.talkman.winlsc")) {
   pthread_mutex_lock((pthread_mutex_t *)((uint8_t *)ctx+0x10));
   *(uint32_t *)((uint8_t *)ctx+0x48)=1;
   pthread_mutex_unlock((pthread_mutex_t *)((uint8_t *)ctx+0x10));
  }
 }
 return result;
}
__attribute__((visibility("default")))
void talkman_lsc_destroy(void *ctx,void *unused,void (*original)(void *)) {
 (void)unused;
 pthread_mutex_lock(&guard);struct state *s=find_context(ctx);
 if(s)memset(s,0,sizeof(*s));
 pthread_mutex_unlock(&guard);
 original(ctx);
}
__attribute__((visibility("default")))
void talkman_lsc_publish_metadata(void *ctx,void *data) {
 if(!ctx||!data||!prop("persist.camera.talkman.winlsc")||
    !prop("persist.camera.talkman.windowsgeometry")||
    !*(uint32_t *)((uint8_t *)ctx+0x50)||*(uint32_t *)((uint8_t *)ctx+0x3128))return;
 uint8_t *output=*(uint8_t **)((uint8_t *)data+4);
 uint8_t *frame=output?*(uint8_t **)(output+0x18):NULL;if(!frame)return;
 pthread_mutex_lock(&guard);struct state *s=find_context(ctx);
 if(s&&s->metadata_valid&&s->private_state&&!*(uint32_t *)((uint8_t *)s->private_state+4)&&
    ((s->fingerprint!=0xcb872a85&&s->fingerprint!=0xa0973fbe)||prop("persist.camera.talkman.winfrontlsc"))) {
  /* Native ISP44 frame metadata ABI, independently verified in the original
   * trigger at2f72..2fc2. The public map spans the full RAW active array,
   * irrespective of preview binning, wide crops or digital zoom. Original
   * Windows crop math supplies the front module's four-pixel border.
   */
  float *map=(float *)(frame+0x4a08);
  unsigned even_gr=*(uint32_t *)((uint8_t *)s->private_state+0xee0c)!=0;
  for(unsigned i=0;i<221;++i){map[i*4]=s->metadata[i];map[i*4+1]=s->metadata[(even_gr?1:3)*221+i];map[i*4+2]=s->metadata[(even_gr?3:1)*221+i];map[i*4+3]=s->metadata[2*221+i];}
  if(s->metadata_reports<8||prop("persist.camera.talkman.lscdiag")){
   unsigned front=s->fingerprint==0xcb872a85||s->fingerprint==0xa0973fbe;
   LOG("PUBLISHED_STOCK_LSC sensor=%u mapFnv=%08x cct=%u gainQ8=%u fullRaw=%ux%u",front,fnv(map,4*221*sizeof(float)),s->metadata_cct,s->metadata_gain,front?2592:5344,front?1944:3744);
  }
  ++s->metadata_reports;
 }
 pthread_mutex_unlock(&guard);
}
__attribute__((visibility("default")))
int talkman_lsc_trigger(void *ctx,void *data,update_fn original) {
 int changed=0;
 if(ctx&&prop("persist.camera.talkman.winlsc")) {
  pthread_mutex_lock(&guard);struct state *s=find_context(ctx);
  uint32_t fingerprint=s?s->fingerprint:0;
  const int native_gain=s&&talkman_lsc_start_native_gain(s->startup_registered_us,monotonic_us(),
                                                         s->original_cct_valid);
  pthread_mutex_unlock(&guard);
  int front=fingerprint==0xcb872a85||fingerprint==0xa0973fbe;
  uint32_t gain=native_gain?0:measured_gain_q8(front,NULL);
  pthread_mutex_lock(&guard);s=find_context(ctx);
  if(s&&(fingerprint==0x352a339e||fingerprint==0x519d04c0||(front&&prop("persist.camera.talkman.winfrontlsc")))&&gain>=256&&gain!=s->last_programmed_gain) {
   s->last_programmed_gain=gain;changed=1;
  }
  if(s&&s->programmed_lux&&!live_lux(s))changed=1;
  pthread_mutex_unlock(&guard);
 }
 if(changed) {
  pthread_mutex_lock((pthread_mutex_t *)((uint8_t *)ctx+0x10));
  *(uint32_t *)((uint8_t *)ctx+0x48)=1;
  pthread_mutex_unlock((pthread_mutex_t *)((uint8_t *)ctx+0x10));
 }
 int result=original(ctx,data);
 if(result)talkman_lsc_publish_metadata(ctx,data);
 return result;
}
/* WinCore 0x458f10, ordinary stage 0. An unskipped AWB result clears
 * config+0x90 (0x4523ae), hence results+0xbf0 is zero (0x452b6a,
 * 0x442eae). Six runs then up to twenty skips. NOT 1:1 with Windows.
 * Count AWB frames instead of packs and restart on any changed input. */
struct lsc_schedule {
 uint64_t stream,epoch;
 uint32_t frame,runs,skips;
 struct lsc_request input;
 struct lsc_reply hw,meta;
};
static struct lsc_schedule schedules[2];
static pthread_mutex_t schedule_lock[2]={PTHREAD_MUTEX_INITIALIZER,PTHREAD_MUTEX_INITIALIZER};

static int temporal_pair(unsigned front,const struct state *s,const struct lsc_request *request,
 struct lsc_reply *hw,struct lsc_reply *meta) {
 struct lsc_temporal_request filtered={.base=*request,.awb_result_mode=s->awb_result_mode,
     .stream=s->temporal_stream};
 if(!s->schedule)
  return talkman_lsc_temporal_query(front,&filtered,hw,0)||
         talkman_lsc_temporal_query(front,&filtered,meta,1);
 struct lsc_schedule *p=schedules+front;
 pthread_mutex_lock(schedule_lock+front);
 const uint32_t frame=s->original_lux_frame;
 int automatic=s->wb_epoch&&frame;
 if(!automatic||p->stream!=s->temporal_stream||p->epoch!=s->wb_epoch||
    (int32_t)(frame-p->frame)<0||memcmp(&p->input,request,sizeof(*request)))
  p->runs=0;
 if(p->runs&&(frame==p->frame||(p->runs>=6&&p->skips<20))){
  if(frame!=p->frame)++p->skips;
  p->frame=frame;
  *hw=p->hw;*meta=p->meta;
  pthread_mutex_unlock(schedule_lock+front);
  return 0;
 }
 /* 0x442f4c -> 0x459132 supplies the 3A stage to 0x4d579c.
  * 0x45911a stores a separate argument (result view +0x704). Assume stage 0
  * only for the paired, automatic, non-flash route. */
 if(automatic)filtered.awb_result_mode=0;
 int failed=talkman_lsc_temporal_query(front,&filtered,hw,0)||
            talkman_lsc_temporal_query(front,&filtered,meta,1);
 if(!failed)for(unsigned i=0;i<4*221;++i)if(meta->gains[i]<1.f)automatic=0;
 if(failed||!automatic)p->runs=0;
 else {
  p->stream=s->temporal_stream;p->epoch=s->wb_epoch;p->frame=frame;
  p->input=*request;p->hw=*hw;p->meta=*meta;
  p->skips=0;if(p->runs<6)++p->runs;
 }
 pthread_mutex_unlock(schedule_lock+front);
 return failed;
}
__attribute__((visibility("default")))
void talkman_lsc_pack(const float *native,void *command,pack_fn original) {
 if(!native||!command){original(native,command);return;}
 const uint8_t *private_state=(const uint8_t *)command-8;
 struct state snapshot={0};
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;++i)if(slots[i].private_state==private_state) {
  snapshot=slots[i];slots[i].metadata_valid=0;if(slots[i].reports<32)++slots[i].reports;break;
 }
 pthread_mutex_unlock(&guard);
 int front=snapshot.fingerprint==0xcb872a85||snapshot.fingerprint==0xa0973fbe;
 if(!snapshot.context||(!front&&snapshot.fingerprint!=0x352a339e&&snapshot.fingerprint!=0x519d04c0)) {
  original(native,command);return;
 }
 const uint32_t *g=(const uint32_t *)(private_state+0x2b9c);
 uint32_t full_w=g[0],full_h=g[1],out_w=g[2],out_h=g[3],x=g[4],y=g[5],scale=g[6];
 if(prop("persist.camera.talkman.lscdiag")&&snapshot.reports<8)
  LOG("Native geometry fp=%08x full=%ux%u out=%ux%u offset=%u/%u scale=%u flash=%u awb=%d gain=%f",
      snapshot.fingerprint,full_w,full_h,out_w,out_h,x,y,scale,
      *(const uint32_t *)(private_state+4),snapshot.awb_valid,*(const float *)(private_state+0xc4e0));
 if(!prop("persist.camera.talkman.winlsc")||!prop("persist.camera.talkman.windowsgeometry")||
    !snapshot.awb_valid||*(const uint32_t *)(private_state+4)!=0||
    *(const uint32_t *)((const uint8_t *)snapshot.context+0x3128)!=0) {
  original(native,command);return;
 }
 /* The legacy sensor module calls its first mode "full sensor". The stock
  * calibration reference is wider: Windows ff02 is X176..5167 inside ff00.
  * Translate only these proven register windows, not arbitrary aspect ratios.
  */
 if(front) {
  /* Legacy Camera1 reports its selected preview mode as "full sensor";
   * native Camera2 instead reports the unbinned mode. Both must resolve to
   * the same real 2600x1952 calibration reference below.
   */
  if(!prop("persist.camera.talkman.winfrontlsc")||
     !((full_w==2592&&full_h==1944)||(full_w==out_w&&full_h==out_h))||x||y){original(native,command);return;}
  /* Exact physical windows from the original 0A214000 mode register programs.
   * Its calibration includes the four-pixel border outside each side of the
   * public RAW image. Binned modes read the same physical region at2x.
   */
  if(out_w==2592&&(out_h==1944||out_h==1456)){x=4;y=out_h==1944?4:248;scale=1;}
  else if(out_w==1296&&(out_h==972||out_h==728)){x=4;y=out_h==972?4:248;scale=2;}
  else {original(native,command);return;}
  full_w=2600;full_h=1952;
 } else {
  if((full_w!=4992&&full_w!=5344)||full_h!=3744||scale!=1){original(native,command);return;}
  if(out_w==4992&&out_h==3744&&(x==0||x==176)&&y==0)x=176;
  else if(out_w==5344&&out_h==3008&&x==0&&(y==0||y==368))y=368;
  else if(!(out_w==5344&&out_h==3744&&x==0&&y==0)){original(native,command);return;}
  full_w=5344;
 }
 uint32_t config=*(const uint32_t *)((uint8_t *)command+0x708);
 if(((config>>18)&63)+2!=17||((config>>24)&63)+2!=13){original(native,command);return;}
 float gain=*(const float *)(private_state+0xc4e0);
 int windows_gain=0;
 const int native_gain=talkman_lsc_start_native_gain(snapshot.startup_registered_us,monotonic_us(),
                                                     snapshot.original_cct_valid);
 uint32_t actual_gain=native_gain?0:measured_gain_q8(front,&windows_gain);
 if(actual_gain>=256&&actual_gain<=65535)gain=actual_gain/256.f;
 float rr=256.f*snapshot.awb_gains[1]/snapshot.awb_gains[0];
 float bb=256.f*snapshot.awb_gains[1]/snapshot.awb_gains[2];
 if(!isfinite(gain)||gain<1.f||gain>255.f||(!snapshot.original_cct_valid&&(rr<31.5f||rr>=512.5f||bb<31.5f||bb>=512.5f))){original(native,command);return;}
 struct lsc_request request={LSC_MAGIC,0,(unsigned)(rr+.5f),(unsigned)(bb+.5f),(unsigned)(gain*256.f+.5f)};
 int use_lux=0;float sent_lux=-1.0f;
 if(snapshot.original_cct_valid){
  request.magic=LSC_ORIGINAL_CCT_MAGIC;request.red_q8=snapshot.original_cct;request.blue_q8=0;
  if(live_lux(&snapshot)){
   request.magic=LSC_ORIGINAL_CCT_LUX_MAGIC;
   memcpy(&request.blue_q8,&snapshot.original_lux,sizeof(request.blue_q8));
   request.gain_q8=snapshot.original_lux_gain_q8;
   use_lux=1;sent_lux=snapshot.original_lux;
  }
 }
 struct lsc_reply reply,metadata_reply;
 int temporal=use_lux&&snapshot.temporal_stream&&prop("persist.vendor.camera.talkman.re16.lsciir");
 if(!temporal&&snapshot.schedule){
  pthread_mutex_lock(schedule_lock+front);
  schedules[front].runs=0;
  pthread_mutex_unlock(schedule_lock+front);
 }
 if(temporal&&temporal_pair(front,&snapshot,&request,&reply,&metadata_reply))temporal=0;
 if(!temporal&&(talkman_lsc_query_sensor(front,&request,&reply)||
    talkman_lsc_metadata_query(front,&request,&metadata_reply))){original(native,command);return;}
 for(unsigned i=0;i<4*221;++i)if(metadata_reply.gains[i]<1.f){original(native,command);return;}
 Dl_info info;
 if(!dladdr((void *)original,&info)||!info.dli_fbase){original(native,command);return;}
 scale_fn scale_table=(scale_fn)((uintptr_t)info.dli_fbase+TALKMAN_LSC_SCALE_OFFSET+1);
 float hardware[4*221];
 for(unsigned c=0;c<4;++c)
  scale_table(reply.gains+c*221,hardware+c*221,full_w,full_h,out_w,out_h,x,y,scale);
 for(unsigned i=0;i<4*221;++i)if(!isfinite(hardware[i])||hardware[i]<.5f||hardware[i]>8.1f){original(native,command);return;}
 original(hardware,command);
 pthread_mutex_lock(&guard);struct state *s=find_context(snapshot.context);
 const int accepted=s&&s->private_state==private_state&&s->temporal_stream==snapshot.temporal_stream;
 if(accepted){memcpy(s->metadata,metadata_reply.gains,sizeof(s->metadata));s->metadata_cct=metadata_reply.cct;s->metadata_gain=request.gain_q8;s->metadata_valid=1;s->programmed_lux=use_lux;}
 pthread_mutex_unlock(&guard);
 if(accepted&&prop(ARC_WIN1TO1_PROP)){
  static int live_fds[2]={-1,-1};
  static pthread_mutex_t live_lock=PTHREAD_MUTEX_INITIALIZER;
  struct talkman_win_lsc_live rec;
  memset(&rec,0,sizeof(rec));
  rec.magic=ARC_WIN_LSC_LIVE_MAGIC;
  rec.version=ARC_WIN_LSC_LIVE_VER;
  rec.camera=(uint32_t)front;
  rec.frame=snapshot.original_lux_frame;
  rec.cct=metadata_reply.cct;
  rec.awb_mode=snapshot.awb_result_mode;
  rec.gain_q8=request.gain_q8;
  rec.iir_active=temporal?1u:0u;
  memcpy(&rec.lux_bits,&sent_lux,sizeof(rec.lux_bits));
  memcpy(&rec.strength_bits,&metadata_reply.strength,sizeof(rec.strength_bits));
  rec.time_us=monotonic_us();
  memcpy(rec.gains,metadata_reply.gains,sizeof(rec.gains));
  rec.checksum=talkman_win_lsc_live_checksum(&rec);
  pthread_mutex_lock(&live_lock);
  /* NOT 1:1 with Windows. Keep the ISP acceptance and checksum gates. */
  int board=fb_publish(front,FB_LSC,rec.frame,0,snapshot.original_lux_source_us,&rec,sizeof(rec));
  if(!board&&live_fds[front]<0)
   live_fds[front]=open(talkman_win_lsc_live_path(front),O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC,0644);
  if(!board&&live_fds[front]>=0&&pwrite(live_fds[front],&rec,sizeof(rec),0)!=(ssize_t)sizeof(rec)){
   close(live_fds[front]);live_fds[front]=-1;
  }
  pthread_mutex_unlock(&live_lock);
 }
 if(snapshot.reports<24||prop("persist.camera.talkman.lscdiag"))
  LOG("LSC_CCT_SOURCE sensor=%u originalAWB=%d sourceCCT=%u consumedCCT=%u",front,snapshot.original_cct_valid,snapshot.original_cct,reply.cct);
 if(native_gain&&snapshot.reports<8)
  LOG("RE16_START_LSC_GAIN sensor=%u source=native-isp gainQ8=%u",front,request.gain_q8);
 if(temporal&&(snapshot.reports<24||prop("persist.camera.talkman.lscdiag")))
  LOG("RE16_LSC_IIR sensor=%u frame=%u mode=%u stream=%llu strength=%.6f scores=unavailable",
      front,snapshot.original_lux_frame,snapshot.awb_result_mode,
      (unsigned long long)snapshot.temporal_stream,reply.strength);
 if(use_lux&&(snapshot.reports<24||prop("persist.camera.talkman.lscdiag")))
  LOG("LSC_LUX_PAIR sensor=%u sourceFrame=%u gainQ8=%u lux=%.2f",front,snapshot.original_lux_frame,request.gain_q8,sent_lux);
 if(!use_lux&&windows_gain&&(snapshot.reports<24||prop("persist.camera.talkman.lscdiag")))
  LOG("LSC_GAIN_INPUT sensor=%u source=windows-q8-product gainQ8=%u",front,request.gain_q8);
 if(snapshot.reports<24||prop("persist.camera.talkman.lscdiag"))
  LOG("CONSUMED_STOCK_LSC sensor=%u WindowsCCT=%u response=%u/%u sensorGainQ8=%u strength=%.6f geometry=%ux%u/%u/%u scale=%u; nativeScaler and realISP44 pack lux=%.2f useLux=%d",
      front,reply.cct,(unsigned)(rr+.5f),(unsigned)(bb+.5f),request.gain_q8,reply.strength,out_w,out_h,x,y,scale,sent_lux,use_lux);
}
