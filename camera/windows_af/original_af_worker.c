/* Original Windows autofocus in an isolated, camera-UID process.
 * No camera/actuator nodes, ioctl, motor writes, or synthetic sensor source.
 * Development sockets and the explicit system-wide windows-af.sock endpoint
 * use the same authenticated protocol. Motor commands remain in the HAL.
 */
#define main calibration_worker_main
#include "../windows_lsc/native_lsc_worker.c"
#undef main
#include "original_af_engine.h"
#include "original_histogram_engine.h"
#include "original_scene_lux.h"
#include "af_protocol.h"
#include "af_worker_io.h"
#include "../talkman_shm_channel.h"
#include "original_af_rgb.h"
#include "af_pdaf_wire.h"
#include <android/log.h>
#include <sys/system_properties.h>
#include "../preview_diagnostics.h"
#include "af_posture.h"
#include "af_motion.h"
#include "af_flat_guard.h"
#include "af_caf_exp_norm.h"
#include "af_ae_dark.h"
#include "af_zoom.h"
#include "../talkman_camsched.h"
#include <time.h>
static void capture_af_rgb(const struct original_af_engine *e,const struct af_rgb_request *q,
 size_t request_bytes,const struct af_rgb_reply *r,size_t reply_bytes){
 /* Explicit bounded capture in the isolated math process; default no I/O.
  * Actual transport and normalized planes, never a fabricated live fixture. */
 char token[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.afrgbcap",token);
 if(!token[0]||!strcmp(token,"0")||strlen(token)>30)return;
 for(unsigned i=0;token[i];i++)if(!isalnum((unsigned char)token[i])&&token[i]!='-'&&token[i]!='_')return;
 static char previous[PROP_VALUE_MAX];static unsigned count;
 if(strcmp(previous,token)){strcpy(previous,token);count=0;}if(count>=16)return;
 unsigned planes=request_bytes==sizeof(*q)&&!r->base.status&&r->version==5?9216:0;
 uint32_t header[8]={0x35464143,1,request_bytes,reply_bytes,planes,count+1,q->base.sequence,q->base.frame};
 char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/afrgb-%s-%02u.bin",token,count+1);
 FILE *f=fopen(path,"wbx");if(!f)return;
 int ok=fwrite(header,sizeof(header),1,f)==1&&fwrite(q,request_bytes,1,f)==1&&fwrite(r,reply_bytes,1,f)==1;
 const uintptr_t rgb=original_af_rgb_planes(e->rgb_statistics,q->base.flags&TALKMAN_AF_CAF_RGB);
 if(ok&&planes)for(unsigned c=0;c<3;c++)if(fwrite(*(const void **)(rgb+4*c),3072,1,f)!=1)ok=0;
 if(fclose(f))ok=0;if(ok)count++;
}
static void capture_pdaf(const struct af_request *request,const struct af_pd_sample *sample,
 unsigned ordinal){
 char token[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.pdafcap",token);
 if(!token[0]||!strcmp(token,"0")||strlen(token)>30)return;
 for(unsigned i=0;token[i];++i)
  if(!isalnum((unsigned char)token[i])&&token[i]!='-'&&token[i]!='_')return;
 char path[128];snprintf(path,sizeof(path),"/data/vendor/camera/pdaf-%s-%02u.bin",token,ordinal);
 FILE *f=fopen(path,"wbx");if(!f)return;
 uint32_t header[]={1,request->sequence,request->physical,request->busy,request->bf.config_id};
 int ok=fwrite(header,sizeof(header),1,f)==1&&fwrite(sample,sizeof(*sample),1,f)==1;
 if(fclose(f)||!ok){unlink(path);return;}
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","PDAF_CAPTURE frame=%u file=%s",
   request->frame,path);
}
static void inspect_pdaf(const struct original_af_engine *engine,const struct af_request *request,const struct af_rgb_payload *rgb,
 const struct af_pd_sample *sample,unsigned *reports){
 if(!sample||request->command!=2||!af_pd_enabled()||
    !af_pd_sample_valid(sample,request->frame,rgb?rgb->identity:0,af_pd_now()))return;
 const unsigned report=++*reports;
 const int orient=af_pd_orient_mode();
 const int pd_win=af_pd_win_enabled();
 const unsigned min_conf=af_pd_min_confidence();
 if(report==1&&(orient!=AF_PD_ORIENT_DEFAULT||pd_win||min_conf!=AF_PD_NIPS_MIN_CONFIDENCE)){
  if(orient!=AF_PD_ORIENT_DEFAULT)
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
     "PDAF_ORIENT worker=%s sw_flip=%d sw_negate=%d",
     orient==AF_PD_ORIENT_HW_0101?"hw_0101_03":"sw_decode_flip180_negate",
     orient==AF_PD_ORIENT_SW_FLIP180,orient==AF_PD_ORIENT_SW_FLIP180);
  if(pd_win)
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
     "PDAF_WIN active=1 unclamped_targets=1 ring_ageout=1 full_crop_offset=1 orient=%d",
     orient);
  if(min_conf!=AF_PD_NIPS_MIN_CONFIDENCE)
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
     "PDAF_CONF minConf=%u stockThreshold=%u mode=consensus minCells=%u band=%u supportPct=%u",
     min_conf,AF_PD_NIPS_MIN_CONFIDENCE,AF_PD_AGG_MIN_CELLS,AF_PD_AGG_BAND,AF_PD_AGG_SUPPORT_PCT);
 }
 /* RE15 diagnostic: persist.camera.talkman.pdafgrid=1 logs the complete
  * compact grid (header + 192 cells, 772 B) with the lens DAC of this
  * request, every frame, for offline phase/DAC slope fitting. */
 if(af_pd_property("persist.camera.talkman.pdafgrid")){
  /* __android_log_print formats into 1024 bytes: two parts of 386 B. */
  static const char digits[]="0123456789abcdef";
  enum{PART=sizeof(sample->data)/2};
  _Static_assert(sizeof(sample->data)%2==0,"grid halves");
  char hex[2*PART+1];
  for(unsigned part=0;part<2;++part){
   const uint8_t *data=sample->data+part*PART;
   for(unsigned i=0;i<PART;++i){hex[2*i]=digits[data[i]>>4];hex[2*i+1]=digits[data[i]&15];}
   hex[2*PART]='\0';
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
     "PDAF_GRID frame=%u dac=%u busy=%u layout=%u part=%u hex=%s orient=%d",
     request->frame,request->physical,request->busy,sample->layout,part,hex,orient);
  }
 }
 if(report>16&&(sample->layout==AF_PD_LAYOUT_LEGACY||report%30))return;
 struct af_pd_grid grid;
 if(af_pd_decode(&grid,sample->data,sizeof(sample->data)))return;
 uint32_t valid=0,peak=0,confident=0,confident_min=0;
 for(unsigned i=0;i<AF_PD_CELLS;++i){
  if(grid.cells[i].phase==-512)continue;
  ++valid;
  if(grid.cells[i].confidence>peak)peak=grid.cells[i].confidence;
  if(grid.cells[i].confidence>=AF_PD_NIPS_MIN_CONFIDENCE)++confident;
  if(grid.cells[i].confidence>=min_conf)++confident_min;
 }
 const int sw_flip=orient==AF_PD_ORIENT_SW_FLIP180;
 const unsigned sc86=sw_flip?(AF_PD_COLUMNS-1-8):8;
 const unsigned sr86=sw_flip?(AF_PD_ROWS-1-6):6;
 const int raw86=grid.cells[sr86*AF_PD_COLUMNS+sc86].phase;
 const int cell86_phase=(sw_flip&&raw86!=-512)?-raw86:raw86;
 struct af_pd_rep rep;
 af_pd_select_representative(&grid,sample->layout,sw_flip,&rep);
 const int calibrated=engine->pd_calibrated&&rep.raw_phase!=-512;
 const int32_t defocus=calibrated?af_pd_window_defocus_q14_orient(engine->pd_slopes,rep.raw_phase,(int)rep.src_col,(int)rep.src_row,sample->layout,sw_flip):0;
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
   "PDAF_SHADOW frame=%u identity=%08x header=%02x/%02x/%02x/%02x cells=%u peak=%u centerPhase=%d calType1=%d clarkDefocusQ14=%d mftDefocus=%d dac=%u layout=%u motor=%u orient=%d win=%d fnv=%08x cell86Phase=%d centerCell=%u/%u centerConf=%u confident=%u confidentMin=%u minConf=%u",
   request->frame,sample->identity,grid.header[0],grid.header[1],grid.header[2],
   grid.header[3],valid,peak,rep.phase,engine->pd_calibrated,defocus,
   af_pd_mft_defocus(defocus),request->physical,sample->layout,sample->motor,
   orient,pd_win,fnv(sample->data,sizeof(sample->data)),
   cell86_phase,rep.col,rep.row,rep.confidence,confident,confident_min,min_conf);
 if(report<=16)capture_pdaf(request,sample,report);
}
enum { AF_RESET_FAILURE_STATUS = 4 };
static int reset_af(struct original_af_engine *e) {
 if(e->adapter)FN(f1,0x48b41c)(e->adapter);
 e->pd_report_count=0;
 memset((void *)e->adapter,0,0xdc);
 if(FN(f3,0x48b200)(e->adapter,e->tuning+0x1f8,(uintptr_t)e->lens)!=e->adapter||FN(f1,0x48b310)(e->adapter))return 1;
 FN(f1,0x48c71c)(e->settings);
 *(uint8_t *)(e->statistics+0x2e4)=0;
 memset((void *)(e->statistics+0x314),0,5);
 if(e->rgb_statistics){
  *(uint8_t *)(e->rgb_statistics+0x2e4)=0;
  memset((void *)(e->rgb_statistics+0x314),0,5);
 }
 return 0;
}
/* NOT 1:1 with Windows: prompt replacement of an idle/orphaned client and bounded send wait. */
static int af_worker_retry_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.afretry",value);
 return value[0]=='1'&&!value[1];
}
static int rectangle(const float *p) {
 return isfinite(p[0])&&isfinite(p[1])&&isfinite(p[2])&&isfinite(p[3])&&
 p[0]>=0&&p[1]>=0&&p[2]>0&&p[3]>0&&p[0]+p[2]<=1.00001f&&p[1]+p[3]<=1.00001f;
}
struct af_posture_session {
 uint64_t last_applied_us;
 unsigned reports;
 int requested_sensor;
};

