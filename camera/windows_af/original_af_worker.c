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
#include "original_af_rgb.h"
#include "af_pdaf_wire.h"
#include <android/log.h>
#include <sys/system_properties.h>
#include "af_posture.h"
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
 if(ok&&planes)for(unsigned c=0;c<3;c++)if(fwrite(*(const void **)(e->rgb_statistics+0x12c+4*c),3072,1,f)!=1)ok=0;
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
     "PDAF_GRID frame=%u dac=%u busy=%u layout=%u part=%u hex=%s",
     request->frame,request->physical,request->busy,sample->layout,part,hex);
  }
 }
 if(report>16&&(sample->layout==AF_PD_LAYOUT_LEGACY||report%30))return;
 struct af_pd_grid grid;
 if(af_pd_decode(&grid,sample->data,sizeof(sample->data)))return;
 uint32_t valid=0,peak=0;
 for(unsigned i=0;i<AF_PD_CELLS;++i){
  if(grid.cells[i].phase==-512)continue;
  ++valid;
  if(grid.cells[i].confidence>peak)peak=grid.cells[i].confidence;
 }
 const unsigned col=8,row=6;
 const int phase=grid.cells[row*AF_PD_COLUMNS+col].phase;
 const int calibrated=engine->pd_calibrated&&phase!=-512;
 const int32_t defocus=calibrated?af_pd_window_defocus_q14(engine->pd_slopes,phase,col,row,sample->layout):0;
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
   "PDAF_SHADOW frame=%u identity=%08x header=%02x/%02x/%02x/%02x cells=%u peak=%u centerPhase=%d calType1=%d clarkDefocusQ14=%d mftDefocus=%d dac=%u layout=%u motor=%u fnv=%08x",
   request->frame,sample->identity,grid.header[0],grid.header[1],grid.header[2],
   grid.header[3],valid,peak,phase,engine->pd_calibrated,defocus,
   af_pd_mft_defocus(defocus),request->physical,sample->layout,sample->motor,
   fnv(sample->data,sizeof(sample->data)));
 if(report<=16)capture_pdaf(request,sample,report);
}
static int reset_af(struct original_af_engine *e) {
 if(e->adapter)FN(f1,0x48b41c)(e->adapter);
 e->pd_report_count=0;
 memset((void *)e->adapter,0,0xdc);
 if(FN(f3,0x48b200)(e->adapter,e->tuning+0x1f8,(uintptr_t)e->lens)!=e->adapter||FN(f1,0x48b310)(e->adapter))return 1;
 FN(f1,0x48c71c)(e->settings);
 *(uint8_t *)(e->statistics+0x2e4)=0;
 memset((void *)(e->statistics+0x314),0,5);
 return 0;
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

static int process_af_inner(struct original_af_engine *e,struct original_histogram_engine *hist,struct af_request *q,struct af_reply *r,
 const struct af_rgb_payload *rgb,struct af_rgb_reply *full,const struct af_pd_sample *phase,
 struct af_posture_session *posture_session) {
 if(q->magic!=TALKMAN_AF_MAGIC||q->version!=(rgb?TALKMAN_AF_RGB_VERSION:TALKMAN_AF_VERSION)||q->command>2||q->mode>2||q->range>4||
 q->flags&~127u||((q->flags&34u)==34u)||((q->flags&32u)&&q->command!=2)||q->controls&~7u||q->roi_type||!talkman_af_dac_in_range(q->physical)||q->busy>1||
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
 if(q->command==1&&reset_af(e))return 4;
 const int accel_supplied=!!(q->flags&TALKMAN_AF_ACCEL_VALID);
 if(posture_session){
  unsigned posture_status=attach_posture(posture_session,q);
  if(posture_status)return (int)posture_status;
 }
 const int live_accel=!accel_supplied&&(q->flags&TALKMAN_AF_ACCEL_VALID);
 if(posture_session&&posture_session->requested_sensor)
  af_posture_write_settings((uint8_t *)e->settings,live_accel,q->motion[0]);
 if(rgb&&original_af_rgb_bind(e,rgb,full))return 13;
 uintptr_t settings=e->settings+0xbc,s=e->statistics;
 *(uint32_t *)settings=q->mode;*(uint32_t *)(settings+4)=q->range;
 *(uint8_t *)(settings+0x30)=!!(q->flags&1);
 if(q->flags&1)memcpy((void *)(settings+0x18),q->roi,16);
 memcpy((void *)(e->settings+0x338),q->viewport,16);memcpy((void *)(e->settings+0x348),&q->zoom,4);
 for(unsigned k=0;k<2;++k){*(uint8_t *)(settings+0x54+k*0x10)=!!(q->flags&(8u<<k));
  if(q->flags&(8u<<k))memcpy((void *)(settings+0x58+k*0x10),q->motion[k],12);}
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
 int32_t pd_min_defocus=INT32_MAX;
 *(uint8_t *)(s+0x31c)=0;
 if(phase&&phase->motor&&q->command==2&&!q->busy&&e->pd_calibrated&&af_pd_motor_enabled()&&
    (phase->layout!=AF_PD_LAYOUT_LEGACY)==af_pd_rdi_enabled()&&
    af_pd_sample_valid(phase,q->frame,rgb?rgb->identity:0,af_pd_now())){
  struct af_pd_grid grid;
  struct af_pd_vectors vectors;
  if(!af_pd_decode(&grid,phase->data,sizeof(phase->data))){
   af_pd_windows_vectors_at(&vectors,&grid,e->pd_slopes,phase->layout);
   pd_usable=af_pd_limit_vectors_at(&vectors,&grid,q->physical,phase->layout);
   if(pd_usable){
    for(unsigned i=0;i<AF_PD_CELLS;++i)
     if(vectors.confidence[i]>=AF_PD_NIPS_MIN_CONFIDENCE&&vectors.defocus[i]<pd_min_defocus)
      pd_min_defocus=vectors.defocus[i];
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
                   r->original_result[1]==2))
  __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAF",
      "PDAF_NIPS frame=%u physical=%u confidenceCells=%u minDefocus=%d minDefocusTarget=%d"
      " state=%u action=%u resultTarget=%u",
      q->frame,q->physical,pd_usable,pd_min_defocus,(int)q->physical-pd_min_defocus,
      r->original_result[0],r->original_result[1],r->original_result[2]);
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
 struct af_posture_session *posture_session){
 /* Never alter constructor geometry or reuse a measured scene as legacy
  * unavailable input. Each input kind retains its original owned statistics.
  * The AF adapter/lens state itself is shared and is not reconstructed. */
 uintptr_t legacy=e->statistics;
 if(rgb){if(!e->rgb_statistics)e->rgb_statistics=FN(f0,0x490ab4)();
  if(!e->rgb_statistics)return 14;e->statistics=e->rgb_statistics;}
 int status=process_af_inner(e,hist,q,r,rgb,full,phase,posture_session);e->statistics=legacy;return status;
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
 umask(0077);unlink(argv[1]);if(bind(server,(void *)&address,sizeof(address))||listen(server,1))return 69;
 printf("ORIGINAL_AF_TEST_READY pid=%d owner_NVM=true motor_output=false socket=%s\n",getpid(),argv[1]);
 for(;;){
  int client=accept4(server,NULL,NULL,SOCK_CLOEXEC);if(client<0){if(errno==EINTR)continue;return 70;}
  struct ucred peer;socklen_t length=sizeof(peer);
  if(getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&length)||(peer.uid!=0&&peer.uid!=1006)){close(client);continue;}
  struct {struct af_rgb_request q;struct af_pd_sample extension;} packet;
  struct af_rgb_request *q=&packet.q;
  unsigned pd_reports=0;
  struct af_posture_session posture={0};
  const int live=!strcmp(argv[1],"/data/vendor/camera/windows-af.sock")&&peer.uid==1006;
  ssize_t n;
  while((n=recv(client,&packet,sizeof(packet),MSG_TRUNC))>0){
   size_t bytes_received=(size_t)n;
   size_t base_bytes=bytes_received;
   struct af_pd_sample sample;
   const struct af_pd_sample *phase=NULL;
   if(base_bytes==sizeof(q->base)+sizeof(sample)||base_bytes==sizeof(*q)+sizeof(sample)){
    base_bytes-=sizeof(sample);
    memcpy(&sample,(const uint8_t *)&packet+base_bytes,sizeof(sample));
    phase=&sample;
   }
   if(base_bytes!=sizeof(q->base)&&base_bytes!=sizeof(*q))break;
   int rgb=base_bytes==sizeof(*q);
   struct af_rgb_reply r={.base={.magic=TALKMAN_AF_MAGIC,.sequence=q->base.sequence,.frame=q->base.frame}};
   r.base.status=(uint32_t)process_af(&e,&hist,&q->base,&r.base,rgb?&q->rgb:NULL,&r,phase,live?&posture:NULL);
   if(!r.base.status)inspect_pdaf(&e,&q->base,rgb?&q->rgb:NULL,phase,&pd_reports);
   size_t bytes=rgb?sizeof(r):sizeof(r.base);
   capture_af_rgb(&e,q,base_bytes,&r,bytes);
   if(send(client,&r,bytes,MSG_NOSIGNAL)!=(ssize_t)bytes)break;
  }
  if(posture.requested_sensor)af_posture_stop();
  close(client);
 }
}
