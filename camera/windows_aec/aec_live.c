/* Global original Windows AEC through real Clark SOF publications. All hardware
 * writes remain with the existing sensor/ISP pipeline. No math wait on MCT. */
#define _GNU_SOURCE
#include <stdint.h>
#include "tone_diag_gate.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/time.h>
#include <sys/system_properties.h>
#include "start_policy.h"
#include <android/log.h>
#include "front_face.h"
#include "front_start.h"
#include "rear_start.h"
#include "rear_flash_win.h"
#include "rear_native_shadow_diag.h"
#include "rear_still.h"
#include "aec_live.h"
#include "../talkman_diagpack.h"
#include "../windows_af/af_ae_dark.h"
#include "../windows_awb/wb_cap.h"
#include "micopt_share.h"
#include "fnf_stats.h"
#include "micopt_frame.h"
#include "../windows_gamma/windows_la40_pack.h"
#include "physical_timing.h"
#include "frame_limit.h"
#include "gain_stats.h"
#include "../windows_gamma/gamma_snapshot.h"
#include "../windows_gamma/gamma_live_ev.h"
#include "../windows_gamma/windows_tone_index.h"
#include "../sensors/imx230_long_exposure/native_modes.h"
#include "../sensors/imx230_long_exposure/clark_sensor_abi.h"
#include "touch_roi.h"
#include "../talkman_3a_io.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsAEC",__VA_ARGS__)
#define EXPORT __attribute__((visibility("default")))
static uint32_t get32(const void *p,unsigned o){uint32_t v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static float get_float(const void *p,unsigned o){float v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
struct ae_state {
 void *owner;struct talkman_aec_limits limits;
 uint64_t start,epoch,received,front_first_sof;uint32_t session,generation,sequence,last_frame;
 int front_start,rear_start;
 uint64_t af_applied_us,af_preview_sof,af_status_us;
 uint32_t af_frame,af_status;
 uint32_t af_et,af_gain;
 struct talkman_rear_ae_start rear_ae;
 unsigned rear_start_reports;
 int active,manual,locked,ev,pending,have,applied;
 int win_limit,video,win_video,winlock;
 uint32_t held_lines,held_iso,held_ll,held_vt;
 float held_gain;
 struct talkman_aec_request queued;
 /* Current stream-owned touch input and frame-private edge snapshot. */
 struct talkman_touch_roi touch;
 struct talkman_face_geometry touch_geometry;
 uint16_t queued_touch[4];
 unsigned touch_stream_enabled;
 struct talkman_aec_reply result,held;
 struct talkman_micopt_lut result_lut;
 struct talkman_micopt_ring micopt;
 struct talkman_gamma_reply gamma,applied_gamma;
 uint64_t applied_gamma_time;
 unsigned reports,applications,native_reports,failures,fallback,front_limit_reports,front_wait_reports;
 struct talkman_front_start_ae front_ae;
 struct talkman_front_face face;
 struct talkman_face_geometry face_geometry;
 struct talkman_face_box face_crop;
 int face_track;
 unsigned face_submitted,face_calculated;
 struct talkman_gain_stats_history gain_stats;
 uint32_t gain_stats_last_dg;
 unsigned gain_stats_pending;
 struct windows_tone_sample tone_ring[8];
 unsigned tone_ring_head;
 uint32_t tone_count,tone_last_sequence;
 unsigned tone_reports;
 /* B03: AIS LED state (native SOF callback) and its copy for the queued statistics. */
 struct talkman_fnf_led fnf_led,fnf_queued_led;
 /* Read-only ordinary rear/native-route shadow observations. */
 struct talkman_rear_shadow_diag rear_shadow;
 unsigned rear_shadow_source_led_clear;
 /* Opt-in rear AUTO/ON flash preview routing to Windows AE (re16.rearflashwin). */
 struct talkman_rear_flash_win rear_flash;
 unsigned rear_flash_slew_reports;
};
static struct ae_state state[2];static uint64_t next_epoch;
/* Avoid entering the AEC guard from new native events on the default-off path. */
static unsigned touch_observing;
struct fps_input {void *owner;uint32_t min,max;};static struct fps_input fps_inputs[4];
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready=PTHREAD_COND_INITIALIZER;static pthread_once_t once=PTHREAD_ONCE_INIT;
static int thread_ready;
EXPORT int talkman_windows_aec_mode_v1(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.windowsae",v);return !v[1]&&(v[0]=='1'||v[0]=='2')?v[0]-'0':0;}
EXPORT int talkman_windows_aec_gamma_state_v1(unsigned profile,uint64_t start,uint32_t *generation){
 if(profile>1||!start||!generation||talkman_windows_aec_mode_v1()!=2)return 1;
 int status=1;pthread_mutex_lock(&guard);const struct ae_state *s=state+profile;
 if(s->owner&&s->active&&!s->manual&&!s->ev&&s->start==start&&s->limits.version==1&&s->limits.profile==profile){*generation=s->generation;status=0;}
 pthread_mutex_unlock(&guard);return status;
}
/* The AWB bridge supplies the active stream identity. Only expose a curve
 * once its AE result was selected for the native SOF route. */
EXPORT int talkman_windows_aec_gamma_latest_v1(unsigned profile,uint64_t start,uint32_t session,
 uint64_t components,struct talkman_gamma_snapshot *out){
 if(profile>1||!start||!session||!components||!out||talkman_windows_aec_mode_v1()!=2||
    !talkman_gamma_live_ev_enabled())return 1;
 int status=1;
 const uint64_t now=now_us();
 pthread_mutex_lock(&guard);
 const struct ae_state *s=state+profile;
 const struct talkman_gamma_reply *r=&s->applied_gamma;
 if(s->active&&s->start==start&&s->session==session&&!s->manual&&!s->locked&&!s->fallback&&
    s->applied&&s->held.epoch==s->epoch&&
    s->held.generation==s->generation&&s->held.sequence==r->sequence&&r->frame==s->held.frame&&
    r->magic==TALKMAN_GAMMA_MAGIC&&r->version==TALKMAN_GAMMA_AEC_VERSION&&!r->status&&r->frame&&
    s->applied_gamma_time&&now>=s->applied_gamma_time&&now-s->applied_gamma_time<=250000u&&
    r->analog_q8==(uint32_t)(components>>32)&&r->digital_q8==(uint32_t)components&&
    talkman_gamma_ev_matches(s->ev,r->exposure_adjustment)){
  *out=(struct talkman_gamma_snapshot){.version=1,.profile=profile,.session=session,.frame=r->frame,
       .generation=s->generation,.analog_q8=r->analog_q8,.digital_q8=r->digital_q8,.source_us=s->applied_gamma_time};
  memcpy(out->rgb_vfe,r->rgb_vfe,sizeof(out->rgb_vfe));status=0;
 }
 pthread_mutex_unlock(&guard);
 return status;
}
static void tone_cache_clear(struct ae_state *s){memset(s->tone_ring,0,sizeof(s->tone_ring));s->tone_ring_head=0;s->tone_count=0;s->tone_last_sequence=0;}
/* Called while the AF bridge owns its own mutex. Never wait for AEC.
 * The latest requested program is not proof of exposure at sensor SOF. */
int talkman_af_applied_distance(uint32_t identity,uint64_t start,uint64_t sample,
 uint32_t et,uint32_t gain,unsigned settled,int16_t *distance){
 if(!identity||!start||!distance||talkman_windows_aec_mode_v1()!=2||
    pthread_mutex_trylock(&guard))return 0;
 const struct ae_state *s=&state[0];
 int match=s->owner&&s->active&&!s->manual&&!s->locked&&!s->fallback&&s->applied&&
    (identity>>16)==(s->session>>16)&&s->held.epoch==s->epoch&&
    s->held.generation==s->generation&&s->af_applied_us>=start&&
    sample>=s->af_applied_us&&sample-s->af_applied_us<=200000u&&
    et==s->af_et&&gain==s->af_gain&&settled==s->held.original_AE[0x3a];
 if(match)*distance=af_dark_distance(s->held.original_AE[0x40]);
 pthread_mutex_unlock(&guard);
 return match;
}
/* VF 4962ea..496316 suppresses the next AEC step only for CAF 2/3.
 * The two workers are asynchronous. Never block AF, extend the validity
 * of a stale result, or hold the sensor when native metering owns it. */
void talkman_af_preview_status(uint32_t identity,uint32_t frame,unsigned status){
 if(!(identity>>16)||pthread_mutex_trylock(&guard))return;
 struct ae_state *s=&state[0];
 if(s->active&&s->owner&&(identity>>16)==(s->session>>16)){
  s->af_frame=frame;s->af_status=status;s->af_status_us=status?now_us():0;
 }
 pthread_mutex_unlock(&guard);
}
static int skip_af_step(const struct ae_state *s,uint32_t frame,uint64_t now){
 return s->af_status_us&&(s->af_status==2||s->af_status==3)&&
   s->af_frame&&frame>s->af_frame&&frame-s->af_frame<=4&&
   now>=s->af_status_us&&now-s->af_status_us<=150000u&&
   s->af_preview_sof&&now>=s->af_preview_sof&&now-s->af_preview_sof<=150000u&&
   s->active&&!s->manual&&!s->locked&&!s->ev&&!s->fallback&&s->applied&&
   s->have&&now>=s->received&&now-s->received<=120000u;
}
static int touch_enabled(void){
 char touch[PROP_VALUE_MAX]={0},face[PROP_VALUE_MAX]={0};
 const int touch_len=__system_property_get(TALKMAN_TOUCH_PROP,touch);
 const int face_len=__system_property_get(TALKMAN_TOUCH_FACE3A_PROP,face);
 return talkman_windows_aec_mode_v1()!=0&&talkman_touch_gate(touch_len,touch[0],face_len,face[0]);
}
/* Caller holds guard. Lifecycle invalidation already retires old generations. */
static void touch_forget(struct ae_state *s){
 s->touch=(struct talkman_touch_roi){0};
 s->touch_geometry=(struct talkman_face_geometry){0};
 memset(s->queued_touch,0,sizeof(s->queued_touch));
}
/* An actual touch transition, like a changed EV, retires old queued/results.
 * Identical repeated regions and the never-used default path do nothing. */
static void touch_replace(struct ae_state *s,const struct talkman_touch_roi *roi,
 const struct talkman_face_geometry *geometry){
 if(!memcmp(&s->touch,roi,sizeof(*roi))&&(!roi->width||
    !memcmp(&s->touch_geometry,geometry,sizeof(*geometry))))return;
 s->touch=*roi;s->touch_geometry=*geometry;memset(s->queued_touch,0,sizeof(s->queued_touch));
 ++s->generation;s->pending=s->have=0;tone_cache_clear(s);if(!s->locked)s->applied=0;
}
static void touch_clear(struct ae_state *s){
 const struct talkman_touch_roi empty={0};const struct talkman_face_geometry geometry={0};
 touch_replace(s,&empty,&geometry);
}
/* Only a stream started with the opt-in can use it. If off is observed,
 * revoke that stream; a live controller may still have face3a cached on. */
static void touch_update_observing(void){
 __atomic_store_n(&touch_observing,state[0].touch_stream_enabled||state[1].touch_stream_enabled,__ATOMIC_RELEASE);
}
static int touch_stream_allowed(struct ae_state *s){
 if(!s->touch_stream_enabled)return 0;
 if(touch_enabled())return 1;
 s->touch_stream_enabled=0;touch_update_observing();touch_clear(s);return 0;
}
/* Same selected native context geometry as the face path. Touch is already
 * sensor-domain; do not apply the face output-to-VFE affine a second time. */
static int touch_geometry(void *ctx,struct talkman_face_geometry *g){
 *g=(struct talkman_face_geometry){.vfe={get32(ctx,0x44cc),get32(ctx,0x44d0),get32(ctx,0x44d4),get32(ctx,0x44d8)},
  .output_w=get32(ctx,0x44ec),.output_h=get32(ctx,0x44f0)};
 if(get32(ctx,0x44dc)||get32(ctx,0x44e0)||
    (get32(ctx,0x44e4)&&get32(ctx,0x44e4)!=g->output_w)||
    (get32(ctx,0x44e8)&&get32(ctx,0x44e8)!=g->output_h))return 0;
 return g->vfe.w&&g->vfe.h&&g->output_w&&g->output_h&&
    g->vfe.x<=TALKMAN_FACE_MAX_DIMENSION&&g->vfe.y<=TALKMAN_FACE_MAX_DIMENSION&&
    g->vfe.w<=TALKMAN_FACE_MAX_DIMENSION&&g->vfe.h<=TALKMAN_FACE_MAX_DIMENSION&&
    g->output_w<=TALKMAN_FACE_MAX_DIMENSION&&g->output_h<=TALKMAN_FACE_MAX_DIMENSION;
}
static void touch_native(void *ctx,unsigned type,const void *parameter){
 pthread_mutex_lock(&guard);
 for(unsigned profile=0;profile<2;++profile){
  struct ae_state *s=state+profile;
  if(s->owner!=ctx)continue;
  if(!touch_stream_allowed(s))continue;
  /* Existing known native reconfigure/reset and crop events. */
  if(type==17||type==40){touch_clear(s);continue;}
  if(type==47){
   struct talkman_face_geometry g;
   if(s->touch.width&&(!parameter||!touch_geometry(ctx,&g)||
      memcmp(&s->touch_geometry,&g,sizeof(g))))touch_clear(s);
   continue;
  }
  /* Drop pre-stream, wrong timing, manual or locked input rather than
   * queueing it for a different future owner/stream. */
  if(s->active&&!s->manual&&!s->locked&&s->start&&s->epoch&&s->limits.version==1&&
     talkman_timing_mode_valid(profile,get32(ctx,0x43b0),get32(ctx,0x43ac),get32(ctx,0x4398))){
   struct talkman_touch_roi roi;struct talkman_face_geometry geometry={0};
   talkman_touch_parse(parameter,&roi);
   if(roi.width&&touch_geometry(ctx,&geometry))touch_replace(s,&roi,&geometry);
   else touch_clear(s);
  }else touch_clear(s);
 }
 pthread_mutex_unlock(&guard);
}
static void invalidate(struct ae_state *s){touch_forget(s);s->af_preview_sof=s->af_status_us=0;++s->generation;s->pending=s->have=s->applied=0;s->gain_stats=(struct talkman_gain_stats_history){0};s->gain_stats_last_dg=0;s->gain_stats_pending=0;tone_cache_clear(s);s->tone_reports=0;}
static int face_enabled(unsigned profile){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get(profile?"persist.camera.talkman.winfrontface":
     "persist.camera.talkman.winrearface",value);
 return value[0]=='1'&&!value[1];
}
static int awb_face_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.vendor.camera.talkman.re16.awbface",value)==1&&value[0]=='1';
}
static int af_face_enabled(unsigned profile){
 char value[PROP_VALUE_MAX]={0};
 return !profile&&__system_property_get("persist.vendor.camera.talkman.re16.afface",value)==1&&value[0]=='1';
}
/* X1: the selected rear face as sensor pixels {x,y,w,h} for the AF bridge (the mapping of
 * talkman_front_face_edges without the BG grid). 1 = face, 0 = none, -1 = state busy: the
 * caller holds the AF bridge mutex, so never block here. */
EXPORT int talkman_af_face_rect_v1(uint64_t now,uint32_t sensor_w,uint32_t sensor_h,uint32_t rect[4]){
 if(!rect||pthread_mutex_trylock(&guard))return -1;
 const struct ae_state *s=state;
 const struct talkman_face_box *vfe=&s->face_geometry.vfe,*box=&s->face.box;
 const uint32_t width=s->face_geometry.output_w,height=s->face_geometry.output_h;
 int valid=s->owner&&s->active&&!s->manual&&s->face.event_us&&now>=s->face.event_us&&
     now-s->face.event_us<=TALKMAN_FACE_MAX_AGE_US&&width&&height&&vfe->w&&vfe->h&&
     vfe->x<=sensor_w&&vfe->w<=sensor_w-vfe->x&&vfe->y<=sensor_h&&vfe->h<=sensor_h-vfe->y;
 if(valid){
  rect[0]=vfe->x+box->x*vfe->w/width;rect[1]=vfe->y+box->y*vfe->h/height;
  rect[2]=vfe->x+(box->x+box->w)*vfe->w/width-rect[0];
  rect[3]=vfe->y+(box->y+box->h)*vfe->h/height-rect[1];
  valid=rect[2]&&rect[3];
 }
 pthread_mutex_unlock(&guard);
 return valid;
}
EXPORT int talkman_windows_aec_face_edges_v1(unsigned profile,uint64_t start,uint32_t session,
 const struct talkman_awb_grid *grid,uint64_t now,uint16_t edges[4]){
 if(profile>1||!grid||!edges||!awb_face_enabled())return 0;
 pthread_mutex_lock(&guard);
 const struct ae_state *s=state+profile;
 const int valid=s->owner&&s->active&&!s->manual&&s->start==start&&s->session==session&&
     talkman_front_face_edges(&s->face,&s->face_geometry,grid,now,edges);
 pthread_mutex_unlock(&guard);
 return valid;
}
static void face_update(void *ctx,unsigned type,const void *parameter){
 const uint32_t ll=get32(ctx,0x43b0),vt=get32(ctx,0x43ac),fl=get32(ctx,0x4398);
 unsigned profile=0;
 while(profile<2&&!talkman_timing_mode_valid(profile,ll,vt,fl))++profile;
 if(profile==2||(!face_enabled(profile)&&!awb_face_enabled()&&!af_face_enabled(profile)))return;
 pthread_mutex_lock(&guard);
 struct ae_state *s=state+profile;
 if(s->owner!=ctx||!s->active){pthread_mutex_unlock(&guard);return;}
 if((type!=21&&type!=47)||!parameter||s->manual||((const uint8_t *)ctx)[0x4458]){
  s->face=(struct talkman_front_face){0};
  pthread_mutex_unlock(&guard);return;
 }
 /* Clark op21 takes rectangles in stats-port output pixels. Op47 records
  * VFE and post-processing crops. */
 struct talkman_face_geometry g={
  .vfe={get32(ctx,0x44cc),get32(ctx,0x44d0),get32(ctx,0x44d4),get32(ctx,0x44d8)},
  .output_w=get32(ctx,0x44ec),.output_h=get32(ctx,0x44f0)};
 const int pp_crop=get32(ctx,0x44dc)||get32(ctx,0x44e0)||
    (get32(ctx,0x44e4)&&get32(ctx,0x44e4)!=g.output_w)||
    (get32(ctx,0x44e8)&&get32(ctx,0x44e8)!=g.output_h);
 /* NOT 1:1 with Windows. Clark 0x26528 filters by the PP rectangle,
  * then 0x26b3e maps from the full output, without a second crop scale. */
 struct talkman_face_box output={0,0,g.output_w,g.output_h},crop=output;
 if(s->face_track&&pp_crop)
  crop=(struct talkman_face_box){get32(ctx,0x44dc),get32(ctx,0x44e0),get32(ctx,0x44e4),get32(ctx,0x44e8)};
 const int reject=pp_crop&&(!s->face_track||!talkman_face_inside(&crop,&output));
 if(reject||memcmp(&s->face_geometry,&g,sizeof(g))||memcmp(&s->face_crop,&crop,sizeof(crop)))
  s->face=(struct talkman_front_face){0};
 s->face_geometry=g;
 s->face_crop=crop;
 if(type==21&&!reject){
  struct talkman_face_box boxes[TALKMAN_FACE_LIMIT];
  uint32_t count=get32(parameter,0x84);
  if(count>TALKMAN_FACE_LIMIT)count=0;
  memcpy(boxes,(const uint8_t *)parameter+8,count*sizeof(*boxes));
  if(pp_crop)for(unsigned i=0;i<count;++i)
   if(!talkman_face_inside(boxes+i,&crop))boxes[i]=(struct talkman_face_box){0};
  talkman_front_face_select(&s->face,boxes,count,&g,now_us(),s->face_track);
 }
 pthread_mutex_unlock(&guard);
}
static int sensor_limits(unsigned profile,struct talkman_aec_limits *l){
 void *h=dlopen(profile?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 struct ducati_sensor_lib *(*open)(void)=dlsym(h,"sensor_open_lib");struct ducati_sensor_lib *lib=open?open():NULL;int status=1;
 if(lib&&lib->aec.min_gain==1.f&&lib->aec.max_analog_gain==(profile?16.f:8.f)&&
    lib->aec.max_gain==(profile?16.f:126.78125f)&&lib->aec.max_linecount==(profile?65526u:398407u)&&
    lib->exposure_addresses.margin==(profile?9u:20u)){
  l->max_analog_q8=(uint32_t)(lib->aec.max_analog_gain*256.f);
  l->max_total_q8=(uint32_t)(lib->aec.max_gain*256.f);
  l->max_digital_q8=l->max_total_q8*256u/l->max_analog_q8;status=0;
 }
 dlclose(h);return status;
}
static void *math_loop(void *unused);
static void start_thread(void){pthread_t t;if(!pthread_create(&t,NULL,math_loop,NULL)){pthread_detach(t);__atomic_store_n(&thread_ready,1,__ATOMIC_RELEASE);}}
EXPORT void talkman_windows_aec_stream_v1(unsigned profile,uint64_t start,uint32_t session,unsigned action){
 if(profile>1||!start||action>TALKMAN_AEC_VIDEO_ON)return;
 const int enabled=action==0&&talkman_legacy_start(profile);
 pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 /* NOT 1:1 with Windows. Video can stop the last stream and repeat
  * sensor setup. Keep only the locked application, never queued results.
  * Native owner changes, close and unlock still invalidate it. */
 const int hold=s->winlock&&s->locked&&s->applied&&s->owner&&s->session==session;
 if(action==0||(action==2&&s->start==start)){s->face=(struct talkman_front_face){0};s->face_submitted=s->face_calculated=0;}
 if(action==0){s->touch_stream_enabled=touch_enabled();s->fnf_led=(struct talkman_fnf_led){0};s->epoch=++next_epoch;s->start=start;s->session=session;s->active=s->manual=0;s->last_frame=0;s->reports=s->applications=s->native_reports=s->failures=s->fallback=0;invalidate(s);}
 if(action==0){
  char limit[PROP_VALUE_MAX]={0};
  s->win_limit=__system_property_get(TALKMAN_AEC_FRAME_PROP,limit)==1&&limit[0]=='1';
  s->win_video=__system_property_get(TALKMAN_AEC_VIDEO_PROP,limit)==1&&limit[0]=='1';
  s->winlock=__system_property_get("persist.vendor.camera.talkman.re16.winlock",limit)==1&&limit[0]=='1';
  if(hold&&s->winlock)s->applied=1;
  s->video=0;
  char track[PROP_VALUE_MAX]={0};
  s->face_track=__system_property_get(TALKMAN_FACE_TRACK_PROP,track)==1&&track[0]=='1';
  if(fb_enabled())fb_advertise(FB_AEC_READER); /* NOT 1:1 with Windows. MICOPT v1. */
  s->front_start=profile==1&&enabled;s->front_first_sof=0;s->front_limit_reports=s->front_wait_reports=0;s->front_ae=(struct talkman_front_start_ae){0};
  s->rear_start=profile==0&&enabled;s->rear_ae=(struct talkman_rear_ae_start){0};s->rear_start_reports=0;
  if(!profile){
   char shadow[PROP_VALUE_MAX]={0},rfw[PROP_VALUE_MAX]={0};
   s->rear_shadow=(struct talkman_rear_shadow_diag){0};s->rear_shadow_source_led_clear=0;
   const int n=__system_property_get(TALKMAN_REAR_SHADOW_PROP,shadow);
   s->rear_shadow.enabled=talkman_rear_shadow_enabled(n,shadow[0]);
   const int rn=__system_property_get(TALKMAN_REAR_FLASH_WIN_PROP,rfw);
   talkman_rear_flash_win_reset(&s->rear_flash,talkman_rear_flash_win_enabled(rn,rfw[0]));
   s->rear_flash_slew_reports=0;
  }
 }
 else if(s->start==start){
  s->active=action==1||action==TALKMAN_AEC_VIDEO_ON;
  /* NOT 1:1 with Windows. With stream tracking, action 1 means no encoder remains. */
  if(s->active&&(s->win_video||(s->win_limit&&action==TALKMAN_AEC_VIDEO_ON))&&
     s->video!=(action==TALKMAN_AEC_VIDEO_ON)){
   s->video=action==TALKMAN_AEC_VIDEO_ON;
   if(s->win_limit)s->limits.version=0;
   invalidate(s);
   if(hold)s->applied=1;
  }
  if(action==2){
   s->video=s->win_limit=0;s->touch_stream_enabled=0;s->rear_shadow.enabled=0;
   talkman_rear_flash_win_reset(&s->rear_flash,0);s->epoch=++next_epoch;invalidate(s);
   if(hold)s->applied=1;
  }
 }
 touch_update_observing();
 pthread_cond_signal(&ready);pthread_mutex_unlock(&guard);
}
EXPORT void talkman_windows_aec_manual_v1(unsigned profile,uint64_t start,int manual){
 if(profile>1||manual<0||manual>1)return;pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 if(s->start==start&&s->manual!=manual){s->face=(struct talkman_front_face){0};s->manual=manual;s->epoch=++next_epoch;invalidate(s);pthread_cond_signal(&ready);}
 pthread_mutex_unlock(&guard);
}
static int gain_stats_enabled(unsigned profile){
 if(profile)return 0;
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.wingainstats",value);
 if(value[0]!='1'||value[1])return 0;
 void *h=dlopen("/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!h)return 0;
 int (*active)(void)=dlsym(h,"talkman_sensor_wingainsplit_active_v1");
 const int enabled=active&&active();
 dlclose(h);
 return enabled;
}
static int gain_stats_split_domain_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.vendor.camera.talkman.re16.gainstatsdg",value)==1&&value[0]=='1';
}
static int af_trace_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.camera.talkman.afdiag",value)==1&&value[0]=='1';
}
static int gain_stats_watchdog_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.wingainstatswd",value);
 return value[0]=='1'&&!value[1];
}
static int gain_stats_observe(unsigned profile,uint32_t session,uint64_t start,uint64_t now,
 struct talkman_isp_program_snapshot *isp){
 void *h=dlopen("/vendor/lib/libtalkman_windows_gamma.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!h)return 1;
 int (*latest)(unsigned,uint32_t,uint64_t,uint64_t,struct talkman_isp_program_snapshot *)=
    dlsym(h,"talkman_isp_program_latest_v1");
 const int missing=!latest||latest(profile,session|0xfu,start,now,isp);
 dlclose(h);
 return missing;
}
static void gain_stats_trace(uint32_t session,uint32_t frame,uint64_t now,uint32_t exposure,
 const struct talkman_gain_snapshot *gain,const void *bg,const void *hist){
 const uint32_t cols=get32(bg,0),rows=get32(bg,4);
 if(!cols||!rows||(uint64_t)cols*rows>TALKMAN_BG_REGIONS)return;
 uint64_t sum=0,count=0;
 // Sum and count for channel zero in the normal BG prefix.
 for(uint32_t i=0;i<cols*rows;++i){
  sum+=get32(bg,36+4*i);
  count+=get32(bg,36+4*(4*TALKMAN_BG_REGIONS+i));
 }
 uint32_t peak=0,bin=0;
 for(uint32_t i=0;i<256;++i){
  uint32_t n=get32(hist,4*i);
  if(n>peak){peak=n;bin=i;}
 }
 LOG("WIN_GAIN_STATS_SAMPLE session=%08x frame=%u observedUs=%llu sensorProgramUs=%llu programExposureUs=%u requestedQ8=%u analogQ8=%u sensorDgQ8=%u bgCols=%u bgRows=%u bgSum0=%llu bgCount0=%llu bhistPeakBin0=%u bhistPeakCount0=%u physical_frame_bound=false",
     session,frame,(unsigned long long)now,(unsigned long long)gain->monotonic_us,exposure,
     gain->requested_q8,gain->analog_q8,gain->digital_q8,cols,rows,
     (unsigned long long)sum,(unsigned long long)count,bin,peak);
 char native[PROP_VALUE_MAX]={0},re16_native[PROP_VALUE_MAX]={0};
 __system_property_get(TALKMAN_NATIVE_MODES_PROP,native);
 __system_property_get(TALKMAN_RE16_NATIVE_MODES_PROP,re16_native);
 if((native[0]=='1'&&!native[1])||talkman_re16_nativemodes_parse(re16_native)>0){
  const uint32_t last=(rows-1)*cols;
  uint64_t first_sum=0,last_sum=0,first_count=0,last_count=0;
  for(uint32_t i=0;i<cols;++i){
   first_sum+=get32(bg,36+4*i);
   last_sum+=get32(bg,36+4*(last+i));
   first_count+=get32(bg,36+4*(4*TALKMAN_BG_REGIONS+i));
   last_count+=get32(bg,36+4*(4*TALKMAN_BG_REGIONS+last+i));
  }
  LOG("NATIVE_AE_BG frame=%u grid=%ux%u firstSum=%llu firstCount=%llu lastSum=%llu lastCount=%llu",
      frame,cols,rows,(unsigned long long)first_sum,(unsigned long long)first_count,
      (unsigned long long)last_sum,(unsigned long long)last_count);
 }
}
#include "aec_diagstats.h"
/* W13 re16.diagpack: BG/BHIST of this statistics frame with the exposure that was
 * programmed (sensor AG, DG, ET) and the ISP digital gain submitted by then. */
TKD_WRITER(gAeDiag,"ae");
static void diag_submit(uint32_t session,unsigned profile,uint64_t start,uint64_t now,uint32_t frame,int wb_mode,
 uint32_t exposure,const struct talkman_gain_snapshot *gain,const void *bg,const void *hist){
 static struct tkd_ae_submit r; /* caller holds guard */
 memset(&r,0,sizeof(r));
 struct talkman_isp_program_snapshot isp={0};
 r.isp_missing=gain_stats_observe(profile,session,start,now,&isp)!=0;
 r.profile=profile;r.wb_mode=(uint32_t)wb_mode;r.session=session;r.exposure_us=exposure;
 r.requested_q8=gain->requested_q8;r.analog_q8=gain->analog_q8;r.sensor_digital_q8=gain->digital_q8;
 r.isp_effective_bits=isp.effective_bits;r.isp_generation=isp.generation;r.isp_sequence=isp.sequence;
 r.start_us=start;r.isp_submit_us=isp.last_submit_us;r.program_us=gain->monotonic_us;
 for(unsigned c=0;c<4;c++)memcpy(r.hist[c],(const uint8_t *)hist+c*0x4000,sizeof(r.hist[c]));
 const uint32_t cols=get32(bg,0),rows=get32(bg,4);
 if(cols&&rows&&(uint64_t)cols*rows<=TALKMAN_BG_REGIONS){
  r.cols=cols;r.rows=rows;
  for(uint32_t y=0;y<rows;y++)for(uint32_t x=0;x<cols;x++){
   const uint32_t i=y*cols+x,block=y*12/rows*16+x*16/cols;
   for(unsigned c=0;c<4;c++){
    r.sum[c][block]+=get32(bg,36+4*(c*TALKMAN_BG_REGIONS+i));
    r.count[c][block]+=get32(bg,36+4*((4+c)*TALKMAN_BG_REGIONS+i));
   }
  }
 }
 tkd_write(&gAeDiag,TKD_AE_SUBMIT,frame,&r,sizeof(r),NULL,0);
 tkd_ae_full_grid(&gAeDiag,profile,session,frame,bg,TALKMAN_BG_REGIONS);
}
EXPORT void talkman_windows_aec_submit_v2(unsigned profile,uint64_t start,uint32_t frame,int wb_mode,int awb_locked,
 const struct talkman_exposure_program *program,const void *bg,const void *hist){
 if(profile>1||!program||!bg||!hist||!frame||!talkman_windows_aec_mode_v1())return;
 pthread_once(&once,start_thread);if(!__atomic_load_n(&thread_ready,__ATOMIC_ACQUIRE))return;
 const int use_face=face_enabled(profile);
 uint64_t now=now_us();struct talkman_aec_timing clock={0};uint32_t exposure=0;
 if(talkman_aec_mode_v1(profile,start,now,&clock)||talkman_register_program_exposure(&clock,profile,start,now,program,&exposure))return;
 const int compensate=gain_stats_enabled(profile);
 char diag[PROP_VALUE_MAX]={0};
 if(!profile)__system_property_get("persist.camera.talkman.wingainstatsdiag",diag);
 pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 if(!s->active||s->manual||s->start!=start||!s->owner||!s->limits.version||
    s->limits.line_length!=clock.line_length||s->limits.vt_clock!=clock.vt_clock||s->limits.nominal_fll!=clock.frame_length||
    (s->last_frame&&(int32_t)(frame-s->last_frame)<=0)){pthread_mutex_unlock(&guard);return;}
 touch_stream_allowed(s);
 uint32_t digital_q8=program->gain.digital_q8;
 if(tkd_enabled())diag_submit(s->session,profile,start,now,frame,wb_mode,exposure,&program->gain,bg,hist);
 if(diag[0]=='1'&&!diag[1])gain_stats_trace(s->session,frame,now,exposure,&program->gain,bg,hist);
 if(compensate){
  struct talkman_isp_program_snapshot isp={0};
  const int missing=gain_stats_observe(profile,s->session,start,now,&isp);
  const int split_domain=gain_stats_split_domain_enabled();
  digital_q8=talkman_gain_stats_update_domain(&s->gain_stats,frame,&program->gain,missing?NULL:&isp,split_domain);
  const int settled=digital_q8!=0;
  if(gain_stats_watchdog_enabled())
   digital_q8=talkman_gain_stats_watchdog_domain(&s->gain_stats_pending,digital_q8,&program->gain,missing?NULL:&isp,split_domain);
  else s->gain_stats_pending=0;
  if((diag[0]=='1'&&!diag[1])||digital_q8!=s->gain_stats_last_dg||frame%30==0||af_trace_enabled())
   LOG("WIN_GAIN_STATS session=%08x frame=%u requestedQ8=%u analogQ8=%u sensorDgQ8=%u ispBits=%08x ispGen=%u ispSeq=%u submitUs=%llu digitalQ8=%u status=%s physical_frame_bound=false",
       s->session,frame,program->gain.requested_q8,program->gain.analog_q8,program->gain.digital_q8,
       isp.effective_bits,isp.generation,isp.sequence,(unsigned long long)isp.last_submit_us,digital_q8,
       digital_q8?settled?"accepted":"watchdog":missing?"isp-unavailable":"unsettled");
  s->gain_stats_last_dg=digital_q8;
  if(!digital_q8){
   /* Skip the mixed-domain frame. The existing result age limit
    * and AE lock policy determine whether the last result is reusable. */
   s->last_frame=frame;
   pthread_mutex_unlock(&guard);
   return;
  }
 }else if(s->gain_stats.frame){
  s->gain_stats=(struct talkman_gain_stats_history){0};
  s->gain_stats_last_dg=0;
 }
 if(!profile&&skip_af_step(s,frame,now)&&talkman_windows_aec_mode_v1()==2){
  if(af_trace_enabled())LOG("RE16_AF_AE_HOLD frame=%u bf=%u status=%u ageUs=%llu source=windows",
      frame,s->af_frame,s->af_status,(unsigned long long)(now-s->received));
  s->last_frame=frame;
  pthread_mutex_unlock(&guard);
  return;
 }
 struct talkman_aec_request *q=&s->queued;memset(q,0,sizeof(*q));
 q->magic=TALKMAN_AEC_MAGIC;q->version=TALKMAN_AEC_VERSION;q->sequence=++s->sequence;q->profile=profile;q->session=s->session;q->generation=s->generation;
 q->video=s->win_video&&s->video;
 q->winlock=s->winlock;q->awb_locked=s->winlock&&awb_locked;
 q->epoch=s->epoch;q->start_us=start;q->queued_us=now;q->limits=s->limits;q->ev_sixths=s->ev;q->locked=s->locked;q->program=*program;
 q->statistics=(struct talkman_awb_request){.magic=TALKMAN_AWB_MAGIC,.version=2,.sequence=q->sequence,.frame=frame,
  .exposure_us=exposure,.analog_q8=program->gain.analog_q8,.digital_q8=digital_q8,
  /* The worker selects both Run3A controls together. */
  .preview_control=1,.gain_cap_q8=talkman_wb_cap(1),.windows_mode=wb_mode>=0?(uint32_t)wb_mode:0};
 memcpy(&q->statistics.grid,bg,sizeof(q->statistics.grid));for(unsigned c=0;c<4;++c)memcpy(q->statistics.histogram[c],(const uint8_t *)hist+c*0x4000,1024);
 uint16_t edges[4]={0};
 if(use_face&&!s->locked&&talkman_front_face_edges(&s->face,&s->face_geometry,&q->statistics.grid,now,edges)){
  q->version=TALKMAN_AEC_FACE_VERSION;
  memcpy(q->reserved,edges,sizeof(edges));
 }
 unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;
 if(!use_face&&!awb_face_enabled()&&!af_face_enabled(profile))s->face=(struct talkman_front_face){0};
 if(s->face_submitted!=face_active||(face_active&&frame%30==0)){
  s->face_submitted=face_active;
  LOG("WIN_%s_FACE_INPUT profile=%u frame=%u active=%u edges=%u/%u/%u/%u",
      profile?"FRONT":"REAR",profile,frame,face_active,edges[0],edges[1],edges[2],edges[3]);
 }
 s->fnf_queued_led=s->fnf_led;
 memset(s->queued_touch,0,sizeof(s->queued_touch));
 if(s->touch_stream_enabled&&!s->locked&&s->touch.width&&
    !talkman_touch_edges(&s->touch,&q->statistics.grid,s->queued_touch)){
  /* An owned region no longer maps to this BG grid. Retire its result
   * and do not resurrect it on a later grid without fresh native input. */
  touch_clear(s);
  q->generation=s->generation;
 }
 s->pending=1;s->last_frame=frame;pthread_cond_signal(&ready);pthread_mutex_unlock(&guard);
}
static void forget_ev_request(void *ctx);
void talkman_windows_aec_close(void *ctx){
 forget_ev_request(ctx);
 pthread_mutex_lock(&guard);for(unsigned i=0;i<4;++i)if(fps_inputs[i].owner==ctx)memset(fps_inputs+i,0,sizeof(fps_inputs[i]));for(unsigned i=0;i<2;++i)if(state[i].owner==ctx){state[i].owner=NULL;state[i].face=(struct talkman_front_face){0};state[i].limits.version=0;state[i].touch_stream_enabled=0;state[i].rear_shadow.enabled=0;talkman_rear_flash_win_reset(&state[i].rear_flash,0);invalidate(state+i);}
 touch_update_observing();
 pthread_cond_signal(&ready);pthread_mutex_unlock(&guard);
}
static int reply_valid(const struct talkman_aec_request *q,const struct talkman_aec_reply *r){
 const int reserved_ok=tone_re16_live_enabled()?talkman_aec_tone_reserved_valid(r->reserved):(r->reserved==0);
 if(r->magic!=q->magic||r->sequence!=q->sequence||r->frame!=q->statistics.frame||r->profile!=q->profile||r->generation!=q->generation||r->epoch!=q->epoch||r->status||!reserved_ok||r->factory_base_iso!=(q->profile?110u:80u))return 0;
 uint32_t time=get32(r->original_AE,0),dg=get32(r->original_AE,0x1c),iso=get32(r->original_AE,0x44);uint16_t ag;memcpy(&ag,r->original_AE+0x12,2);
 uint64_t gain=(uint64_t)ag*dg;
 return time>=q->limits.min_exposure_us&&time<=q->limits.max_exposure_us&&ag>=256&&ag<=q->limits.max_analog_q8&&dg>=256&&dg<=65535&&
  gain>=65536u&&gain<=(uint64_t)q->limits.max_total_q8*256u&&iso&&r->original_AE[0x10]==1&&r->original_AE[0x3a]<=1;
}
/* NOT 1:1 with Windows. Never reuse an abandoned slot, including still AE. */
struct connection {int fd;uint64_t epoch;struct talkman_aec_limits limits;struct talkman_shm channel;};
static void close_math(struct connection *c){talkman_3a_close(&c->channel,&c->fd);}
static void capture(const struct talkman_aec_request *q,const struct talkman_aec_reply *r){
 char property[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",property);if(property[0]!='6'||property[1])return;
 static unsigned counts[2];if(counts[q->profile]>=32)return;unsigned id=++counts[q->profile];
 char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/aec-original-%d-camera%u-frame%u-%u.bin",getpid(),q->profile,q->statistics.frame,id);
 int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return;
 const void *blocks[]={q,r};const size_t sizes[]={sizeof(*q),sizeof(*r)};int ok=1;
 for(unsigned i=0;i<2&&ok;++i){const uint8_t *p=blocks[i];size_t n=sizes[i];while(n){ssize_t v=write(fd,p,n);if(v<0&&errno==EINTR)continue;if(v<=0){ok=0;break;}p+=v;n-=v;}}
 close(fd);LOG("ORIGINAL_AEC_CAPTURE profile=%u complete=%d file=%s",q->profile,ok,path);
}
static int frame_lut_enabled(void){
 char mode[PROP_VALUE_MAX]={0};
 return __system_property_get(TALKMAN_LA40_FRAME_PROP,mode)==1&&mode[0]=='1'&&
        __system_property_get(TALKMAN_RE16_LA40_PROP,mode)==1&&mode[0]=='1';
}
static int calculate(struct connection *c,struct talkman_aec_request *q,struct talkman_aec_reply *r,
 struct talkman_micopt_lut *lut,const uint16_t *touch){
 if(c->fd>=0&&(c->epoch!=q->epoch||memcmp(&c->limits,&q->limits,sizeof(c->limits))))close_math(c);
 if(c->fd<0){
  int rc=talkman_3a_connect(&c->channel,&c->fd,q->profile?"/data/vendor/camera/windows-awb-front.sock":"/data/vendor/camera/windows-awb-rear.sock",1);
  if(rc)return rc;
  c->epoch=q->epoch;c->limits=q->limits;
 }
 /* q is the math thread's private copy. Restore it for validation, captures and still AE. */
 if(lut)q->magic=TALKMAN_AEC_FRAME_MAGIC;
 const uint32_t version=q->version;
 size_t tail=touch&&talkman_touch_present(touch)?sizeof(uint16_t[4]):0;
 if(tail)q->version=TALKMAN_AEC_TOUCH_VERSION;
 int failed=talkman_3a_send(&c->channel,c->fd,q->sequence,q,sizeof(*q),touch,tail);
 q->magic=TALKMAN_AEC_MAGIC;q->version=version;
 struct talkman_micopt_packet packet={0};
 size_t bytes=lut?sizeof(packet):sizeof(packet.ae);
 if(failed||recv(c->fd,&packet,bytes,MSG_TRUNC)!=(ssize_t)bytes||
    packet.reserved||packet.lut.present>1||
    (c->channel.slot&&(packet.ae.magic!=q->magic||packet.ae.frame!=q->statistics.frame||
     packet.ae.profile!=q->profile||packet.ae.generation!=q->generation||packet.ae.epoch!=q->epoch||
     talkman_shm_complete(&c->channel,packet.ae.sequence)))){
  close_math(c);return 3;
 }
 *r=packet.ae;
 if(lut)*lut=packet.lut;
 return 0;
}
static int calculate_live_gamma(struct connection *c,const struct talkman_aec_request *q,
 struct talkman_gamma_reply *g){
 const struct talkman_gamma_query query={TALKMAN_GAMMA_MAGIC,TALKMAN_GAMMA_AEC_VERSION,
                                        q->sequence,q->statistics.frame};
 if(send(c->fd,&query,sizeof(query),MSG_NOSIGNAL)!=sizeof(query)||
    recv(c->fd,g,sizeof(*g),MSG_TRUNC)!=sizeof(*g)){
  close_math(c);return 1;
 }
 if(g->magic!=query.magic||g->version!=query.version||g->sequence!=query.sequence||
    g->frame!=query.frame||g->status||g->analog_q8!=q->statistics.analog_q8||
    g->digital_q8!=q->statistics.digital_q8||g->normalized_flag>1||g->temporal_control||
    !talkman_gamma_ev_matches(q->ev_sixths,g->exposure_adjustment))return 1;
 for(unsigned i=0;i<256;++i){
  if(i?g->byte_curve[i]<g->byte_curve[i-1]:g->byte_curve[i]!=0)return 1;
  for(unsigned channel=0;channel<3;++channel)
   if(g->rgb_vfe[channel*256+i]!=((uint32_t)g->byte_curve[i]*257u>>4))return 1;
 }
 return 0;
}
static int fnf_stats_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get(TALKMAN_FNF_PROP,value)==1&&value[0]=='1';
}
/* B03, math thread only: metrics of the just-solved frame, latched as no-flash or
 * pre-flash sample by the LED state at its submit. Nothing is written without both. */
static void fnf_stats_frame(struct connection *c,const struct talkman_aec_request *q,
 const struct talkman_fnf_led *led){
 static struct talkman_fnf_tracker tracker;static uint32_t seq;static unsigned reports,misses;
 const struct talkman_fnf_query query={TALKMAN_FNF_QUERY_MAGIC,TALKMAN_FNF_VERSION,q->sequence,q->statistics.frame};
 struct talkman_fnf_reply r;
 if(c->fd<0)return;
 if(send(c->fd,&query,sizeof(query),MSG_NOSIGNAL)!=sizeof(query)||
    recv(c->fd,&r,sizeof(r),MSG_TRUNC)!=sizeof(r)||
    r.magic!=query.magic||r.version!=query.version||r.sequence!=query.sequence||r.frame!=query.frame){
  close_math(c);return;
 }
 if(r.status){
  if(led->flags&&misses++<16)LOG("RE16_FNF_STATS frame=%u led=%u metrics=none",q->statistics.frame,led->flags);
  return;
 }
 if(!talkman_fnf_track(&tracker,q->epoch,led,q->statistics.frame,q->queued_us,r.v))return;
 const int failed=talkman_fnf_publish(TALKMAN_FNF_PATH_REAR,0,&seq,&tracker);
 if(reports++<64)
  LOG("RE16_FNF_STATS nfFrame=%u NF=%d/%d/%d/%d fFrame=%u F=%d/%d/%d/%d publish=%d",tracker.nf_frame,
      tracker.nf[0],tracker.nf[1],tracker.nf[2],tracker.nf[3],tracker.f_frame,
      tracker.f[0],tracker.f[1],tracker.f[2],tracker.f[3],failed);
}
static uint32_t still_limit_for_profile(unsigned front){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get(front?TALKMAN_FRONT_STILL_PROPERTY:TALKMAN_REAR_STILL_PROPERTY,value);
 return front?talkman_front_still_limit(value):talkman_rear_still_limit(value);
}
static struct talkman_front_still calculate_still(struct connection *c,
 struct talkman_aec_request *q,uint32_t limit,const uint16_t *touch){
 const uint32_t vf_cap=q->limits.max_exposure_us;
 q->limits.max_exposure_us=limit;q->tail_reserved=limit;
 struct talkman_aec_reply r={0};
 const int valid=!calculate(c,q,&r,NULL,touch)&&reply_valid(q,&r);
 if(tkd_enabled()&&!talkman_touch_present(touch))tkd_aec_exchange(&gAeDiag,q->profile,q->epoch,q->statistics.frame,q,sizeof(*q),&r,sizeof(r),!valid,1);
 q->limits.max_exposure_us=vf_cap;q->tail_reserved=0;
 if(!valid||get32(r.original_AE,0)<=(q->profile?66000u:0u))return (struct talkman_front_still){0};
 uint32_t margin=((uint64_t)(q->profile?9u:20u)*q->limits.line_length*1000000u+q->limits.vt_clock-1u)/q->limits.vt_clock;
 return (struct talkman_front_still){.magic=q->profile?TALKMAN_FRONT_STILL_MAGIC:TALKMAN_REAR_STILL_MAGIC,.version=1,
    .frame=r.frame,.limit_us=limit,.exposure_us=get32(r.original_AE,0),
    .iso=((uint64_t)get32(r.original_AE,0x44)*50u+r.factory_base_iso/2)/r.factory_base_iso,
    .margin_us=margin,.ev_sixths=q->ev_sixths,.start_us=q->start_us,.source_us=q->queued_us};
}
/* Atomic publication to the separate HAL process. It validates monotonic
 * age, configure time, EV and requested cap before using a sample. */
static void publish_still(unsigned front,const struct talkman_front_still *sample){
 /* NOT 1:1 with Windows. Preserve the latest-only invalidation. */
 if(fb_publish(front,FB_STILL,sample->frame,0,sample->source_us,sample,sizeof(*sample)))return;
 const char *path=front?TALKMAN_FRONT_STILL_PATH:TALKMAN_REAR_STILL_PATH;
 const char *tmp=front?TALKMAN_FRONT_STILL_PATH ".tmp":TALKMAN_REAR_STILL_PATH ".tmp";
 if(!sample->magic){unlink(path);return;}
 int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0640);
 if(fd<0)return;
 const int complete=write(fd,sample,sizeof(*sample))==sizeof(*sample);
 close(fd);
 if(!complete||rename(tmp,path)){
  unlink(tmp);unlink(path);
 }
}
static void *math_loop(void *unused){
 (void)unused;struct connection still_connection[2]={{.fd=-1},{.fd=-1}};int still_published[2]={0};struct connection c[2]={{.fd=-1},{.fd=-1}};struct talkman_aec_request *q=malloc(sizeof(*q));if(!q)return NULL;unsigned cursor=0;
 for(;;){pthread_mutex_lock(&guard);unsigned chosen=2;
  while(chosen==2){for(unsigned n=0;n<2;++n){unsigned i=(cursor+n)%2;if(state[i].pending){touch_stream_allowed(state+i);if(state[i].pending){chosen=i;break;}}}if(chosen==2)pthread_cond_wait(&ready,&guard);}
  struct ae_state *s=state+chosen;*q=s->queued;const struct talkman_fnf_led fnf_led=s->fnf_queued_led;
  uint16_t touch[4];memcpy(touch,s->queued_touch,sizeof(touch));s->pending=0;cursor=1-chosen;pthread_mutex_unlock(&guard);
  struct talkman_aec_reply r={0};struct talkman_micopt_lut lut={0};
  int error=calculate(c+chosen,q,&r,frame_lut_enabled()?&lut:NULL,touch);
  if(tkd_enabled()&&!talkman_touch_present(touch))tkd_aec_exchange(&gAeDiag,chosen,q->epoch,q->statistics.frame,q,sizeof(*q),&r,sizeof(r),error,0);
  const int valid=!error&&reply_valid(q,&r);
  const uint64_t completed=now_us();
  struct talkman_gamma_reply gamma={0};
  const int gamma_valid=valid&&!q->locked&&talkman_windows_aec_mode_v1()==2&&
     talkman_gamma_live_ev_enabled()&&!calculate_live_gamma(c+chosen,q,&gamma);
  /* The legacy capture format has no touch edges. */
  if(!error&&!talkman_touch_present(touch))capture(q,&r);
  pthread_mutex_lock(&guard);s=state+chosen;touch_stream_allowed(s);
  if(s->epoch==q->epoch&&s->generation==q->generation&&s->active&&!s->manual&&completed>=q->queued_us&&completed-q->queued_us<=250000u){
   if(valid){s->result=r;s->result_lut=lut;s->received=q->queued_us;s->have=1;
    if(!chosen&&s->rear_shadow.enabled)
     s->rear_shadow_source_led_clear=!fnf_led.flags&&fnf_led.since_us&&q->queued_us>=fnf_led.since_us&&
         q->queued_us-fnf_led.since_us>=TALKMAN_FNF_DARK_SETTLE_US;
    s->gamma=gamma_valid?gamma:(struct talkman_gamma_reply){0};
    if(gamma_valid&&s->reports<24)
     LOG("RE16_GAMMA_EV profile=%u statsFrame=%u generation=%u EVsixths=%d EV=%.3f descriptor=%u normalized=%u",
         chosen,r.frame,q->generation,q->ev_sixths,gamma.exposure_adjustment,r.original_AE[0x10],gamma.normalized_flag);
    const unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;
    if(s->face_calculated!=face_active){
     s->face_calculated=face_active;
     LOG("WIN_%s_FACE_SOLVER profile=%u frame=%u active=%u timeUs=%u",
         chosen?"FRONT":"REAR",chosen,r.frame,face_active,get32(r.original_AE,0));
    }
    if(s->reports++<24){uint16_t ag;memcpy(&ag,r.original_AE+0x12,2);LOG("ORIGINAL_AEC_SOLVER profile=%u frame=%u timeUs=%u analogQ8=%u digitalQ8=%u factoryISO=%u converged=%u EVsixths=%d minUs=%u maxUs=%u mode=%d original_code=true",chosen,r.frame,get32(r.original_AE,0),ag,get32(r.original_AE,0x1c),get32(r.original_AE,0x44),r.original_AE[0x3a],q->ev_sixths,q->limits.min_exposure_us,q->limits.max_exposure_us,talkman_windows_aec_mode_v1());}
   }else if(s->failures++<8)LOG("ORIGINAL_AEC_UNAVAILABLE profile=%u transport=%d status=%u valid=%d timeUs=%u iso=%u flags=%u/%u",chosen,error,r.status,valid,get32(r.original_AE,0),get32(r.original_AE,0x44),r.original_AE[0x10],r.original_AE[0x3a]);
  }
  const uint32_t still_limit=still_limit_for_profile(chosen);
  /* NOT 1:1 with Windows. A video snapshot must never open the long still slot. */
  const int still_eligible=still_limit&&valid&&!q->video&&!q->locked&&(chosen==0||get32(r.original_AE,0)>=65000u)&&
    s->active&&!s->manual&&s->epoch==q->epoch&&s->generation==q->generation&&
    (!s->front_start||(s->front_first_sof&&completed>=s->front_first_sof&&
       completed-s->front_first_sof>=TALKMAN_FRONT_START_AE_WINDOW_US))&&
    talkman_windows_aec_mode_v1()==2;
  pthread_mutex_unlock(&guard);
  /* After the result is published, so the extra query never delays the native route. */
  if(valid&&chosen==0&&fnf_stats_enabled())fnf_stats_frame(c+chosen,q,&fnf_led);
  {
   struct talkman_front_still still={0};
   struct connection *solver=still_connection+chosen;
   if(still_eligible){
    still=calculate_still(solver,q,still_limit,touch);
    pthread_mutex_lock(&guard);touch_stream_allowed(s);
    const int current=s->active&&!s->manual&&!s->locked&&s->epoch==q->epoch&&
       s->generation==q->generation&&s->have&&s->result.sequence==q->sequence;
    pthread_mutex_unlock(&guard);
    if(!current||!talkman_still_sample_valid(&still,chosen?TALKMAN_FRONT_STILL_MAGIC:TALKMAN_REAR_STILL_MAGIC,
       chosen?66000u:0u,still_limit,q->start_us,now_us(),q->ev_sixths))
     still.magic=0;
   }else if(solver->fd>=0){
    close_math(solver);
   }
   if(still.magic||still_published[chosen]){
    publish_still(chosen,&still);
    if(still.magic&&!still_published[chosen])LOG("RE16_%s_STILL_SOLVER statsFrame=%u capUs=%u timeUs=%u iso=%u",
       chosen?"FRONT":"REAR",still.frame,still.limit_us,still.exposure_us,still.iso);
    still_published[chosen]=still.magic!=0;
   }
  }
 }
 return NULL;
}
/* Windows +-3 EV (CPropertiesEA 42e596): the native AEC keeps only +-12
 * sixths at ctx+0x12c4; remember the requested value of this context. */
static struct {void *ctx;int ev;int valid;} ev_requests[4];
static pthread_mutex_t ev_guard=PTHREAD_MUTEX_INITIALIZER;
/* EV requests are scoped to a native callback context, not its reused address. */
static void forget_ev_request(void *ctx){
 pthread_mutex_lock(&ev_guard);
 for(unsigned i=0;i<4;++i)if(ev_requests[i].ctx==ctx)memset(ev_requests+i,0,sizeof(ev_requests[i]));
 pthread_mutex_unlock(&ev_guard);
}
static int requested_ev(void *ctx,int native){
 int ev=native;pthread_mutex_lock(&ev_guard);
 for(unsigned i=0;i<4;++i)if(ev_requests[i].ctx==ctx&&ev_requests[i].valid){
  int r=ev_requests[i].ev;
  if(r>=-18&&r<=18&&((r<-12&&native==-12)||(r>12&&native==12)))ev=r;break;}
 pthread_mutex_unlock(&ev_guard);return ev;
}
/* Native AIS LED sequences (handle offsets from libmmcamera2_q3a_core
 * ais_aec_led_preprocess / aec_set_parameters, same base as 0x43b0):
 * 0x8d2c pre-flash active, 0x8d40 LED focus assist active, 0x8d68 strobe active. */
static int ais_led_busy(const void *ctx){return get32(ctx,0x8d2c)||get32(ctx,0x8d40)||get32(ctx,0x8d68);}
static uint32_t sensor_max_lines(unsigned profile){
 uint32_t max_lines=profile?65526u:65515u;
 char long_lines[PROP_VALUE_MAX]={0};
 if(!profile&&__system_property_get("persist.vendor.camera.talkman.re16.aeclong",long_lines)==1&&long_lines[0]=='1')
  max_lines=398407u; /* sensor_limits() above verified the active 0x3028 wrapper cap. */
 return max_lines;
}

/* NOT 1:1 with Windows. Keep the original application as the lock target
 * across FPS/mode changes. Trade time for gain within both physical caps. */
static void locked_exposure(const struct ae_state *s,uint32_t cap,uint32_t *lines,float *gain){
 const struct talkman_aec_limits *l=&s->limits;
 const double max_gain=l->max_total_q8/256.;
 const double ideal=(double)s->held_lines*s->held_ll*l->vt_clock/((double)s->held_vt*l->line_length);
 const double product=ideal*s->held_gain;
 uint32_t n=(uint32_t)(ideal+.5);
 if(n>product)n=(uint32_t)product;
 if(n*max_gain<product){
  n=(uint32_t)(product/max_gain);
  if(n*max_gain<product)++n;
 }
 if(!n)n=1;
 if(n>cap)n=cap;
 *lines=n;
 const double g=n?product/n:1.;
 *gain=g<1.?1.f:g>max_gain?(float)max_gain:(float)g;
}

void talkman_windows_aec_native(void *ctx,unsigned type,const void *parameter,void *out,int status){
 /* The AIS adapter leaves its LED-estimation output flag (+0x60) set after an
  * LED-assisted AF scan ends; the AEC port then stays in AF estimation, keeps
  * PRECAPTURE and swallows the next precapture trigger (no pre-flash, flash photo
  * on the ambient exposure). Clear it once no AIS LED sequence is active. */
 if(type==57&&out&&ctx&&get32(out,0x60)&&!ais_led_busy(ctx)&&!get32(ctx,0x8d3c)){static unsigned cleared;uint32_t z=0;memcpy((uint8_t *)out+0x60,&z,4);if(cleared++<20)LOG("AIS_LED_STALE_CLEARED frame=%u",get32(out,0x8c));}
 if(type==57&&out&&ctx){ /* trace AIS LED output/handle state transitions (diagnostic, rate-limited) */
  static uint32_t last[8];static unsigned traces;
  uint32_t now[8]={get32(out,0x60),get32(out,0x64),get32(out,0x68),get32(out,0x90),get32(ctx,0x8d2c),get32(ctx,0x8d40),get32(ctx,0x8d68),get32(ctx,0x8d3c)};
  if(memcmp(now,last,sizeof now)&&traces++<200){memcpy(last,now,sizeof now);LOG("AIS_LED_TRACE frame=%u out60=%u out64=%u out68=%u out90=%u preflash=%u focus=%u strobe=%u ledEstAF=%u",get32(out,0x8c),now[0],now[1],now[2],now[3],now[4],now[5],now[6],now[7]);}
 }
 if(ctx&&type==2&&parameter){
  int req=(int32_t)get32(parameter,8);static unsigned reports;
  pthread_mutex_lock(&ev_guard);unsigned slot=4;
  for(unsigned i=0;i<4;++i)if(ev_requests[i].ctx==ctx){slot=i;break;}
  if(slot==4)for(unsigned i=0;i<4;++i)if(!ev_requests[i].ctx){slot=i;break;}
  if(slot==4)slot=0;
  ev_requests[slot].ctx=ctx;ev_requests[slot].ev=req;ev_requests[slot].valid=1;
  pthread_mutex_unlock(&ev_guard);
  if(reports++<16)LOG("WINDOWS_EV_REQUEST requested=%d nativeStatus=%d nativeEV=%d",req,status,(int32_t)get32(ctx,0x12c4));
 }
 if(ctx&&(type==TALKMAN_NATIVE_AEC_ROI_RECT||type==17||type==40||type==47)&&
    __atomic_load_n(&touch_observing,__ATOMIC_ACQUIRE))
  touch_native(ctx,type,parameter);
 if(ctx&&(type==17||type==21||type==40||type==47)&&(talkman_windows_aec_mode_v1()||awb_face_enabled()))
  face_update(ctx,type,parameter);
 if(!ctx||(!status&&type!=35&&type!=2)||(type!=2&&type!=16&&type!=35&&type!=40&&type!=42&&type!=57))return;
 if(type==16&&parameter){
  uint32_t lo=get32(parameter,8),hi=get32(parameter,12);unsigned slot=4;
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i)if(fps_inputs[i].owner==ctx){slot=i;break;}
  if(slot==4)for(unsigned i=0;i<4;++i)if(!fps_inputs[i].owner){slot=i;break;}
  if(slot<4&&lo>=256&&lo<=hi&&hi<=120u*256u)fps_inputs[slot]=(struct fps_input){ctx,lo,hi};
  pthread_mutex_unlock(&guard);
  if(talkman_windows_aec_mode_v1())LOG("ORIGINAL_AEC_FPS nativeMinQ8=%u nativeMaxQ8=%u nativeReturn=%d",lo,hi,status);
 }
 unsigned ll=get32(ctx,0x43b0),vt=get32(ctx,0x43ac),fl=get32(ctx,0x4398),profile=2;
 for(unsigned i=0;i<2;++i)if(talkman_timing_mode_valid(i,ll,vt,fl))profile=i;if(profile>1)return;
 struct talkman_aec_limits limits={.version=1,.profile=profile,.line_length=ll,.vt_clock=vt,.nominal_fll=fl};
 uint32_t physical_fps=(uint64_t)vt*256u/((uint64_t)ll*fl),min=0,max=0;
 /* Native FPS op16 often precedes native sensor configuration. Keep only
  * the actual tracked-context input until that context is destroyed. */
 pthread_mutex_lock(&guard);for(unsigned i=0;i<4;++i)if(fps_inputs[i].owner==ctx){min=fps_inputs[i].min;max=fps_inputs[i].max;break;}pthread_mutex_unlock(&guard);
 if(!physical_fps||physical_fps>120u*256u)return;
 const uint32_t requested_min=min,requested_max=max;
 if(max<256||max>physical_fps)max=physical_fps;if(min<256||min>max)min=max;
 limits.min_fps_q8=min;limits.max_fps_q8=max;limits.min_exposure_us=((uint64_t)ll*1000000u+vt-1u)/vt;
 uint32_t period=256000000u/min,margin=((uint64_t)(profile?9u:20u)*ll*1000000u+vt-1u)/vt;
 if(period<=margin||period>1000000u||sensor_limits(profile,&limits))return;limits.max_exposure_us=period-margin;
 int ev=requested_ev(ctx,(int32_t)get32(ctx,0x12c4)),locked=get32(ctx,0x4808)!=0;if(ev< -18||ev>18)return; /* Windows +-3 EV */
 pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 if(s->win_limit){
  uint32_t cap=talkman_aec_frame_limit(s->video,requested_min,requested_max);
  if(cap<limits.max_exposure_us)limits.max_exposure_us=cap;
 }
 /* Floor after taking both limits. Nearest-line rounding and hand-over
  * slew must not consume the reserved lines of the allowed frame. */
 const int guard_frame=s->win_limit||(s->win_video&&s->video);
 const uint32_t frame_lines=(guard_frame||(s->winlock&&locked))?
     (uint64_t)limits.max_exposure_us*vt/((uint64_t)ll*1000000u):0;
 if(s->owner!=ctx||memcmp(&s->limits,&limits,sizeof(limits))){
  const int hold=s->winlock&&locked&&s->applied&&s->owner==ctx;
  s->owner=ctx;s->limits=limits;s->face=(struct talkman_front_face){0};s->rear_ae.last_us=0;
  talkman_rear_flash_win_reset(&s->rear_flash,s->rear_flash.enabled);s->rear_flash_slew_reports=0;
  invalidate(s);
  if(hold)s->applied=1;
 }
 if(s->ev!=ev){s->ev=ev;s->reports=s->applications=0;++s->generation;s->pending=s->have=0;tone_cache_clear(s);if(!locked)s->applied=0;}
 if(s->locked!=locked)s->applications=0;
 if(s->locked&&!locked)invalidate(s);s->locked=locked;
 if(s->locked)touch_clear(s);
 touch_stream_allowed(s);
 if((type==2||type==35)&&talkman_windows_aec_mode_v1())LOG("ORIGINAL_AEC_CONTROL profile=%u nativeType=%u nativeReturn=%d locked=%d EVsixths=%d",profile,type,status,locked,ev);
 int selected=talkman_windows_aec_mode_v1();
 if(type!=57||!out||get32(out,0xca0)!=1||!selected){pthread_mutex_unlock(&guard);return;}
 const int af_trace=!profile&&af_trace_enabled();
 if(s->native_reports++<(s->rear_start?100u:8u)||af_trace)LOG("NATIVE_AEC_SOF profile=%u frame=%u lines=%u gain=%f time=%f ISO=%u settled=%u flash=%u/%u/%u lock=%d EVsixths=%d",profile,get32(out,0x8c),get32(out,8),get_float(out,4),get_float(out,0x7c),get32(out,0x30),get32(out,0),get32(out,0x60),get32(out,0x68),get32(out,0x90),locked,ev);
 uint64_t now=now_us();uint64_t max_age=(uint64_t)256000000u/min+250000u;
 talkman_fnf_led_update(&s->fnf_led,(get32(ctx,0x8d2c)?TALKMAN_FNF_LED_PREFLASH:0)|
     (get32(ctx,0x8d40)?TALKMAN_FNF_LED_FOCUS:0)|(get32(ctx,0x8d68)?TALKMAN_FNF_LED_STROBE:0),now,get32(out,0x8c));
 const struct talkman_aec_reply *r=s->have&&now>=s->received&&now-s->received<=max_age?&s->result:NULL;
 if(locked&&s->applied)r=&s->held;
 else if(locked&&s->winlock)r=NULL; /* No Windows application to hold. */
 /* Clark AIS ctx+0x1254 selects OFF (0), AUTO (1) or ON (2).
  * out+0x90 is the current flash decision, so AUTO can change it on every frame.
  * With flashnative=1 (and rearflashwin=0), keep native metering from flash-mode
  * setup through still. With rearflashwin=1, Windows AE drives rear AUTO/ON
  * preview and hands over early with hysteresis and slew for flash sequences.
  * NOT 1:1 with Windows, which keeps one AE and decides about the flash itself. */
 uint32_t led_mode=get32(ctx,0x1254);
 char flash_native[PROP_VALUE_MAX]={0};
 const int flash_native_prop=__system_property_get("persist.camera.talkman.flashnative",flash_native)==1 &&
     flash_native[0]=='1';
 if(s->front_start&&s->active&&!s->front_first_sof){s->front_first_sof=now;talkman_front_start_begin(&s->front_ae,now);}
 uint16_t ag=0;
 uint32_t dg=0,us=0,lines=0;
 float gain=0;
 if(r){
  memcpy(&ag,r->original_AE+0x12,2);dg=get32(r->original_AE,0x1c);us=get32(r->original_AE,0);
  lines=((uint64_t)us*vt+(uint64_t)ll*500000u)/((uint64_t)ll*1000000u);
  /* Quantization at the last legal line is still a settled solver result.
   * Don't mark it as a startup slew and starve AF in a dark scene. */
  if(guard_frame&&lines>frame_lines)lines=frame_lines;
  gain=(float)((double)ag*dg/65536.);
  if(s->winlock&&locked){
   const uint32_t cap=sensor_max_lines(profile);
   locked_exposure(s,cap<frame_lines?cap:frame_lines,&lines,&gain);
   us=((uint64_t)lines*ll*1000000u+vt/2u)/vt;
  }
 }
 const uint32_t native_frame=get32(out,0x8c);
 const double native_product=talkman_front_start_product(get32(out,8),ll,vt,get_float(out,4));
 double windows_product=r?talkman_front_start_product(lines,ll,vt,gain):0;
 unsigned rear_flash_slew=0;
 const struct talkman_rear_flash_input rfi={
  .now_us=now,.reply_received_us=r==&s->result?s->received:now,
  .profile=profile,.selected=selected,.active=s->active,.manual=s->manual,
  .locked=locked,.has_reply=!!r,.flash_native_prop=flash_native_prop,
  .led_mode=led_mode,.out60=get32(out,0x60),.out68=get32(out,0x68),.out90=get32(out,0x90),
  .preflash=get32(ctx,0x8d2c),.focus_led=get32(ctx,0x8d40),.strobe=get32(ctx,0x8d68),
  .led_est_af=get32(ctx,0x8d3c),.fnf_led_flags=s->fnf_led.flags,.fnf_led_since_us=s->fnf_led.since_us,
  .native_product=native_product,.windows_product=windows_product};
 unsigned fallback=talkman_aec_select_route(&s->rear_flash,&rfi,&rear_flash_slew);
 if(!profile)s->af_preview_sof=!fallback&&!locked&&!ev&&!led_mode&&!get32(ctx,0x8d3c)?now:0;
 /* Front start (AUTO, EV 0, not locked): the native exposure stays in control
  * until it has settled and the Windows request agrees with it. */
 const int front_auto=s->front_start&&s->front_first_sof&&!locked&&!s->ev&&(!fallback||fallback==5);
 if(front_auto){
  talkman_front_start_note_native(&s->front_ae,native_frame,native_product);
  if(!fallback){
   int takeover=0;
   const int wait=talkman_front_start_gate(&s->front_ae,now,r->frame,windows_product,native_product,&takeover);
   if(takeover)
    LOG("RE16_FRONT_START_AE_TAKEOVER reason=%s nativeFrame=%u statsFrame=%u elapsedMs=%u nativeUsGain=%.0f windowsUsGain=%.0f",
        takeover==TALKMAN_FRONT_START_BY_SETTLED?"settled":"timeout",native_frame,r->frame,
        (unsigned)((now-s->front_ae.first_us)/1000u),native_product,windows_product);
   if(wait){
    fallback=7;
    if(s->front_wait_reports++<12)
     LOG("RE16_FRONT_START_AE_WAIT reason=%s nativeFrame=%u statsFrame=%u runFrame=%u nativeUsGain=%.0f windowsUsGain=%.0f",
         wait==TALKMAN_FRONT_START_DISAGREE?"disagree":"settling",native_frame,r->frame,
         s->front_ae.run_frame,native_product,windows_product);
   }
  }
 }
 if(fallback!=s->fallback){s->rear_ae.last_us=0;s->fallback=fallback;if(selected==2)LOG("ORIGINAL_AEC_ROUTE profile=%u route=%s reason=%u",profile,fallback?"native":"original",fallback);}
 if(tone_diag_enabled())
  LOG("WIN_TONE_SOF profile=%u session=%08x epoch=%llu generation=%u aecSof=%u statsFrame=%u statsUs=%llu sofObserveUs=%llu route=%u lock=%d",
      profile,s->session,(unsigned long long)s->epoch,s->generation,get32(out,0x8c),r?r->frame:0,
      (unsigned long long)(r==&s->result?s->received:0),(unsigned long long)now,fallback,locked);
 if(af_trace)LOG("RE16_AF_AE_SOF frame=%u session=%08x route=%u src=%u targetUs=%u gain=%.5f settled=%u distance=%d valid=%d nominalFll=%u",
     native_frame,s->session,fallback,r?r->frame:0,us,gain,r?r->original_AE[0x3a]:0,
     r?af_dark_distance(r->original_AE[0x40]):0,!!r,fl);
 const uint32_t requested_lines=fallback?get32(out,8):lines;
 const float requested_gain=fallback?get_float(out,4):gain;
 /* This is an opt-in comparison of native callback values against the existing
  * ambient-only worker reply. It does not participate in AE routing or write
  * output, ACK, LED state or any other control. Both grids are measurements,
  * not detection of mains/monitor frequency. */
 if(!profile&&s->rear_shadow.enabled){
  char shadow[PROP_VALUE_MAX]={0};
  const int n=__system_property_get(TALKMAN_REAR_SHADOW_PROP,shadow);
  if(!talkman_rear_shadow_enabled(n,shadow[0]))s->rear_shadow.enabled=0;
  else if(r&&r==&s->result){
   const struct talkman_rear_shadow_observation o={
    .now_us=now,.received_us=s->received,.epoch=s->epoch,.reply_epoch=r->epoch,
    .generation=s->generation,.reply_generation=r->generation,.sequence=r->sequence,
    .source_frame=r->frame,.native_frame=native_frame,.native_lines=requested_lines,
    .line_length=ll,.vt_clock=vt,.shadow_us=us,.profile=profile,.selected=selected,
    .active=s->active,.manual=s->manual,.locked=locked,.ev=ev!=0,.fallback=fallback,
    .led_mode=led_mode,.busy=get32(out,0x60)||get32(out,0x68)||ais_led_busy(ctx)||get32(ctx,0x8d3c)||
       !s->fnf_led.since_us||now<s->fnf_led.since_us||now-s->fnf_led.since_us<TALKMAN_FNF_DARK_SETTLE_US,
    .latest_result=s->have&&!r->status&&r->profile==0,.source_led_clear=s->rear_shadow_source_led_clear};
   struct talkman_rear_shadow_measurement m;
   if(talkman_rear_shadow_note(&s->rear_shadow,&o,&m))
    LOG("RE16_REAR_SHADOW session=%08x epoch=%llu generation=%u seq=%u route=6 mode=%u decision=%u nativeFrame=%u statsFrame=%u ageUs=%llu nativeRequestUs=%u nativeGain=%f shadowUs=%u shadowGain=%f nativeGrid50=%u nativeGrid60=%u shadowGrid50=%u shadowGrid60=%u physical_frame_bound=false ambient_shadow=true",
        s->session,(unsigned long long)o.epoch,o.generation,o.sequence,o.led_mode,get32(out,0x90),
        o.native_frame,o.source_frame,(unsigned long long)m.age_us,m.native_us,requested_gain,m.shadow_us,gain,
        m.native50_us,m.native60_us,m.shadow50_us,m.shadow60_us);
  }
 }
 int limited=0;
 if(front_auto&&!fallback){
  /* After the hand-over follow Windows with a bounded per-SOF step. */
  const double cap=talkman_front_start_slew(&s->front_ae,now,windows_product,native_product);
  if(cap!=windows_product){
   const uint32_t max_lines=(uint32_t)((uint64_t)limits.max_exposure_us*vt/((uint64_t)ll*1000000u));
   lines=talkman_front_start_lines_for(cap,ll,vt,requested_lines,requested_gain,max_lines);
   limited=lines!=requested_lines;
   if(limited&&s->front_limit_reports++<24)
    LOG("RE16_FRONT_START_AE_LIMIT route=original nativeFrame=%u statsFrame=%u budgetUsGain=%.0f requestedLines=%u appliedLines=%u gain=%f",
        native_frame,r->frame,cap,requested_lines,lines,requested_gain);
  }
  talkman_front_start_applied(&s->front_ae,talkman_front_start_product(lines,ll,vt,gain));
 }else if(front_auto)
  talkman_front_start_applied(&s->front_ae,native_product);
 if(fallback){
  double applied_native_product=native_product;
  /* Non-LED early hand-over to native (re16.rearflashwin=1): slew from the
   * last applied exposure so the route transition produces no brightness jump.
   * Active LED / precapture / strobe exposures are never modified. */
  if(!profile&&s->rear_flash.enabled&&rear_flash_slew&&!locked){
   const double target=talkman_rear_flash_slew_step(&s->rear_flash,native_product);
   if(target!=native_product){
    uint32_t adj_lines=requested_lines,adj_iso=get32(out,0x30),max_nat=65515u;
    char long_nat[PROP_VALUE_MAX]={0};
    if(__system_property_get("persist.vendor.camera.talkman.re16.aeclong",long_nat)==1&&long_nat[0]=='1')
     max_nat=398407u;
    float adj_gain=requested_gain;
    if(guard_frame&&frame_lines<max_nat)max_nat=frame_lines;
    if(talkman_rear_flash_adjust_exposure(target,ll,vt,max_nat,limits.max_total_q8/256.f,
                                          &adj_lines,&adj_gain,&adj_iso)&&(!guard_frame||adj_lines<=max_nat)){
     float adj_sec=(float)((double)adj_lines*ll/vt);
     const uint32_t settled=0;
     memcpy((uint8_t *)out+4,&adj_gain,4);memcpy((uint8_t *)out+8,&adj_lines,4);
     memcpy((uint8_t *)out+0x7c,&adj_sec,4);memcpy((uint8_t *)out+0x30,&adj_iso,4);
     memcpy(out,&settled,4);
     memcpy((uint8_t *)ctx+0x12e4,&adj_lines,4);memcpy((uint8_t *)ctx+0x12e8,&adj_gain,4);
     applied_native_product=talkman_front_start_product(adj_lines,ll,vt,adj_gain);
     if(s->rear_flash_slew_reports++<32)
      LOG("RE16_REAR_FLASH_WIN_SLEW route=native nativeFrame=%u lines=%u->%u gain=%f->%f product=%.0f->%.0f",
          native_frame,requested_lines,adj_lines,requested_gain,adj_gain,native_product,applied_native_product);
    }
   }
  }
  /* The current AUTO-flash decision (+0x90) is distinct from an active
   * LED sequence. Keep native AE ownership and leave all flash bits intact. */
  if(s->rear_start&&fallback==6&&led_mode==1&&!locked&&!s->ev&&
     !get32(out,0x60)&&!get32(out,0x68)&&!ais_led_busy(ctx)&&!get32(ctx,0x8d3c)){
   const float applied=talkman_rear_start_gain(&s->rear_ae,now,requested_lines,requested_gain,
                                                limits.max_total_q8/256.f);
   if(applied!=requested_gain){
    const uint32_t settled=0;
    const uint32_t native_iso=get32(out,0x30);
    const uint32_t iso=(uint32_t)((double)native_iso*applied/requested_gain+.5);
    memcpy((uint8_t *)out+4,&applied,4);memcpy((uint8_t *)ctx+0x12e8,&applied,4);
    memcpy((uint8_t *)out+0x30,&iso,4);memcpy(out,&settled,4);
    applied_native_product=talkman_front_start_product(requested_lines,ll,vt,applied);
    if(s->rear_start_reports++<32)
     LOG("RE16_REAR_START_AE_SLEW nativeFrame=%u route=6 lines=%u requestedGain=%f appliedGain=%f elapsedUs=%llu",
         get32(out,0x8c),requested_lines,requested_gain,applied,
         (unsigned long long)(now-s->rear_ae.first_us));
   }
  }else if(s->rear_start){
   s->rear_ae.product=0;s->rear_ae.last_us=0;
  }
  if(!profile&&s->rear_flash.enabled)
   talkman_rear_flash_note_applied(&s->rear_flash,applied_native_product);
  pthread_mutex_unlock(&guard);return;
 }
 uint32_t max_lines=sensor_max_lines(profile);
 if(guard_frame&&frame_lines<max_lines)max_lines=frame_lines;
 if(!lines||lines>max_lines){
  if(!profile&&s->rear_flash.enabled)
   talkman_rear_flash_note_applied(&s->rear_flash,native_product);
  pthread_mutex_unlock(&guard);return;
 }
 /* Original ISO stays in its factory domain inside the engine. The existing
  * Clark public sensitivity domain has measured base50 on both sensors;
  * convert only that interface value, preserving actual physical gains. */
 uint32_t iso=((uint64_t)get32(r->original_AE,0x44)*50u+r->factory_base_iso/2)/r->factory_base_iso;
 if(s->winlock&&locked){
  double scaled=(double)s->held_iso*gain/s->held_gain+.5;
  iso=scaled<1.?1u:scaled>UINT32_MAX?UINT32_MAX:(uint32_t)scaled;
 }
 if(!profile&&s->rear_flash.enabled&&rear_flash_slew&&!locked){
  const double win_prod=talkman_front_start_product(lines,ll,vt,gain);
  const double target=talkman_rear_flash_slew_step(&s->rear_flash,win_prod);
  if(target!=win_prod){
   const uint32_t orig_lines=lines;
   const float orig_gain=gain;
   if(talkman_rear_flash_adjust_exposure(target,ll,vt,max_lines,limits.max_total_q8/256.f,
                                         &lines,&gain,&iso)){
    limited=1;
    if(s->rear_flash_slew_reports++<32)
     LOG("RE16_REAR_FLASH_WIN_SLEW route=original nativeFrame=%u lines=%u->%u gain=%f->%f product=%.0f->%.0f",
         native_frame,orig_lines,lines,orig_gain,gain,win_prod,
         talkman_front_start_product(lines,ll,vt,gain));
   }
  }
 }
 if(lines>65515u&&!profile&&s->applications<12)
  LOG("RE16_AEC_LONG frame=%u lines=%u cap=%u exposureUs=%u",r->frame,lines,max_lines,us);
 const uint64_t line_us=(uint64_t)lines*ll*1000000u;
 if(limited)us=(line_us+vt/2u)/vt;
 float seconds=(float)((double)lines*ll/vt);
 memcpy((uint8_t *)out+4,&gain,4);memcpy((uint8_t *)out+8,&lines,4);memcpy((uint8_t *)out+0x7c,&seconds,4);memcpy((uint8_t *)out+0x30,&iso,4);
 uint32_t settled=limited?0:r->original_AE[0x3a];memcpy(out,&settled,4);
 memcpy((uint8_t *)ctx+0x12e4,&lines,4);memcpy((uint8_t *)ctx+0x12e8,&gain,4);
 if(!profile&&s->rear_flash.enabled)
  talkman_rear_flash_note_applied(&s->rear_flash,talkman_front_start_product(lines,ll,vt,gain));
 if(!limited&&r==&s->result&&s->gamma.magic==TALKMAN_GAMMA_MAGIC&&
    s->gamma.sequence==r->sequence&&s->gamma.frame==r->frame){
  s->applied_gamma=s->gamma;s->applied_gamma_time=s->received;
 }else s->applied_gamma_time=0;
 int32_t tone_idx=0;
 const uint32_t aec_sof=get32(out,0x8c);
 if(!limited&&!locked&&r==&s->result&&s->result_lut.present&&frame_lut_enabled()&&
    micopt_select(&s->micopt,r,&s->result_lut,s->session,aec_sof,s->received)&&
    (s->applications<24||s->applications%100==0))
  LOG("RE16_LA40_BIND profile=%u session=%08x stats=%u sof=%u seq=%u generation=%u",
      profile,s->session,r->frame,aec_sof,r->sequence,r->generation);
 const uint32_t tone_gain_q8=(uint32_t)((uint64_t)ag*dg>>8);
 const int tone_mode=tone_re16_mode();
 /* NOT 1:1 with Windows. Do not bind a solver index to a limited exposure in mode 2. */
 if(profile<(unsigned)tone_mode&&(tone_mode!=2||!limited)&&r==&s->result&&!s->ev&&!locked&&s->received&&
    aec_sof&&(int32_t)(aec_sof-r->frame)>=0&&tone_gain_q8>=256u&&tone_gain_q8<=65536u&&
    talkman_aec_tone_unpack(r->reserved,&tone_idx)){
  if(r->sequence!=s->tone_last_sequence){
   ++s->tone_count;
   s->tone_last_sequence=r->sequence;
  }
  s->tone_ring[s->tone_ring_head]=(struct windows_tone_sample){
   .epoch=r->epoch,.time_us=s->received,.session=s->session,.profile=profile,
   .aec_frame=aec_sof,.source_frame=r->frame,.index=tone_idx,
   .gain_q8=tone_gain_q8,.count=s->tone_count,.settled=settled};
  s->tone_ring_head=(s->tone_ring_head+1u)&7u;
  if(s->tone_reports++<16||s->tone_reports%120==0)
   LOG("RE16_TONE_INDEX profile=%u session=%08x epoch=%llu aecSof=%u sourceFrame=%u index=%d gainQ8=%u count=%u settled=%u",
       profile,s->session,(unsigned long long)r->epoch,aec_sof,r->frame,tone_idx,tone_gain_q8,s->tone_count,settled);
 }
 s->held=*r;s->applied=1;
 /* NOT 1:1 with Windows. Hold the actual post-slew application, including
  * startup, independently of any locked results returned by the solver. */
 if(s->winlock&&!locked){
  s->held_lines=lines;s->held_gain=gain;s->held_iso=iso;s->held_ll=ll;s->held_vt=vt;
 }
 if(!profile){
  s->af_applied_us=limited?0:now;
  s->af_et=(uint32_t)((double)seconds*1000000.0+.5);
  s->af_gain=(uint32_t)(gain*256.f+.5f);
 }
 if(limited){
  memcpy(s->held.original_AE,&us,sizeof(us));
  s->held.original_AE[0x3a]=0;
 }
 if(s->applications++<24||s->applications%100==0||af_trace)LOG("ORIGINAL_AEC_APPLIED profile=%u sourceFrame=%u nativeFrame=%u targetUs=%u lines=%u gain=%f nativeISO=%u factoryISO=%u converged=%u lock=%d source=%s",profile,r->frame,get32(out,0x8c),us,lines,gain,iso,get32(r->original_AE,0x44),settled,locked,limited?"startup-limited":"original-116-byte-result");
 pthread_mutex_unlock(&guard);
}
EXPORT int talkman_windows_aec_tone_sample_v1(unsigned profile,uint32_t session,uint32_t aec_frame,
 struct windows_tone_sample *out){
 if(profile>=(unsigned)tone_re16_mode()||!session||!aec_frame||!out||talkman_windows_aec_mode_v1()!=2)return 1;
 int status=1;
 pthread_mutex_lock(&guard);
 const struct ae_state *s=state+profile;
 if(s->owner&&s->active&&!s->manual&&!s->ev&&!s->locked&&!s->fallback){
  for(unsigned i=0;i<8;++i){
   const struct windows_tone_sample *c=&s->tone_ring[(s->tone_ring_head+7u-i)&7u];
   if(c->epoch&&c->epoch==s->epoch&&c->profile==profile&&
      c->session==session&&c->aec_frame==aec_frame){
    *out=*c;
    status=0;
    break;
   }
  }
 }
 pthread_mutex_unlock(&guard);
 return status;
}
/* E5 LUKA 19: the LA40 consumer (isp_re16_ioctl.h, priority 1) asks for the original MICOPT ContrastLUTY. The AEC worker
 * (original_aec_engine.h, re16.la40=1) writes one seqlock file per camera; the freshest valid one is returned.
 * mono_us is the worker's CLOCK_MONOTONIC (same clock domain); the consumer applies its own age limit. */
