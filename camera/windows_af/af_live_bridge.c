/* Original single and continuous autofocus. Same-frame histogram and BG
 * feed original Windows math. PDAF metadata can be examined in the worker. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <pthread.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <sys/time.h>
#include <time.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include <linux/videodev2.h>
#include "af_protocol.h"
#include "af_exchange_io.h"
#include "af_geometry.h"
#include "af_zoom.h"
#include "af_pdaf_wire.h"
#include "af_lens_command.h"
#include "af_lens_frame.h"
#include "af_restore_sof_progress.h"
#include "af_bf_hpf.h"
#include "af_caf_controls.h"
#include "af_ae_dark.h"
#include "af_flat_guard.h"
/* The standalone bridge replay has no AEC provider. */
extern void talkman_af_preview_status(uint32_t,uint32_t,unsigned) __attribute__((weak));
extern int talkman_af_applied_distance(uint32_t,uint64_t,uint64_t,uint32_t,uint32_t,
 unsigned,int16_t *) __attribute__((weak));
extern int talkman_af_face_rect_v1(uint64_t,uint32_t,uint32_t,uint32_t *) __attribute__((weak));
/* X1 face AF for the rear camera (the only one with a lens). Default off. */
#define AF_FACE_PROP "persist.vendor.camera.talkman.re16.afface"
/* Current v1 producer limit: TALKMAN_FACE_MAX_AGE_US in windows_aec/front_face.h. */
#define AF_FACE_MAX_AGE_US 250000u
#include "af_measure_cache.h"
#include "af_rgb_cache.h"
#include "original_af_ae.h"
#include "talkman_ois_mode.h"
#include "../talkman_diagpack.h"
#ifndef AF_SOCKET
#define AF_SOCKET "/data/vendor/camera/windows-af.sock"
#endif
#define LOG(...) __android_log_print(4,"TalkmanWindowsAF",__VA_ARGS__)
typedef int (*set_fn)(void *,void *,void *);
typedef void (*process_fn)(void *,void *,void *);
static pthread_mutex_t guard=PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
struct af_live {
 uint8_t *object;int fd,owned,full,roi_ok,roi_active,phase;struct af_region roi;uint32_t physical,sequence,last_frame,frames,invalid_frames,last_status;
 uint64_t settling,deadline,search_deadline,sensor_start;struct af_geometry geometry;uint8_t backup[0xf8];
 unsigned analysis_reports,analysis_missing,ae_reports,lux_reports;struct af_native_aec aec;
 struct af_dark_gate dark_gate;
 int dark_preview;
 struct af_rgb_request *rgb_wire;unsigned rgb_reports;
 /* Continuous AF (native mode3): original NIPS mode1, controls0 preview /4
  * video run mode (native type22 value2). caf_terminal is the last original
  * terminal state (4 focused /5 failed) for monitor state6 and locks. */
 struct af_lens_frame lens_frame;
 int frame_gate,windows_hpf,pd_motor,physical_ack,native_pdaf,native_modes,legacy_pdaf;uint32_t pending_terminal;
 struct af_region viewport;int cropped,roi_extended,video_crop,zoom_view,win_bf,win_geometry;
 int caf,caf_locked,caf_busy,caf_rgb;uint32_t runmode,caf_terminal;uint64_t caf_hold;
 /* RE16 B2/B3: frames spent waiting in phase 2 (restored donor config not yet
  * echoed by a BF frame), last logged begin() refusal, single-AF ROI fallback. */
 struct af_restore_sof_progress restore_sof;
 uint32_t restore_wait;int restore_wait_off,restore_quiet,restore_failure_emitted;char refusal[28];char refusal_logged[28];int roi_fallback;
 /* roi_why: why the last ROI request was rejected (0 none, 1 kind/count, 2 outside the sensor).
  * cfg_stale/stale_cfg: donor config restored by a timed-out restore (not refreshed since);
  * wait_timeouts/caf_off: consecutive restore timeouts, Windows CAF disabled for the session. */
 int roi_why,cfg_stale,wait_timeouts,caf_off;uint8_t stale_cfg[0xf8];
 unsigned pd_grid_misses;
 /* X1: this exchange's face rectangle (sensor pixels) and face window, plus log state. */
 uint32_t face_rect[4];int face_window,face_logged;
 /* NOT 1:1 with Windows: transport-loss classification and bounded single restart
  * budget for an active tap or locked CAF trigger (persist.camera.talkman.afretry). */
 int last_exchange_transport,trigger_restarts;
 struct talkman_shm channel;
 int lost_channel;
};
static struct af_live slots[4];
static void (*pack)(void *,void *);static void (*focus_status)(void *,int,int);
static uint32_t get32(const void *p,unsigned o){uint32_t v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static void put32(void *p,unsigned o,uint32_t v){memcpy((uint8_t *)p+o,&v,4);}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
#include "../preview_diagnostics.h"
#include "af_measure_event.h"
static int enabled(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.windowsaf",v);return v[0]=='1'&&!v[1];}
/* Original continuous AF; persist.camera.talkman.windowscaf=0 keeps native
 * CAF (A/B for optical tests) while single AF stays original. */
static int caf_enabled(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.windowscaf",v);return strcmp(v,"0")!=0;}
static int af_opt_in(const char *property){
 char value[PROP_VALUE_MAX]={0};__system_property_get(property,value);
 return value[0]=='1'&&!value[1];
}
static int af_resume_enabled(const struct af_live *s){
 return s->owned&&af_opt_in("persist.vendor.camera.talkman.re16.afresume");
}
static int af_regions_enabled(void){return af_opt_in("persist.camera.talkman.afregions");}
static int af_video_enabled(void){return af_opt_in("persist.camera.talkman.afvideocaf");}
/* NOT 1:1 with Windows: bounded transport-error restart of an active trigger. */
#define AF_RETRY_MIN_REMAIN_US 1500000u
static int af_retry_enabled(void){return af_opt_in("persist.camera.talkman.afretry");}
static int af_retry_has_budget(const struct af_live *s,uint64_t now){
 if(s->deadline&&(now>=s->deadline||s->deadline-now<AF_RETRY_MIN_REMAIN_US))return 0;
 if(s->search_deadline&&(now>=s->search_deadline||s->search_deadline-now<AF_RETRY_MIN_REMAIN_US))return 0;
 return s->deadline!=0||s->search_deadline!=0;
}
/* Kill-switch props (default ON, "0" disables): unambiguous bug fixes.
 *  afreadout    restore the Windows session when the sensor readout changes
 *               even without native modes (RE16 B2a)
 *  afrestorewait give up an unanswered restore after AF_RESTORE_WAIT_FRAMES (B3) */
static int af_default_on(const char *property){
 char value[PROP_VALUE_MAX]={0};__system_property_get(property,value);
 return strcmp(value,"0")!=0;
}
#define AF_RESTORE_WAIT_FRAMES 120u
#define AF_RESTORE_MAX_TIMEOUTS 2
#define OIS_RUNTIME "/sys/module/msm_actuator/parameters/talkman_eaca_ois_runtime"
static int re16_ois_enabled(void){return af_opt_in("persist.vendor.camera.talkman.re16.ois");}
static int windows_ois_enabled(void){return af_opt_in("persist.camera.talkman.winois")||re16_ois_enabled();}
static int windows_ois_send(char command){
 int fd=open(OIS_RUNTIME,O_WRONLY|O_CLOEXEC);
 if(fd<0){
  int rc=-errno;
  LOG("WINOIS_RUNTIME command=%c open_error=%d",command,rc);
  return rc;
 }
 ssize_t n=write(fd,&command,1);
 int rc=n==1?0:(n<0?-errno:-EIO);
 close(fd);
 LOG("WINOIS_RUNTIME command=%c result=%d",command,rc);
 return rc;
}
TKD_WRITER(gAfDiag,"af");
static void windows_ois_apply(const struct af_live *s,uint32_t mode){
 if(!s->owned||mode<1||mode>3)return;
 int rc=talkman_ois_request(mode,windows_ois_send);
 const char *use=mode==1?"viewfinder":mode==2?"video":"still";
 LOG("WINOIS_REQUEST runmode=%u use=%s result=%d",mode,use,rc);
 if(tkd_enabled()){ /* W13b: the OIS target; lens position is not readable without the kernel */
  const struct tkd_ois request={mode,re16_ois_enabled()?1u:0u,rc};
  tkd_write(&gAfDiag,TKD_OIS,0,&request,sizeof(request),NULL,0);
 }
 if(re16_ois_enabled())
  LOG("RE16_OIS_REQUEST runmode=%u use=%s cmd=%c result=%d",mode,use,(char)('3'+mode),rc);
}
static int af_roi_supported(const struct af_live *s){
 return s->roi_ok&&(!s->roi_extended||af_regions_enabled());
}
static int af_centered_crop_mode(const struct af_live *s){
 /* V02 returns to viewfinder before Clark removes the centered VFE crop. */
 return s->runmode==2||(s->runmode==1&&af_resume_enabled(s));
}
static int af_video_view_supported(const struct af_live *s){
 return s->video_crop&&af_centered_crop_mode(s)&&!s->roi_active&&
        get32(s->object,0x3d5c)==3&&af_video_enabled()&&
        af_opt_in("persist.vendor.camera.talkman.re16.videocropaf");
}
static int af_view_supported(const struct af_live *s){
 return s->full||(s->cropped&&af_regions_enabled())||af_video_view_supported(s);
}
static struct af_region af_sensor_view(const struct af_live *s){
 return (struct af_region){0,0,get32(s->object,0x3b64),get32(s->object,0x3b60)};
}
/* Windows touch/face AF window: 20% x 35% of the viewport (DCC 0AEACA05 AF
 * block), centred on the touch rectangle and shifted to stay inside the view.
 * Same normalized centre/size convention as struct af_reply.window. The
 * engine itself produces this window, but only after its first measured
 * frame; a command-1 reset reply still carries the 55%x55% default, so the
 * single-AF BF window must be seeded from the touch here (see begin()). */
#define AF_TOUCH_WINDOW_W 0.20f
#define AF_TOUCH_WINDOW_H 0.35f
static int af_touch_window(const struct af_live *s,float window[4]){
 if(!s->roi_active)return 0;
 const struct af_region sensor=af_sensor_view(s);
 if(!sensor.width||!sensor.height)return 0;
 struct af_region view=sensor;
 if(s->cropped&&af_regions_enabled())view=s->viewport;
 const struct af_region roi=af_region_clip(s->roi,view);
 if(!roi.width||!roi.height)return 0;
 const float w=AF_TOUCH_WINDOW_W*((float)view.width/sensor.width),h=AF_TOUCH_WINDOW_H*((float)view.height/sensor.height);
 const float left=(float)view.x/sensor.width,top=(float)view.y/sensor.height;
 const float right=left+(float)view.width/sensor.width,bottom=top+(float)view.height/sensor.height;
 float cx=((float)roi.x+roi.width*.5f)/sensor.width,cy=((float)roi.y+roi.height*.5f)/sensor.height;
 if(cx<left+w*.5f)cx=left+w*.5f;else if(cx>right-w*.5f)cx=right-w*.5f;
 if(cy<top+h*.5f)cy=top+h*.5f;else if(cy>bottom-h*.5f)cy=bottom-h*.5f;
 window[0]=cx;window[1]=cy;window[2]=w;window[3]=h;
 return 1;
}
/* W4 uses the 1x fractions within the visible field. The NIPS zoom
 * minimum can exceed that field (e.g. 37% of CAMIF at 4x). Apply the
 * same constraint on BEGIN and on measured replies, retaining the real
 * NIPS grid and the ISP44 pixel counts. */
static int af_live_geometry(const struct af_live *s,struct af_reply *r,
                            struct af_geometry *g,uint32_t generation){
 const struct af_region sensor=af_sensor_view(s),view=s->viewport;
 if(!s->zoom_view)
  return af_geometry_policy(g,r,get32(s->object,0x3b64),get32(s->object,0x3b60),generation,s->win_geometry);
 if(!af_region_inside(view,sensor.width,sensor.height))return -1;
 /* 0x48b9d8 returns sensor coordinates, including the minimum BF size
  * at high zoom. Only ISP44 quantization belongs after this step. */
 if(s->win_bf||s->face_window)return af_geometry_policy(g,r,sensor.width,sensor.height,generation,s->win_geometry);
 if(!af_touch_window(s,r->window)){
  if(s->roi_active)return -1;
  r->window[0]=(view.x+view.width*.5f)/sensor.width;
  r->window[1]=(view.y+view.height*.5f)/sensor.height;
  r->window[2]=.55f*view.width/sensor.width;
  r->window[3]=.55f*view.height/sensor.height;
 }
 if(af_geometry_policy(g,r,sensor.width,sensor.height,generation,s->win_geometry))return -1;
 if(s->win_geometry)return 0; /* Core clamps in sensor space after composition. */
 /* Quantizing a touch against an odd viewport edge can round it out. */
 g->left=af_region_max(g->left,(view.x+1u)&~1u);
 g->top=af_region_max(g->top,(view.y+1u)&~1u);
 if(g->left+g->width>view.x+view.width||g->top+g->height>view.y+view.height)return -1;
 return 0;
}
static struct af_live *find(void *obj,int create){
 for(unsigned i=0;i<4;++i)if(slots[i].object==obj)return slots+i;
 if(create)for(unsigned i=0;i<4;++i)if(!slots[i].object){slots[i].object=obj;slots[i].fd=-1;return slots+i;}
 return NULL;
}
static int utilities(void){
 if(pack&&focus_status)return 1;
 void *h=dlopen("libmmcamera2_q3a_core.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 0;
 pack=dlsym(h,"af_util_pack_output");focus_status=dlsym(h,"af_util_update_focus_status");dlclose(h);
 return pack&&focus_status;
}
static void disconnect_worker(struct af_live *s){
 talkman_shm_close(&s->channel);
 if(s->fd>=0)close(s->fd);s->fd=-1;
}
static void native_gain_snapshot(struct talkman_gain_snapshot *snapshot){
 memset(snapshot,0,sizeof(*snapshot));
 void *h=dlopen("/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return;
 int (*get)(struct talkman_gain_snapshot *)=dlsym(h,"talkman_sensor_gain_snapshot_v1");
 if(get&&get(snapshot))memset(snapshot,0,sizeof(*snapshot));dlclose(h);
}
static int native_sensor_flag(const char *symbol)
{
 void *h=dlopen("/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!h)return 0;
 int (*enabled)(void)=dlsym(h,symbol);
 const int installed=enabled&&enabled();
 dlclose(h);
 return installed;
}
static int exchange(struct af_live *s,struct af_request *q,struct af_reply *r){
 s->last_exchange_transport=0;
 if(s->lost_channel){
  s->lost_channel=0;
  if(q->command!=1){s->last_exchange_transport=1;return -3;}
 }
 s->face_window=0;
 memset(s->face_rect,0,sizeof(s->face_rect));
 /* NOT 1:1 with Windows: negotiate only on a fresh socket, before any AF
  * command. Stage 1 closes on an unknown size, so reconnect once there. */
 for(int attempt=0;s->fd<0;++attempt){
  int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(fd<0){s->last_exchange_transport=1;return -1;}
  struct timeval t={0,100000};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t));setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
  struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,AF_SOCKET);
  struct ucred peer;socklen_t length=sizeof(peer);
  if(connect(fd,(void *)&a,sizeof(a))||getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&length)||peer.uid!=1006){close(fd);s->last_exchange_transport=1;return -2;}
  s->fd=fd;
  if(!attempt&&af_opt_in("persist.camera.talkman.afshm")){
   int rc=talkman_shm_offer(&s->channel,fd,sizeof(struct af_rgb_request)+sizeof(struct af_pd_sample));
   LOG("RE16_AF_SHM result=%d",rc);
   if(rc)disconnect_worker(s);
   if(rc<0){s->last_exchange_transport=1;return -2;}
  }
 }
 q->magic=TALKMAN_AF_MAGIC;q->version=TALKMAN_AF_VERSION;q->sequence=++s->sequence;
 q->physical=s->physical;q->viewport[2]=q->viewport[3]=1;q->zoom=1;
 if(s->owned){
  struct talkman_gain_snapshot gain;native_gain_snapshot(&gain);
  uint64_t now=now_us();struct talkman_aec_timing timing={0};
  int physical=!talkman_aec_timing_v1(0,s->sensor_start,now,gain.lines,&timing);
  int physical_used=0;struct original_af_ae ae;unsigned mask=af_native_aec_pack_physical(&s->aec,s->sensor_start,now,&gain,physical?&timing:NULL,&ae,&physical_used);
  const char *source="default";
  if(q->command==2&&s->dark_preview&&s->runmode==1&&!s->caf_locked&&!s->roi_active&&mask){
   uint32_t identity=s->rgb_wire&&s->rgb_wire->rgb.frame==q->frame?s->rgb_wire->rgb.identity:0;
   if(talkman_af_applied_distance&&talkman_af_applied_distance(identity,s->sensor_start,
      s->aec.time,s->aec.exposure_us,s->aec.total_gain_q8,ae.converged,&ae.distance_from_target)){
    source="windows";
    s->dark_gate=(struct af_dark_gate){0};
   }else if(af_dark_wait(&s->dark_gate,s->aec.time,s->aec.exposure_us,s->aec.total_gain_q8,ae.converged)){
    ae.distance_from_target=AF_DARK_WAIT_DISTANCE;
    source="native-wait";
   }else source=s->dark_gate.expired?"native-timeout":"native-open";
  }else if(q->command==2)s->dark_gate=(struct af_dark_gate){0};
  if(q->command==2&&af_opt_in("persist.camera.talkman.afdiag"))
   LOG("RE16_AF_AE_INPUT frame=%u seq=%u fields=%u etUs=%u gainQ8=%u analogQ8=%u settled=%u distance=%d source=%s stable=%u physical=%u busy=%u",
       q->frame,q->sequence,mask,ae.exposure_us,mask?s->aec.total_gain_q8:0,ae.analog_gain_q8,
       ae.converged,ae.distance_from_target,source,s->dark_gate.count,q->physical,q->busy);
  if(mask){
   q->flags|=4;memcpy(q->ae,&ae,sizeof(ae));
   if(mask==7u&&(q->flags&32u)){
    /* Same integer/fixed-point domain as original4522ea..452332. This is
     * latest AEC/register-program association, not an applied-frame tag.
     */
    uint64_t effective=(uint64_t)ae.exposure_us*gain.analog_q8*gain.digital_q8/65536u;
    if(effective&&effective<=0x7fffffffu){q->flags|=64u;q->reserved[0]=(uint32_t)effective;}
   }
   if(q->command==2&&s->ae_reports<8){
    LOG("ORIGINAL_AF_AEC frame=%u fields=%u exposureUs=%u analogQ8=%u converged=%u nativeTotalQ8=%u requestedQ8=%u componentsQ8=%u/%u source=%s %s",q->frame,mask,ae.exposure_us,ae.analog_gain_q8,ae.converged,s->aec.total_gain_q8,gain.requested_q8,gain.analog_q8,gain.digital_q8,physical_used?"fresh-native-mode-and-matching-register-program":"latest-native-AEC-and-register-program",s->dark_preview?"distance=W5 luxFlash=original-defaults":"luxDistanceFlash=original-defaults");++s->ae_reports;
   }
  }
 }
 struct af_region sensor=af_sensor_view(s),view=sensor;
 if((s->cropped&&af_regions_enabled())||af_video_view_supported(s)){
  view=s->viewport;
  if(!af_region_inside(view,sensor.width,sensor.height))return -4;
  af_region_normalize(q->viewport,view,sensor);
  q->zoom=1.0f/fmaxf(q->viewport[2],q->viewport[3]);
 }
 if(s->roi_active){
  struct af_region roi=af_region_clip(s->roi,view);
  if(roi.width&&roi.height){
   q->flags|=1;
   af_region_normalize(q->roi,roi,view);
  }
 }
 /* X1: Windows cnips3a_apply_face_roi (0x452fcc) makes the face the AF ROI through
  * 0x48cbd0(..., is_face=1), which a user ROI overrides (settings+0x1e1). The worker
  * refuses a ROI together with AF_DARK_NO_SWEEP, so that request goes without it. */
 int face_roi=0;
 if(!s->roi_active&&!s->roi_fallback&&!s->video_crop&&!(q->flags&AF_DARK_NO_SWEEP)&&
    talkman_af_face_rect_v1&&af_opt_in(AF_FACE_PROP)){
  /* v1 does not carry a session identity. Wait out its maximum event age
   * after the latest AF sensor configuration, so any accepted event cannot
   * predate that timestamp. Busy/absent results never reuse a prior face. */
  const uint64_t now=now_us();
  uint32_t rect[4];
  if(s->sensor_start&&now>=s->sensor_start&&now-s->sensor_start>=AF_FACE_MAX_AGE_US&&
     talkman_af_face_rect_v1(now,sensor.width,sensor.height,rect)>0){
   memcpy(s->face_rect,rect,sizeof(rect));
   const struct af_region face=af_region_clip((struct af_region){s->face_rect[0],s->face_rect[1],
       s->face_rect[2],s->face_rect[3]},view);
   if(face.width&&face.height){
    q->flags|=1;q->roi_type=1;
    af_region_normalize(q->roi,face,view);
    face_roi=1;
    /* The single-AF reset reply still carries the default window (no face yet). */
    s->face_window=q->command==2||q->mode==1;
   }
  }
 }
 if(face_roi!=s->face_logged){
  s->face_logged=face_roi;
  LOG("RE16_AF_FACE frame=%u active=%d rect=%u/%u/%u/%u",q->frame,face_roi,
      s->face_rect[0],s->face_rect[1],s->face_rect[2],s->face_rect[3]);
 }
 const void *wire=q;size_t wire_bytes=sizeof(*q),reply_bytes=sizeof(*r);struct af_rgb_reply full={0};void *reply=r;
 int rgb=q->command==2&&s->rgb_wire&&s->rgb_wire->rgb.frame==q->frame;
 if(rgb){s->rgb_wire->base=*q;s->rgb_wire->base.version=TALKMAN_AF_RGB_VERSION;wire=s->rgb_wire;wire_bytes=sizeof(*s->rgb_wire);reply=&full;reply_bytes=sizeof(full);}
 struct af_pd_sample phase;
 struct af_exchange_io io;
 int transport;
 const int rdi=q->command==2&&af_pd_rdi_enabled();
 const unsigned width=get32(s->object,0x3b64),height=get32(s->object,0x3b60);
 const int pd_win=af_pd_win_enabled();
 enum af_pd_layout layout=pd_win?af_pd_rdi_layout_win(width,height):af_pd_rdi_layout(width,height);
 if(rdi){
  if(s->native_pdaf)
   layout=af_pd_native_rdi_layout(width,height);
  else if(s->legacy_pdaf&&width==4992&&height==3744)
   layout=pd_win?AF_PD_LAYOUT_FULL_WIN_4992:AF_PD_LAYOUT_FULL; /* v25 mode 0, AF sees the cropped CAMIF view. */
 }
 const int pd_layout_ok=layout==AF_PD_LAYOUT_WIDE||(rdi&&layout!=AF_PD_LAYOUT_LEGACY);
 const int pd=q->command==2&&!q->busy&&pd_layout_ok&&
    af_pd_enabled()&&af_measure_attach_pd(s,q->frame,rdi?layout:AF_PD_LAYOUT_LEGACY,&phase);
 if(pd){
  s->pd_grid_misses=0;
  /* The normalized Clark position is only a contrast AF seed. An
   * acknowledged DAC plus the existing frame gate is required for phase. */
  phase.motor=s->pd_motor&&s->frame_gate&&s->physical_ack;
 }else{
  if(q->command==2&&!q->busy&&af_pd_enabled()&&af_pd_property("persist.camera.talkman.pdafgrid")){
   const unsigned misses=++s->pd_grid_misses;
   if(misses==1||misses%60==0){
    const unsigned pd_reports=af_measure_pd_reports(s);
    const char *reason=!pd_layout_ok?"layout-unsupported":!pd_reports?"no-rdi-divert":"frame-unmatched";
    LOG("PDAF_GRID_MISS frame=%u layout=%u rdi=%d orient=%d pdReports=%u size=%ux%u reason=%s",
        q->frame,(unsigned)layout,rdi,af_pd_orient_mode(),pd_reports,width,height,reason);
   }
  }
 }
 transport=af_exchange_request(s->fd,&s->channel,q->sequence,wire,&wire_bytes,
     &phase,pd?sizeof(phase):0,reply,reply_bytes,&io);
 if(transport||io.send_interrupted||io.receive_interrupted){
  LOG("RE16_AF_IO frame=%u seq=%u result=%d tx=%zd/%zu txErrno=%d txEINTR=%u rxAttempted=%d rx=%zd/%zu rxErrno=%d rxEINTR=%u",
      q->frame,q->sequence,transport,io.sent,wire_bytes,io.send_error,io.send_interrupted,
      io.receive_attempted,io.received,reply_bytes,io.receive_error,io.receive_interrupted);
 }
 if(transport){s->last_exchange_transport=1;disconnect_worker(s);return -3;}
 if(rgb){*r=full.base;
  if(full.version!=TALKMAN_AF_RGB_VERSION||full.source_frame!=q->frame||full.identity!=s->rgb_wire->rgb.identity||full.h!=64||full.v!=48){disconnect_worker(s);return -6;}
  if(s->rgb_reports++<8)LOG("ORIGINAL_AF_RGB frame=%u sourceFrame=%u identity=%08x grid=%ux%u normalizedFnv=%08x producer=completed-ISP44-BG converter=original493368 sameFrame=true",q->frame,full.source_frame,full.identity,full.h,full.v,full.normalized_fnv);
 }
 if(r->magic!=q->magic||r->sequence!=q->sequence||r->frame!=q->frame){
  LOG("RE16_AF_IO_REPLY_MISMATCH frame=%u seq=%u",q->frame,q->sequence);
  s->last_exchange_transport=1;disconnect_worker(s);return -3;
 }
 if(r->status){LOG("RE16_AF_IO_WORKER_STATUS frame=%u seq=%u status=%u",q->frame,q->sequence,r->status);disconnect_worker(s);return r->status==TALKMAN_AF_POSTURE_LOST?-7:-3;}
 if((q->flags&64u)&&r->lux_valid!=1u){disconnect_worker(s);return -5;}
 if(r->lux_valid&&s->lux_reports<8){
  LOG("ORIGINAL_AF_LUX frame=%u lux=%u exposureGainUs=%u histogram=exact-BF-frame exposure=latest-AEC-register-program math=original-Windows-global-AWB",q->frame,r->lux_level,q->reserved[0]);++s->lux_reports;
 }
 return 0;
}
static void clear_output(struct af_live *s,void *out,uint32_t frame){memset(s->object+0x4cb0,0,0xc90);memset(out,0,0xc90);put32(s->object,0x1c,frame);}
static void config_output(struct af_live *s){
 memcpy(s->object+0x54ec,s->object+0x3c18,0xf8);
 if(s->phase!=2&&s->windows_hpf)af_bf_windows_hpf(s->object+0x54ec);
 put32(s->object,0x4cb8,get32(s->object,0x4cb8)|256);put32(s->object,0x4cb4,1);
}
static void publish(struct af_live *s,void *out,int status){
 /* Native callers own the current/previous status cache; the utility only
  * writes the outgoing status structure. Maintain both native domains.
  */
 put32(s->object,0xc,(uint32_t)status);focus_status(s->object,status,1);put32(s->object,0x10,(uint32_t)status);pack(s->object,out);
}
static void publish_restore(struct af_live *s,void *out){
 config_output(s);
 if(s->restore_quiet){
  /* A BF handover is not an AF completion. Leave trigger completion to
   * the active AF algorithm once it has accepted its own BF generation. */
  put32(s->object,0xc,0);put32(s->object,0x10,0);pack(s->object,out);
 }else publish(s,out,2);
}
static void af_preview_feedback(struct af_live *s,uint32_t frame,unsigned status){
 if(s->dark_preview&&s->rgb_wire&&talkman_af_preview_status)
  talkman_af_preview_status(s->rgb_wire->rgb.identity,frame,
      s->caf&&!s->caf_locked&&s->runmode==1&&!s->roi_active?status:0);
}
static void reset_restore_sof(struct af_live *s){
 af_restore_sof_reset(&s->restore_sof,get32(s->object,0x5984));
}
static void restore_with_result(struct af_live *s,void *out,const char *reason,uint32_t frame,int complete_failure){
 af_preview_feedback(s,0,0);
 /* A rejected active trigger gets one terminal result. Later BF handover
  * output, including a fresh donor readout while waiting, is not a second
  * completion of that same trigger. Ordinary restore policy is unchanged. */
 s->restore_failure_emitted=complete_failure||(s->phase==2&&s->restore_failure_emitted);
 s->restore_quiet=af_resume_enabled(s)||s->restore_failure_emitted;
 s->restore_wait=0;reset_restore_sof(s);s->roi_fallback=0;s->pd_grid_misses=0;s->restore_wait_off=!af_default_on("persist.camera.talkman.afrestorewait");
 if(s->caf){s->caf_hold=now_us()+2000000u;s->caf=0;s->caf_locked=0;s->caf_terminal=0;}
 s->pending_terminal=0;s->trigger_restarts=0;
 disconnect_worker(s);s->physical_ack=0;s->phase=2;s->frames=s->invalid_frames=0;clear_output(s,out,frame);
 memcpy(s->object+0x3c18,s->backup,0xf8);uint32_t gen=frame?frame:1;put32(s->object,0x3c18,gen);
 if(complete_failure){
  config_output(s);publish(s,out,2);
  LOG("RE16_AF_TRIGGER_FAILED frame=%u reason=%s",frame,reason);
 }else publish_restore(s,out);
 LOG("RESTORE_NATIVE frame=%u reason=%s generation=%u",frame,reason,gen);
}
static void restore(struct af_live *s,void *out,const char *reason,uint32_t frame){
 restore_with_result(s,out,reason,frame,0);
}
static void restore_rejected_exchange(struct af_live *s,void *out,const char *reason,uint32_t frame){
 const int complete_failure=s->phase==1&&(!s->caf||s->caf_locked);
 restore_with_result(s,out,reason,frame,complete_failure);
}
static void restore_wait_timeout(struct af_live *s){
 /* 0x3c18 still holds the donor config that never matched: remember it so
  * begin() does not restart on it; repeated timeouts switch Windows CAF off
  * for the session (native AF continues). */
 memcpy(s->stale_cfg,s->object+0x3c18,sizeof(s->stale_cfg));s->cfg_stale=1;
 if(++s->wait_timeouts>=AF_RESTORE_MAX_TIMEOUTS&&!s->caf_off){
  s->caf_off=1;LOG("CAF_DISABLED_AFTER_TIMEOUTS timeouts=%d windows-caf=off-until-new-session",s->wait_timeouts);
 }
 s->phase=0;s->restore_wait=0;reset_restore_sof(s);
}
static int move(struct af_live *s,const struct af_reply *r,uint32_t frame){
 uint32_t action=r->original_result[1],target=r->original_result[2],delay=r->original_result[3];
 if(!action||target==0xffffffffu||
    (target==s->physical&&(!s->pd_motor||s->physical_ack||
      !(s->native_pdaf||s->legacy_pdaf))))return 0;
 if(action!=2||!talkman_af_dac_in_range(target)||delay>50)return -1;
 talkman_native_move_cb cb=(talkman_native_move_cb)(uintptr_t)get32(s->object,0x596c);
 uint32_t index=get32(s->object,0x10d4);if(index>999)return -2;
 uint32_t sof=get32(s->object,0x5984);
 if(talkman_af_send_physical(cb,(int32_t)get32(s->object,0x5968),get32(s->object,0x8794),frame,index,target,delay))return -3;
 /* ACK is the real MCT actuator return. Keep exact physical DAC separately;
  * the native compatibility cache remains in its own0..999 index domain.
  */
 s->physical=target;s->physical_ack=1;int mapped=talkman_af_range_index_from_dac_legacy(target);if(mapped<0)mapped=0;if(mapped>999)mapped=999;
 if(s->native_modes)mapped=talkman_af_index_from_dac(target);
 put32(s->object,0x10d4,(uint32_t)mapped);s->settling=now_us()+(uint64_t)delay*1000u;
 if(s->frame_gate)af_lens_frame_arm(&s->lens_frame,sof,frame);
 LOG("ORIGINAL_LENS_ACK frame=%u physical=%u settling_ms=%u native_index=%d",frame,target,delay,mapped);return 0;
}
static void publish_result(struct af_live *s,void *out,uint32_t frame,uint32_t state){
 int status=state==4?1:(state==5?2:3);
 if(s->caf){
  if(state==4||state==5)s->caf_terminal=state;
  if(s->last_status==6&&(state==1||state==2)&&s->native_modes)
   LOG("NATIVE_CAF_RETRIGGER frame=%u state=%u physical=%u source=NIPS",frame,state,s->physical);
  if(state==6)status=s->caf_terminal==4?1:(s->caf_terminal==5?2:3);
  if(s->caf_locked&&(state==4||state==5||(state==6&&s->caf_terminal))){s->phase=3;s->last_status=s->caf_terminal;}
 }else if(state==4||state==5){s->deadline=0;s->phase=3;}
 if(state!=s->last_status){LOG("ORIGINAL_AF_STATE mode=%s frame=%u state=%u physical=%u inputAccepted=1 generation=%u",s->caf?"continuous":"single",frame,state,s->physical,s->geometry.generation);s->last_status=state;}
 publish(s,out,status);
}
/* RE16 B2b: a silent return from begin() left no trace why a tap fell back to
 * the native AF. Log each distinct reason once (CAF retries every frame). */
static void begin_refused(struct af_live *s,int caf,const char *why){
 snprintf(s->refusal,sizeof(s->refusal),"%s",why);
 /* CAF retries every frame: log a reason once until a begin() succeeds. A tap
  * (single AF) is rare: log every refusal so each tap leaves a trace. */
 if(caf){if(!strcmp(s->refusal_logged,why))return;snprintf(s->refusal_logged,sizeof(s->refusal_logged),"%s",why);}
 LOG("ORIGINAL_AF_BEGIN_REFUSED mode=%s reason=%s objectMode=%u owned=%d full=%d cropped=%d roiOk=%d roiActive=%d roi=%u/%u/%u/%u sensor=%ux%u",
     caf?"continuous":"single",why,get32(s->object,0x3d5c),s->owned,s->full,s->cropped,s->roi_ok,s->roi_active,
     s->roi.x,s->roi.y,s->roi.width,s->roi.height,get32(s->object,0x3b64),get32(s->object,0x3b60));
}
static int begin_session(struct af_live *s,void *out,int caf,int restart,int keep_locked,uint32_t restart_frame){
 const char *why=!utilities()?"utilities":!s->owned?"not-owned":!af_view_supported(s)?"viewport":
  !af_roi_supported(s)?(s->roi_ok?"extended-roi-disabled":s->roi_why==1?"roi-invalid-request":"roi-outside-sensor"):
  get32(s->object,0x3d5c)!=(caf?3u:2u)?"mode":(caf&&s->caf_off)?"caf-disabled-after-timeouts":NULL;
 uint32_t index=get32(s->object,0x10d4);if(!why&&index>999)why="lens-index";
 /* RE16 B3: do not restart on the stale donor config a timed-out restore left
  * in 0x3c18; wait until the donor rewrote it (sensor configuration event). */
 if(!why&&s->cfg_stale){
  if(!memcmp(s->object+0x3c18+4,s->stale_cfg+4,sizeof(s->stale_cfg)-4))why="config-stale";else s->cfg_stale=0;
 }
 if(why){begin_refused(s,caf,why);return 0;}
 /* The lens range is this module's own calibration (kernel-verified NVM). */
 static uint32_t range_logged;
 static int range_failed_logged;
 if(talkman_af_range_refresh_from_kernel()==0){
  const uint32_t max=talkman_af_lens_max();
  if(range_logged!=max){
   range_logged=max;range_failed_logged=0;
   LOG("LENS_RANGE min=%u max=%u source=kernel_nvm",talkman_af_lens_min(),max);
  }
 }else if(!range_failed_logged){
  range_failed_logged=1;
  LOG("LENS_RANGE kernel range unavailable (errno=%d); keeping min=%u max=%u",errno,talkman_af_lens_min(),talkman_af_lens_max());
 }
 const int native_req=af_native_modes_requested();
 s->native_modes=native_req&&
     native_sensor_flag("talkman_sensor_native_modes_v1");
 s->native_pdaf=s->native_modes&&native_sensor_flag("talkman_sensor_native_pdaf_v1");
 s->legacy_pdaf=!native_req&&af_pd_property(TALKMAN_NATIVE_PDAF_PROP);
 if(!s->physical||(s->native_modes&&!s->physical_ack))
  s->physical=s->native_modes?
      talkman_af_dac_from_index(index):talkman_af_range_dac_from_index_legacy(index);
 uint32_t req_frame=get32(s->object,0x5984);
 if(restart&&af_frame_after(restart_frame,req_frame))req_frame=restart_frame;
 struct af_request q={.command=1,.mode=caf?1u:0u,
  .controls=caf?af_caf_controls(s->runmode,af_video_enabled()):0u};struct af_reply r={0};q.frame=req_frame;
 const int dark=af_dark_preview(af_opt_in(AF_DARK_PROP),caf,s->runmode,s->roi_active,keep_locked);
 if(dark)q.flags|=AF_DARK_NO_SWEEP;
 const int was_connected=s->fd>=0;
 int rc=exchange(s,&q,&r);
 /* NOT 1:1 with Windows: reconnect once if begin() hit a dead fd kept from a prior session. */
 if(rc&&!restart&&was_connected&&s->last_exchange_transport&&af_retry_enabled()){
  memset(&r,0,sizeof(r));
  rc=exchange(s,&q,&r);
 }
 if(rc){char why[28];snprintf(why,sizeof(why),"worker-exchange-%d",rc);begin_refused(s,caf,why);return 0;}
 struct af_geometry g;
 /* Single AF after a tap: the command-1 reply is the engine's default
  * centred window (the touch window only appears after its first measured
  * frame), so seed the very first BF configuration from the touch window.
  * Continuous AF already receives it from the engine; no touch = unchanged. */
 float touch[4];
 /* Pin the policy through the first BF echo and the rest of the scan.
  * For Windows single AF the centred BEGIN precedes the measured ROI. */
 s->win_bf=s->zoom_view&&q.zoom>1.f&&af_opt_in("persist.vendor.camera.talkman.re16.afwinbf");
 s->win_geometry=af_opt_in("persist.vendor.camera.talkman.re16.winbf");
 const int touched=!caf&&!s->win_bf&&af_touch_window(s,touch);
 if(touched)memcpy(r.window,touch,sizeof(touch));
 /* Config IDs are the requesting SOF, not arbitrary generation numbers.
  * The real AF port also uses this field as skip-until-frame scheduling.
  */
 if(af_live_geometry(s,&r,&g,q.frame?q.frame:1)){begin_refused(s,caf,"geometry");disconnect_worker(s);return 0;}
 s->refusal[0]=0;s->refusal_logged[0]=0;
 if(!s->phase||s->phase==2)memcpy(s->backup,s->object+0x3c18,0xf8);
 const uint64_t old_deadline=s->deadline,old_search_deadline=s->search_deadline;
 s->geometry=g;s->phase=1;s->restore_failure_emitted=0;s->frames=s->invalid_frames=0;
 s->last_frame=restart?restart_frame:0;s->last_status=~0u;s->pd_grid_misses=0;
 uint64_t start=now_us();s->deadline=start+6000000u;s->search_deadline=caf?0:start+20000000u;
 if(restart){
  if(old_deadline&&old_deadline<s->deadline)s->deadline=old_deadline;
  if(!caf&&old_search_deadline&&old_search_deadline<s->search_deadline)s->search_deadline=old_search_deadline;
  s->trigger_restarts=1;
 }else s->trigger_restarts=0;
 s->caf=caf;s->caf_locked=caf&&keep_locked;s->caf_terminal=0;
 s->dark_preview=dark;s->dark_gate=(struct af_dark_gate){0};
 if(dark)LOG("RE16_AF_AE_DARK frame=%u preview=1 sweep=0",q.frame);
 /* Both opt-in (default off) so each can be A/B tested; single AF never sets them. */
 s->caf_busy=caf&&af_opt_in("persist.camera.talkman.cafbusy");
 s->caf_rgb=caf&&af_opt_in("persist.camera.talkman.cafrgb");
 char frame_gate[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.afframe",frame_gate);
 s->frame_gate=!strcmp(frame_gate,"1");s->pending_terminal=0;
 s->pd_motor=s->frame_gate&&af_pd_motor_enabled();
 s->lens_frame=(struct af_lens_frame){0};
 char hpf[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.afhpf",hpf);
 s->windows_hpf=!strcmp(hpf,"1");
 if(s->windows_hpf)LOG("ORIGINAL_AF_BF_HPF generation=%u windows22=1 donorThresholds=1",g.generation);
 clear_output(s,out,q.frame);af_geometry_config(&g,s->object+0x3c18);config_output(s);
 if(move(s,&r,q.frame)){
  if(restart)restore_with_result(s,out,"initial-actuator-ACK",q.frame,1);
  else restore(s,out,"initial-actuator-ACK",q.frame);
  return 1;
 }
 publish(s,out,3);
 if(s->win_bf)LOG("RE16_AF_WINBF frame=%u zoom=%.4f window=%.6f/%.6f/%.6f/%.6f",
     q.frame,q.zoom,r.window[0],r.window[1],r.window[2],r.window[3]);
 if(touched)LOG("ORIGINAL_AF_TOUCH_WINDOW mode=single window=%.4f/%.4f/%.4f/%.4f",touch[0],touch[1],touch[2],touch[3]);
 if(s->roi_extended)LOG("ORIGINAL_AF_EXTENDED_ROI crop=%d rect=%u/%u/%u/%u",s->cropped,s->roi.x,s->roi.y,s->roi.width,s->roi.height);
 if(restart)LOG("RE16_AF_RESTART mode=%s locked=%d frame=%u generation=%u physical=%u",
     caf?"continuous":"single",s->caf_locked,q.frame,g.generation,s->physical);
 LOG("ORIGINAL_AF_BEGIN mode=%s controls=%u frame=%u physical=%u ROI=%u/%u/%u/%u grid=%ux%u pixels=%u generation=%u touch=%d requested=%u/%u/%u/%u aux=measured-global-histogram-when-matched",caf?"continuous":"single",caf?q.controls:1u,q.frame,s->physical,g.left,g.top,g.width,g.height,g.h,g.v,g.pixels,g.generation,s->roi_active,s->roi.x,s->roi.y,s->roi.width,s->roi.height);return 1;
}
static int begin(struct af_live *s,void *out,int caf){return begin_session(s,out,caf,0,0,0);}
__attribute__((visibility("default")))
int talkman_af_set(void *parameter,void *out,void *obj,set_fn original){
 if(!parameter||!out||!obj)return original(parameter,out,obj);
 pthread_mutex_lock(&guard);struct af_live *s=find(obj,1);unsigned type=get32(parameter,0);
 {
  /* Diagnostic only (persist.camera.talkman.afdiag=1): native AF parameter
   * stream, to map public CAF picture/video/trigger/cancel onto this pinned
   * core. Bounded; never changes behaviour. SOF(27)/stats-like spam skipped. */
  static unsigned diag_count;char v[PROP_VALUE_MAX]={0};
  __system_property_get("persist.camera.talkman.afdiag",v);
  if(v[0]=='1'&&!v[1]&&type!=27&&diag_count<400){++diag_count;
   LOG("AF_DIAG_SET type=%u w2=%u w3=%u w4=%u w5=%u w6=%u mode3d5c=%u status=%u phase=%d",type,get32(parameter,8),get32(parameter,12),get32(parameter,16),get32(parameter,20),get32(parameter,24),get32(obj,0x3d5c),get32(obj,0xc),s?s->phase:-1);}
  if(!(v[0]=='1'&&!v[1]))diag_count=0;
 }
 if(s&&type==2){
  int previously_owned=s->owned;
  Dl_info info={0};const void *p=(void *)(uintptr_t)get32(parameter,16);
  s->owned=p&&dladdr(p,&info)&&info.dli_fname&&strstr(info.dli_fname,"libactuator_talkman_bu24210_")!=NULL;
  s->roi_ok=1;s->roi_why=0;s->physical_ack=0;s->caf_off=0;s->wait_timeouts=0;
  if(!previously_owned&&windows_ois_enabled())windows_ois_apply(s,s->runmode);
 }
 if(s&&type==13){
  /* The pinned core copies 0x4c bytes at parameter+8. Rectangles start
   * at +24, stride 8, with space for up to ten before the struct ends. */
  uint32_t kind=get32(parameter,12),count=get32(parameter,20);
  struct af_region sensor=af_sensor_view(s),view=sensor,roi={0};
  int expanded=af_regions_enabled()&&s->owned;
  int ok=(expanded?kind<=2:(kind==0||kind==2))&&count<=(expanded?5u:1u);
  int why_roi=ok?0:1;
  if(s->cropped&&expanded)view=s->viewport;
  if(ok&&count){
   if(expanded){
    struct af_region candidates[5];memcpy(candidates,(const uint8_t *)parameter+24,count*sizeof(roi));
    roi=af_region_choose(candidates,count,view,sensor);
    if(s->roi_active&&(kind==1||count>1)&&roi.width&&
       af_region_inside(s->roi,sensor.width,sensor.height)&&af_region_close(roi,s->roi,view))
     roi=s->roi;
   }else{
    memcpy(&roi,(const uint8_t *)parameter+24,sizeof(roi));
   }
   ok=af_region_inside(roi,sensor.width,sensor.height);if(!ok)why_roi=2;
  }
  if(!ok&&s->roi_fallback&&(s->phase==1||s->phase==3)){ok=1;count=0;memset(&roi,0,sizeof(roi));} /* fallback session: keep ignoring the bad ROI */
  int active=ok&&count!=0;
  if((s->phase==1||s->phase==3)&&(!ok||active!=s->roi_active||
     (active&&memcmp(&roi,&s->roi,sizeof(roi)))))
   restore(s,out,"ROI-change",get32(obj,0x5984));
  s->roi_ok=ok;s->roi_active=active;s->roi=roi;s->roi_why=ok?0:why_roi;
  s->roi_extended=expanded&&(kind==1||count>1);
 }
 if(s&&type==21){
  /* Legacy gates first. W4 can also map a PP subrectangle below. */
  struct af_region sensor=af_sensor_view(s);
  uint32_t x=get32(parameter,8),y=get32(parameter,12);
  uint32_t w=get32(parameter,16),h=get32(parameter,20);
  uint32_t ppw=get32(parameter,32),pph=get32(parameter,36);
  int pp_origin_zero=!get32(parameter,24)&&!get32(parameter,28);
  int full=sensor.width&&sensor.height&&!x&&!y&&w<=sensor.width&&h<=sensor.height&&
    sensor.width-w<=8&&sensor.height-h<=8&&pp_origin_zero;
  const int valid_crop=s->owned&&x<=sensor.width&&y<=sensor.height&&
    w<=sensor.width-x&&h<=sensor.height-y&&w>=64&&h>=64&&
    ((w*16>=sensor.width)||(h*16>=sensor.height));
  const uint32_t output_w=get32(parameter,40),output_h=get32(parameter,44);
  int cropped=!full&&valid_crop&&af_regions_enabled()&&pp_origin_zero&&
    ((!ppw&&!pph)||(ppw&&pph&&ppw==output_w&&pph==output_h));
  /* Clark's op21 can report a centered VFE viewport followed by a PP crop.
   * Continuous AF without a tap can meter the centered VFE rectangle.
   * Keep the strict existing PP guard for any user/face ROI and single AF. */
  int video_crop=!full&&!cropped&&valid_crop&&
    af_opt_in("persist.vendor.camera.talkman.re16.videocropaf")&&
    abs((int)(2*x+w)-(int)sensor.width)<=8&&
    abs((int)(2*y+h)-(int)sensor.height)<=8;
  struct af_region viewport=(cropped||video_crop)?(struct af_region){x,y,w,h}:sensor;
  int zoom_view=0;
  if(valid_crop&&af_regions_enabled()&&af_opt_in(AF_ZOOM_PROP)){
   const int no_pp=pp_origin_zero&&!ppw&&!pph;
   const int identity=pp_origin_zero&&ppw&&pph&&ppw==output_w&&pph==output_h;
   if(!full||(!no_pp&&!identity)){
    full=video_crop=0;
    const struct af_region vfe={x,y,w,h};
    if(no_pp){viewport=vfe;cropped=1;}
    else cropped=af_zoom_compose(&viewport,sensor,vfe,get32(parameter,24),
          get32(parameter,28),ppw,pph,output_w,output_h);
    zoom_view=cropped;
   }
  }
  if(full!=s->full)LOG("AF_VIEWPORT full=%d viewport=%ux%u sensor=%ux%u",full,w,h,sensor.width,sensor.height);
  if(zoom_view!=s->zoom_view||cropped!=s->cropped||video_crop!=s->video_crop||
     ((cropped||video_crop)&&memcmp(&viewport,&s->viewport,sizeof(viewport)))){
   LOG("ORIGINAL_AF_CROP enabled=%d video=%d crop=%u/%u/%u/%u pp=%u/%u/%u/%u out=%u/%u",
       cropped,video_crop,x,y,w,h,get32(parameter,24),get32(parameter,28),ppw,pph,output_w,output_h);
   if(zoom_view)LOG("RE16_AF_ZOOM view=%u/%u/%u/%u sensor=%ux%u",
        viewport.x,viewport.y,viewport.width,viewport.height,sensor.width,sensor.height);
   /* A previous tap may leave the frame during pinch. Do not let it
    * block CAF. New op13 requests still have to intersect the view. */
   if(zoom_view&&s->roi_active&&!af_region_clip(s->roi,viewport).width){
    s->roi_active=s->roi_extended=0;
    s->roi=(struct af_region){0};
    LOG("RE16_AF_ZOOM cleared=previous-roi");
   }
   const int restart_video=s->caf&&af_centered_crop_mode(s)&&af_video_enabled()&&
       af_opt_in("persist.vendor.camera.talkman.re16.videocropaf")&&
       (full||cropped||(video_crop&&!s->roi_active));
   if(s->phase==1||s->phase==3){
    restore(s,out,"crop-change",get32(obj,0x5984));
    if(restart_video||zoom_view||s->zoom_view)s->caf_hold=0; /* wait for the real BF config echo */
   }
  }
  s->zoom_view=zoom_view;s->full=full;s->cropped=cropped;s->video_crop=video_crop;s->viewport=viewport;
 }
 /* Actual pinned enum:11=CANCEL,12=BESTSHOT,13=ROI,14=no-op. Public
  * headers from other Qualcomm versions insert STOP and shift these values.
  * Camera2 repeats unchanged mode/scene settings with its preview requests.
  */
 if(s&&(s->phase==1||s->phase==3)&&(!enabled()||(type==9&&get32(parameter,8)!=get32(obj,0x3d5c))||type==10||type==11||(type==12&&get32(parameter,8)!=get32(obj,0x4824))||(type==21&&!af_view_supported(s)))){
  LOG("ORIGINAL_AF_CONTROL type=%u value=%u mode=%u fullViewport=%d",type,get32(parameter,8),get32(obj,0x3d5c),s->full);
  restore(s,out,"control-or-mode-change",get32(obj,0x5984));
 }
 const uint32_t previous_runmode=s?s->runmode:0;
 if(s&&type==22){
  /* R05: Windows runs the rear OIS in its video block (0x0521=6) while in
   * video run mode and in the viewfinder/still block (0x0521=2) otherwise
   * (DCC 0AEACA05 blocks 21-23). The kernel applies it live to the open
   * BU24210 and ignores it when OIS is disabled. */
  uint32_t mode=get32(parameter,8);
  if(mode!=s->runmode){
   af_preview_feedback(s,0,0);
   if(af_video_enabled()&&s->caf&&(s->phase==1||s->phase==3)&&(mode==2||s->runmode==2)){
    LOG("ORIGINAL_CAF_RUNMODE from=%u to=%u",s->runmode,mode);
    restore(s,out,"CAF-runmode-change",get32(obj,0x5984));
   }
   if(windows_ois_enabled())windows_ois_apply(s,mode);
   else { /* Keep the legacy 1/2 write even before AF ownership. */
    int fd=open(OIS_RUNTIME,O_WRONLY|O_CLOEXEC);
    if(fd>=0){const char *v=mode==2?"2":"1";ssize_t n=write(fd,v,1);close(fd);
     LOG("WINDOWS_OIS_RUNMODE runmode=%u ois=%s result=%zd",mode,mode==2?"video":"viewfinder-still",n);}
   }
  }
  s->runmode=mode;
 }
 if(s&&type==15&&s->caf&&(s->phase==1||s->phase==3)){
  /* Android CAF trigger: lock after the current original decision; unlock
   * resumes the same original state machine (no reconstruction). */
  int lock=get32(parameter,8)!=0;
  if(!lock&&s->phase==3){s->phase=1;s->deadline=now_us()+6000000u;s->last_status=~0u;}
  if(lock!=s->caf_locked){s->trigger_restarts=0;LOG("ORIGINAL_CAF_LOCK value=%d terminal=%u phase=%d",lock,s->caf_terminal,s->phase);}
  if(lock)af_preview_feedback(s,0,0);
  s->caf_locked=lock;
 }
 if(s&&type==6&&s->caf&&(s->phase==1||s->phase==3)){
  /* Camera1 autoFocus() in continuous mode: lock after the current original
   * decision, like the Camera2 CAF trigger; cancel(11) returns to native. */
  if(!s->caf_locked){s->trigger_restarts=0;LOG("ORIGINAL_CAF_LOCK value=1 source=autoFocus terminal=%u phase=%d",s->caf_terminal,s->phase);}
  af_preview_feedback(s,0,0);
  s->caf_locked=1;
 }
 if(s&&type==6&&!s->caf&&enabled()){
  int started=begin(s,out,0);
  /* persist.camera.talkman.afroifallback=1 (default off): a tap whose ROI is
   * outside the CAMIF (HAL mapper still on RAW coordinates, afroimap=0) starts
   * the Windows single AF on its default centred window instead of handing the
   * request to the native AF. The ROI is kept ignored while this session runs. */
  if(!started&&!s->roi_ok&&!strncmp(s->refusal,"roi-",4)&&af_opt_in("persist.camera.talkman.afroifallback")){
   const int old_ok=s->roi_ok,old_active=s->roi_active,old_fallback=s->roi_fallback;
   LOG("ORIGINAL_AF_ROI_FALLBACK reason=%s roi=%u/%u/%u/%u sensor=%ux%u ignored=1",s->refusal,s->roi.x,s->roi.y,s->roi.width,s->roi.height,get32(obj,0x3b64),get32(obj,0x3b60));
   s->roi_ok=1;s->roi_active=0;s->roi_fallback=1;started=begin(s,out,0);
   if(!started){s->roi_ok=old_ok;s->roi_active=old_active;s->roi_fallback=old_fallback;}
  }
  if(started){pthread_mutex_unlock(&guard);return 1;}
 }
 if(s&&type==6&&enabled())LOG("NATIVE_AF_REQUEST mode=%u owner=%d fullViewport=%d sensor=%ux%u crop=%u/%u/%u/%u pp=%u/%u/%u/%u out=%u/%u",get32(obj,0x3d5c),s->owned,s->full,get32(obj,0x3b64),get32(obj,0x3b60),get32(obj,0x5940),get32(obj,0x5944),get32(obj,0x5948),get32(obj,0x594c),get32(obj,0x5950),get32(obj,0x5954),get32(obj,0x5958),get32(obj,0x595c),get32(obj,0x5960),get32(obj,0x5964));
 unsigned old_width=type==3?get32(obj,0x3b64):0,old_height=type==3?get32(obj,0x3b60):0;
 int result=original(parameter,out,obj);
 if(s&&af_resume_enabled(s)&&get32(obj,0x3d5c)==3&&
    ((type==9&&get32(parameter,8)==3&&s->caf_hold)||
     (type==22&&s->runmode!=previous_runmode&&s->phase==2)||
     (type==11&&s->phase==2))){
  s->caf_hold=0;s->restore_wait=0;reset_restore_sof(s);
  LOG("RE16_CAF_RESUME type=%u runmode=%u phase=%d generation=%u",
      type,s->runmode,s->phase,get32(obj,0x3c18));
 }
 if(s&&type==3){
  s->physical_ack=0;memset(&s->aec,0,sizeof(s->aec));s->sensor_start=now_us();
  /* RE16 B2a: the readout can change while a session started in the other
   * mode is running (CAF begun while the sensor was still in the 4992x3744
   * capture mode, native_modes=0 there). The BF grid then never matches the
   * session geometry. Restore for every owned session, not only native modes
   * (afreadout=0 keeps the old native-modes-only behaviour). */
  if(s->owned&&(s->native_modes||af_default_on("persist.camera.talkman.afreadout"))){
   unsigned width=get32(obj,0x3b64),height=get32(obj,0x3b60);
   if(width!=old_width||height!=old_height){
    if(enabled())LOG("NATIVE_AF_READOUT from=%ux%u to=%ux%u mode=%u nativeModes=%d phase=%d caf=%d",
        old_width,old_height,width,height,get32(obj,0x3d5c),s->native_modes,s->phase,s->caf);
    if(af_resume_enabled(s)||s->zoom_view){
     s->full=s->cropped=s->video_crop=s->zoom_view=0;
     s->viewport=(struct af_region){0};
    }
    s->cfg_stale=0;   /* the donor just rebuilt its configuration for the new readout */
    /* Without native modes only a CAF session is restored: a locked single
     * (tap) AF in phase 3 would sit in phase 2 publishing "AF failed" to the
     * HAL while the photo is taken. Phase 2 itself must also pick up the new
     * donor config (preview -> capture -> preview before the BF echoed). */
    const int running=(s->phase==1||s->phase==3)&&(s->native_modes||s->caf);
    if(running||s->phase==2){
     /* The saved BF ROI belongs to the old CAMIF. Publish the new
      * donor configuration before requesting another Windows grid. */
     memcpy(s->backup,s->object+0x3c18,sizeof(s->backup));
     restore(s,out,"sensor-readout-change",get32(obj,0x5984));
     if(af_resume_enabled(s))s->caf_hold=0;
    }
   }
  }
 }
 if(s&&s->owned&&type==17&&result){
  float seconds,gain;memcpy(&seconds,(const uint8_t *)parameter+36,4);memcpy(&gain,(const uint8_t *)parameter+28,4);
  af_native_aec_update(&s->aec,get32(parameter,8),seconds,gain,now_us());
 }
 if(s&&s->phase==2&&(type==2||type==3))reset_restore_sof(s);
 if(s&&s->owned){if(!s->rgb_wire)s->rgb_wire=calloc(1,sizeof(*s->rgb_wire));af_measure_install(s);}
 /* SOF controls still arrive if the port withholds missing/synchronizing
  * statistic buffers; a frame-count-only timeout cannot recover that case.
  */
 if(s&&s->phase==1&&type==27){
  if(s->frame_gate)af_lens_frame_sof(&s->lens_frame,get32(obj,0x5984));
  uint64_t now=now_us();
  if(s->search_deadline&&now>s->search_deadline)restore(s,out,"whole-search-watchdog",get32(obj,0x5984));
  else if(s->deadline&&now>s->deadline)restore(s,out,"SOF-no-progress-watchdog",get32(obj,0x5984));
 }else if(s&&s->owned&&s->phase==2&&type==27&&!s->restore_wait_off){
  /* The native port can withhold ALL process callbacks while SOF advances.
   * Count only consecutive SOF deliveries without any process callback;
   * the existing invalid-process budget remains separate. */
  uint32_t sof=get32(obj,0x5984);
  if(af_restore_sof_advance(&s->restore_sof,sof,AF_RESTORE_WAIT_FRAMES)){
   LOG("RESTORE_WAIT_SOF_TIMEOUT frame=%u waited=%u generation=%u timeouts=%d",
       sof,s->restore_sof.without_process,get32(obj,0x3c18),s->wait_timeouts+1);
   /* The native set callback already ran. Leave its output alone. */
   restore_wait_timeout(s);
  }
 }
 pthread_mutex_unlock(&guard);return result;
}
/* W13 re16.diagpack: the BF grid of every statistics frame with the lens and AEC
 * state. s may be NULL (Windows AF not attached). */
static void diag_stats(const struct af_live *s,const void *stats){
 const uint32_t flags=get32(stats,0);
 const struct talkman_bf_frame *bf=(const void *)(uintptr_t)get32(stats,0x14);
 if(!(flags&4)||!bf||!bf->h||!bf->v||bf->h>18||bf->v>14)return;
 const unsigned cells=bf->h*bf->v;
 static struct tkd_bf_cell tail[252]; /* caller holds guard */
 for(unsigned i=0;i<cells;i++)for(unsigned c=0;c<4;c++){
  tail[i].sharp[c]=bf->sharp[c][i];tail[i].sum[c]=bf->sum[c][i];tail[i].count[c]=bf->count[c][i];
 }
 struct tkd_af_stats r={.stats_flags=flags,.config_id=bf->config_id,.h=bf->h,.v=bf->v};
 if(s){r.phase=(uint32_t)s->phase;r.physical=s->physical;r.aec_exposure_us=s->aec.exposure_us;
  r.aec_gain_q8=s->aec.total_gain_q8;r.aec_converged=s->aec.converged;r.caf=(uint32_t)s->caf;r.owned=(uint32_t)s->owned;}
 tkd_write(&gAfDiag,TKD_AF_STATS,get32(stats,4),&r,sizeof(r),tail,cells*sizeof(tail[0]));
}
__attribute__((visibility("default")))
void talkman_af_process_live(void *stats,void *out,void *obj,process_fn original){
 if(!stats||!out||!obj){original(stats,out,obj);return;}
 pthread_mutex_lock(&guard);struct af_live *s=find(obj,0);
 if(tkd_enabled())diag_stats(s,stats);
 if(s&&!s->phase&&enabled()&&caf_enabled()&&get32(obj,0x3d5c)==3&&now_us()>=s->caf_hold&&begin(s,out,1)){pthread_mutex_unlock(&guard);return;}
 if(!s||!s->phase){pthread_mutex_unlock(&guard);original(stats,out,obj);return;}
 uint32_t frame=get32(stats,4);const struct talkman_bf_frame *bf=(const void *)(uintptr_t)get32(stats,0x14);
 if(s->owned&&af_opt_in("persist.camera.talkman.afdiag")){
  unsigned cells=(get32(stats,0)&4)&&bf&&bf->h<=18&&bf->v<=14?bf->h*bf->v:0;
  double fv=cells?afg_frame_fv(&bf->sum[0][0],&bf->sharp[0][0],252,cells,4):0;
  LOG("RE16_AF_BF frame=%u phase=%d cells=%u gen=%u expected=%u fv=%.7f physical=%u ack=%d etUs=%u gainQ8=%u settled=%u aeTimeUs=%llu",
      frame,s->phase,cells,cells?bf->config_id:0,s->geometry.generation,fv,s->physical,s->physical_ack,
      s->aec.exposure_us,s->aec.total_gain_q8,s->aec.converged,(unsigned long long)s->aec.time);
 }
 if(s->phase==2){
  reset_restore_sof(s);
  if((get32(stats,0)&4)&&bf&&bf->config_id==get32(obj,0x3c18)){s->phase=0;s->restore_wait=0;s->wait_timeouts=0;s->cfg_stale=0;pthread_mutex_unlock(&guard);original(stats,out,obj);return;}
  /* RE16 B3: an unanswered restore (the BF frames never echo the restored
   * generation, e.g. stale backup after a readout change) used to keep the
   * session in phase 2 forever: no Windows CAF restart, native AF blocked.
   * Give up after AF_RESTORE_WAIT_FRAMES and let the native path run; CAF
   * restarts through the normal begin() after caf_hold. afrestorewait=0 disables. */
  if(!s->restore_wait_off&&++s->restore_wait>AF_RESTORE_WAIT_FRAMES){
   LOG("RESTORE_WAIT_TIMEOUT frame=%u waited=%u generation=%u bfGeneration=%u bfGrid=%ux%u timeouts=%d",frame,s->restore_wait,
       get32(obj,0x3c18),bf?bf->config_id:0,bf?bf->h:0,bf?bf->v:0,s->wait_timeouts+1);
   restore_wait_timeout(s);pthread_mutex_unlock(&guard);original(stats,out,obj);return;
  }
  clear_output(s,out,frame);publish_restore(s,out);pthread_mutex_unlock(&guard);return;
 }
 if(!enabled()||!af_view_supported(s)||!af_roi_supported(s)||(s->caf&&!caf_enabled())){restore(s,out,"disabled",frame);pthread_mutex_unlock(&guard);return;}
 if(s->phase==3){
  /* NOT 1:1 with Windows: reap a dead idle worker on preview progress.
   * Resuming locked CAF must not send command 2 to an unreset engine. */
  if(s->channel.slot){
   struct pollfd p={.fd=s->fd};
   if(poll(&p,1,0)>0&&(p.revents&(POLLHUP|POLLERR|POLLNVAL))){
    disconnect_worker(s);s->lost_channel=1;
   }
  }
  /* Keep the real terminal state without re-announcing completion on every
   * BF frame. The donor forces its done flag for statuses1/2 even when its
   * third argument is zero. Repeated old completions can be paired with a
   * newly queued trigger ID before the AF worker processes that trigger.
   */
  clear_output(s,out,frame);uint32_t status=(s->caf?s->caf_terminal:s->last_status)==4?1:2;
  put32(s->object,0xc,status);put32(s->object,0x10,status);pack(s->object,out);
  pthread_mutex_unlock(&guard);return;
 }
 clear_output(s,out,frame);++s->frames;
 const int have_bf=(get32(stats,0)&4)&&bf;
 const int window_ready=have_bf&&af_geometry_accept(&s->geometry,bf);
 const int motor_ready=now_us()>=s->settling&&
     (!s->frame_gate||af_lens_frame_accept(&s->lens_frame,frame));
 const int new_frame=!s->last_frame||(int32_t)(frame-s->last_frame)>0;
 if(!window_ready||(!motor_ready&&!s->caf_busy)||!new_frame){
  if(++s->invalid_frames>90)restore(s,out,"configuration-or-statistics-timeout",frame);
  else{
   if((s->frames<=3||s->frames%30==0)&&have_bf){
    const int native=s->native_modes;
    if(!native||!window_ready)
     LOG("WAIT_ORIGINAL_WINDOW frame=%u generation=%u expected=%u grid=%ux%u expectedGrid=%ux%u count=%u expectedCount=%u",frame,bf->config_id,s->geometry.generation,bf->h,bf->v,s->geometry.h,s->geometry.v,bf->count[0][0],s->geometry.pixels/4);
    else
     LOG("NATIVE_AF_WAIT_FRAME frame=%u generation=%u motor_ready=%d new_frame=%d",
         frame,bf->config_id,motor_ready,new_frame);
   }
   if(s->frames<=3)config_output(s);
   else if(!window_ready&&s->frames%15==0&&s->native_modes){
    LOG("NATIVE_AF_BF_RETRY frame=%u generation=%u expected=%ux%u",
        frame,s->geometry.generation,s->geometry.h,s->geometry.v);
    config_output(s);
   }
   publish(s,out,3);
  }
  pthread_mutex_unlock(&guard);return;
 }
 s->last_frame=frame;
 if(s->pending_terminal&&motor_ready&&(!s->caf_busy||s->caf_locked)){
  uint32_t state=s->pending_terminal;s->pending_terminal=0;
  s->invalid_frames=0;s->deadline=now_us()+6000000u;
  LOG("ORIGINAL_AF_SETTLED frame=%u discardedThrough=%u physical=%u",
      frame,s->lens_frame.discard_through,s->physical);
  publish_result(s,out,frame,state);pthread_mutex_unlock(&guard);return;
 }
 struct af_request q={.command=2,.frame=frame,.pixels=s->geometry.pixels,.controls=1};struct af_reply r={0};
 memcpy(&q.bf,bf,sizeof(q.bf));
 if(s->caf){q.mode=1;q.controls=af_caf_controls(s->runmode,af_video_enabled());}
 if(s->caf_busy)q.busy=!motor_ready;
 if(s->caf_rgb)q.flags|=TALKMAN_AF_CAF_RGB;
 if(af_measure_attach_hist(s,&q)<0){pthread_mutex_unlock(&guard);return;}
 if(s->caf&&(!s->rgb_wire||s->rgb_wire->rgb.frame!=frame)){
  /* Original CAF scene/stability logic needs the same-frame RGB grid. */
  if(++s->invalid_frames>90)restore(s,out,"CAF-scene-grid-timeout",frame);else publish(s,out,s->caf_terminal==4?1:(s->caf_terminal==5?2:3));
  pthread_mutex_unlock(&guard);return;
 }
 int exchanged=exchange(s,&q,&r);
 if(exchanged||!r.input_accepted){
  /* W13: one reason string covered every failure (w21-scena0); name it. */
  LOG("RE16_AF_REJECT frame=%u exchange=%d status=%u accepted=%u",frame,exchanged,r.status,r.input_accepted);
  if(tkd_enabled()){
   const struct tkd_af_reject reject={exchanged,r.status,r.input_accepted,s->physical};
   tkd_write(&gAfDiag,TKD_AF_REJECT,frame,&reject,sizeof(reject),NULL,0);
  }
  /* NOT 1:1 with Windows: bounded single restart on transport loss for an active
   * tap or locked CAF trigger when >= 1.5 s of its deadline remain. */
  const int active_trigger=s->phase==1&&(!s->caf||s->caf_locked);
  if(af_retry_enabled()&&active_trigger&&exchanged&&s->last_exchange_transport&&!r.status&&
     !s->trigger_restarts&&af_retry_has_budget(s,now_us())){
   disconnect_worker(s);
   if(begin_session(s,out,s->caf,1,s->caf_locked,frame)){
    pthread_mutex_unlock(&guard);return;
   }
   LOG("RE16_AF_RESTART_FAILED mode=%s frame=%u refusal=%s",
       s->caf?"continuous":"single",frame,s->refusal);
  }
  restore_rejected_exchange(s,out,exchanged==-7?"posture-source-lost":"original-worker-input",frame);
  pthread_mutex_unlock(&guard);return;
 }
 /* A valid settled input is forward progress. Slow real exposure plus a
  * calibrated lens scan can exceed six seconds. Busy inputs update the
  * engine but cannot extend the missing-progress watchdog.
  */
 if(q.busy){
  if(++s->invalid_frames>90){restore(s,out,"CAF-motor-not-ready",frame);pthread_mutex_unlock(&guard);return;}
 }else{
  s->invalid_frames=0;s->deadline=now_us()+6000000u;
 }
 if(q.flags&32u){
  if(!r.reserved){restore(s,out,"original-analysis-result",frame);pthread_mutex_unlock(&guard);return;}
  if(s->analysis_reports<8){LOG("ORIGINAL_AF_BRIGHTNESS frame=%u bfFrame=%u WBQ8=%u/%u analysisFnv=%08x source=real-global-BHIST wb=latest-measured-session-update",frame,q.frame,q.histogram.response_red,q.histogram.response_blue,r.reserved);++s->analysis_reports;}
 }else if(s->analysis_missing<3){LOG("ORIGINAL_AF_BRIGHTNESS_UNAVAILABLE frame=%u auxiliary=original-constructor-defaults",frame);++s->analysis_missing;}
 struct af_geometry next;
 if(af_live_geometry(s,&r,&next,s->geometry.generation)){
  restore(s,out,"original-window",frame);pthread_mutex_unlock(&guard);return;
 }
 if(memcmp(&next,&s->geometry,sizeof(next))){next.generation=frame?frame:1;s->geometry=next;af_geometry_config(&next,s->object+0x3c18);config_output(s);LOG("ORIGINAL_AF_WINDOW frame=%u ROI=%u/%u/%u/%u grid=%ux%u pixels=%u generation=%u",frame,next.left,next.top,next.width,next.height,next.h,next.v,next.pixels,next.generation);}
 uint32_t state=r.original_result[0];
 af_preview_feedback(s,q.frame,state);
 if(q.busy){
  /* NIPS consumes scene history during motion. Keep the outstanding motor
   * command and defer the public terminal decision until a settled frame. */
  if(!s->pending_terminal&&(state==4||state==5))s->pending_terminal=state;
  if(af_opt_in("persist.camera.talkman.afdiag"))
   LOG("ORIGINAL_CAF_BUSY frame=%u busy=1 state=%u physical=%u action=%u target=%u dropped=%d",frame,state,q.physical,r.original_result[1],r.original_result[2],(int)(r.original_result[1]!=0));
  publish(s,out,3);pthread_mutex_unlock(&guard);return;
 }
 if(s->caf_busy&&s->pending_terminal){
  s->caf_terminal=s->pending_terminal;s->pending_terminal=0;
 }
 if(move(s,&r,frame)){restore(s,out,"actuator-ACK",frame);pthread_mutex_unlock(&guard);return;}
 if(s->frame_gate&&s->lens_frame.waiting_for_sof&&(state==4||state==5)){
  s->pending_terminal=state;publish(s,out,3);
 }else publish_result(s,out,frame,state);
 pthread_mutex_unlock(&guard);
}
__attribute__((visibility("default")))
void talkman_af_done(void *obj,int success,void (*original)(void *,int)){
 if(!obj){original(obj,success);return;}
 pthread_mutex_lock(&guard);uint32_t dac=get32(obj,0x3500),physical=get32(obj,0x3504);original(obj,success);
 struct af_live *s=find(obj,0);
 if(s){
  s->physical_ack=success&&dac&&talkman_af_dac_in_range(physical);
  if(success){
   uint32_t index=get32(obj,0x10d4);
   if(s->physical_ack)s->physical=physical;
   else if(index<=999)s->physical=s->native_modes?
       talkman_af_dac_from_index(index):talkman_af_range_dac_from_index_legacy(index);
  }
 }
 pthread_mutex_unlock(&guard);
}
__attribute__((visibility("default")))
void talkman_af_roi(void *obj,void *unused,void (*original)(void *)){
 (void)unused;original(obj);pthread_mutex_lock(&guard);struct af_live *s=find(obj,0);
 if(s){
  if(s->phase==1||s->phase==3){
   if(!af_roi_supported(s))restore(s,s->object+0x4cb0,"unsupported-ROI",get32(obj,0x5984));
   else{af_geometry_config(&s->geometry,s->object+0x3c18);config_output(s);}
  }
 }
 pthread_mutex_unlock(&guard);
}
__attribute__((visibility("default")))
void talkman_af_destroy(void *obj,void *unused,void (*original)(void *)){
 (void)unused;pthread_mutex_lock(&guard);struct af_live *s=find(obj,0);if(s){af_measure_remove(s);disconnect_worker(s);free(s->rgb_wire);memset(s,0,sizeof(*s));}
 pthread_mutex_unlock(&guard);original(obj);
}