static unsigned attach_posture(struct af_posture_session *session, struct af_request *q)
{
 char value[PROP_VALUE_MAX]={0};
 __system_property_get(AF_POSTURE_PROPERTY,value);
 enum af_posture_mode mode=af_posture_mode(value);
 if(q->command==1){
  session->last_applied_us=0;
  session->reports=0;
  if(mode!=AF_POSTURE_OFF){
   session->requested_sensor=1;
   struct af_posture_sample unused;
   af_posture_read(&unused);
  }
  return 0;
 }
 if(q->command!=2||(q->flags&TALKMAN_AF_ACCEL_VALID))return 0;

 uint64_t now=0;
 if(mode!=AF_POSTURE_OFF){
  session->requested_sensor=1;
  struct af_posture_sample sample;
  float xyz[3];
  af_posture_read(&sample);
  now=af_posture_now_us();
  int fresh=af_posture_fresh(sample.time_us,now);
  int valid=fresh&&af_posture_convert(sample.acceleration,xyz);
  unsigned count=++session->reports;
  if(count<=12||count%30==0){
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
     "AF_POSTURE frame=%u seq=%u mode=%s valid=%d sampleUs=%llu ageUs=%lld ms2=%+.4f/%+.4f/%+.4f input=%+.4f/%+.4f/%+.4f",
     q->frame,q->sequence,value,valid,(unsigned long long)sample.time_us,
     sample.time_us&&now>=sample.time_us?(long long)(now-sample.time_us):-1LL,
     sample.acceleration[0],sample.acceleration[1],sample.acceleration[2],
     valid?xyz[0]:0.f,valid?xyz[1]:0.f,valid?xyz[2]:0.f);
  }
  if(mode==AF_POSTURE_APPLY&&valid){
   memcpy(q->motion[0],xyz,sizeof(xyz));
   q->flags|=TALKMAN_AF_ACCEL_VALID;
   session->last_applied_us=now;
  }
 }
 /* An invalid sample leaves the original moving average in place. Drop the
  * current AF session after prolonged loss, or immediately on mode change. */
 return af_posture_lost(mode,session->last_applied_us,now)?TALKMAN_AF_POSTURE_LOST:0;
}