EXPORT int talkman_windows_aec_contrast_lut_v2(uint32_t sof,uint64_t pix_us,
 struct talkman_re16_la40_lut *out){
 if(!out||!frame_lut_enabled()||talkman_windows_aec_mode_v1()!=2)return 1;
 int status=1;
 pthread_mutex_lock(&guard);
 /* The VFE event does not carry a camera/session ID. Reject ambiguity. */
 if(!!state[0].active!=!!state[1].active){
  unsigned profile=!!state[1].active;
  const struct ae_state *s=state+profile;
  if(s->owner&&!s->manual&&!s->locked&&!s->fallback&&s->applied&&s->start&&s->start<=pix_us&&
     micopt_match(&s->micopt,profile,s->session,s->epoch,s->generation,sof,pix_us,now_us(),out))
   status=0;
 }
 pthread_mutex_unlock(&guard);
 return status;
}
EXPORT int talkman_windows_aec_contrast_lut_v1(struct talkman_re16_la40_lut *out){
 if(!out||frame_lut_enabled())return 1;
 struct talkman_micopt_file f[2];
 const int ok[2]={talkman_micopt_read(TALKMAN_MICOPT_PATH_REAR,0,&f[0]),talkman_micopt_read(TALKMAN_MICOPT_PATH_FRONT,1,&f[1])};
 int pick=-1;
 for(int i=0;i<2;++i)if(ok[i]&&(pick<0||f[i].mono_us>f[pick].mono_us))pick=i;
 if(pick<0)return 1;
 memset(out,0,sizeof(*out));
 out->version=TALKMAN_RE16_LA40_LUT_VERSION;out->profile=f[pick].profile;out->frame=f[pick].frame;
 out->mono_us=f[pick].mono_us;out->source=1u;out->tone_index=-1;
 memcpy(out->lut_y,f[pick].lut,256);
 return 0;
}
