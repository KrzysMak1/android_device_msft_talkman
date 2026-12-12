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
#include <sys/un.h>
#include <sys/time.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "front_face.h"
#include "aec_live.h"
#include "physical_timing.h"
#include "gain_stats.h"
#include "../sensors/imx230_long_exposure/native_modes.h"
#include "../sensors/imx230_long_exposure/clark_sensor_abi.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsAEC",__VA_ARGS__)
#define EXPORT __attribute__((visibility("default")))
static uint32_t get32(const void *p,unsigned o){uint32_t v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static float get_float(const void *p,unsigned o){float v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
struct ae_state {
 void *owner;struct talkman_aec_limits limits;
 uint64_t start,epoch,received;uint32_t session,generation,sequence,last_frame;
 int active,manual,locked,ev,pending,have,applied;
 struct talkman_aec_request queued;
 struct talkman_aec_reply result,held;
 unsigned reports,applications,native_reports,failures,fallback;
 struct talkman_front_face face;
 struct talkman_face_geometry face_geometry;
 unsigned face_submitted,face_calculated;
 struct talkman_gain_stats_history gain_stats;
 uint32_t gain_stats_last_dg;
 unsigned gain_stats_pending;
};
static struct ae_state state[2];static uint64_t next_epoch;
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
static void invalidate(struct ae_state *s){++s->generation;s->pending=s->have=s->applied=0;s->gain_stats=(struct talkman_gain_stats_history){0};s->gain_stats_last_dg=0;s->gain_stats_pending=0;}
static int face_enabled(unsigned profile){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get(profile?"persist.camera.talkman.winfrontface":
     "persist.camera.talkman.winrearface",value);
 return value[0]=='1'&&!value[1];
}
static void face_update(void *ctx,unsigned type,const void *parameter){
 const uint32_t ll=get32(ctx,0x43b0),vt=get32(ctx,0x43ac),fl=get32(ctx,0x4398);
 unsigned profile=0;
 while(profile<2&&!talkman_timing_mode_valid(profile,ll,vt,fl))++profile;
 if(profile==2||!face_enabled(profile))return;
 pthread_mutex_lock(&guard);
 struct ae_state *s=state+profile;
 if(s->owner!=ctx||!s->active){pthread_mutex_unlock(&guard);return;}
 if((type!=21&&type!=47)||!parameter||s->manual||((const uint8_t *)ctx)[0x4458]){
  s->face=(struct talkman_front_face){0};
  pthread_mutex_unlock(&guard);return;
 }
 /* Clark op21 takes rectangles in stats-port output pixels. Op47 records
  * VFE and post-processing crops. Accept the path without an extra PP crop. */
 struct talkman_face_geometry g={
  .vfe={get32(ctx,0x44cc),get32(ctx,0x44d0),get32(ctx,0x44d4),get32(ctx,0x44d8)},
  .output_w=get32(ctx,0x44ec),.output_h=get32(ctx,0x44f0)};
 const int pp_crop=get32(ctx,0x44dc)||get32(ctx,0x44e0)||
    (get32(ctx,0x44e4)&&get32(ctx,0x44e4)!=g.output_w)||
    (get32(ctx,0x44e8)&&get32(ctx,0x44e8)!=g.output_h);
 if(pp_crop||memcmp(&s->face_geometry,&g,sizeof(g)))s->face=(struct talkman_front_face){0};
 s->face_geometry=g;
 if(type==21&&!pp_crop){
  struct talkman_face_box boxes[TALKMAN_FACE_LIMIT];
  uint32_t count=get32(parameter,0x84);
  if(count>TALKMAN_FACE_LIMIT)count=0;
  memcpy(boxes,(const uint8_t *)parameter+8,count*sizeof(*boxes));
  talkman_front_face_select(&s->face,boxes,count,&g,now_us());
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
 if(profile>1||!start||action>2)return;
 pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 if(action==0||(action==2&&s->start==start)){s->face=(struct talkman_front_face){0};s->face_submitted=s->face_calculated=0;}
 if(action==0){s->epoch=++next_epoch;s->start=start;s->session=session;s->active=s->manual=0;s->last_frame=0;s->reports=s->applications=s->native_reports=s->failures=s->fallback=0;invalidate(s);}
 else if(s->start==start){s->active=action==1;if(action==2){s->epoch=++next_epoch;invalidate(s);}}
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
static int gain_stats_watchdog_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.wingainstatswd",value);
 return value[0]=='1'&&!value[1];
}
static int gain_stats_observe(uint32_t session,uint64_t start,uint64_t now,
 struct talkman_isp_program_snapshot *isp){
 void *h=dlopen("/vendor/lib/libtalkman_windows_gamma.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!h)return 1;
 int (*latest)(unsigned,uint32_t,uint64_t,uint64_t,struct talkman_isp_program_snapshot *)=
    dlsym(h,"talkman_isp_program_latest_v1");
 const int missing=!latest||latest(0,session|0xfu,start,now,isp);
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
 char native[PROP_VALUE_MAX]={0};
 __system_property_get(TALKMAN_NATIVE_MODES_PROP,native);
 if(native[0]=='1'&&!native[1]){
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
EXPORT void talkman_windows_aec_submit_v1(unsigned profile,uint64_t start,uint32_t frame,int wb_mode,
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
 uint32_t digital_q8=program->gain.digital_q8;
 if(diag[0]=='1'&&!diag[1])gain_stats_trace(s->session,frame,now,exposure,&program->gain,bg,hist);
 if(compensate){
  struct talkman_isp_program_snapshot isp={0};
  const int missing=gain_stats_observe(s->session,start,now,&isp);
  digital_q8=talkman_gain_stats_update(&s->gain_stats,frame,&program->gain,missing?NULL:&isp);
  const int settled=digital_q8!=0;
  if(gain_stats_watchdog_enabled())
   digital_q8=talkman_gain_stats_watchdog(&s->gain_stats_pending,digital_q8,&program->gain,missing?NULL:&isp);
  else s->gain_stats_pending=0;
  if((diag[0]=='1'&&!diag[1])||digital_q8!=s->gain_stats_last_dg||frame%30==0)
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
 struct talkman_aec_request *q=&s->queued;memset(q,0,sizeof(*q));
 q->magic=TALKMAN_AEC_MAGIC;q->version=1;q->sequence=++s->sequence;q->profile=profile;q->session=s->session;q->generation=s->generation;
 q->epoch=s->epoch;q->start_us=start;q->queued_us=now;q->limits=s->limits;q->ev_sixths=s->ev;q->locked=s->locked;q->program=*program;
 q->statistics=(struct talkman_awb_request){.magic=TALKMAN_AWB_MAGIC,.version=2,.sequence=q->sequence,.frame=frame,
  .exposure_us=exposure,.analog_q8=program->gain.analog_q8,.digital_q8=digital_q8,
  .preview_control=1,.gain_cap_q8=256,.windows_mode=wb_mode>=0?(uint32_t)wb_mode:0};
 memcpy(&q->statistics.grid,bg,sizeof(q->statistics.grid));for(unsigned c=0;c<4;++c)memcpy(q->statistics.histogram[c],(const uint8_t *)hist+c*0x4000,1024);
 uint16_t edges[4]={0};
 if(use_face&&!s->locked&&talkman_front_face_edges(&s->face,&s->face_geometry,&q->statistics.grid,now,edges)){
  q->version=TALKMAN_AEC_FACE_VERSION;
  memcpy(q->reserved,edges,sizeof(edges));
 }
 unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;
 if(!use_face)s->face=(struct talkman_front_face){0};
 if(s->face_submitted!=face_active||(face_active&&frame%30==0)){
  s->face_submitted=face_active;
  LOG("WIN_%s_FACE_INPUT profile=%u frame=%u active=%u edges=%u/%u/%u/%u",
      profile?"FRONT":"REAR",profile,frame,face_active,edges[0],edges[1],edges[2],edges[3]);
 }
 s->pending=1;s->last_frame=frame;pthread_cond_signal(&ready);pthread_mutex_unlock(&guard);
}
void talkman_windows_aec_close(void *ctx){
 pthread_mutex_lock(&guard);for(unsigned i=0;i<4;++i)if(fps_inputs[i].owner==ctx)memset(fps_inputs+i,0,sizeof(fps_inputs[i]));for(unsigned i=0;i<2;++i)if(state[i].owner==ctx){state[i].owner=NULL;state[i].face=(struct talkman_front_face){0};state[i].limits.version=0;invalidate(state+i);}
 pthread_cond_signal(&ready);pthread_mutex_unlock(&guard);
}
static int reply_valid(const struct talkman_aec_request *q,const struct talkman_aec_reply *r){
 if(r->magic!=q->magic||r->sequence!=q->sequence||r->frame!=q->statistics.frame||r->profile!=q->profile||r->generation!=q->generation||r->epoch!=q->epoch||r->status||r->reserved||r->factory_base_iso!=(q->profile?110u:80u))return 0;
 uint32_t time=get32(r->original_AE,0),dg=get32(r->original_AE,0x1c),iso=get32(r->original_AE,0x44);uint16_t ag;memcpy(&ag,r->original_AE+0x12,2);
 uint64_t gain=(uint64_t)ag*dg;
 return time>=q->limits.min_exposure_us&&time<=q->limits.max_exposure_us&&ag>=256&&ag<=q->limits.max_analog_q8&&dg>=256&&dg<=65535&&
  gain>=65536u&&gain<=(uint64_t)q->limits.max_total_q8*256u&&iso&&r->original_AE[0x10]==1&&r->original_AE[0x3a]<=1;
}
struct connection {int fd;uint64_t epoch;struct talkman_aec_limits limits;};
static void capture(const struct talkman_aec_request *q,const struct talkman_aec_reply *r){
 char property[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",property);if(property[0]!='6'||property[1])return;
 static unsigned counts[2];if(counts[q->profile]>=32)return;unsigned id=++counts[q->profile];
 char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/aec-original-%d-camera%u-frame%u-%u.bin",getpid(),q->profile,q->statistics.frame,id);
 int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return;
 const void *blocks[]={q,r};const size_t sizes[]={sizeof(*q),sizeof(*r)};int ok=1;
 for(unsigned i=0;i<2&&ok;++i){const uint8_t *p=blocks[i];size_t n=sizes[i];while(n){ssize_t v=write(fd,p,n);if(v<0&&errno==EINTR)continue;if(v<=0){ok=0;break;}p+=v;n-=v;}}
 close(fd);LOG("ORIGINAL_AEC_CAPTURE profile=%u complete=%d file=%s",q->profile,ok,path);
}
static int calculate(struct connection *c,const struct talkman_aec_request *q,struct talkman_aec_reply *r){
 if(c->fd>=0&&(c->epoch!=q->epoch||memcmp(&c->limits,&q->limits,sizeof(c->limits)))){close(c->fd);c->fd=-1;}
 if(c->fd<0){
  c->fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(c->fd<0)return 1;
  struct timeval timeout={0,100000};setsockopt(c->fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(c->fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
  struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,q->profile?"/data/vendor/camera/windows-awb-front.sock":"/data/vendor/camera/windows-awb-rear.sock");struct ucred peer;socklen_t len=sizeof(peer);
  if(connect(c->fd,(void *)&a,sizeof(a))||getsockopt(c->fd,SOL_SOCKET,SO_PEERCRED,&peer,&len)||peer.uid!=1006){close(c->fd);c->fd=-1;return 2;}c->epoch=q->epoch;c->limits=q->limits;
 }
 if(send(c->fd,q,sizeof(*q),MSG_NOSIGNAL)!=sizeof(*q)||recv(c->fd,r,sizeof(*r),MSG_TRUNC)!=sizeof(*r)){close(c->fd);c->fd=-1;return 3;}
 return 0;
}
static void *math_loop(void *unused){
 (void)unused;struct connection c[2]={{.fd=-1},{.fd=-1}};struct talkman_aec_request *q=malloc(sizeof(*q));if(!q)return NULL;unsigned cursor=0;
 for(;;){pthread_mutex_lock(&guard);unsigned chosen=2;
  while(chosen==2){for(unsigned n=0;n<2;++n){unsigned i=(cursor+n)%2;if(state[i].pending){chosen=i;break;}}if(chosen==2)pthread_cond_wait(&ready,&guard);}
  struct ae_state *s=state+chosen;*q=s->queued;s->pending=0;cursor=1-chosen;pthread_mutex_unlock(&guard);
  struct talkman_aec_reply r={0};int error=calculate(c+chosen,q,&r);uint64_t completed=now_us();int valid=!error&&reply_valid(q,&r);
  if(!error)capture(q,&r);
  pthread_mutex_lock(&guard);s=state+chosen;
  if(s->epoch==q->epoch&&s->generation==q->generation&&s->active&&!s->manual&&completed>=q->queued_us&&completed-q->queued_us<=250000u){
   if(valid){s->result=r;s->received=q->queued_us;s->have=1;
    const unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;
    if(s->face_calculated!=face_active){
     s->face_calculated=face_active;
     LOG("WIN_%s_FACE_SOLVER profile=%u frame=%u active=%u timeUs=%u",
         chosen?"FRONT":"REAR",chosen,r.frame,face_active,get32(r.original_AE,0));
    }
    if(s->reports++<24){uint16_t ag;memcpy(&ag,r.original_AE+0x12,2);LOG("ORIGINAL_AEC_SOLVER profile=%u frame=%u timeUs=%u analogQ8=%u digitalQ8=%u factoryISO=%u converged=%u EVsixths=%d minUs=%u maxUs=%u mode=%d original_code=true",chosen,r.frame,get32(r.original_AE,0),ag,get32(r.original_AE,0x1c),get32(r.original_AE,0x44),r.original_AE[0x3a],q->ev_sixths,q->limits.min_exposure_us,q->limits.max_exposure_us,talkman_windows_aec_mode_v1());}
   }else if(s->failures++<8)LOG("ORIGINAL_AEC_UNAVAILABLE profile=%u transport=%d status=%u valid=%d timeUs=%u iso=%u flags=%u/%u",chosen,error,r.status,valid,get32(r.original_AE,0),get32(r.original_AE,0x44),r.original_AE[0x10],r.original_AE[0x3a]);
  }
  pthread_mutex_unlock(&guard);
 }
 return NULL;
}
/* Windows +-3 EV (CPropertiesEA 42e596): the native AEC keeps only +-12
 * sixths at ctx+0x12c4; remember the requested value of this context. */
static struct {void *ctx;int ev;int valid;} ev_requests[4];
static pthread_mutex_t ev_guard=PTHREAD_MUTEX_INITIALIZER;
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
 if(ctx&&(type==17||type==21||type==40||type==47)&&talkman_windows_aec_mode_v1())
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
 if(max<256||max>physical_fps)max=physical_fps;if(min<256||min>max)min=max;
 limits.min_fps_q8=min;limits.max_fps_q8=max;limits.min_exposure_us=((uint64_t)ll*1000000u+vt-1u)/vt;
 uint32_t period=256000000u/min,margin=((uint64_t)(profile?9u:20u)*ll*1000000u+vt-1u)/vt;
 if(period<=margin||period>1000000u||sensor_limits(profile,&limits))return;limits.max_exposure_us=period-margin;
 int ev=requested_ev(ctx,(int32_t)get32(ctx,0x12c4)),locked=get32(ctx,0x4808)!=0;if(ev< -18||ev>18)return; /* Windows +-3 EV */
 pthread_mutex_lock(&guard);struct ae_state *s=state+profile;
 if(s->owner!=ctx||memcmp(&s->limits,&limits,sizeof(limits))){s->owner=ctx;s->limits=limits;s->face=(struct talkman_front_face){0};invalidate(s);}
 if(s->ev!=ev){s->ev=ev;s->reports=s->applications=0;++s->generation;s->pending=s->have=0;if(!locked)s->applied=0;}
 if(s->locked!=locked)s->applications=0;
 if(s->locked&&!locked)invalidate(s);s->locked=locked;
 if((type==2||type==35)&&talkman_windows_aec_mode_v1())LOG("ORIGINAL_AEC_CONTROL profile=%u nativeType=%u nativeReturn=%d locked=%d EVsixths=%d",profile,type,status,locked,ev);
 int selected=talkman_windows_aec_mode_v1();
 if(type!=57||!out||get32(out,0xca0)!=1||!selected){pthread_mutex_unlock(&guard);return;}
 if(s->native_reports++<8)LOG("NATIVE_AEC_SOF profile=%u frame=%u lines=%u gain=%f time=%f ISO=%u settled=%u flash=%u/%u/%u lock=%d EVsixths=%d",profile,get32(out,0x8c),get32(out,8),get_float(out,4),get_float(out,0x7c),get32(out,0x30),get32(out,0),get32(out,0x60),get32(out,0x68),get32(out,0x90),locked,ev);
 uint64_t now=now_us();uint64_t max_age=(uint64_t)256000000u/min+250000u;
 int flash=get32(out,0x60)||get32(out,0x68)||get32(out,0x90)||ais_led_busy(ctx); /* native AE owns every LED sequence */
 const struct talkman_aec_reply *r=s->have&&now>=s->received&&now-s->received<=max_age?&s->result:NULL;
 if(locked&&s->applied)r=&s->held;
 /* Clark AIS ctx+0x1254 selects OFF (0), AUTO (1) or ON (2).
  * out+0x90 is the current flash decision, so AUTO can change it on every frame.
  * With the switch enabled, keep native metering from flash-mode setup through still. */
 uint32_t led_mode=get32(ctx,0x1254);
 char flash_native[PROP_VALUE_MAX]={0};
 int native_metering=profile==0 && (led_mode==1||led_mode==2) &&
     __system_property_get("persist.camera.talkman.flashnative",flash_native)==1 &&
     flash_native[0]=='1';
 unsigned fallback=selected!=2?1:!s->active?2:s->manual?3:native_metering?6:flash?4:!r?5:0;
 if(fallback!=s->fallback){s->fallback=fallback;if(selected==2)LOG("ORIGINAL_AEC_ROUTE profile=%u route=%s reason=%u",profile,fallback?"native":"original",fallback);}
 if(tone_diag_enabled())
  LOG("WIN_TONE_SOF profile=%u session=%08x epoch=%llu generation=%u aecSof=%u statsFrame=%u statsUs=%llu sofObserveUs=%llu route=%u lock=%d",
      profile,s->session,(unsigned long long)s->epoch,s->generation,get32(out,0x8c),r?r->frame:0,
      (unsigned long long)(r==&s->result?s->received:0),(unsigned long long)now,fallback,locked);
 if(fallback){pthread_mutex_unlock(&guard);return;}
 uint16_t ag;memcpy(&ag,r->original_AE+0x12,2);uint32_t dg=get32(r->original_AE,0x1c),us=get32(r->original_AE,0);
 uint32_t lines=((uint64_t)us*vt+(uint64_t)ll*500000u)/((uint64_t)ll*1000000u);
 if(!lines||lines>(profile?65526u:65515u)){pthread_mutex_unlock(&guard);return;}
 float seconds=(float)((double)lines*ll/vt),gain=(float)((double)ag*dg/65536.);
 /* Original ISO stays in its factory domain inside the engine. The existing
  * Clark public sensitivity domain has measured base50 on both sensors;
  * convert only that interface value, preserving actual physical gains. */
 uint32_t iso=((uint64_t)get32(r->original_AE,0x44)*50u+r->factory_base_iso/2)/r->factory_base_iso;
 memcpy((uint8_t *)out+4,&gain,4);memcpy((uint8_t *)out+8,&lines,4);memcpy((uint8_t *)out+0x7c,&seconds,4);memcpy((uint8_t *)out+0x30,&iso,4);
 uint32_t settled=r->original_AE[0x3a];memcpy(out,&settled,4);
 memcpy((uint8_t *)ctx+0x12e4,&lines,4);memcpy((uint8_t *)ctx+0x12e8,&gain,4);
 s->held=*r;s->applied=1;
 if(s->applications++<24||s->applications%100==0)LOG("ORIGINAL_AEC_APPLIED profile=%u sourceFrame=%u nativeFrame=%u targetUs=%u lines=%u gain=%f nativeISO=%u factoryISO=%u converged=%u lock=%d source=original-116-byte-result",profile,r->frame,get32(out,0x8c),us,lines,gain,iso,get32(r->original_AE,0x44),settled,locked);
 pthread_mutex_unlock(&guard);
}