static void log_caf_retrigger(const struct original_af_engine *e,const struct af_request *q,
 const struct af_reply *r,uint32_t lux,uint32_t previous){
 /* Diagnostic only (persist.camera.talkman.afdiag=1). Every pointer is
  * checked: a wrong layout must cost a log line, not the worker process. */
 char diag[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.afdiag",diag);
 if(strcmp(diag,"1"))return;
 const uintptr_t controller=*(uintptr_t *)(e->adapter+4);if(!controller)return;
 const uintptr_t sm=*(uintptr_t *)(controller+4),caf=*(uintptr_t *)(controller+8);if(!sm||!caf)return;
 const uintptr_t rgb=*(uintptr_t *)(caf+0x18);if(!rgb)return;
 const uintptr_t ring=*(uintptr_t *)(rgb+0x18);if(!ring)return;
 const float fv=*(float *)(caf+0x1c);
 const float threshold=*(float *)(caf+((q->controls&4u)?0x68:0x60));
 /* 4f26f0 stores the mean short RGB shift at the ring head (ring+0x10 data,
  * ring+0xc head, ring+4 capacity). 4e41ec permits a search on low RGB
  * motion or high BF similarity (0.83). */
 const float *history=*(const float **)(ring+0x10);
 const uint32_t head=*(uint32_t *)(ring+0xc),capacity=*(uint32_t *)(ring+4);
 if(!history||head>=capacity)return;
 const float motion=history[head];
 const uintptr_t long_ring=*(uintptr_t *)(rgb+0x1c);
 if(!long_ring)return;
 const float *ref=*(const float **)(long_ring+0x10);
 const uint32_t index=*(uint32_t *)(long_ring+0xc);
 if(!ref||index>=*(uint32_t *)(long_ring+4))return;
 const unsigned cells=q->bf.h*q->bf.v;
 double bf=cells<=252?afg_frame_fv(&q->bf.sum[0][0],&q->bf.sharp[0][0],252,cells,4):0;
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
   "RE16_AF_NIPS frame=%u seq=%u sm=%u ticks=%u countdown=%u prev=%u state=%u action=%u target=%u physical=%u busy=%u lux=%u measured=%u bf=%.7f short=%.5f limit=%.3f similarity=%.5f min=0.83 long=%.5f base=%.3f stability=%.5f minStable=0.7",
   q->frame,q->sequence,*(uint32_t *)(sm+0x30),*(uint32_t *)(sm+0x50),*(uint32_t *)(sm+0x28),previous,r->original_result[0],
   r->original_result[1],r->original_result[2],q->physical,q->busy,lux,r->lux_valid,bf,motion,threshold,
   fv,ref[index],*(float *)(caf+((q->controls&4u)?0x6c:0x64)),*(float *)(caf+0x30));
 if(previous!=6||(r->original_result[0]!=1&&r->original_result[0]!=2))return;
 const char *reason="unknown";
 if(!(q->controls&2u)&&*(uint32_t *)(sm+0x34)==0x13&&*(uint32_t *)(sm+0x30)==10){
  const int motion_ok=motion<threshold;
  const int fv_ok=fv>0.83f;
  if(motion_ok)reason=fv_ok?"motion+fv":"motion";
  else if(fv_ok)reason="fv";
 }
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
   "ORIGINAL_CAF_RETRIGGER frame=%u state=%u reason=%s busy=%u physical=%u"
   " rgbMotion=%.3f rgbLimit=%.3f fvSimilarity=%.3f lux=%u luxMeasured=%u",
   q->frame,r->original_result[0],reason,q->busy,q->physical,motion,threshold,fv,lux,r->lux_valid);
}

/* persist.camera.talkman.cafsweep=1 (default off): flat-FV guard, see
 * af_flat_guard.h. Tunables are percent / DAC; invalid values keep defaults. */
static unsigned guard_prop_uint(const char *name,unsigned fallback,unsigned lo,unsigned hi){
 char v[PROP_VALUE_MAX]={0};__system_property_get(name,v);
 if(!v[0])return fallback;
 char *end=NULL;unsigned long n=strtoul(v,&end,10);
 return (end&&!*end&&n>=lo&&n<=hi)?(unsigned)n:fallback;
}
static void guard_configure(const struct original_af_engine *e,struct afg_state *g,int suppress){
 struct afg_config c;
 const uint32_t infinity=e->lens[1]>>16,macro=e->lens[2]&0xffffu;
 afg_defaults(&c,infinity,macro);
 char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.cafsweep",v);
 c.enabled=!suppress&&v[0]=='1'&&!v[1]&&infinity&&macro>infinity;
 c.flat_ratio=guard_prop_uint("persist.camera.talkman.cafsweepflat",20,1,90)/100.0;
 c.prominence=guard_prop_uint("persist.camera.talkman.cafsweepprom",10,1,90)/100.0;
 c.step=guard_prop_uint("persist.camera.talkman.cafsweepstep",40,25,100);
 afg_reset(g,&c);
 if(c.enabled)
  __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
    "CAF_SWEEP_ARMED range=%u..%u step=%u flat=%.2f prominence=%.2f",
    (unsigned)c.lo,(unsigned)c.hi,(unsigned)c.step,c.flat_ratio,c.prominence);
}
static void af_set_view(struct original_af_engine *e,const struct af_request *q){
 uintptr_t settings=e->settings+0xbc;
 *(uint32_t *)settings=q->mode;*(uint32_t *)(settings+4)=q->range;
 *(uint8_t *)(settings+0x30)=!!(q->flags&1);
 if(q->flags&1)memcpy((void *)(settings+0x18),q->roi,16);
 /* TRoi type, copied with the rectangle by 0x48cbd0: 1 = face (0x4f36xx sizes the BF window
  * from the face), 0 = touch and the constructor default. The weight stays 0 (TRoi default). */
 *(uint32_t *)(settings+0x28)=q->roi_type;
 memcpy((void *)(e->settings+0x338),q->viewport,16);memcpy((void *)(e->settings+0x348),&q->zoom,4);
}
static int caf_exp_norm_enabled(void){
 char v[PROP_VALUE_MAX]={0};
 const int n=__system_property_get(AF_CAF_EXP_NORM_PROP,v);
 return af_caf_exp_norm_prop_enabled(n,v[0]);
}
static int process_af_inner(struct original_af_engine *e,struct original_histogram_engine *hist,struct af_request *q,struct af_reply *r,
 const struct af_rgb_payload *rgb,struct af_rgb_reply *full,const struct af_pd_sample *phase,
 struct af_posture_session *posture_session,struct afg_state *guard,struct af_caf_exp_norm *exp_norm) {
 const int caf_rgb=!!(q->flags&TALKMAN_AF_CAF_RGB);
 if(q->magic!=TALKMAN_AF_MAGIC||q->version!=(rgb?TALKMAN_AF_RGB_VERSION:TALKMAN_AF_VERSION)||q->command>2||q->mode>2||q->range>4||
 q->flags&~(127u|TALKMAN_AF_CAF_RGB|AF_DARK_NO_SWEEP)||
 ((q->flags&AF_DARK_NO_SWEEP)&&(q->command!=1||q->mode!=1||q->controls||(q->flags&1u)))||(caf_rgb&&(!rgb||q->command!=2||q->mode!=1))||
 ((q->flags&34u)==34u)||((q->flags&32u)&&q->command!=2)||q->controls&~7u||q->roi_type>1||(q->roi_type&&!(q->flags&1u))||!talkman_af_dac_in_range(q->physical)||q->busy>1||
 ((q->flags&64u)?((q->flags&36u)!=36u||!q->reserved[0]||q->reserved[0]>0x7fffffffu):q->reserved[0]!=0)||
 q->reserved[1]||q->reserved[2]||q->pad||!rectangle(q->viewport)||
 !isfinite(q->zoom)||q->zoom<1||q->zoom>16||((q->flags&1)&&!rectangle(q->roi)))return 1;
 if(rgb){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
  if(q->command!=2||(q->controls!=0&&q->controls!=1&&q->controls!=2&&q->controls!=4)||
   af_rgb_validate(rgb,q->frame,(uint64_t)ts.tv_sec*1000000u+ts.tv_nsec/1000u))return 12;}
 for(unsigned k=0;k<2;++k)if(q->flags&(8u<<k))for(unsigned c=0;c<3;++c)
  if(!isfinite(q->motion[k][c])||fabsf(q->motion[k][c])>1000)return 2;
 if(q->flags&2){
  if(q->analysis.valid>1)return 3;
  for(unsigned i=0;i<35;++i)if(!isfinite(q->analysis.statistics[i])||q->analysis.statistics[i]<-1||q->analysis.statistics[i]>1e9f)return 3;
 }
 if(q->command==1&&reset_af(e))return AF_RESET_FAILURE_STATUS;
 if(q->command==1&&exp_norm)af_caf_exp_norm_reset(exp_norm);
 if(q->command==1&&guard)guard_configure(e,guard,!!(q->flags&AF_DARK_NO_SWEEP));
 const int accel_supplied=!!(q->flags&TALKMAN_AF_ACCEL_VALID);
 if(posture_session){
  unsigned posture_status=attach_posture(posture_session,q);
  if(posture_status)return (int)posture_status;
 }
 const int live_accel=!accel_supplied&&(q->flags&TALKMAN_AF_ACCEL_VALID);
 if(q->mode!=1&&posture_session&&posture_session->requested_sensor)
  af_posture_write_settings((uint8_t *)e->settings,live_accel,q->motion[0]);
 if(rgb&&original_af_rgb_bind(e,rgb,full,caf_rgb))return 13;
 uintptr_t s=e->statistics;
 af_set_view(e,q);
 af_bind_motion((uint8_t *)e->settings,q);
 *(uint32_t *)(s+0x2dc)=q->physical;*(uint8_t *)(s+0x2e0)=(uint8_t)q->busy;
 *(uint8_t *)(s+0x2e4)=0;
 /* Original4b6318 checks channel pointers/counts, not input.valid. Without
  * clearing these flags an inactive/control-only packet can accidentally
  * reuse a previous BF payload (the receive buffer has already changed).
  */
 if(q->command!=2)memset((void *)(s+0x314),0,5);
 if(q->command==2&&original_af_bind_bf(e,&q->bf,q->pixels,q->physical,q->busy))return 5;
 uint32_t ae[5]={300,0,0,0,0},controls[2]={0};struct original_ae_analysis analysis;
 if(q->flags&4)memcpy(ae,q->ae,20);
 memcpy(&analysis,(q->flags&2)?(const void *)&q->analysis:(const void *)(e->aec+0x194),sizeof(analysis));
 if(q->flags&32u){
  struct original_histogram_result measured={0};
  if(original_histogram_frame(hist,&q->histogram,&measured))return 10;
  memcpy(&analysis,&measured.analysis,sizeof(analysis));
  r->reserved=fnv(&analysis,sizeof(analysis));
  if(q->flags&64u){
   struct original_scene_lux_result lux;
   if(original_scene_lux(measured.cdf,q->reserved[0],&lux))return 11;
   ae[0]=lux.rounded;r->lux_valid=1;r->lux_level=lux.rounded;
  }
 }
 uint8_t *control=(uint8_t *)controls;for(unsigned i=0;i<3;++i)control[i]=!!(q->controls&(1u<<i));
 unsigned pd_available=0, pd_usable=0;
 struct af_pd_agg pd_agg={0,0,0,0};
 int32_t pd_min_defocus=INT32_MAX;
 const int pd_orient=af_pd_orient_mode();
 const int pd_sw_flip=pd_orient==AF_PD_ORIENT_SW_FLIP180;
 const int pd_win=af_pd_win_enabled();
 const unsigned pd_min_conf=af_pd_min_confidence();
 *(uint8_t *)(s+0x31c)=0;
 if(phase&&phase->motor&&q->command==2&&!q->busy&&e->pd_calibrated&&af_pd_motor_enabled()&&
    (phase->layout!=AF_PD_LAYOUT_LEGACY)==af_pd_rdi_enabled()&&
    af_pd_sample_valid(phase,q->frame,rgb?rgb->identity:0,af_pd_now())){
  struct af_pd_grid grid;
  struct af_pd_vectors vectors;
  if(!af_pd_decode(&grid,phase->data,sizeof(phase->data))){
   af_pd_windows_vectors_orient(&vectors,&grid,e->pd_slopes,phase->layout,pd_sw_flip);
   if(pd_min_conf<AF_PD_NIPS_MIN_CONFIDENCE)
    pd_usable=af_pd_aggregate_vectors(&vectors,&grid,q->physical,phase->layout,pd_sw_flip,pd_win,pd_min_conf,&pd_agg);
   else
    pd_usable=af_pd_limit_vectors_conf(&vectors,&grid,q->physical,phase->layout,pd_sw_flip,pd_win,pd_min_conf);
   if(pd_min_conf<AF_PD_NIPS_MIN_CONFIDENCE&&!pd_usable){
    static unsigned rejects;
    if(rejects++<16||rejects%120==0)
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
       "PDAF_AGG_REJECT frame=%u physical=%u minConf=%u aggCells=%u aggSupport=%u aggMedian=%d reason=%s",
       q->frame,q->physical,pd_min_conf,pd_agg.cells,pd_agg.support,pd_agg.median,
       pd_agg.cells<AF_PD_AGG_MIN_CELLS?"too-few-cells":"no-consensus");
   }
   if(pd_usable||pd_win){
    if(pd_usable){
     for(unsigned i=0;i<AF_PD_CELLS;++i)
      if(vectors.confidence[i]>=AF_PD_NIPS_MIN_CONFIDENCE&&vectors.defocus[i]<pd_min_defocus)
       pd_min_defocus=vectors.defocus[i];
    }else{
     pd_min_defocus=9999;
    }
    uint32_t frame[0x11c/4]={0};
    frame[0xf8/4]=AF_PD_COLUMNS;frame[0xfc/4]=AF_PD_ROWS;
    frame[0x108/4]=(uintptr_t)vectors.defocus;
    frame[0x110/4]=AF_PD_CELLS;frame[0x114/4]=(uintptr_t)vectors.confidence;
    ((uint8_t *)frame)[0x118]=1;
    uint8_t copied=0;
    FN(f3,0x493188)(s,(uintptr_t)frame,(uintptr_t)&copied);
    pd_available=copied!=0;
   }
  }
 }
 uintptr_t input=FN(f1,0x4943e8)(s),config=FN(f1,0x48d610)(e->settings);
 if(caf_rgb){
  int normalized=0;
  /* NOT 1:1 with Windows: compensate our own AE exposure changes before NIPS
   * compares CAF RGB scene planes (persist.camera.talkman.cafexpnorm=1). */
  if(exp_norm&&rgb&&q->mode==1&&q->command==2&&caf_exp_norm_enabled()){
   const uintptr_t planes=original_af_rgb_planes(s,1);
   const uint8_t *src[3]={
    *(const uint8_t *const *)(planes+0),
    *(const uint8_t *const *)(planes+4),
    *(const uint8_t *const *)(planes+8)};
   const unsigned cells=(unsigned)full->h*(unsigned)full->v;
   const uint16_t ae_ag=(uint16_t)(ae[2]&0xffffu);
   unsigned domain=0;
   const uint64_t eff=af_caf_exp_norm_extract(q->flags,q->reserved[0],ae[1],ae_ag,&domain);
   struct af_caf_exp_norm_info info;
   if(af_caf_exp_norm_apply(exp_norm,src,cells,eff,domain,&info)){
    uint32_t ptrs[3]={(uint32_t)(uintptr_t)exp_norm->planes[0],
                      (uint32_t)(uintptr_t)exp_norm->planes[1],
                      (uint32_t)(uintptr_t)exp_norm->planes[2]};
    memcpy((void *)(input+0x50),ptrs,sizeof(ptrs));
    normalized=1;
    if(exp_norm->reports<8||exp_norm->reports%120==0)
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
       "CAF_EXP_NORM frame=%u domain=%u effUs=%llu refUs=%llu scale=%.4f rawMean=%.2f normMean=%.2f",
       q->frame,domain,(unsigned long long)info.eff_us,(unsigned long long)info.ref_eff_us,
       info.scale,info.raw_mean,info.norm_mean);
    ++exp_norm->reports;
   }
  }
  if(!normalized)memcpy((void *)(input+0x50),(const void *)original_af_rgb_planes(s,1),3*sizeof(uint32_t));
 }
 const uint32_t previous=*(uint32_t *)(e->adapter+0x7c);
 FN(lsc_f8,0x48b500)(e->adapter,q->command==2,input,pd_available,config,(uintptr_t)ae,(uintptr_t)controls,(uintptr_t)&analysis);
 if(live_accel&&
    (posture_session->reports<=12||posture_session->reports%30==0)){
  const uintptr_t controller=*(uintptr_t *)(e->adapter+4);
  const uintptr_t posture=*(uintptr_t *)(controller+0x10);
  if(posture)__android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
    "AF_POSTURE_NIPS frame=%u seq=%u meanZ=%+.5f delta=%d reference=%u adjusted=%u",
    q->frame,q->sequence,*(float *)(posture+0x14),*(int32_t *)(posture+0x18),
    *(uint32_t *)(posture+0xc),*(uint32_t *)(posture+0x10));
 }
 r->input_accepted=!!*(uint8_t *)(*(uintptr_t *)(e->adapter+8)+0x14);
 FN(af_f2,0x48b9d8)(e->adapter,config);
 memcpy(r->original_result,(const void *)(e->adapter+0x7c),32);
 if(q->mode==1&&q->command==2)
  log_caf_retrigger(e,q,r,ae[0],previous);
 if(guard&&guard->cfg.enabled&&q->command==2&&q->mode==1&&q->busy)afg_busy(guard,r->original_result[0]);
 if(guard&&guard->cfg.enabled&&q->command==2&&q->mode==1&&!q->busy&&q->bf.h&&q->bf.v){
  /* Flat-FV guard: lens command override only; the engine keeps running. */
  const unsigned cells=q->bf.h*q->bf.v;
  const double fv=cells<=252?afg_frame_fv(&q->bf.sum[0][0],&q->bf.sharp[0][0],252,cells,4):0;
  char note[200];
  const unsigned act=afg_step(guard,q->physical,fv,r->original_result,note,sizeof(note));
  if(note[0])__android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","CAF_SWEEP frame=%u %s",q->frame,note);
  if((act&AFG_RESET_ENGINE)&&reset_af(e)){
   /* the engine adapter is half-initialised: never run it again */
   guard->cfg.enabled=0;
   __android_log_print(ANDROID_LOG_ERROR,"TalkmanWindowsAF","CAF_SWEEP engine reset failed, guard disabled");
   return AF_RESET_FAILURE_STATUS;
  }
  if((act&AFG_RESET_ENGINE)&&exp_norm)af_caf_exp_norm_reset(exp_norm);
  if((act&AFG_RESET_ENGINE)&&q->zoom>1.f&&af_pd_property(AF_ZOOM_PROP)){
   /* reset_af clears the BF valid bits and leaves a constructor-only
    * 1x1 window. Prime the new adapter as on BEGIN, without reusing BF,
    * issuing another move or rearming the flat-scene sweep. */
   af_set_view(e,q);
   uintptr_t fresh=FN(f1,0x48d610)(e->settings);
   FN(lsc_f8,0x48b500)(e->adapter,0,FN(f1,0x4943e8)(s),0,fresh,
                        (uintptr_t)ae,(uintptr_t)controls,(uintptr_t)&analysis);
   FN(af_f2,0x48b9d8)(e->adapter,fresh);
   __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
       "RE16_AF_ZOOM_RESET frame=%u grid=%ux%u",q->frame,
       *(uint32_t *)(e->adapter+0xac),*(uint32_t *)(e->adapter+0xb0));
  }
 }
 /* RE15 diagnostic: persist.camera.talkman.pdafsweep=1 replaces the lens
  * command with a triangle 650..1400..650 DAC, 25 DAC per 3 frames
  * (~6 s per direction at 30 fps), for phase/DAC fitting with PDAF_GRID.
  * The AF engine keeps running; only its move command is overridden. */
 if(af_pd_property("persist.camera.talkman.pdafsweep")){
  const unsigned steps=(1400-650)/25,phase=(q->frame/3)%(2*steps);
  const unsigned k=phase<steps?phase:2*steps-phase;
  r->original_result[1]=2;r->original_result[2]=650+25*k;r->original_result[3]=0;
 }
 if(pd_available&&(e->pd_report_count++<32||e->pd_report_count%120==0||
                   (r->original_result[1]==2&&!talkman_preview_quiet())))
  __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
      "PDAF_NIPS frame=%u physical=%u confidenceCells=%u minDefocus=%d minDefocusTarget=%d"
      " state=%u action=%u resultTarget=%u orient=%d win=%d minConf=%u"
      " aggCells=%u aggSupport=%u aggMedian=%d",
      q->frame,q->physical,pd_usable,pd_min_defocus,
      pd_usable?(int)q->physical-pd_min_defocus:0,
      r->original_result[0],r->original_result[1],r->original_result[2],
      pd_orient,pd_win,pd_min_conf,pd_agg.cells,pd_agg.support,pd_agg.accepted?pd_agg.median:0);
 memcpy(r->window,(const void *)(e->adapter+0x9c),24);
 memcpy(r->scale_window,(const void *)(e->adapter+0xb8),24);
 if(!r->h||r->h>18||!r->v||r->v>14)return 6;
 if(r->original_result[2]!=0xffffffffu&&!talkman_af_dac_in_range(r->original_result[2]))return 7;
 if(r->original_result[3]>50)return 8;
 for(unsigned c=0;c<4;++c)if(!isfinite(r->window[c])||r->window[c]<0||r->window[c]>1.0001f)return 9;
 return 0;
}
static int process_af(struct original_af_engine *e,struct original_histogram_engine *hist,struct af_request *q,struct af_reply *r,
 const struct af_rgb_payload *rgb,struct af_rgb_reply *full,const struct af_pd_sample *phase,
 struct af_posture_session *posture_session,struct afg_state *guard,struct af_caf_exp_norm *exp_norm){
 /* Never alter constructor geometry or reuse a measured scene as legacy
  * unavailable input. Each input kind retains its original owned statistics.
  * The AF adapter/lens state itself is shared and is not reconstructed. */
 uintptr_t legacy=e->statistics;
 if(rgb){if(!e->rgb_statistics)e->rgb_statistics=FN(f0,0x490ab4)();
  if(!e->rgb_statistics)return 14;e->statistics=e->rgb_statistics;}
 int status=process_af_inner(e,hist,q,r,rgb,full,phase,posture_session,guard,exp_norm);e->statistics=legacy;return status;
}
int main(int argc,char **argv) {
 if(argc!=2||strlen(argv[1])>=100||
   (strcmp(argv[1],"/data/vendor/camera/windows-af.sock")&&strncmp(argv[1],"/data/vendor/camera/talkman-af-test-",36)))return 64;
 setvbuf(stdout,NULL,_IONBF,0);
 if(initialize_math("/vendor/etc/camera/windows-iq-mapped.bin","/vendor/etc/camera/windows-rear.dcc","/data/vendor/camera/windows-owner-parsed-nvm.bin"))return 65;
 struct original_af_engine e={0};if(original_af_construct(&e))return 66;
 struct original_histogram_engine hist={0};if(original_histogram_construct(&hist))return 71;
 if(geteuid()==0&&(setgroups(0,NULL)||setgid(1006)||setuid(1006)))return 67;
 int server=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(server<0)return 68;
 struct sockaddr_un address={.sun_family=AF_UNIX};strcpy(address.sun_path,argv[1]);
 umask(0077);unlink(argv[1]);if(bind(server,(void *)&address,sizeof(address))||listen(server,4))return 69;
 printf("ORIGINAL_AF_TEST_READY pid=%d owner_NVM=true motor_output=false socket=%s\n",getpid(),argv[1]);
 /* NOT 1:1 with Windows: raise only the per-frame 3A thread after loader init. */
 struct talkman_camsched_state camsched=TALKMAN_CAMSCHED_STATE_INIT;
 (void)talkman_camsched_apply(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsAF","talkman-stock-afd");
 int pending_client=-1;
 struct ucred pending_peer={0};
 for(;;){
  int client;
  struct ucred peer={0};
  if(pending_client>=0){
   client=pending_client;peer=pending_peer;pending_client=-1;
  }else{
   client=accept4(server,NULL,NULL,SOCK_CLOEXEC);if(client<0){if(errno==EINTR)continue;return 70;}
   socklen_t length=sizeof(peer);
   if(getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&length)||(peer.uid!=0&&peer.uid!=1006)){close(client);continue;}
  }
  (void)talkman_camsched_sync(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsAF","talkman-stock-afd");
  if(af_worker_retry_enabled())af_worker_set_send_timeout(client,100u);
  struct {struct af_rgb_request q;struct af_pd_sample extension;} packet;
  struct af_rgb_request *q=&packet.q;
  /* NOT 1:1 with Windows: opt in per connection. An old bridge sends
   * its ordinary first request even when this worker supports memfd. */
  struct talkman_shm channel={.legacy=!af_pd_property("persist.camera.talkman.afshm")};
  unsigned pd_reports=0;
  struct af_posture_session posture={0};
  struct afg_state guard;memset(&guard,0,sizeof(guard));
  struct af_caf_exp_norm exp_norm;af_caf_exp_norm_reset(&exp_norm);
  const int live=!strcmp(argv[1],"/data/vendor/camera/windows-af.sock")&&peer.uid==1006;
  ssize_t n;
  int retire_engine=0;
  for(;;){
   int next_client=-1;struct ucred next_peer={0};int wait_error=0;
   const int retry_on=af_worker_retry_enabled();
   const int wait_rc=af_worker_wait_client(server,client,1006u,retry_on,&next_client,&next_peer,&wait_error);
   if(wait_rc==AF_WORKER_WAIT_CONTINUE){
    if(wait_error==EINTR)
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_IO receive-interrupted errno=%d",wait_error);
    continue;
   }
   if(wait_rc==AF_WORKER_WAIT_REPLACED){
    pending_client=next_client;pending_peer=next_peer;
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_END reason=replaced-by-new-client");
    break;
   }
   if(wait_rc==AF_WORKER_WAIT_ERROR){
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_END reason=poll-error errno=%d",wait_error);
    break;
   }
   n=talkman_shm_receive(&channel,client,&packet,sizeof(packet));
   if(n==TALKMAN_SHM_READY)continue;
   const int receive_error=n<0?errno:0;
   if(receive_error==EINTR){
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_IO receive-interrupted errno=%d",receive_error);
    continue;
   }
   if(n<=0){
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_END reason=%s bytes=%zd errno=%d",n==0?"peer-closed":"receive-error",n,receive_error);
    break;
   }
   size_t bytes_received=(size_t)n;
   size_t base_bytes=bytes_received;
   struct af_pd_sample sample;
   const struct af_pd_sample *phase=NULL;
   if(base_bytes==sizeof(q->base)+sizeof(sample)||base_bytes==sizeof(*q)+sizeof(sample)){
    base_bytes-=sizeof(sample);
    memcpy(&sample,(const uint8_t *)&packet+base_bytes,sizeof(sample));
    phase=&sample;
   }
   if(base_bytes!=sizeof(q->base)&&base_bytes!=sizeof(*q)){
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_END reason=request-size bytes=%zu base=%zu",bytes_received,base_bytes);
    break;
   }
   int rgb=base_bytes==sizeof(*q);
   if(channel.slot&&!talkman_shm_match(&channel,q->base.sequence))break;
   struct af_rgb_reply r={.base={.magic=TALKMAN_AF_MAGIC,.sequence=q->base.sequence,.frame=q->base.frame}};
   r.base.status=(uint32_t)process_af(&e,&hist,&q->base,&r.base,rgb?&q->rgb:NULL,&r,phase,live?&posture:NULL,live?&guard:NULL,live?&exp_norm:NULL);
   if(r.base.status==AF_RESET_FAILURE_STATUS)retire_engine=1;
   if(!r.base.status&&phase&&!talkman_preview_quiet())
    inspect_pdaf(&e,&q->base,rgb?&q->rgb:NULL,phase,&pd_reports);
   size_t bytes=rgb?sizeof(r):sizeof(r.base);
   capture_af_rgb(&e,q,base_bytes,&r,bytes);
   if(channel.slot&&!talkman_shm_match(&channel,r.base.sequence))break;
   int send_error=0;
   ssize_t sent=af_worker_send_reply(client,&r,bytes,retry_on,&send_error);
   if(sent!=(ssize_t)bytes||retire_engine){
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF","RE16_AF_WORKER_END reason=%s frame=%u seq=%u tx=%zd/%zu errno=%d status=%u retire=%d",
       sent!=(ssize_t)bytes?"send-error-or-size":"engine-retired",q->base.frame,q->base.sequence,sent,bytes,send_error,r.base.status,retire_engine);
    break;
   }
  }
  talkman_shm_close(&channel);
  if(posture.requested_sensor)af_posture_stop();
  close(client);
  if(retire_engine){if(pending_client>=0)close(pending_client);af_posture_shutdown();_exit(66);}
 }
}
